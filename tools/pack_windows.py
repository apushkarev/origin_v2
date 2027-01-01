"""Stage a source-only snapshot for a Windows build, with the matching film renderer."""
import argparse
import json
from pathlib import Path
import subprocess
import tarfile

project = Path(__file__).resolve().parents[1]
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('archive', type=Path)
parser.add_argument('--film', type=Path, default=project / 'build/dev/film')
parser.add_argument('--libraw', type=Path, default=project.parent / 'LibRaw')
parser.add_argument('--trichromate', type=Path, default=project.parent / 'trichromate_dev_v2')
args = parser.parse_args()


def add(root, source, destination=None):
    path = root / source
    if not path.is_file() or path.is_symlink():
        raise ValueError(f'Expected regular file at {path}')
    archive.add(path, arcname=destination or source, recursive=False)


def tracked(root, *inputs):
    files = subprocess.check_output(['git', 'ls-files', '-z', '--', *inputs], cwd=root)
    return files.decode().rstrip('\0').split('\0')


with tarfile.open(args.archive, 'w:gz', compresslevel=3) as archive:
    # Limit the snapshot to build inputs, public documentation and test fixtures.
    sources = set(tracked(project, 'CMakeLists.txt', 'BUILD.md', 'README.md', 'MANUAL.md', 'LICENSE',
                        'assets', 'licenses', 'src', 'tests', 'cmake/*.cmake', 'config/data/cameras',
                        'config/data/d3500-reference.json', 'research/shadows/study.cpp'))
    sources.update(['config/update-key.pub', 'cmake/Updates.cmake', 'cmake/UpdateSDK.cmake',
                    'src/updates.h', 'src/updates_win.cpp', 'tools/update_feeds.py', 'tests/test_update_feeds.py',
                    'assets/Origin.ico', 'cmake/Origin.rc.in', 'cmake/WindowsDeps.cmake',
                    'cmake/WindowsPackage.cmake', 'tools/build_windows.cmd',
                    'cmake/ReleaseData.cmake', 'cmake/WindowsRelease.cmake',
                    'cmake/Origin.iss', 'cmake/InnoSetup.cmake', 'licenses/Qt-LGPL.txt',
                    'cmake/FilmHlsl.cmake', 'src/direct_compute.h', 'src/direct_spatial.cpp', 'src/spatial.hlsl',
                    'src/direct_film.cpp', 'src/film.hlsl', 'src/display_pass.hlsli', 'src/direct_export.cpp',
                    'src/export.hlsl', 'src/publish.hlsl', 'src/dng.h', 'src/dng.hlsl',
                    'src/clear.hlsl', 'src/classify.hlsl', 'src/analysis.hlsl', 'src/direct_analysis.cpp',
                    'src/profiling.hlsl', 'src/direct_scopes.cpp', 'src/scopes.hlsl',
                    'src/direct3d.cpp', 'src/camera.hlsl', 'src/preview.hlsl', 'src/preview_params.h',
                    'src/sensor.hlsl', 'src/sensor_params.h', 'tests/sensor_cases.h', 'tests/test_sensor_direct3d.cpp',
                    'research/preview/direct3d.md', 'tests/camera_cases.h', 'tests/test_camera_direct3d.cpp'])
    for name in sorted(sources):
        add(project, name)
    for name in tracked(args.libraw, 'Makefile.am', 'COPYRIGHT', 'LICENSE.*', 'libraw', 'internal', 'src'):
        add(args.libraw, name, 'build/inputs/LibRaw/' + name)
    for name in ['look.h', 'look.cpp', 'shader_types.h']:
        add(args.trichromate / 'native/ofx', name, 'build/inputs/film/' + name)
    for name in ['film_matrices.inc', 'pixel_kernel.inc', 'trichromate/manifest.json']:
        add(args.film, name, 'build/inputs/film/' + name)
    library = args.film / 'trichromate'
    manifest = json.loads((library / 'manifest.json').read_bytes())
    if manifest['version'] != 5:
        raise ValueError('Rebuild the film library with print highlight tables before packaging')
    for look in manifest['looks']:
        name = look['resource']
        if Path(name).name != name or not name.endswith('.bin'):
            raise ValueError(f'Invalid film resource name {name}')
        for item in (name, name + '.paper'):
            add(library, item, 'build/inputs/film/trichromate/' + item)
