@echo off
setlocal EnableExtensions
pushd "%~dp0.." || exit /b 1
rem Match CMake's MSVC include-prefix detection to Ninja on localized Windows.
for /f "tokens=2 delims=:" %%C in ('chcp') do set "ORIGINAL_CP=%%C"
chcp 65001 >nul
call :build "%~1" "%~2"
set "RESULT=%ERRORLEVEL%"
if defined ORIGINAL_CP chcp %ORIGINAL_CP% >nul
popd
exit /b %RESULT%

:build
set "PACKAGE=WindowsPackage"
set "UPDATES=OFF"
if /i "%~2"=="--release" (
    set "PACKAGE=WindowsRelease"
    set "UPDATES=ON"
)
if not "%~2"=="" if /i not "%~2"=="--release" (
    echo Usage: tools\build_windows.cmd [QtPath] [--release]
    exit /b 1
)
if not "%~1"=="" set "QTDIR=%~f1"
if not exist "%QTDIR%\bin\windeployqt.exe" (
    echo Supply the Qt MSVC 2022 x64 installation directory as the first argument.
    exit /b 1
)
if not exist "build\inputs\film\trichromate\manifest.json" (
    echo Extract the snapshot from tools/pack_windows.py in the project folder first.
    exit /b 1
)
set "VSCMD_SKIP_SENDTELEMETRY=1"
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
for /f "usebackq delims=" %%V in (`call "%VSWHERE%" -latest -products * -version "[17.0,18.0)" -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSROOT=%%V"
if not defined VSROOT exit /b 1
set "VSCMD_START_DIR=%CD%"
call "%VSROOT%\VC\Auxiliary\Build\vcvars64.bat" || exit /b 1
set "NINJA=%VSROOT%\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja\ninja.exe"
if not exist "%NINJA%" set "NINJA=ninja"
set "PATH=%QTDIR%\bin;%PATH%"
set "VCPKG_ROOT=%CD%\build\deps\vcpkg"
set "VCPKG_DOWNLOADS=%CD%\build\deps\downloads"
set "VCPKG_DISABLE_METRICS=1"
set "VCPKG_BINARY_SOURCES=clear"
set "VCPKG_MAX_CONCURRENCY=16"
cmake -P cmake/WindowsDeps.cmake || exit /b 1
if not defined ORIGIN_D3D12 set "ORIGIN_D3D12=ON"
cmake -S . -B build/win64 -G Ninja -DCMAKE_BUILD_TYPE=Release ^
    "-DORIGIN_UPDATES=%UPDATES%" "-DORIGIN_D3D12=%ORIGIN_D3D12%" "-DCMAKE_MAKE_PROGRAM=%NINJA%" "-DCMAKE_PREFIX_PATH=%QTDIR%" ^
    "-DCMAKE_TOOLCHAIN_FILE=%VCPKG_ROOT%\scripts\buildsystems\vcpkg.cmake" ^
    -DVCPKG_TARGET_TRIPLET=x64-windows "-DORIGIN_OPENBLAS_DIR=%CD%\build\deps\openblas" ^
    "-DLIBRAW_SOURCE_DIR=%CD%\build\inputs\LibRaw" "-DORIGIN_FILM_BUNDLE=%CD%\build\inputs\film" || exit /b 1
cmake --build build/win64 --parallel 12 || exit /b 1
ctest --test-dir build/win64 --output-on-failure -j 3 || exit /b 1
cmake -P cmake/%PACKAGE%.cmake || exit /b 1
exit /b 0
