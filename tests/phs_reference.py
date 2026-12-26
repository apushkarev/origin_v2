"""Independent SciPy reference for the native, projected C² PHS solution."""
import argparse
import csv
import json
from pathlib import Path
import sys

import numpy as np
from scipy.interpolate import RBFInterpolator
from scipy.spatial import cKDTree


def evaluate(x, y, q):
    residual = RBFInterpolator(x, y-x, kernel="cubic", degree=1, smoothing=1e-4)(q)
    distance = cKDTree(x).query(q)[0]
    fade = np.exp(-(np.maximum(distance-.35, 0)/.35)**2)
    return (q + residual * fade[:, None]).clip(0, 1).astype("<f4")


def grid(x, y):
    q = np.indices((33,)*3).reshape(3, -1).T / 32.
    return evaluate(x, y, q).reshape(33, 33, 33, 3)


def main():
    root = Path(__file__).resolve().parents[1]
    parser = argparse.ArgumentParser()
    parser.add_argument("--data", type=Path, default=root / "config/data")
    args = parser.parse_args()
    sys.path.insert(0, str(root.parent / "ssf_works_v2/src"))
    from ssf_works.profiles.measurements import load_measurement
    from ssf_works.profiles.inputs import Sensor, Light, library, default_lights, FULL
    from ssf_works.profiles.training import prepare, shared_domains
    from ssf_works.profiles.color import features, normalize, encode, FLOOR, Transform
    # Only evaluate the Catmull-Rom neighborhoods needed for these balanced RGB probes.
    probes = np.array([[.5, .23, .08], [.85, .96, .76], [.04, .05, .7], [.03, .85, .18]])
    offsets = np.indices((4,)*3).reshape(3, -1).T - 1
    bank = [library()[k] for k in default_lights()]
    wl = FULL * 1.e-9
    spd = wl**-5 / np.expm1(.01438776877 / (wl * 4570))
    extra = Light("P4570", "Planck", spd / spd.max())
    folder = args.data / "cameras"
    with (root / "tests/spectral.csv").open("w", newline="") as out:
        table = csv.writer(out, lineterminator="\n")
        for key, entry in json.loads((folder / "index.json").read_bytes())["cameras"].items():
            info = load_measurement(folder / entry["measurement"])
            if info.get("test_source"):
                continue
            sensor = Sensor.from_curves(info["ssf"]["values"])
            fitted = [(l, prepare(sensor, l)) for l in bank]
            domains = shared_domains(fitted)
            for light, p in fitted + [(extra, prepare(sensor, extra))]:
                bounds = domains.get(light.family, domains.get(light.id))
                x = normalize(p.source, bounds)
                y = normalize(p.destination, bounds)
                coords = normalize(encode(np.maximum(features(probes) @ p.matrix.T, FLOOR)), bounds)
                idx = ((coords*32).astype(int)[:, None, :] + offsets).clip(0, 32).reshape(-1, 3)
                cube = np.full((33, 33, 33, 3), np.nan, dtype="<f4")
                cube[tuple(idx.T)] = evaluate(x, y, idx/32.)
                xyz = Transform(p.matrix, p.linear, bounds, cube).xyz(probes)
                table.writerow([key, light.id, *("%.12g" % v for v in np.r_[p.gains, xyz.ravel()])])
            print(key, len(fitted)+1, flush=True)


if __name__ == "__main__":
    main()
