"""Assemble the x86-64 Gentoo test archive and an equivalent extractable DEB on Debian 13."""
import argparse
import hashlib
import os
from pathlib import Path
import platform
import re
import shutil
import subprocess
import tempfile

# Private copies are for the test packages only. Use the desktop's Qt libraries
# and platform plugins together, including on Gentoo's non-default Qt builds.
LIBS = {
    'libopenblas0-pthread': ['libopenblas.so.0'],
    'libgfortran5': ['libgfortran.so.5'],
    'libjxl0.11': ['libjxl.so.0.11', 'libjxl_threads.so.0.11', 'libjxl_cms.so.0.11'],
    'libhwy1t64': ['libhwy.so.1'],
    'libbrotli1': ['libbrotlienc.so.1', 'libbrotlidec.so.1', 'libbrotlicommon.so.1'],
    'liblcms2-2': ['liblcms2.so.2'],
}


def run(*args, **options):
    subprocess.run(args, check=True, **options)


def stage(app, build, film, version, qt):
    app.mkdir(parents=True)
    lib = app / 'lib'
    lib.mkdir()
    shutil.copytree('licenses', app / 'licenses')
    shutil.copy('LICENSE', app)
    shutil.copy('assets/Origin.png', app)
    for files in LIBS.values():
        for name in files:
            dst = lib / name
            shutil.copy(Path('/usr/lib/x86_64-linux-gnu') / name, dst)
            run('patchelf', '--set-rpath', '$ORIGIN', dst)
    for pkg in [*LIBS, 'libaom3']:
        shutil.copyfile(Path('/usr/share/doc') / pkg / 'copyright', app / 'licenses' / (pkg + '.txt'))
    exe = app / 'origin2'
    shutil.copy(build / 'Origin 2', exe)
    run('strip', '--strip-unneeded', exe)
    run('patchelf', '--set-rpath', '$ORIGIN/lib', exe)
    run('cmake', f'-Ddata={app}/resources/config/data', f'-Dfilm={film}/trichromate',
        '-P', 'cmake/ReleaseData.cmake')
    # Check that the program can load its private libraries from the portable tree.
    # Qt itself remains on the build host's SDK path here.
    env = dict(os.environ, QT_QPA_PLATFORM='offscreen', LC_ALL='C.UTF-8')
    links = subprocess.check_output(['ldd', exe], text=True, env=env)
    for library in lib.iterdir():
        if f'{library.name} => {library} ' not in links:
            raise RuntimeError(f'Expected the private copy of {library.name} in the loader map')
    if 'not found' in links:
        raise RuntimeError(links)
    run(exe, '--version', env=env)
    (app / 'README.txt').write_text(f"""Origin 2 {version} | Linux x86-64 | Gentoo test build

Extract the entire folder. Open a terminal in it and run ./origin2
To start with the sample gallery, run ./origin2 --gallery
The gallery uses Qt's JPEG image plugin. On Gentoo, check that qtbase
includes JPEG support if the gallery is blank.

This build uses system Qt {qt} (Core, Gui, Widgets and Concurrent) with
your native X11 or Wayland plugin. It requires glibc 2.38 or newer, a
recent libstdc++ (GCC 14 or newer), libglvnd and zlib. Keep the lib and
resources folders with the executable. No root permissions are needed.

The preview and exports use the CPU. HDR and automatic updates are off.
Use copies of a few RAWs for this test. Edits save to .origin.json files
beside the originals. Check the preview, change an adjustment, switch on
film, export a JPEG and reopen the folder to check the saved edits.

If startup fails, send the terminal message, your Qt version and desktop
type (X11 or Wayland). Check for missing libraries with ldd ./origin2
If both display plugins are installed, try QT_QPA_PLATFORM=xcb ./origin2
The user manual is at https://github.com/apushkarev/origin_v2/blob/v{version}/MANUAL.md
""")


def package(build, output):
    if platform.system() != 'Linux' or platform.machine() != 'x86_64':
        raise RuntimeError('Run inside the Linux amd64 builder')
    cache = dict(re.findall(r'^([\w]+):\w+=(.*)$', (build / 'CMakeCache.txt').read_text(), re.M))
    version = cache['CMAKE_PROJECT_VERSION']
    if cache['CMAKE_BUILD_TYPE'] != 'Release' or cache['ORIGIN_UPDATES'] != 'OFF':
        raise RuntimeError('Expected a Release build without automatic updates')
    if not cache.get('ORIGIN_FILM_BUNDLE') or cache.get('JXL_FOUND') != '1':
        raise RuntimeError('Use the prepacked film bundle and Debian JPEG XL libraries')
    qt = subprocess.check_output([Path(cache['Qt6_DIR']).parents[2] / 'bin/qmake', '-query', 'QT_VERSION'],
                                 text=True).strip()
    if qt != '6.12.1':
        raise RuntimeError(f'Expected Qt 6.12.1, found {qt}')
    prefix = f'Origin-{version}-linux-x86_64-qt{qt}-test1'
    output.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory() as tmp:
        work = Path(tmp)
        root = work / 'pkg'
        app = root / 'opt/origin2-test'
        stage(app, build, Path(cache['ORIGIN_FILM_BUNDLE']), version, qt)
        archive = work / (prefix + '.tar.xz')
        deb = work / (prefix + '.deb')
        run('tar', '--owner=0', '--group=0', '-cJf', archive, '-C', app.parent, app.name)
        control = root / 'DEBIAN'
        control.mkdir()
        (control / 'control').write_text(f"""Package: origin2-test
Version: {version}~test1
Section: graphics
Priority: optional
Architecture: amd64
Maintainer: Origin v2 contributors <apushkarev@users.noreply.github.com>
Homepage: https://github.com/apushkarev/origin_v2
Depends: libc6 (>= 2.38), libstdc++6 (>= 14), libgcc-s1, libglx0, libopengl0, zlib1g, libqt6core6t64 (>= 6.12.1), libqt6concurrent6 (>= 6.12.1), libqt6gui6 (>= 6.12.1), libqt6widgets6 (>= 6.12.1), qt6-qpa-plugins
Description: Origin 2 RAW developer for Qt 6.12.1 (experimental CPU build)
""")
        desktop = root / 'usr/share/applications'
        desktop.mkdir(parents=True)
        (desktop / 'origin2-test.desktop').write_text("""[Desktop Entry]
Type=Application
Name=Origin 2 (test)
Exec=/opt/origin2-test/origin2 %F
Icon=/opt/origin2-test/Origin.png
Categories=Graphics;Photography;
Terminal=false
""")
        run('dpkg-deb', '--root-owner-group', '--threads-max=3', '-Zxz', '-z5', '--build', root, deb)
        sums = []
        for path in (archive, deb):
            with path.open('rb') as stream:
                digest = hashlib.file_digest(stream, 'sha256').hexdigest()
            sums.append(f'{digest}  {path.name}\n')
            shutil.copyfile(path, output / path.name)
        (output / (prefix + '-SHA256SUMS.txt')).write_text(''.join(sums))
        print(''.join(sums))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--build', type=Path, default=Path('build/linux-x86_64'))
    parser.add_argument('--out', type=Path, default=Path('build/linux-test'))
    opt = parser.parse_args()
    package(opt.build.resolve(), opt.out.resolve())

