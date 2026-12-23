#!/bin/sh
# Repack the adjacent Trichromate project's baked film/print looks.
set -eu
cd "$(dirname "$0")"
root="${TRICHROMATE_ROOT:-../trichromate_dev_v2}"
python="${TRICHROMATE_PYTHON:-$root/venv/bin/python}"
PYTHONPATH="$root/src" "$python" -B cmake/film_assets.py "$root" --install
