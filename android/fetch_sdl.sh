#!/bin/bash
# Fetches the SDL2 sources the Android build compiles (third_party/ is gitignored).
set -e
HERE="$(cd "$(dirname "$0")" && pwd)"
VERSION="${SDL_VERSION:-release-2.30.12}"
DEST="$HERE/third_party/SDL"
if [ -f "$DEST/CMakeLists.txt" ]; then
  echo "SDL already in $DEST"
  exit 0
fi
mkdir -p "$HERE/third_party"
git clone --depth 1 --branch "$VERSION" https://github.com/libsdl-org/SDL.git "$DEST"
echo "SDL $VERSION in $DEST"
