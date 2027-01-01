"""Build Origin's film kernels or refresh only the external look library."""
from datetime import datetime
import json
from pathlib import Path
import sys
from tempfile import TemporaryDirectory

root = Path(sys.argv[1]).resolve()
sys.path.insert(0, str(root / 'native/ofx'))
import export_look
from combined import add_paper_tables, before_trims


def pack(dest):
    library = dest / 'trichromate'
    export_look.export(root, dest, library, include_metal=False, before_trims=before_trims(metal=False))
    manifest = json.loads((library / 'manifest.json').read_text())
    if manifest['version'] != 4 or manifest['encoding'] != 'Oklab-D65-v1':
        raise ValueError('This version of Origin requires Trichromate v4 Oklab-D65-v1 data.')
    if len(manifest['looks']) != len(manifest['films']) * len(manifest['prints']):
        raise ValueError('The film and print catalog is incomplete.')
    add_paper_tables(root, library)
    return library


def install():
    project = Path(__file__).resolve().parents[1]
    active = project / 'config/data/trichromate'
    if active.is_symlink() or (active.exists() and not active.is_dir()):
        raise ValueError(f'Expected a library folder at {active}')
    build = project / 'build'
    build.mkdir(exist_ok=True)
    # A failed bake leaves the current files alone. Keep code generation in
    # scratch space, so only the manifest and packed data can be installed.
    with TemporaryDirectory(dir=build) as tmp:
        new = pack(Path(tmp))
        count = len(list(new.glob('*.bin')))
        files = list(new.iterdir())
        if all((active / f.name).is_file() and (active / f.name).read_bytes() == f.read_bytes()
               for f in files):
            print('The Trichromate library is up to date.')
            return
        previous = build / datetime.now().strftime('trichromate-backup-%Y%m%d-%H%M%S-%f')
        if active.exists():
            active.rename(previous)
            print(f'Previous library saved to {previous}')
        try:
            new.rename(active)
        except OSError:
            if previous.exists():
                previous.rename(active)
            raise
        print(f'Installed {count} film and print looks in {active}. Restart Origin 2.')


def build_kernels(dest):
    from trichromate.gui.images import AP1_TO_XYZ_D50, XYZ_D50_TO_AP1

    def matrix(m):
        return '{' + ','.join('{' + ','.join(map(repr, map(float, row))) + '}' for row in m) + '}'

    pack(dest)
    (dest / 'simulation.metal').write_text(export_look.metal_source(
        linear_xyz=True, before_trims=before_trims(metal=True)))
    (dest / 'film_matrices.inc').write_text(
        'constexpr Matrix ap1ToFilm = ' + matrix(AP1_TO_XYZ_D50) + ';\n'
        'constexpr Matrix filmToAP1 = ' + matrix(XYZ_D50_TO_AP1) + ';\n')


if __name__ == '__main__':
    if sys.argv[2] == '--install':
        install()
    else:
        build_kernels(Path(sys.argv[2]))
