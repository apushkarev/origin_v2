#!/bin/bash
# Optional standalone libavif + AV1 build. Run from the Origin root.
set -euo pipefail
test -f cmake/Codecs.cmake
if test -e build/avif; then echo "build/avif already exists" >&2; exit 1; fi
B=$(mktemp -d "${TMPDIR:-/tmp}/origin-avif.XXXXXXXX")
sdk="$B/sdk"
echo "Building in $B"
fetch_source() {
    local url=$1 hash=$2 target=$3
    curl --fail -LsS "$url" -o "$B/source.tar.gz"
    printf '%s  %s\n' "$hash" "$B/source.tar.gz" | shasum -a 256 -c -
    mkdir -p "$target"
    tar -xzf "$B/source.tar.gz" -C "$target" --strip-components 1
}
fetch_source https://storage.googleapis.com/aom-releases/libaom-3.13.1.tar.gz \
    19e45a5a7192d690565229983dad900e76b513a02306c12053fb9a262cbeca7d "$B/aom"
fetch_source https://codeload.github.com/AOMediaCodec/libavif/tar.gz/refs/tags/v1.4.0 \
    713e2b998ca0bf5473fe4624afdbc7fa9f6e4799dd414020fe67d56f6997bf4e "$B/avif"
cmake -S "$B/aom" -B "$B/aom-build" -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$sdk" \
  -DCMAKE_POLICY_VERSION_MINIMUM=3.5 -DBUILD_SHARED_LIBS=OFF -DENABLE_DOCS=OFF -DENABLE_EXAMPLES=OFF \
  -DENABLE_TESTS=OFF -DENABLE_TOOLS=OFF -DENABLE_TESTDATA=OFF -DCONFIG_AV1_HIGHBITDEPTH=1
cmake --build "$B/aom-build" --target install --parallel 8
PKG_CONFIG_PATH="$sdk/lib/pkgconfig" cmake -S "$B/avif" -B "$B/avif-build" -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_INSTALL_PREFIX="$sdk" -DCMAKE_PREFIX_PATH="$sdk" -DBUILD_SHARED_LIBS=OFF \
  -DAVIF_CODEC_AOM=SYSTEM -DAVIF_LIBYUV=OFF -DAVIF_BUILD_APPS=OFF -DAVIF_BUILD_TESTS=OFF
cmake --build "$B/avif-build" --target install --parallel 8
mkdir -p build/avif/lib
cp -R "$sdk/include" build/avif/
cp "$sdk/lib/libavif.a" "$sdk/lib/libaom.a" build/avif/lib/
