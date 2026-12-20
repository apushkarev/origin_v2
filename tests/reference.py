"""Regenerate laboratory fixtures from the local SSF Works D3500 session.

Run using the SSF Works v2 environment. Python is not used by Origin itself.
"""
import argparse
from hashlib import sha256
import json
from pathlib import Path
import sys

import numpy as np
import rawpy

here = Path(__file__).resolve().parents[1]
parser = argparse.ArgumentParser()
parser.add_argument("--projects", type=Path, default=here.parent)
args = parser.parse_args()
ssf = args.projects / "ssf_works_v2"
sys.path[:0] = [str(ssf / "src"), str(args.projects / "trichromate_dev_v2/src/trichromate/gui")]
import opendrt
from ssf_works.capture import load_capture
from ssf_works.chart import NAMES, CENTERS, homography, project
from ssf_works.measure import measure
from ssf_works.profiles.package import load_profile
from ssf_works.profiles.color import TO_AP1, ACES, adapt, D65

def write(path, value):
    path.write_text(json.dumps(value, indent=2, allow_nan=False) + "\n")

def installed(kind):
    root = here / "config/data" / kind
    entry = json.loads((root / "index.json").read_bytes())["cameras"]["nikon-d3500"]
    return load_profile((root / entry["manifest"]).parent, expected_camera="Nikon D3500")

main = installed("cameras")
profile = installed("capture")
assert profile.manifest["ssf"]["normalized_sha256"] == main.manifest["ssf"]["normalized_sha256"]
for field in ("matrix","bounds","linear","cube"):
    np.testing.assert_array_equal(getattr(profile.anchors["D50"],field),getattr(main.anchors["D50"],field))
session = ssf / "sessions/D3500.ssf-session.json"
layout = json.loads(session.read_text())
dng = (session.parent / layout["chart"]).resolve()
nef = dng.parent.parent / "nef" / "DSC_9435.NEF"
lamp = "Honeycomb-4690"
wb = next(a["wb"] for a in profile.manifest["anchors"] if a["id"] == lamp)
calibration = {"profile": main.manifest["revision"], "capture": profile.manifest["revision"], "anchor": lamp, "captures": {}}
cases = []
for path in [dng, nef]:
    capture = load_capture(path)
    corners = np.array(layout["corners"])
    patches = measure(capture, None, corners, layout["width"] / 100)
    i = NAMES.index("M13")
    assert patches.usable[i] and not patches.chart.clipped[i]
    m13 = patches.chart.mean[i]
    scale = 1 / np.mean(wb * m13)
    key = sha256(path.read_bytes()).hexdigest()
    with rawpy.imread(str(path)) as r:
        data = r.raw_image_visible
        limits = np.minimum(r.camera_white_level_per_channel, r.white_level)[r.raw_colors_visible]
        record = dict(file=path.name, m13=m13.tolist(), pixels=int(patches.chart.count[i]),
                      scale=scale, black=r.black_level_per_channel, white=r.white_level,
                      sensor_sha256=sha256(data.astype("<u2").tobytes()).hexdigest(),
                      clipped=int(np.sum(data >= limits)))
    calibration["captures"][key] = record
    print(path.name, record)
    # Uncorrected central pixels are distinct from the flat-corrected chart fit.
    # The first 864 rows are balanced CMP patch means. The rest exercise range handling.
    values = np.vstack([patches.chart.mean * wb * scale, [[0,0,0], [-.002,.01,.012],
        [.18,.18,.18], [1.3,.6,.29], [1,.999,.998], [.0003,.004,.005], [4.,1.,.05]]])
    xyz = profile.xyz(values, lamp, balanced=True)
    cases.append(np.column_stack([values,xyz,xyz @ TO_AP1.T]))
    if path == dng:
        # Single-site comparison against a full-resolution, bilinear development.
        # Use central CFA cells inside the patches, away from crop boundaries.
        xy = (project(homography(corners), CENTERS)*2).astype(int)
        with rawpy.imread(str(path)) as raw:
            d = raw.raw_image_visible.astype(float)
            rgb = np.zeros((len(xy),3))
            for c in range(3):
                mask = np.minimum(raw.raw_colors_visible,3)
                w = np.where(mask==3,1,mask)==c
                x,y = xy.T
                numerator,denominator = 0,0
                for dy in (-1,0,1):
                    for dx in (-1,0,1):
                        f = w[y+dy,x+dx]*(2-abs(dx))*(2-abs(dy))
                        numerator += f*(d[y+dy,x+dx]-150)
                        denominator += f
                # Preserve each known site, especially green with four green diagonals.
                rgb[:,c] = np.where(w[y,x],d[y,x]-150,numerator/denominator)/(raw.white_level-150)
            xy -= [raw.sizes.crop_left_margin,raw.sizes.crop_top_margin]
        xyz = profile.xyz(rgb, lamp, scale=scale)
        ap1 = xyz @ TO_AP1.T
        to_d65 = adapt(ACES.whitepoint,D65) @ ACES.matrix_RGB_to_XYZ
        def display(encoding):
            out = opendrt.transform(ap1 @ to_d65.T, encoding, encode=False)
            return np.where(out<=.0031308,12.92*out,1.055*out**(1/2.4)-.055)
        pixels = np.column_stack([xy,rgb,ap1,display("rec1886"),display("displayp3")])
        np.savetxt(here/"tests/pixels.csv",pixels,delimiter=",",fmt="%.12g")
write(here/"config/data/d3500-reference.json",calibration)
np.savetxt(here/"tests/patches.csv",np.vstack(cases),delimiter=",",fmt="%.13g")
