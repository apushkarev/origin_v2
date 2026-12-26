"""Refresh the shared spectral reference with the sibling SSF Works v2 environment.

Run explicitly when updating the reference materials. Ordinary builds need only
the checked-in resources. No camera measurements or fitted transforms here.
"""
import json
from pathlib import Path
import sys
import numpy as np

root = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(root.parent / "ssf_works_v2/src"))
from ssf_works.profiles.color import TO_AP1, TO_D50, TO_D65
from ssf_works.profiles.inputs import default_lights, digest, library
from ssf_works.profiles.training import NAMES, NEUTRALS, WHITE_PATCH, samples

data = samples(True)
assets = root / "assets"
neutral = np.flatnonzero(NEUTRALS & (data.targets[:len(NAMES), 1] * 84.97 >= 10))
spectra = data.reflectance.astype("<f8").tobytes() + data.targets.astype("<f8").tobytes()
assert len(spectra) == 964 * (64 + 3) * 8
(assets / "surfaces.f64").write_bytes(spectra)
reference = dict(schema="origin.surfaces/1", sha256=digest(spectra), sources=data.provenance,
                 white=WHITE_PATCH, neutrals=neutral.tolist(), to65=TO_D65.tolist(),
                 to50=TO_D50.tolist(), toAP1=TO_AP1.tolist())
(assets / "surfaces.json").write_text(json.dumps(reference, indent=2, allow_nan=False) + "\n")

# The GUI and the profiling engine both use the same full precision spectra.
path = assets / "lights.json"
catalog = json.loads(path.read_bytes())
assert set(default_lights()) == {row["id"] for row in catalog["lights"]}
for row in catalog["lights"]:
    light = library()[row["id"]]
    row["power"] = light.power.tolist()
    if light.family == "Planck":
        row["cct"] = int(light.id[1:])
path.write_text(json.dumps(catalog, separators=(",", ":"), ensure_ascii=False, allow_nan=False) + "\n")
