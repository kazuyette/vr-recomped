#!/bin/sh
# vr-recomp - Windows build, cross-compiled from Linux or WSL2.
#   sh build_windows.sh /path/to/vr.zip      (or without argument once ./build.sh or gen.sh has run)
# -> out/windows/vr.exe, launcher.exe (the same program, started as the launcher) and launcher.ini
# Needs mingw-w64 (Debian/Ubuntu: sudo apt install mingw-w64 python3), or llvm-mingw in ~/mingw.
set -e
P=$(cd "$(dirname "$0")" && pwd)
if [ -n "$1" ]; then sh "$P/gen.sh" "$1"; fi
[ -f "$P/recomp/gen_all_pc.c" ] || { echo "usage: sh build_windows.sh /path/to/vr.zip"; exit 1; }
if [ ! -x "$HOME/mingw/bin/x86_64-w64-mingw32-clang" ]; then
  command -v x86_64-w64-mingw32-gcc >/dev/null || { echo "missing: mingw-w64 (sudo apt install mingw-w64)"; exit 1; }
  export WINCC=x86_64-w64-mingw32-gcc WINCXX=x86_64-w64-mingw32-g++ WINDRES=x86_64-w64-mingw32-windres
fi
mkdir -p "$P/out/windows"
REL="$P/out/windows" O="$P/build/obj" sh "$P/pc/construire.sh" windows
cp "$P/launcher.ini" "$P/out/windows/launcher.ini"
echo "Done: out/windows (vr.exe, launcher.exe, launcher.ini). Copy the folder to Windows with your vr.zip next to vr.exe."
