#!/usr/bin/env bash
set -euo pipefail

if [[ $# -lt 1 || $# -gt 3 || (${3:-} != '' && ${3:-} != --rebuild) ]]; then
    echo 'Usage: fetch-saribbon-linux.sh QT_PREFIX [debug|release] [--rebuild]' >&2
    exit 2
fi

qt=$(cd "$1" && pwd -P)
mode=${2:-debug}
case "$mode" in
    debug) config=Debug; library=libSARibbonBard.a ;;
    release) config=Release; library=libSARibbonBar.a ;;
    *) echo "Invalid build mode: $mode" >&2; exit 2 ;;
esac
if [[ ! -f "$qt/lib/cmake/Qt6/Qt6Config.cmake" ]]; then
    echo "Qt 6 SDK not found at $qt" >&2
    exit 2
fi

version=2.9.8
sha=285a3727efbbbc829dd5632ab13dc4234b09725bf1cc82c93b969494b81b20fd
repo=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd -P)
deps="$repo/build/deps/saribbon"
triplet="linux-$(uname -m)-$mode"
variant="$deps/$triplet"
install="$variant/install"
stamp="$install/pano-saribbon-install.txt"
archive="$deps/SARibbon-v$version.tar.gz"
if [[ ${3:-} != --rebuild && -f "$install/lib/$library" &&
      -f "$install/include/SARibbonBar/SARibbonMainWindow.h" && -f "$stamp" ]] &&
    [[ $(cat "$stamp") == "$(printf '%s\n' "$version" "$triplet" "$qt")" ]]; then
    echo "SARibbon $version already installed at $install"
    exit 0
fi

mkdir -p "$deps"
if [[ ! -f "$archive" ]]; then
    curl -fL "https://codeload.github.com/czyt1988/SARibbon/tar.gz/refs/tags/v$version" -o "$archive.tmp"
    mv "$archive.tmp" "$archive"
fi
if ! printf '%s  %s\n' "$sha" "$archive" | sha256sum --check --status; then
    echo "SHA-256 mismatch. Remove or replace $archive before retrying." >&2
    exit 1
fi

source_dir=$(mktemp -d "$deps/source-XXXXXX")
trap 'rm -rf -- "$source_dir"' EXIT
tar -xzf "$archive" -C "$source_dir"
cmake -S "$source_dir/SARibbon-$version" -B "$source_dir/build" -G Ninja \
    -DCMAKE_BUILD_TYPE="$config" -DCMAKE_PREFIX_PATH="$qt" \
    -DCMAKE_INSTALL_PREFIX="$install" -DCMAKE_INSTALL_LIBDIR=lib \
    -DSARIBBON_BUILD_STATIC_LIBS=ON -DSARIBBON_BUILD_EXAMPLES=OFF \
    -DBUILD_TESTS=OFF -DSARIBBON_USE_FRAMELESS_LIB=OFF \
    -DSARIBBON_QWK_AUTO_INIT_SUBMODULE=OFF -DSARIBBON_INSTALL_IN_CURRENT_DIR=OFF
cmake --build "$source_dir/build" --parallel 4
cmake --install "$source_dir/build"
test -f "$install/lib/$library"
test -f "$install/include/SARibbonBar/SARibbonMainWindow.h"
printf '%s\n' "$version" "$triplet" "$qt" > "$stamp"
