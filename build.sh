#!/bin/sh
# vr-recomp - native Linux build in one step.
#   ./build.sh /path/to/vr.zip
#   1. checks your ROM set and generates the recompiled sources from it (gen.sh)
#   2. builds out/linux/vr (SDL2 + OpenGL ES 3) with its launcher.ini
# Debian/Ubuntu: sudo apt install build-essential python3 libsdl2-dev libgles-dev libegl-dev
# Windows build (cross-compiled): sh build_windows.sh. Android: see docs/android.md.
set -e
P=$(cd "$(dirname "$0")" && pwd)
[ -n "$1" ] || { echo "usage: ./build.sh /path/to/vr.zip"; exit 1; }
for t in gcc g++ sdl2-config python3; do command -v $t >/dev/null || { echo "missing: $t (Debian/Ubuntu: sudo apt install build-essential python3 libsdl2-dev libgles-dev libegl-dev)"; exit 1; }; done
sh "$P/gen.sh" "$1"
echo "building out/linux/vr..."
REL="$P/out" O="$P/build/obj" sh "$P/pc/construire.sh" sdl
mv "$P/out/Linux" "$P/out/linux.new" 2>/dev/null && rm -rf "$P/out/linux" && mv "$P/out/linux.new" "$P/out/linux"
cp "$P/launcher.ini" "$P/out/linux/launcher.ini"
z=$(cd "$(dirname "$1")" && pwd)/$(basename "$1")
[ -e "$P/out/linux/vr.zip" ] || ln -s "$z" "$P/out/linux/vr.zip"
echo "Done: out/linux/vr (your vr.zip is linked next to it). Run: out/linux/vr"
