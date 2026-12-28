#!/bin/bash
# Build a private static SDK at the release deployment target. Homebrew bottles
# can have a higher minimum macOS version than the Qt libraries.
set -euo pipefail
test -f cmake/Codecs.cmake
: "${MACOSX_DEPLOYMENT_TARGET:?Set the minimum macOS version}"
sdk=${1:?Supply the new SDK directory}
if test -e "$sdk"; then echo "$sdk already exists" >&2; exit 1; fi
mkdir -p "$(dirname "$sdk")"
sdk=$(cd "$(dirname "$sdk")" && pwd)/$(basename "$sdk")
B=$(mktemp -d "$(dirname "$sdk")/codec-build.XXXXXXXX")
trap 'rm -rf "$B"' EXIT
export ORIGIN_CODEC_TEMP="$B"
source cmake/codec-source.sh

fetch_source https://github.com/libjpeg-turbo/libjpeg-turbo/releases/download/3.2.1/libjpeg-turbo-3.2.1.tar.gz \
    c27ad72a68da151177929aa969ae773a2da5ac2af9ce946079314fdac8cece7f "$B/jpeg"
cmake -S "$B/jpeg" -B "$B/jpeg-build" -DCMAKE_BUILD_TYPE=Release \
    -DENABLE_SHARED=OFF -DENABLE_STATIC=ON -DWITH_TOOLS=OFF -DWITH_TESTS=OFF
cmake --build "$B/jpeg-build" --target turbojpeg-static --parallel 8
mkdir -p "$B/sdk/jpeg/include" "$B/sdk/jpeg/lib"
cp "$B/jpeg/src/turbojpeg.h" "$B/sdk/jpeg/include/"
cp "$B/jpeg-build/libturbojpeg.a" "$B/sdk/jpeg/lib/"

fetch_source https://downloads.sourceforge.net/project/lcms/lcms/2.20/lcms2-2.20.tar.gz \
    18ff5504fa9cc8a2b1f3591180d90ead16c8a2ea78e530523b46eab70e1ca6b9 "$B/lcms"
(
    cd "$B/lcms"
    ./configure --prefix="$B/lcms-install" --disable-shared --enable-static --without-jpeg --without-tiff
    make -C src -j8
)
export ORIGIN_LCMS_DIR="$B/lcms"
mkdir -p "$ORIGIN_LCMS_DIR/lib"
cp "$B/lcms/src/.libs/liblcms2.a" "$ORIGIN_LCMS_DIR/lib/"
bash cmake/build-jxl.sh "$B/sdk/codecs"
bash cmake/build-avif.sh "$B/sdk/avif"
mv "$B/sdk" "$sdk"
