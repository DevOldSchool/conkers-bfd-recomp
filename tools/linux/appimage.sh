#!/usr/bin/env bash
# Called by build.sh with the same staging directory used for the tarball.
set -euo pipefail
here="$(cd "$(dirname "$0")/../.." && pwd)"
stage="$1"
arch="$2"
case "$arch" in
    amd64)
        cpu=x86_64
        tool_sha=ed4ce84f0d9caff66f50bcca6ff6f35aae54ce8135408b3fa33abfc3cb384eb0
        runtime_sha=2fca8b443c92510f1483a883f60061ad09b46b978b2631c807cd873a47ec260d
        ;;
    arm64)
        cpu=aarch64
        tool_sha=f0837e7448a0c1e4e650a93bb3e85802546e60654ef287576f46c71c126a9158
        runtime_sha=00cbdfcf917cc6c0ff6d3347d59e0ca1f7f45a6df1a428a0d6d8a78664d87444
        ;;
    *) echo "Unsupported AppImage architecture: $arch" >&2; exit 1 ;;
esac

# Only the pinned runtime is shipped. Check both downloads again on cache hits.
cache="$here/build/appimage-tools"
mkdir -p "$cache"
fetch() {
    local url="$1" file="$cache/${1##*/}"
    if [ ! -f "$file" ]; then
        curl -fLSs --retry 3 "$url" -o "$file.part"
        mv "$file.part" "$file"
    fi
    printf '%s  %s\n' "$2" "$file" | shasum -a 256 -c -
}
fetch "https://github.com/AppImage/appimagetool/releases/download/1.9.1/appimagetool-$cpu.AppImage" "$tool_sha"
fetch "https://github.com/AppImage/type2-runtime/releases/download/20251108/runtime-$cpu" "$runtime_sha"

output="$(basename "$stage").AppImage"
docker run --rm --network none --platform "linux/$arch" --user "$(id -u):$(id -g)" \
    -v "$stage:/stage:ro" -v "$cache:/tools:ro" -v "$here/tools/linux:/scripts:ro" \
    -v "$here/dist:/out" -w /tmp -e HOME=/tmp -e ARCH="$cpu" \
    "conker-recomp-linux:$arch" bash /scripts/pack-appimage.sh "$output"
echo "==> dist/$output ($(du -h "$here/dist/$output" | cut -f1))"
