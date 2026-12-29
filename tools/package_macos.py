"""Build, test and package the Apple Silicon release. Run with the dmgbuild venv."""
import argparse
import hashlib
import os
from pathlib import Path
import platform
import plistlib
import re
import shutil
import subprocess
import tempfile

import dmgbuild

ROOT = Path(__file__).resolve().parents[1]
BUILD = ROOT / 'build/macos-arm64'
OUT = ROOT / 'build/release'
MINIMUM = '13.3'  # Accelerate’s current LAPACK interface.
NAME = 'Origin 2.app'


def run(*args, **kwargs):
    subprocess.run(args, check=True, **kwargs)


def build(qt):
    sdk = BUILD / 'sdk'
    if not sdk.exists():
        run('bash', 'cmake/build-macos-codecs.sh', sdk,
            env=dict(os.environ, MACOSX_DEPLOYMENT_TARGET=MINIMUM))
    for lib in ('jpeg/lib/libturbojpeg.a', 'codecs/lib/libjxl.a', 'avif/lib/libavif.a'):
        if not (sdk / lib).is_file():
            raise FileNotFoundError(f'Incomplete release SDK at {sdk}, missing {lib}')
    run('cmake', '-S', ROOT, '-B', BUILD, '-DCMAKE_BUILD_TYPE=Release',
        f'-DCMAKE_PREFIX_PATH={qt}', '-DCMAKE_OSX_ARCHITECTURES=arm64',
        f'-DCMAKE_OSX_DEPLOYMENT_TARGET={MINIMUM}', '-DBUILD_TESTING=ON', '-DORIGIN_UPDATES=ON',
        f'-DTURBOJPEG_INCLUDE_DIR={sdk}/jpeg/include',
        f'-DTURBOJPEG_LIBRARY={sdk}/jpeg/lib/libturbojpeg.a',
        f'-DORIGIN_AVIF_DIR={sdk}/avif', f'-DORIGIN_CODEC_DIR={sdk}/codecs',
        '-DORIGIN_HDR_OUTPUT=ON', '-DORIGIN_AVIF=ON', '-DORIGIN_JXL=ON')
    run('cmake', '--build', BUILD, '--parallel', '8')
    run('ctest', '--test-dir', BUILD, '--output-on-failure', '-j', '2')


def check_links(app):
    # macdeployqt must not leave a dependency on the build machine.
    binaries = [app / 'Contents/MacOS/Origin 2', *app.rglob('*.dylib')]
    for framework in app.rglob('*.framework'):
        binaries.append(framework / framework.stem)
    for binary in binaries:
        info = subprocess.check_output(['otool', '-arch', 'arm64', '-l', binary], text=True)
        minimum = re.search(r'\bminos ([\d.]+)', info)
        if not minimum or tuple(map(int, minimum[1].split('.')[:2])) > tuple(map(int, MINIMUM.split('.'))):
            raise ValueError(f'Check the arm64 minimum macOS version of {binary}')
        for path in re.findall(r'^\s*(?:name|path) (.+) \(offset \d+\)', info, re.M):
            if not path.startswith(('@rpath/', '@loader_path/', '@executable_path/',
                                    '/System/Library/', '/usr/lib/')):
                raise ValueError(f'External dependency in {binary}: {path}')


def deploy(app, qt):
    source = BUILD / NAME / 'Contents'
    contents = app / 'Contents'
    resources = contents / 'Resources'
    resources.mkdir(parents=True)
    (contents / 'MacOS').mkdir()
    shutil.copy(source / 'MacOS/Origin 2', contents / 'MacOS')
    shutil.copy(source / 'Resources/Origin.icns', resources)
    info = plistlib.loads((source / 'Info.plist').read_bytes())
    info['LSMinimumSystemVersion'] = MINIMUM
    (contents / 'Info.plist').write_bytes(plistlib.dumps(info))
    shutil.copy('LICENSE', resources)
    shutil.copytree('licenses', resources / 'licenses', ignore=shutil.ignore_patterns('.DS_Store'))
    run('cmake', f'-Ddata={resources}/config/data', f'-Dfilm={BUILD}/film/trichromate',
        '-P', 'cmake/ReleaseData.cmake')
    if not info.get('SURequireSignedFeed') or not info.get('SUPublicEDKey'):
        raise ValueError('Release requires an authenticated update feed')
    shutil.copy(source / 'Resources/Sparkle-LICENSE.txt', resources / 'licenses')
    framework = contents / 'Frameworks/Sparkle.framework'
    # Give macdeployqt a resolvable dependency. Restore the vendor's complete
    # signed framework (including XPC services and relauncher) after deployment.
    sparkle = source / 'Frameworks/Sparkle.framework'
    shutil.copytree(sparkle, framework, symlinks=True)
    run(qt / 'bin/macdeployqt', app, '-codesign=-')
    shutil.rmtree(framework)
    shutil.copytree(sparkle, framework, symlinks=True)
    run('codesign', '--force', '--sign', '-', app)
    check_links(app)
    run('codesign', '--verify', '--deep', '--strict', app)
    return info['CFBundleShortVersionString']


def make_image(app, version):
    name = f'Origin-{version}-macos-arm64.dmg'
    image = app.parent / name
    dmgbuild.build_dmg(str(image), 'Origin 2', settings={
        'files': [str(app)], 'symlinks': {'Applications': '/Applications'},
        # Finder's hide-extension flag would modify the signed bundle.
        'icon': str(ROOT / 'assets/Origin.icns'),
        'window_rect': ((240, 180), (640, 240)), 'background': 'builtin-arrow',
        'icon_size': 112, 'text_size': 14,
        'icon_locations': {NAME: (155, 106), 'Applications': (485, 106)},
    })
    run('hdiutil', 'verify', '-quiet', image)
    mount = app.parent / 'check'
    run('hdiutil', 'attach', '-quiet', '-nobrowse', '-readonly', '-mountpoint', mount, image)
    try:
        if os.readlink(mount / 'Applications') != '/Applications':
            raise ValueError('Missing Applications shortcut')
        run('codesign', '--verify', '--deep', '--strict', mount / NAME)
        run(mount / NAME / 'Contents/MacOS/Origin 2', '--gallery', '--snapshot',
            app.parent / 'gallery.png', timeout=60)
    finally:
        run('hdiutil', 'detach', '-quiet', mount)
    with image.open('rb') as f:
        digest = hashlib.file_digest(f, 'sha256').hexdigest()
    image.replace(OUT / name)
    (OUT / (name + '.sha256')).write_text(f'{digest}  {name}\n')
    print(f'Created {OUT / name}')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('qt', type=Path, help='Qt SDK directory containing bin/macdeployqt')
    qt = parser.parse_args().qt.resolve()
    if platform.system() != 'Darwin' or platform.machine() != 'arm64':
        parser.error('Run natively on Apple Silicon.')
    if not (qt / 'bin/macdeployqt').is_file():
        parser.error(f'Cannot find macdeployqt under {qt}')
    os.chdir(ROOT)
    for key in ('ORIGIN_DATA', 'ORIGIN_TRICHROMATE', 'QT_PLUGIN_PATH', 'QT_QPA_PLATFORM'):
        os.environ.pop(key, None)
    build(qt)
    OUT.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=OUT) as work:
        app = Path(work) / NAME
        make_image(app, deploy(app, qt))
