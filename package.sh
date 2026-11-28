#!/bin/sh
# vr-recomp - builds the PUBLISHABLE release archives. They hold no part of the game: no ROM, no translated code.
# The programs are built without the game's code (JEU=tcc): at first start they translate the player's own vr.zip
# with the generator shipped next to them (gen/), then compile the result in memory with TinyCC at every start.
#   sh package.sh            (no ROM set needed)
# -> out/release/VirtuaRacing-<version>-windows-x64.zip, out/release/VirtuaRacing-<version>-linux-x86_64.tar.gz
# Needs: git, curl, python3, mingw-w64 (gcc, or llvm-mingw in ~/mingw), zig (python3 -m pip install ziglang) for the portable Linux build,
# and the SDL2 / GLES3 / EGL / KHR headers in $SDLINC_DIR (default ~/zig/inc) with libSDL2 in /usr/lib/x86_64-linux-gnu.
set -e
P=$(cd "$(dirname "$0")" && pwd)
B=$P/build/package; OUT=$P/out/release
TCC_COMMIT=aade7baf                                   # TinyCC "mob", 2026-11-09
PY_VER=3.12.8
PY_SHA256=8d3f33be9eb810f23c102f08475af2854e50484b8e4e06275e937be61ce3d2fb
ZIG="python3 -m ziglang"; ZT=x86_64-linux-gnu.2.31   # glibc 2.31+: Ubuntu 20.04, Steam Deck, ...
SDLINC_DIR=${SDLINC_DIR:-$HOME/zig/inc}
mkdir -p "$B" "$OUT"
# llvm-mingw in ~/mingw (https://github.com/mstorsjo/llvm-mingw) gives faster Windows code than mingw-w64 gcc: used when present
[ -x "$HOME/mingw/bin/x86_64-w64-mingw32-clang" ] && PATH=$HOME/mingw/bin:$PATH
VER=$(cat "$P/VERSION")
echo "== VR Recomp $VER"

# 1. TinyCC (libtcc, LGPL-2.1): Linux (zig, portable) and Windows (mingw-w64)
if [ ! -d "$B/tinycc" ]; then git clone -q https://repo.or.cz/tinycc.git "$B/tinycc"; fi
( cd "$B/tinycc" && git checkout -q $TCC_COMMIT )
if [ ! -f "$B/tcc-linux/libtcc.a" ]; then
  rm -rf "$B/tcc-linux"; cp -r "$B/tinycc" "$B/tcc-linux"
  ( cd "$B/tcc-linux" && ./configure --cc="$ZIG cc -target $ZT" >/dev/null && make -j8 libtcc.a >/dev/null )
fi
if true; then          # always: it must match the Windows toolchain found above
  rm -rf "$B/tcc-win"; cp -r "$B/tinycc" "$B/tcc-win"
  ( cd "$B/tcc-win" && ./configure --cross-prefix=x86_64-w64-mingw32- --targetos=WIN32 --cpu=x86_64 >/dev/null \
    && make c2str.exe >/dev/null && cp "$B/tcc-linux/tccdefs_.h" . && touch tccdefs_.h \
    && make -j8 libtcc.a >/dev/null )    # c2str.exe is a Windows program: take tccdefs_.h from the Linux build
fi

# 2. vrdasm (MAME's disassemblers) for both systems
D=$P/tools/dasm
x86_64-w64-mingw32-g++ -O1 -s -std=c++17 -w -static -I"$D" "$D/vrdasm.cpp" "$D/v60d.cpp" "$D/mb86233d.cpp" -o "$B/vrdasm.exe"
$ZIG c++ -target $ZT -O1 -s -std=c++17 -w -I"$D" "$D/vrdasm.cpp" "$D/v60d.cpp" "$D/mb86233d.cpp" -o "$B/vrdasm"

# 3. embedded Python for Windows (python.org "embeddable package")
if [ ! -f "$B/python.zip" ]; then
  curl -sSfL -o "$B/python.zip" "https://www.python.org/ftp/python/$PY_VER/python-$PY_VER-embed-amd64.zip"
fi
echo "$PY_SHA256  $B/python.zip" | sha256sum -c --quiet
rm -rf "$B/python"; mkdir -p "$B/python"; ( cd "$B/python" && python3 -m zipfile -e "$B/python.zip" . )

# 4. the programs, without the game's code
rm -rf "$B/obj"         # fresh objects: they must all come from the toolchains above
W=$B/windows; rm -rf "$W"; mkdir -p "$W"
( command -v x86_64-w64-mingw32-gcc >/dev/null && export WINCC=x86_64-w64-mingw32-gcc WINCXX=x86_64-w64-mingw32-g++ \
    WINDRES=x86_64-w64-mingw32-windres; JEU=tcc TCC="$B/tcc-win" REL="$W" O="$B/obj" sh "$P/pc/construire.sh" windows )
L=$B/linux; rm -rf "$L"; mkdir -p "$L"
JEU=tcc TCC="$B/tcc-linux" EXE="$L/vr" REL="$B/rel_sdl" O="$B/obj" SDLCC="$ZIG cc -target $ZT" SDLCXX="$ZIG c++ -target $ZT" \
  SDLINC="-I$SDLINC_DIR -I$SDLINC_DIR/SDL2" SDLLIBS="-L/usr/lib/x86_64-linux-gnu -lSDL2 -Wl,--allow-shlib-undefined" \
  sh "$P/pc/construire.sh" sdl

# 4b. the Android module (RecompDroid), also without the game's code: "Generate the Android version" in the launcher
#     packs it with the program translated from the player's vr.zip. Needs the Android NDK (ANDROID_NDK, or
#     /opt/android/sdk/ndk/<version>); without it the Windows archive has no Android\ folder.
NDK=${ANDROID_NDK:-$(ls -d /opt/android/sdk/ndk/* 2>/dev/null | tail -1)}
if [ -n "$NDK" ] && [ -d "$NDK/toolchains/llvm" ]; then
  [ -f "$P/android/tcc-arm64/libtcc.a" ] || sh "$P/tools/tcc_android.sh" "$NDK"
  CMK=$(ls -d "$NDK/../../cmake"/*/bin 2>/dev/null | tail -1)
  mkdir -p "$B/android-wrap"
  printf 'cmake_minimum_required(VERSION 3.18)\nproject(rdvr C CXX)\ninclude_directories("%s/android")\nadd_subdirectory("%s/android" vr)\n' "$P" "$P" > "$B/android-wrap/CMakeLists.txt"
  "$CMK/cmake" -S "$B/android-wrap" -B "$B/android-build" -G Ninja -DCMAKE_MAKE_PROGRAM="$CMK/ninja" \
    -DCMAKE_TOOLCHAIN_FILE="$NDK/build/cmake/android.toolchain.cmake" -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-26 \
    -DCMAKE_BUILD_TYPE=Release -DVR_DIR="$P" >/dev/null
  "$CMK/cmake" --build "$B/android-build" >/dev/null
  mkdir -p "$W/Android"
  "$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-strip" -o "$W/Android/librd_virtuaracing.so" "$B/android-build/vr/librd_virtuaracing.so"
  python3 -c "from PIL import Image; Image.open('$P/packaging/virtua-racing.png').convert('RGBA').resize((256, 256)).save('$W/Android/thumb.webp', 'WEBP', quality=90)"
  echo "Android module: $W/Android/librd_virtuaracing.so"
else
  echo "no Android NDK: the Windows archive has no Android module"
fi

# 5. generator, notices, archives
for d in "$W" "$L"; do
  cp "$P/launcher.ini" "$P/LICENSE" "$P/THIRD_PARTY_NOTICES.md" "$P/CHANGELOG.md" "$d/"
  mkdir -p "$d/licenses"; cp "$B/tinycc/COPYING" "$d/licenses/TinyCC-LGPL-2.1.txt"
done
sh "$P/tools/paquet_gen.sh" "$W" "$B/vrdasm.exe" "$B/python"
cp "$B/python/LICENSE.txt" "$W/licenses/Python-PSF.txt"
sh "$P/tools/paquet_gen.sh" "$L" "$B/vrdasm"
cp "$P/packaging/README-windows.txt" "$W/README.txt"
cp "$P/packaging/README-linux.txt" "$L/README.txt"
cp "$P/packaging/install-shortcut.sh" "$P/packaging/virtua-racing.png" "$L/" 2>/dev/null || true
chmod -R a+rX,go-w "$W" "$L"
# check: nothing of the game in the archives
python3 "$P/tools/sans_jeu.py" "$W" "$L"
NW=VirtuaRacing-$VER-windows-x64; NL=VirtuaRacing-$VER-linux-x86_64
rm -f "$OUT/$NW.zip" "$OUT/$NL.tar.gz"
( cd "$B" && rm -rf "$NW" "$NL" && cp -r windows "$NW" && cp -r linux "$NL" \
  && python3 -m zipfile -c "$OUT/$NW.zip" "$NW" && tar czf "$OUT/$NL.tar.gz" "$NL" && rm -rf "$NW" "$NL" )
ls -la "$OUT"
