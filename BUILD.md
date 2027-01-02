# Build and verify Origin v2

[Overview](README.md) · [User manual](MANUAL.md) · [Implementation plan](PLAN.md) · [Interface reference](mockup.html) · [Task log and glossary](agent_tasks.md)

[macOS build](#build-on-macos) · [Windows x64 build](#build-on-windows-x64) · [Gentoo test](#gentoo-x86-64-test-build) · [Release packages](#github-release-packages) · [Verify](#verification) · [Camera import](#import-raw-to-aces-camera-measurements) · [Profiling](#on-demand-camera-profiling) · [CLI](#command-line-and-verification) · [Licenses](#dependencies-and-licenses)

## Build on macOS

Run commands from the Origin project root. This is a native C++20 and Qt 6 Widgets app. The macOS build uses Accelerate for profiles and Metal for rendering.

1. Install CMake 3.22 or newer, a C++20 compiler with Objective-C++ support and Qt 6.6 or newer with Widgets, Concurrent and Test. The local build uses Qt 6.11.1.
2. Provide the adjacent `../LibRaw` source checkout or set `LIBRAW_SOURCE_DIR`. The local checkout is LibRaw 0.22 at `a4a4a0a2fa29b5f5fd19c9fbb0e198b8e77b0d5a`. [LibRaw.cmake](cmake/LibRaw.cmake) reads its source list without modifying the checkout. With no source tree it looks up `libraw_r >= 0.22` through pkg-config.
3. Provide `../trichromate_dev_v2` with its OFX source, baked film assets and Python environment. Set `TRICHROMATE_ROOT` and `TRICHROMATE_PYTHON` to override the paths. [Trichromate.cmake](cmake/Trichromate.cmake) compiles the shared renderer and packs the Oklab looks with [print highlight tables](cmake/combined.py). Use Trichromate revision `614ad9f` or a compatible checkout that supplies `gui.print_highlights` and the pre-trim kernel hook. Each v5 library entry covers a `.bin` and a `.bin.paper` file. Regenerate older prepacked bundles before compiling. The resulting app runs without Python or an installed OFX plugin.
4. Provide libjpeg-turbo with the TurboJPEG 3.1 ICC API and zlib. For optional JPEG XL and AVIF, install the encoders via pkg-config or follow the [codec build notes](research/preview/export.md#build). The supplied scripts `bash cmake/build-jxl.sh` and `bash cmake/build-avif.sh` populate `build/codecs` and `build/avif` on a fresh checkout. Run them before configuring. The AVIF script verifies libavif 1.4.0 and libaom 3.13.1.

The camera measurements, illuminants and profiling targets are checked in. A normal build needs neither the RAW-to-ACES checkout nor SSF Works. Set `qt` below to your Qt installation.

```sh
qt="$PWD/../trichromate_dev_v2/build/qt-sdk/6.11.1/macos"
cmake -S . -B build/dev -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="$qt"
cmake --build build/dev --parallel 6
ctest --test-dir build/dev --output-on-failure
open "build/dev/Origin 2.app"
```

The development app uses the Qt SDK. For a movable bundle, deploy Qt with `macdeployqt` from the same SDK, verify the codec dependencies and sign the finished bundle. CMake stages the camera library and Trichromate data under `Contents/Resources/config/data`. Check [library search order and updates](MANUAL.md#updating-cameras-and-film-simulations) before testing a standalone copy. Set `ORIGIN_EDR_OFF=1` to check the SDR proof on a Mac with EDR.

## Build on Windows x64

The Windows release uses Direct3D 12 for RAW preview and export, the C++ CPU renderer for reference and fallback, Qt Widgets, LibRaw, [OpenBLAS](https://github.com/OpenMathLib/OpenBLAS/releases/tag/v0.3.34) and the same camera and Trichromate data as the Mac. HDR PQ remains macOS-only. The Windows viewer uses an sRGB canvas. Display P3 files retain their P3 profile.

### Prepare the source snapshot on macOS

Build the Mac version first so the film data and kernels match the current Trichromate checkout. Run these commands from the Origin project folder.

```sh
cmake --build build/dev --target origin --parallel 6
python3 tools/pack_windows.py build/origin-windows-source.tgz
```

[The packer](tools/pack_windows.py) reads the working copies of tracked Origin build inputs, including the bundled gallery, tests and camera library. It includes the adjacent LibRaw source and the three Trichromate renderer files with the generated kernels and film looks. Git history, external test photographs and local edit files stay out of the archive. Use `--film`, `--libraw` and `--trichromate` for other input locations.

### Compile and deploy

Use Windows x64 with Visual Studio 2022 Desktop development with C++, the Windows SDK including the x64 DirectX Shader Compiler (`dxc.exe`), CMake, Ninja, Git and Qt for MSVC 2022 x64 including Qt Test. Tested with Qt 6.11.1. Copy the source archive to the PC. In Command Prompt, change to a dedicated project directory containing the archive and run the following.

```bat
tar -xf origin-windows-source.tgz
tools\build_windows.cmd C:\Qt\6.11.1\msvc2022_64
```

[The build script](tools/build_windows.cmd) selects MSVC x64 and uses UTF-8 for localized compiler diagnostics and Ninja header tracking. [Dependency setup](cmake/WindowsDeps.cmake) uses a pinned [vcpkg](https://github.com/microsoft/vcpkg) checkout in `build\deps` for TurboJPEG, zlib, JPEG XL and AVIF with libaom. The separate OpenBLAS binary uses **LP64** with 32-bit LAPACK indices. The first run requires network access. The script builds Release in `build\win64` and runs CTest. Set `ORIGIN_D3500_TEST` to a local DSC_9435 DNG path before running the script to include the optional UI checks.

[Deployment](cmake/WindowsPackage.cmake) puts the app, runtime DLLs, Qt plugins, licenses and both data libraries in `out\Origin 2 Direct3D Plus`. Launch `Origin 2.exe` from that folder. Copy the entire folder to move the app. The PC needs neither a Trichromate installation nor a Python environment. Close Origin before updating the package.

### Windows preview checks

The build embeds Shader Model 6.0 compute shaders for sensor clipping and reconstruction, camera profiles, spatial filters, film simulation, display, Auto Curves, scopes and export in the executable. The [film build step](cmake/FilmHlsl.cmake) translates the generated Trichromate photo kernel included in the snapshot. It needs the matching film tables and shader types. The app tries hardware adapters in high-performance order and reverts to CPU when Direct3D is unavailable. To build the CPU edition without DXC, set `ORIGIN_D3D12=OFF` before running the build script. That edition goes to `out\Origin 2`. Set it back to `ON` for the GPU build.

Set the `ORIGIN_REQUIRE_*` variables below before running the build script to make the hardware tests fail on CPU fallback. The fit and DNG requirements need hardware double precision. On other adapters, leave those two requirements unset. The renderer keeps using Direct3D for the supported stages. The scope tests compare eight histograms, the waveform and the normal and isolated vectorscope. The DNG tests compare complete files from identical XYZ samples, including odd strip sizes and a forced spill to system memory. The `sensor_direct3d` suite checks signed camera RGB before the profile, Bayer and Linear DNG reconstruction, local and broad clipped highlights, orientation, tiling and the original clipping mask. The `camera_direct3d` suite uses the same camera inputs and error bounds as Metal and checks each extension flag against the CPU. The `film_pipeline` suite compares each installed stock and paper combination to C++. The `full_export` suite covers odd-width packing, spatial and film edits, strip boundaries, CPU retry, conversion-only XYZ, both AP1 scene stages in TIFF and Open EXR, and Publish preview versus export. For a standalone comparison after building, use a developer Command Prompt with Qt on PATH, from the project directory. Substitute your chart path. Omit both benchmark variables to run only the generated test cases.

```bat
set "ORIGIN_REQUIRE_D3D12=1"
set "ORIGIN_REQUIRE_CAMERA_D3D12=1"
set "ORIGIN_REQUIRE_SENSOR_D3D12=1"
set "ORIGIN_REQUIRE_SPATIAL_D3D12=1"
set "ORIGIN_REQUIRE_FILM_D3D12=1"
set "ORIGIN_REQUIRE_EXPORT_D3D12=1"
set "ORIGIN_REQUIRE_FIT_D3D12=1"
set "ORIGIN_REQUIRE_AUTO_D3D12=1"
set "ORIGIN_REQUIRE_SCOPES_D3D12=1"
set "ORIGIN_REQUIRE_DNG_D3D12=1"
build\win64\profiling_tests.exe
set "ORIGIN_REQUIRE_FIT_D3D12="
build\win64\film_tests.exe
set "ORIGIN_EXPORT_BENCHMARK=%CD%\DSC_9435.dng"
build\win64\export_tests.exe
set "ORIGIN_EXPORT_BENCHMARK="
set "ORIGIN_REQUIRE_EXPORT_D3D12="
set "ORIGIN_REQUIRE_DNG_D3D12="
build\win64\sensor_direct3d_tests.exe
build\win64\camera_direct3d_tests.exe
set "ORIGIN_PREVIEW_BENCHMARK=%CD%\DSC_9435.dng"
set "ORIGIN_PREVIEW_TRACE=1"
build\win64\preview_tests.exe
set "ORIGIN_PREVIEW_BENCHMARK="
set "ORIGIN_PREVIEW_TRACE="
set "ORIGIN_REQUIRE_SPATIAL_D3D12="
set "ORIGIN_REQUIRE_FILM_D3D12="
set "ORIGIN_REQUIRE_AUTO_D3D12="
set "ORIGIN_REQUIRE_SCOPES_D3D12="
set "ORIGIN_FIT_CPU=1"
set "ORIGIN_AUTO_CPU=1"
set "ORIGIN_SCOPES_CPU=1"
set "ORIGIN_WAVEFORM_CPU=1"
build\win64\preview_tests.exe
set "ORIGIN_FIT_CPU="
set "ORIGIN_AUTO_CPU="
set "ORIGIN_SCOPES_CPU="
set "ORIGIN_WAVEFORM_CPU="
set "ORIGIN_SPATIAL_CPU=1"
build\win64\preview_tests.exe
set "ORIGIN_SPATIAL_CPU="
set "ORIGIN_FILM_CPU=1"
build\win64\preview_tests.exe
set "ORIGIN_FILM_CPU="
set "ORIGIN_REQUIRE_SENSOR_D3D12="
set "ORIGIN_SENSOR_CPU=1"
build\win64\preview_tests.exe
set "ORIGIN_SENSOR_CPU="
set "ORIGIN_REQUIRE_CAMERA_D3D12="
set "ORIGIN_PROFILE_CPU=1"
build\win64\preview_tests.exe
set "ORIGIN_PROFILE_CPU="
set "ORIGIN_REQUIRE_D3D12="
set "ORIGIN_PREVIEW_CPU=1"
build\win64\preview_tests.exe
set "ORIGIN_PREVIEW_CPU="
```

The [benchmark results](research/preview/direct3d.md) cover the render call through Qt canvas conversion. Guided WB varies the sampled red gain. This forces reconstruction for each frame and keeps the camera and display passes on Direct3D in both runs. Profile EV compares GPU camera conversion to CPU camera conversion with GPU display in both runs. Scene Exposure compares CPU and GPU grading on already converted images. The spatial and film runs vary Shadows and Density with identical camera and display paths. The Windows run also times nine redraws of each filtered scope and nine exposure changes with Dark/light analysis and the same Direct3D viewer. The optional export benchmark writes temporary uncompressed TIFFs with film and spatial edits at native resolution and Fit 1920. It checks every 16-bit channel and includes encoding and writing in the timing. Click the RAW filename to check the active renderer in the app. Launch with `--cpu-preview` to compare a grade on the same PC.

To test headlessly, use the commands below in a separate Command Prompt. Use a new destination for each export. Check `renderer` in the command-line report. Repeat with `--cpu-export` and a different filename to compare on the same PC.

```bat
set "QT_QPA_PLATFORM=offscreen"
set "QT_QPA_FONTDIR=%SystemRoot%\Fonts"
start "" /wait "out\Origin 2 Direct3D Plus\Origin 2.exe" --gallery --snapshot windows.png
start "" /wait "out\Origin 2 Direct3D Plus\Origin 2.exe" --wb source --lamp Honeycomb-4690 --fit 1920 --bits 16 --no-zip --tiff windows.tif DSC_9435.dng
```

## Gentoo x86-64 test build

For a Gentoo amd64 tester, extract the `.tar.xz` in a user directory and run `./origin2-test/origin2 --gallery`. Run `./origin2-test/origin2` to open RAWs. The `.deb` contains the same tree under `opt/origin2-test` and a desktop entry. Gentoo needs no package installation. Keep the executable, `lib` and `resources` together.

The target is a glibc desktop with system Qt 6.12.1 (Core, Gui, Widgets, Concurrent, JPEG and either XCB or Wayland), glibc 2.38+, recent libstdc++, libglvnd and zlib. Check `ldd ./origin2-test/origin2` for unresolved libraries. For Qt plugin errors run `QT_DEBUG_PLUGINS=1 ./origin2-test/origin2 --gallery`. The CPU renderer supports SDR preview and export. HDR and automatic updates stay off. This build has its own output directory and stays outside the release feeds.

### Rebuild the test packages

1. Follow [Prepare the source snapshot](#prepare-the-source-snapshot-on-macos) with `--film build/macos-arm64/film` for the matching release data. That snapshot works on both Linux and Windows. Transfer it and [tools/package_linux.py](tools/package_linux.py) to the Linux builder. Extract the snapshot in an empty directory and place the script in its `tools` directory.
2. Use Debian 13 amd64 with GCC 14, CMake, Ninja, pkg-config, NASM, Python 3.11+, `patchelf`, `xz-utils`, `dpkg-deb`, `libopenblas-pthread-dev`, `libaom-dev`, `libjxl-dev` and `zlib1g-dev`. Install the Qt 6.12.1 x86-64 SDK and its desktop dependencies. The packager expects the SDK layout and Debian's amd64 library names. The resulting executable uses the tester's Qt and its matching platform plugins.
3. Set `QT_ROOT` to the SDK prefix and `SDK` to a directory containing static libjpeg-turbo 3.2.1 (`jpeg/include/turbojpeg.h` and `jpeg/lib/libturbojpeg.a`) and libavif 1.4.0 (`avif/include` and `avif/lib`). For libavif set `BUILD_SHARED_LIBS=OFF`, `AVIF_CODEC_AOM=SYSTEM`, `AVIF_LIBYUV=OFF` and `CMAKE_INSTALL_LIBDIR=lib`. Copy Debian's `/usr/lib/x86_64-linux-gnu/libaom.a` beside `libavif.a`.
4. Run from the extracted source root with both variables set to absolute paths.

```sh
export LD_LIBRARY_PATH="$QT_ROOT/lib" OPENBLAS_NUM_THREADS=1 QT_QPA_PLATFORM=offscreen
cmake -S . -B build/linux-x86_64 -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_PREFIX_PATH="$QT_ROOT" -DBLA_VENDOR=OpenBLAS \
    -DORIGIN_FILM_BUNDLE="$PWD/build/inputs/film" -DLIBRAW_SOURCE_DIR="$PWD/build/inputs/LibRaw" \
    -DORIGIN_AVIF_DIR="$SDK/avif" -DORIGIN_AVIF=ON -DORIGIN_JXL=ON \
    -DTURBOJPEG_INCLUDE_DIR="$SDK/jpeg/include" -DTURBOJPEG_LIBRARY="$SDK/jpeg/lib/libturbojpeg.a" \
    -DCMAKE_CXX_FLAGS_RELEASE="-O2 -DNDEBUG -march=x86-64 -mtune=generic" \
    -DBUILD_TESTING=ON -DORIGIN_UPDATES=OFF
cmake --build build/linux-x86_64 --parallel 6
ctest --test-dir build/linux-x86_64 --output-on-failure -j3
python3 tools/package_linux.py
(cd build/linux-test && sha256sum -c *-SHA256SUMS.txt)
```

Test the extracted archive on the target desktop with the builder's `LD_LIBRARY_PATH` and `QT_QPA_PLATFORM` unset. The [packager](tools/package_linux.py) verifies the catalogs, strips a staging copy and checks that its math and codec dependencies load from the adjacent `lib` folder. A packaged run also exercises system Qt, desktop plugins and the user's fonts.

## GitHub release packages

Both builds use the version in [CMakeLists.txt](CMakeLists.txt) and write local files into `build/release`. Each package has a matching `.sha256` file. The commands leave GitHub, tags and the installed app untouched.

| File | Installation |
| --- | --- |
| `Origin-<version>-macos-arm64.dmg` | On Apple silicon, open the image and drag Origin 2 into Applications. The app targets macOS 13.3 or later. |
| `Origin-<version>-windows-x64-setup.exe` | Run the per-user installer. It defaults to `%LOCALAPPDATA%\Programs\Origin 2` and creates a Start menu shortcut. The desktop shortcut is optional. |
| `Origin-<version>-windows-x64-portable.zip` | Extract the entire `Origin 2` folder and run `Origin 2.exe`. Extract each new version into a fresh folder. |

The Mac app has a local ad hoc signature. The DMG has no Apple notarization and the Windows binaries have no publisher signature. Downloaded builds can trigger OS security warnings. A checksum verifies a copy against the supplied digest. It does not establish publisher identity.

Release packaging enables `ORIGIN_UPDATES` and obtains [checksum-pinned SDKs](cmake/UpdateSDK.cmake) in `build/deps`. Ordinary builds leave it off. The Mac app uses [Sparkle](https://sparkle-project.org/documentation/) and an installed Windows copy uses [WinSparkle](https://winsparkle.org/guides/integrating-winsparkle/). The shared Windows executable starts its updater only when the current user’s Inno Setup installation path matches its own location. The portable ZIP, command-line exports and snapshots never start an update check.

### Make the DMG and matching Windows inputs

Use the [Mac prerequisites](#build-on-macos) with Apple silicon, an SDK containing `macdeployqt`, Xcode Command Line Tools and Python 3.11 or later. Run from the project root on the build Mac. Create the isolated [dmgbuild](https://pypi.org/project/dmgbuild/) environment once.

```sh
python3 -m venv build/dmg-tools
build/dmg-tools/bin/python -m pip install --only-binary=:all: -r tools/dmg-requirements.txt
```

For each release, run both commands with the same film library.

```sh
qt="$PWD/../trichromate_dev_v2/build/qt-sdk/6.11.1/macos"
build/dmg-tools/bin/python tools/package_macos.py "$qt"
python3 tools/pack_windows.py build/origin-windows-source.tgz --film build/macos-arm64/film
```

[The Mac packager](tools/package_macos.py) builds in `build/macos-arm64`, runs CTest, deploys Qt to a temporary bundle, checks linked libraries and verifies the signed app on the mounted image. It briefly opens the gallery. The first run builds a [separate static codec SDK](cmake/build-macos-codecs.sh) from checksum-pinned sources. Reuse it for later builds. If codec versions or deployment targets change, move the old `build/macos-arm64/sdk` out of the build tree before rebuilding.

### Make the Windows installer and portable ZIP

Transfer `build/origin-windows-source.tgz` to the [Windows build machine](#compile-and-deploy). This is a private build input. Keep it outside the public release assets. Extract it in a dedicated workspace. Use Inno Setup 7 on PATH or run the optional [portable compiler setup](cmake/InnoSetup.cmake) once. It verifies the pinned [Inno Setup](https://jrsoftware.org/isdl.php) download and places the compiler in `build\deps\inno`.

```bat
tar -xf origin-windows-source.tgz
cmake -P cmake/InnoSetup.cmake
tools\build_windows.cmd C:\Qt\6.11.1\msvc2022_64 --release
```

[Windows packaging](cmake/WindowsRelease.cmake) requires the Direct3D Release build. After CTest, it launches the staged app offscreen with the development SDKs removed from PATH. It feeds the same clean folder to the ZIP writer and [Inno Setup](cmake/Origin.iss). The installer keeps the same application ID across updates. Omitting `--release` keeps the usual development deployment and needs no Inno Setup compiler.

### Sign updates for GitHub Releases

1. Increment `PROJECT_VERSION` in [CMakeLists.txt](CMakeLists.txt) for every stable release, including film-only changes. Build both platforms from the same source and film snapshot.
2. Put the three packages, their `.sha256` files and the previous stable portable ZIP in `build/release` on the signing Mac. Compare the Windows hashes with `Get-FileHash -Algorithm SHA256` on the PC. Keep the previous ZIP for its film manifest.
3. Write plain text release notes with one paragraph per line in `build/release-notes.txt`. Run the following from the project root, replacing `0.25.0` with the previous published version. These commands leave GitHub unchanged.

```sh
build/dmg-tools/bin/python -B tests/test_update_feeds.py
build/dmg-tools/bin/python -B tools/update_feeds.py --previous 0.25.0 --notes build/release-notes.txt
cd build/release
shasum -a 256 -c Origin-0.26.0-SHA256SUMS.txt
```

[The signing tool](tools/update_feeds.py) checks all three package hashes, compares the Windows and Mac film manifests and lists added, changed and removed film and print pairs. It checks the Keychain identity against [the public key](config/update-key.pub) before signing. It verifies both package signatures, signs the Mac feed and generates a checksum list covering all five assets. Keep the XML bytes unchanged after signing. Regenerate the feeds and checksums after any package or notes change.

The release signing identity is a dedicated Ed25519 key in the maintainer’s login Keychain under the Sparkle account `local.origin.v2`. Only the public key belongs in source control. Protect the signing identity with a secure backup and keep it off the Windows builder. A replacement key requires a migration for existing installs. A fork must use its own signing key and change both the feed and package URLs. See [Sparkle key management](https://sparkle-project.org/documentation/) and [WinSparkle publishing](https://winsparkle.org/guides/publishing-updates/).

### Before publishing

- Test a RAW export from each package, the installer upgrade and removal, and a local update from an older build. Verify that a changed package is rejected. Check [library overrides](MANUAL.md#updating-cameras-and-film-simulations) when testing the shipped data. Review [distribution permissions and notices](#dependencies-and-licenses).
- Prepare a draft tagged `v<version>`. Attach the DMG, setup EXE, portable ZIP, `macos.xml`, `windows.xml`, `Origin-<version>-SHA256SUMS.txt` and any required source materials. Review the film changes and include them in the GitHub notes too. Publish all assets together as the latest stable release. Leave the previous stable release as latest until both new feeds are ready.
- Each client requests `https://github.com/apushkarev/origin_v2/releases/latest/download/` followed by its platform XML filename. These [GitHub latest links](https://docs.github.com/en/repositories/releasing-projects-on-github/linking-to-releases) need public access. Each feed points to a specific tagged package. Verify the public assets against your local hashes and test **Check for Updates…** from an older updater-enabled installation.
- [Sparkle](https://sparkle-project.org/documentation/publishing/) requires a signed feed bound to `local.origin.v2` and a signed DMG. WinSparkle checks the installer signature. The Windows feed itself relies on HTTPS. [Origin](src/updates_win.cpp) additionally checks the file version in the verified installer and supplies its own Inno Setup arguments. The update signatures are separate from notarization and publisher certificates.

## Verification

HDR PQ output defaults to on for macOS and is unavailable on other platforms. To exercise the Windows output restrictions on a Mac, configure a separate build with `-DORIGIN_HDR_OUTPUT=OFF`. Run the same tests in that build. They check the SDR-only selectors, saved HDR edits, mixed batch exports and rejection of explicit HDR requests. This checks the output restrictions independently of Windows compilation and display drivers.

The default tests use the installed camera library, generated Linear DNGs, numerical fixtures and temporary projects. To exercise the source copy, unset `ORIGIN_DATA` and `ORIGIN_TRICHROMATE` and avoid adjacent data overrides.

- `native_ui` checks model selection through LibRaw, including regional aliases, similar model names and matrix-only fallbacks. Synthetic metadata checks cannot certify every camera’s native compression modes.
- `spectral_profiling` builds the daylight transform for all 62 entries. [Independent SciPy probes](tests/phs_reference.py) cover 58 camera-specific profiles at the 56 standard lights and 4570 K, for 3,306 combinations. D3400, D5600, Z6 II and Z5 II use separate donor checks.
- `camera_metal` compares CPU and Metal in linear AP1 across installed cameras and lights, including extrapolation flags. To require the GPU paths on a Mac, run the command below.

```sh
ORIGIN_REQUIRE_METAL=1 ORIGIN_REQUIRE_CAMERA_METAL=1 ORIGIN_REQUIRE_SENSOR_METAL=1 \
ORIGIN_REQUIRE_AUTO_METAL=1 ORIGIN_REQUIRE_EXPORT_METAL=1 ORIGIN_REQUIRE_SCOPES_METAL=1 \
ORIGIN_REQUIRE_SPATIAL_METAL=1 ctest --test-dir build/dev --output-on-failure
```

### Optional original photographs

Pass any of these cache variables with `-DNAME="/path/to/source"` at configure time. For example, `-DORIGIN_D3500_DIR="$HOME/Documents/_profile_works/2026.12.17 ND3500 REV 1/src"` enables the two chart inputs. Run `ctest --test-dir build/dev -N` to see the configured tests.

| CMake variable | Input and test |
| --- | --- |
| `ORIGIN_D3500_DIR` | Session source with `dng/DSC_9435.dng` and `nef/DSC_9435.NEF` for `d3500` |
| `ORIGIN_TEST_FOLDER` | D3500 folder containing DSC_5630, DSC_5776 and the `_ldng` folder for `linear_dng` and UI checks |
| `ORIGIN_NIKON_DIR` | Parent of `ND3400` and `ND5600` for `nikon_samples` and all three recovery modes |
| `ORIGIN_CANON_DIR` | Parent of `CR5II` and `CR6II` with same-stem CR3 and `_ldng` pairs for `canon_pairs` |
| `ORIGIN_OS1_DIR` | Session 4 Stylus 1 source with ORF, Adobe DNG and DxO DNG for `stylus` and UI checks |
| `ORIGIN_OLYMPUS_FOLDER` | Stylus 1 ORFs and matching `_ldng` files for `olympus_pairs` and the filmstrip |
| `ORIGIN_XZ2_DIR` | XZ-2 studio `src` folder for `xz2_studio`, including ORF, Bayer DNG and a temporary profile-free library |
| `ORIGIN_XZ2_TEST` | Single XZ-2 ORF for UI checks |

## Import RAW-to-ACES camera measurements

The checked-in library uses [rawtoaces-data at e9b8503](https://github.com/AcademySoftwareFoundation/rawtoaces-data/tree/e9b8503cf8a0641f40e5345d9757bde60c15f423/data/camera). The [import tool](tools/import_rawtoaces.py) uses the SSF Works measurement writer. With the three repositories side by side, verify the library without writing files first.

```sh
python=../ssf_works_v2/venv/bin/python
"$python" tools/import_rawtoaces.py ../rawtoaces-data --check
```

To add missing revisions, run the following commands. For a different SSF Works checkout pass `--ssf-works /path/to/ssf_works_v2` to the importer and use the corresponding Python environment.

```sh
"$python" tools/import_rawtoaces.py ../rawtoaces-data
"$python" tools/import_rawtoaces.py ../rawtoaces-data --check
```

A new model becomes active. A different measurement for an existing model is stored alongside it. The batch import leaves the active revision unchanged, including the studio Nikon Z f. Repeating the command with identical measurements adds no files. See [choosing between measurements](MANUAL.md#choosing-between-measurements) for explicit activation.

The [data notice](licenses/RAW-to-ACES-data.txt) credits the original document creators. When updating the dataset, review the licenses, model names and metadata aliases and update the notice and [camera list](README.md#supported-cameras). Rebuild the app to refresh its factory copy. For a changed active camera library, regenerate the numerical fixtures with `"$python" tests/phs_reference.py` and review the diff before rerunning the tests.

To rebuild the shared spectral targets and lights from the adjacent SSF Works project, use `"$python" cmake/profiling_data.py`. This is separate from importing a camera. Other development platforms need LP64 LAPACK and CBLAS for the solver.

## On-demand camera profiling

Origin reads [camera measurements](config/data/cameras/index.json) exported by SSF Works 2.1. Each revision contains 64 RGB sensitivity samples on a 380–695 nm grid, source information and any additional measured lights. Origin supplies the 56 standard SPDs and the [shared spectral reference](assets/surfaces.json). The D3500 measurement also carries the Honeycomb-4690 spectrum used for DSC_9435.

[profile.cpp](src/profile.cpp) verifies identifiers, spectral grids and file and sample checksums. [profiling.cpp](src/profiling.cpp) integrates the selected spectrum against the SSF and 864 CMP patches plus 100 NIST skin spectra. It computes neutral gains and M13 normalization, solves the 19-term NN-B matrix and signed linear fallback, then models the remaining color error in normalized JzAzBz with a C² polyharmonic spline. The cubic kernel uses an affine tail, a 0.0001 ridge and distance damping beyond 0.35. The Planckian family shares a domain derived from 14 reference lights. The selected temperature determines the actual SPD.

On Windows, OpenBLAS solves the double-precision system. On capable adapters, [the Direct3D shader](src/profiling.hlsl) then evaluates all 964 radial terms per node in double precision, including the affine tail and distance damping. Set `ORIGIN_FIT_CPU=1` before launch to use the CPU evaluator. The 33³ table is shared with the renderer.

The multithreaded CPU solver uses Accelerate, Grand Central Dispatch and double-precision SIMD on Apple Silicon. It samples a 33³ float grid for the current light. CPU and Metal rendering share this grid, Catmull–Rom interpolation, the signed range extension and the D50 XYZ to AP1 transform. No camera LUTs or fitted matrices are written to disk. White balance can be calculated directly from the spectra without waiting for a fit.

Origin keeps the 12 most recent fits per sensor revision in memory and retains four recently opened camera revisions. Concurrent exports of the same combination share one solve. An active render keeps its own reference through cache eviction. Changes to WB mode, tint, Profile EV, framing, output space and subsequent grading reuse the fit. [develop.cpp](src/develop.cpp) also caches the clean linear AP1 image for downstream edits.

At the edge of the LUT, Origin blends the corrected color into a signed linear transform across one cell. [Metal](src/camera_kernel.h) retains the low-order remainders of the camera coefficients and bounds in this transition. This limits rounding errors when saturated colors produce nearly cancelling terms.

**Shadow range extension in 0.27.0.** After white balance and Profile EV, let `p` be the peak camera channel. The existing black, signed and neutral weights use the original signal. For a positive nonlinear weight and `p < 0.10`, evaluate NN-B and the cube at a common scale of `(0.075 + 0.10 t²) / p`, where `t = max(0, p / 0.10 − 0.5)`. Divide the nonlinear XYZ result by the same scale. To protect saturated shadows, ramp the nonlinear weight from zero to full as the smallest predicted XYZ channel rises from the training floor `1/84.97` to 1.5 times that floor. Release this safeguard with a smoothstep over peaks 0.05–0.10. Higher peaks retain the previous transform. The extension count includes scaled pixels. Command-line reports for profiled exports identify this behavior as `profileRangeExtension = shadow-scale-v1`.

The [independent chart reference](tests/reference.py) uses the SSF Works replay at the scaled coordinates. [CPU tests](tests/test_raw.cpp) cover the ILCE-7RM3 blue ramp, signed samples and transition slopes. [GPU tests](tests/camera_cases.h) exercise both transitions across cameras and lights on Metal and Direct3D.

**Earlier edits.** Camera names, lamp IDs and edit controls carry forward. Photos reopen using the active measurements and current solver. Colors can change from the earlier HRBF rendering. RGB export diagnostics include the solver, measurement revision, SSF hash and selected SPD. Keep a rendered master if you need the exact earlier appearance.

## Command line and verification

```sh
app="build/dev/Origin 2.app/Contents/MacOS/Origin 2"
src="$HOME/Documents/_profile_works/2026.12.17 ND3500 REV 1/src"
"$app" --wb source --lamp Honeycomb-4690 --tiff /tmp/chart.tif "$src/dng/DSC_9435.dng" > /tmp/chart.json
"$app" --wb source --lamp Honeycomb-4690 --p3 --tiff /tmp/chart-p3.tif "$src/dng/DSC_9435.dng" > /tmp/chart-p3.json
"$app" --lamp D50 --profile-ev 0 --exposure 0 --tiff /tmp/chart-nef.tif "$src/nef/DSC_9435.NEF"
"$app" --crop camera --recovery Guided --tiff /tmp/5630.tif "$HOME/Documents/_buffer/D3500_test/sel/_ldng/DSC_5630.dng"
"$app" --wb source --lamp Honeycomb-4690 --acescct --export /tmp/chart-aces.tif "$src/dng/DSC_9435.dng"
"$app" --wb source --lamp Honeycomb-4690 --export /tmp/chart.exr "$src/dng/DSC_9435.dng"
"$app" --with-corrections --exposure 1 --fit 2560 --export /tmp/graded.exr "$src/dng/DSC_9435.dng"
"$app" --export /tmp/chart-8.tif --bits 8 --zip "$src/dng/DSC_9435.dng"
"$app" --export /tmp/chart.jpg --quality 95 --subsampling 444 --progressive "$src/dng/DSC_9435.dng"
"$app" --export /tmp/chart.jxl --distance 1 --effort 7 "$src/dng/DSC_9435.dng"
"$app" --fit 2560 --export /tmp/chart-2560.jpg "$src/dng/DSC_9435.dng"
"$app" --hdr --bits 12 --export /tmp/chart-pq.jxl "$src/dng/DSC_9435.dng"
"$app" --hdr --quality 92 --speed 7 --subsampling 444 --export /tmp/chart-pq.avif "$src/dng/DSC_9435.dng"
"$app" --export /tmp/chart-xyz.dng --profile-ev 0.25 "$src/dng/DSC_9435.dng"
"$app" --snapshot /tmp/origin-window.png
```

CLI export requires a new output path. Use `--acescct` with TIFF or a `.exr` output path for conversion-only AP1. Add `--with-corrections` to include scene settings such as `--exposure`. Profile EV applies in either mode. Open EXR always uses ZIP and 32-bit float. Use `--no-zip` for uncompressed TIFF, omit `--distance` for lossless JPEG XL, and add `--cpu-export` for the CPU renderer. WB defaults to `--wb shot` even with `--lamp`. Use `--wb source` to follow the selected light. Use `--crop camera|full|3:2|4:3` and `--recovery Off|Conservative|Guided`. The optional [Python verification](tests/verify_tiff.py) runs with the existing SSF Works environment. The native solver is built into Origin. Use `--lamp P4570` for a 4570 K Planckian light, or `--lamp Custom` for an SPD included in the installed camera measurement.

```sh
../ssf_works_v2/venv/bin/python tests/verify_tiff.py /tmp/chart.tif
../ssf_works_v2/venv/bin/python tests/verify_tiff.py /tmp/chart-p3.tif --p3
../ssf_works_v2/venv/bin/python tests/verify_tiff.py /tmp/chart-aces.tif --acescct
# Optional independent decoder check in a Python environment with OpenEXR 3.3+, NumPy and tifffile
python3 tests/verify_scene.py /tmp/chart.exr /tmp/chart-aces.tif --chart
```

For DSC_9435, compare each output with the independent decoder, SSF Works and Trichromate calculations at 864 sampled sites. The reference tolerance is one 16-bit code value. [reference.py](tests/reference.py) regenerates the committed CSV fixtures and calibration record from the adjacent projects and the original captures. It checks the measured Honeycomb spectrum and uses an independent SciPy cubic spline. [phs_reference.py](tests/phs_reference.py) regenerates separate probes for the 58 camera-specific profiles at the 56 standard lights and 4570 K. These checks establish numerical parity. Physical color accuracy depends on the capture light, chart and calibration.

## Scope of this build

The CPU baseline uses bilinear demosaicing. See [input requirements](MANUAL.md#camera-matching-and-file-formats) for sensor layouts and DNG limitations. Absolute exposure calibration is specific to the [D3500 reference captures](MANUAL.md#d3500-processing-and-calibration). The built-in gallery is a 1440-pixel interaction demo. Mixed scene illuminants and reading scene TIFFs or EXRs as input remain outside this build.

## Dependencies and licenses

The [GNU GPL v3.0 only](LICENSE) applies to the original Origin source. The renderer incorporates [OpenDRT 1.1.0](https://github.com/jedypod/open-display-transform/tree/v1.1.0) by Jed Smith. The checked-in notices are also compiled into Qt resources.

| Component | Use and terms |
| --- | --- |
| OpenDRT | Display rendering under the [GNU GPL v3](licenses/OpenDRT-GPLv3.txt) |
| Qt 6 | Dynamically linked Widgets, Core, Gui and Concurrent modules. See [Qt’s LGPL v3 terms](https://www.qt.io/development/open-source-lgpl-obligations) for the open-source build. |
| Sparkle | The Mac release includes the [Sparkle 2.11.1 license and third-party notices](https://github.com/sparkle-project/Sparkle/blob/2.11.1/LICENSE) in `Contents/Resources/licenses/Sparkle-LICENSE.txt`. |
| WinSparkle | Both Windows packages include the [WinSparkle 0.9.4 license](https://github.com/vslavik/winsparkle/blob/v0.9.4/COPYING) and [Expat notice](https://github.com/vslavik/winsparkle/blob/v0.9.4/COPYING.expat) under `licenses`. |
| OpenBLAS | Windows CBLAS and LAPACK from [OpenBLAS 0.3.34](https://github.com/OpenMathLib/OpenBLAS/tree/v0.3.34). The Windows package includes its [license](https://github.com/OpenMathLib/OpenBLAS/blob/v0.3.34/LICENSE) in `licenses/OpenBLAS.txt`. |
| LibRaw | Sensor decoding under the [LGPL 2.1](licenses/LibRaw-LGPL.txt) option. See [LibRaw and dcraw credits](licenses/LibRaw-COPYRIGHT.txt). |
| RAW-to-ACES | Camera measurements under [Apache 2.0](licenses/RAW-to-ACES-data.txt). Each imported file records the original source and checksum. |
| Image Engineering | Nikon Z6 and Sony ILCE-6300 camera sensitivities. [Sources and upstream license status](licenses/Spectral-reference.txt). |
| Spectral references | [CMP, NIST skin reflectances, CIE illuminants and outdoor daylight credits](licenses/Spectral-reference.txt). The outdoor spectra are credited to Morimoto, Zhang, Fukuda and Uchikawa under CC BY 4.0. |
| JPEG and ZIP | [libjpeg-turbo](licenses/libjpeg-turbo.md) uses the [IJG terms](licenses/libjpeg-ijg.txt) and three-clause BSD license. This software is based in part on the work of the Independent JPEG Group. ZIP uses [zlib](https://zlib.net/zlib_license.html). |
| JPEG XL | [libjxl](licenses/libjxl.txt) and [patent notice](licenses/libjxl-patents.txt), [Brotli](licenses/Brotli.txt), [Highway](licenses/Highway.txt) and its [BSD notice](licenses/Highway-BSD3.txt), [Little CMS](licenses/LCMS2.txt) |
| AVIF | [libavif](licenses/libavif.txt), [libaom](licenses/libaom.txt) and the [AOM patent terms](licenses/libaom-patents.txt) |

The adjacent Trichromate checkout provides renderer code, spectral data and film looks. The Origin license does not grant separate rights to that project, third-party calibration data or example photographs. Before publishing a source or binary distribution, verify those permissions, include the applicable notices and make the required corresponding sources and build materials available.
