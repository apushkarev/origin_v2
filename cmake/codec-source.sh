# Sourced by the Mac codec builds. B is a private temporary directory.
fetch_source() {
    local url=$1 hash=$2 target=$3
    curl --fail --retry 3 -LsS "$url" -o "$B/source.tar.gz"
    printf '%s  %s\n' "$hash" "$B/source.tar.gz" | shasum -a 256 -c -
    mkdir -p "$target"
    tar -xzf "$B/source.tar.gz" -C "$target" --strip-components 1
}
