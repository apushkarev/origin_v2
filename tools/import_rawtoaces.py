"""Add RAW-to-ACES measurements to Origin without changing active revisions.

Run with the SSF Works v2 Python environment. See BUILD.md for usage.
"""
import argparse
import hashlib
import json
from pathlib import Path
import sys
import tempfile

PROJECT = Path(__file__).resolve().parents[1]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path, help="rawtoaces-data checkout")
    parser.add_argument("--ssf-works", type=Path, default=PROJECT.parent / "ssf_works_v2")
    parser.add_argument("--check", action="store_true", help="verify without writing")
    args = parser.parse_args()
    sys.path.insert(0, str(args.ssf_works.resolve() / "src"))
    from ssf_works.profiles.inputs import Sensor
    from ssf_works.profiles.measurements import INDEX, SUFFIX, encode, measurement, save_measurement

    # Convert the whole batch first. Use the same channel labels, normalization,
    # revision hashes and validation as the SSF Works "Install" button.
    batch = {}
    for path in sorted((args.source / "data/camera").glob("*.json")):
        header = json.loads(path.read_bytes())["header"]
        if header.get("license") != "Apache-2.0":
            parser.error(f"Review the data license for {path.name}")
        sensor = Sensor.read(path)
        info = measurement(sensor, sensor.camera)
        key = info["camera"]["id"]
        if key in batch:
            parser.error(f"Multiple measurements for {key}. Review them before importing.")
        batch[key] = info
    if not batch:
        parser.error("Expected camera JSON files in data/camera")

    root = PROJECT / "config/data/cameras"
    index = root / "index.json"
    if root.resolve() != root or index.is_symlink():
        parser.error("Linked camera libraries are unsupported")
    # Use the SSF Works installer lock. Immutable files go first, then a single
    # atomic index replacement. An interrupted import can simply be repeated.
    lock = root / ".install.lock"
    if not args.check:
        lock.mkdir()
    try:
        doc = json.loads(index.read_bytes())
        if doc.get("schema") != INDEX or not isinstance(doc.get("cameras"), dict):
            parser.error("Unsupported camera index")
        cameras = doc["cameras"]
        missing = []
        new = alternate = 0
        for key, info in batch.items():
            payload = encode(info)
            digest = hashlib.sha256(payload).hexdigest()
            revision = digest[:16]
            relative = f"{key}/{revision}{SUFFIX}"
            target = root / relative
            if target.parent.is_symlink() or target.is_symlink():
                parser.error(f"Linked measurement path for {key}")
            if target.exists():
                if target.read_bytes() != payload:
                    parser.error(f"Conflicting content at {relative}")
            else:
                missing.append((info, target))
            entry = dict(measurement=relative, revision=revision, sha256=digest)
            if key not in cameras:
                cameras[key] = entry
                new += 1
            elif cameras[key] != entry:
                active = cameras[key]
                if active.get("revision") == revision:
                    parser.error(f"Inconsistent index entry for {key}")
                alternate += 1
                print(f"{key}: keeping {active['revision']} active, alternate {revision}")
        if args.check and (missing or new):
            parser.error(f"Missing {len(missing)} measurements and {new} camera entries")
        for info, target in missing:
            target.parent.mkdir(exist_ok=True)
            save_measurement(info, target)
        if new:
            with tempfile.NamedTemporaryFile(dir=root, delete=False) as stream:
                staged = Path(stream.name)
                stream.write(encode(doc))
            staged.replace(index)
        print(f"{len(batch)} source files, {new} new models, {alternate} alternates, "
              f"{len(cameras)} active cameras")
    finally:
        if not args.check:
            lock.rmdir()


if __name__ == "__main__":
    main()
