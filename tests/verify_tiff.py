"""Verify an unedited DSC_9435.dng render with independent TIFF and color readers."""
import argparse
from pathlib import Path

import numpy as np
import tifffile

parser = argparse.ArgumentParser()
parser.add_argument("file", type=Path)
parser.add_argument("--p3", action="store_true")
args = parser.parse_args()
reference = np.loadtxt(Path(__file__).with_name("pixels.csv"), delimiter=",")
x, y = reference[:, :2].astype(int).T
with tifffile.TiffFile(args.file) as image:
    page = image.pages[0]
    assert page.shape == (4000, 6000, 3) and page.dtype == np.uint16
    assert page.photometric.name == "RGB" and page.tags["Orientation"].value == 1
    icc = page.tags[34675].value
    assert icc[36:40] == b"acsp" and icc[16:20] == b"RGB "
    rendered = page.asarray()
start = 11 if args.p3 else 8
error = np.abs(rendered[y, x] - np.rint(reference[:, start:start+3] * 65535))
print(f"{len(x)} sites, maximum difference {error.max():g} and mean {error.mean():.6g} in 16-bit codes")
assert error.max() <= 1, "Output disagrees with the full-resolution OpenDRT reference"
