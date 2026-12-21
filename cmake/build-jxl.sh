#!/bin/bash
# Optional private static JPEG XL build for the macOS app. Run from the repo root.
set -euo pipefail
test -f cmake/Codecs.cmake
if test -e build/codecs; then echo "build/codecs already exists" >&2; exit 1; fi
lcms=$(brew --prefix lcms2)
test -f "$lcms/lib/liblcms2.a"
B=$(mktemp -d "${TMPDIR:-/tmp}/origin-codecs.XXXXXXXX")
echo "Working in $B"
fetch_source() {
    local url=$1 hash=$2 target=$3
    curl --fail -LsS "$url" -o "$B/source.tar.gz"
    printf '%s  %s\n' "$hash" "$B/source.tar.gz" | shasum -a 256 -c -
    mkdir -p "$target"
    tar -xzf "$B/source.tar.gz" -C "$target" --strip-components 1
}
src="$B/libjxl-0.11.2"
fetch_source https://codeload.github.com/libjxl/libjxl/tar.gz/refs/tags/v0.11.2 \
    ab38928f7f6248e2a98cc184956021acb927b16a0dee71b4d260dc040a4320ea "$src"
fetch_source https://codeload.github.com/google/highway/tar.gz/457c891775a7397bdb0376bb1031e6e027af1c48 \
    5124b0501c98d9930dbb065bfa1a5bbbd59ce0f12facb7e1e33aaef01a5f1f1a "$src/third_party/highway"
fetch_source https://codeload.github.com/google/brotli/tar.gz/36533a866ed1ca4b75cf049f4521e4ec5fe24727 \
    9dbeae5b67739ad00f8e355a20f9af5507ed578abace0a4939a54c6c2b597005 "$src/third_party/brotli"
cmake -S "$B/libjxl-0.11.2" -B "$B/jxlbuild" \
    -DCMAKE_INSTALL_PREFIX="$B/jxl_install" \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_POLICY_VERSION_MINIMUM=3.5 \
    -DBUILD_TESTING=OFF \
    -DBUILD_SHARED_LIBS=OFF \
    -DJPEGXL_ENABLE_TOOLS=OFF \
    -DJPEGXL_ENABLE_JPEGLI=OFF \
    -DJPEGXL_ENABLE_JPEGLI_LIBJPEG=OFF \
    -DJPEGXL_ENABLE_SJPEG=OFF \
    -DJPEGXL_ENABLE_SKCMS=OFF \
    -DJPEGXL_ENABLE_DOXYGEN=OFF \
    -DJPEGXL_ENABLE_MANPAGES=OFF \
    -DJPEGXL_ENABLE_BENCHMARK=OFF \
    -DJPEGXL_ENABLE_EXAMPLES=OFF \
    -DJPEGXL_ENABLE_JNI=OFF \
    -DJPEGXL_ENABLE_OPENEXR=OFF \
    -DJPEGXL_FORCE_SYSTEM_LCMS2=ON \
    -DLCMS2_LIBRARY="$lcms"/lib/liblcms2.a \
    -DLCMS2_INCLUDE_DIR="$lcms"/include \
    -DJPEGXL_ENABLE_TCMALLOC=OFF \
    -DJPEGXL_ENABLE_FUZZERS=OFF
cmake --build "$B/jxlbuild" --target jxl jxl_threads --parallel 8
mkdir -p "$B/codecs/include" "$B/codecs/lib"
cp -RL "$B/jxlbuild/lib/include/jxl" "$B/codecs/include/"
cp "$B/jxlbuild/lib/"*.a "$B/jxlbuild/third_party/brotli/"*.a "$B/jxlbuild/third_party/highway/libhwy.a" "$lcms"/lib/liblcms2.a "$B/codecs/lib"
mkdir -p build
mv "$B/codecs" build/codecs
echo "Installed in build/codecs. The temporary source and build tree is in $B."
