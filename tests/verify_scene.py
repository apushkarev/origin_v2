"""Compare paired scene exports using independent OpenEXR and TIFF decoders."""
import argparse
from pathlib import Path

import numpy as np
import OpenEXR
import tifffile

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("exr", type=Path)
parser.add_argument("tiff", type=Path, help="same processing and size as the EXR")
parser.add_argument("--chart", action="store_true", help="also check the DSC_9435 reference from BUILD.md")
args = parser.parse_args()

image = OpenEXR.File(str(args.exr), separate_channels=True)
header = image.header()
assert header["compression"] == OpenEXR.ZIP_COMPRESSION
assert header["type"] == OpenEXR.scanlineimage
assert header["dataWindow"][0].tolist() == [0, 0]
np.testing.assert_array_equal(header["dataWindow"], header["displayWindow"])
np.testing.assert_allclose(header["chromaticities"],
                           [.713, .293, .165, .830, .128, .044, .32168, .33767], atol=1e-7)
assert set(image.channels()) == set("RGB")
channels = [image.channels()[c].pixels for c in "RGB"]
height, width = channels[0].shape
assert all(c.dtype == np.float32 and c.shape == (height, width) for c in channels)
with tifffile.TiffFile(args.tiff) as tif:
    page = tif.pages[0]
    assert page.shape == (height, width, 3) and page.dtype == np.uint16
    assert "ACEScct" in page.description and 34675 not in page.tags
    pixels = page.asarray()

# Verify channel order, row order and values after ACEScct and 16-bit rounding.
peak = 0
for i, channel in enumerate(channels):
    for top in range(0, height, 128):
        v = channel[top:top + 128].astype(np.float64)
        assert np.isfinite(v).all()
        code = np.where(v <= .0078125, 10.5402377416545 * v + .0729055341958355,
                        (np.log2(np.maximum(v, .0078125)) + 9.72) / 17.52)
        delta = np.rint(np.clip(code, 0, 1) * 65535) - pixels[top:top + 128, :, i]
        peak = max(peak, int(np.max(np.abs(delta))))
print(f"{width} x {height}, float32 AP1 ZIP, peak TIFF difference {peak} codes")
assert peak <= 1

if args.chart:
    assert (width, height) == (6000, 4000)
    ref = np.loadtxt(Path(__file__).with_name("pixels.csv"), delimiter=",")
    x, y = ref[:, :2].astype(int).T
    rgb = np.stack([c[y, x] for c in channels], axis=1)
    assert min(c.min() for c in channels) < 0 and max(c.max() for c in channels) > 1
    error = np.max(np.abs(rgb - ref[:, 5:8]))
    print(f"{len(x)} chart sites, peak linear AP1 error {error:.6g}")
    assert error < 1e-5
