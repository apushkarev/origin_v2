"""Verify an unedited DSC_9435.dng render with independent TIFF and color readers."""
import argparse
from pathlib import Path

import numpy as np
import tifffile

parser = argparse.ArgumentParser()
parser.add_argument("file", type=Path)
targets = parser.add_mutually_exclusive_group()
targets.add_argument("--p3", action="store_true")
targets.add_argument("--acescct", action="store_true")
args = parser.parse_args()
reference = np.loadtxt(Path(__file__).with_name("pixels.csv"), delimiter=",")
x, y = reference[:, :2].astype(int).T
with tifffile.TiffFile(args.file) as image:
    page = image.pages[0]
    assert page.shape == (4000, 6000, 3) and page.dtype == np.uint16
    assert page.photometric.name == "RGB" and page.tags["Orientation"].value == 1
    if args.acescct:
        assert 34675 not in page.tags and "AP1 / ACEScct" in page.description
        assert page.tags[318].value == (32168, 100000, 33767, 100000)
        assert page.tags[319].value == (713, 1000, 293, 1000, 165, 1000, 830, 1000, 128, 1000, 44, 1000)
    else:
        icc = page.tags[34675].value
        assert icc[36:40] == b"acsp" and icc[16:20] == b"RGB "
    rendered = page.asarray()
if args.acescct:
    ap1 = reference[:, 5:8]
    codes = np.where(ap1 <= 0.0078125, ap1 * 10.5402377416545 + 0.0729055341958355,
                     (np.log2(np.maximum(ap1, 0.0078125)) + 9.72) / 17.52)
    expected = np.clip(codes, 0, 1)
else:
    start = 11 if args.p3 else 8
    expected = reference[:, start:start+3]
error = np.abs(rendered[y, x] - np.rint(expected * 65535))
print(f"{len(x)} sites, maximum difference {error.max():g} and mean {error.mean():.6g} in 16-bit codes")
assert error.max() <= 1, "Output disagrees with the full-resolution reference"
