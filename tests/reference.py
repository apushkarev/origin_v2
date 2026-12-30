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
parser.add_argument("--data", type=Path, default=here / "config/data")
args = parser.parse_args()
ssf = args.projects / "ssf_works_v2"
sys.path[:0] = [str(ssf / "src"), str(args.projects / "trichromate_dev_v2/src/trichromate/gui")]
import opendrt
from ssf_works.capture import load_capture
from ssf_works.chart import NAMES, CENTERS, homography, project
from ssf_works.measure import measure
from ssf_works.profiles.measurements import load_measurement
from ssf_works.profiles.inputs import Sensor, CAPTURE, library
from ssf_works.profiles.training import prepare
from phs_reference import grid
from ssf_works.profiles.color import (TO_AP1, ACES, adapt, D65, FLOOR, encode,
                                     features, normalize, smoothstep)


def origin_xyz(profile, rgb):
    """Origin's shadow extension around the independent SSF Works replay."""
    result = profile.xyz(rgb)
    peak = rgb.max(axis=1)
    mask = (peak > .005) & (peak < .10) & (rgb.min(axis=1) > 0)
    x = rgb[mask]
    hi = peak[mask, None]
    t = np.maximum(hi / .10 - .5, 0.)
    scale = (.075 + .10*t*t) / hi
    lookup = x * scale
    nn = features(lookup) @ profile.matrix.T
    q = normalize(encode(np.maximum(nn, FLOOR)), profile.bounds)
    edge = np.minimum(q, 1 - q).min(axis=1, keepdims=True)
    confidence = smoothstep((nn.min(axis=1, keepdims=True) / FLOOR - 1) * 2)
    weight = 1 - (1 - confidence) * (1 - smoothstep(2*t))
    weight *= smoothstep(x.min(axis=1, keepdims=True) / .002)
    weight *= smoothstep((hi - .005) / .015)
    weight *= smoothstep(np.ptp(x, axis=1, keepdims=True) / .002)
    weight *= smoothstep(edge * (len(profile.cube) - 1))
    result[mask] = (profile.xyz(lookup, replay=True) / scale * weight
                    + (x @ profile.linear.T) * (1 - weight))
    return result

def write(path, value):
    path.write_text(json.dumps(value, indent=2, allow_nan=False) + "\n")

root = args.data / "cameras"
entry = json.loads((root / "index.json").read_bytes())["cameras"]["nikon-d3500"]
info = load_measurement(root / entry["measurement"])
sensor = Sensor.from_curves(info["ssf"]["values"])
lamp = library()[CAPTURE]
capture_light = next(row for row in info["lights"] if row["id"] == CAPTURE)
np.testing.assert_array_equal(capture_light["power"], lamp.power)
prepared = prepare(sensor, lamp)
profile = prepared.fit(grid)
session = ssf / "sessions/D3500.ssf-session.json"
layout = json.loads(session.read_text())
dng = (session.parent / layout["chart"]).resolve()
nef = dng.parent.parent / "nef" / "DSC_9435.NEF"
wb = prepared.gains
calibration = {"ssf_sha256": info["ssf"]["normalized_sha256"], "spd_sha256": capture_light["sha256"],
               "anchor": CAPTURE, "captures": {}}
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
    xyz = origin_xyz(profile, values)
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
        xyz = origin_xyz(profile, rgb * wb * scale)
        ap1 = xyz @ TO_AP1.T
        to_d65 = adapt(ACES.whitepoint,D65) @ ACES.matrix_RGB_to_XYZ
        def display(encoding):
            out = opendrt.transform(ap1 @ to_d65.T, encoding, encode=False)
            return np.where(out<=.0031308,12.92*out,1.055*out**(1/2.4)-.055)
        pixels = np.column_stack([xy,rgb,ap1,display("rec1886"),display("displayp3")])
        np.savetxt(here/"tests/pixels.csv",pixels,delimiter=",",fmt="%.12g")
write(args.data / "d3500-reference.json",calibration)
np.savetxt(here/"tests/patches.csv",np.vstack(cases),delimiter=",",fmt="%.13g")
