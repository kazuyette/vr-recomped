#!/bin/sh
# Builds libtcc (TinyCC, LGPL-2.1) for Android arm64 into android/tcc-arm64/ (libtcc.h, libtcc.a), for the module.
#   sh tools/tcc_android.sh <Android NDK folder>
set -e
P=$(cd "$(dirname "$0")/.." && pwd)
[ -d "$1/toolchains/llvm" ] || { echo "usage: sh tools/tcc_android.sh <Android NDK folder>"; exit 1; }
TB=$1/toolchains/llvm/prebuilt/linux-x86_64/bin
COMMIT=aade7baf                                    # the same TinyCC as package.sh
W=$P/build/tcc-android; rm -rf "$W"; mkdir -p "$P/build"
git clone -q https://repo.or.cz/tinycc.git "$W"
cd "$W" && git checkout -q $COMMIT
# tccdefs_.h is made by a small program of the build: make it with the host compiler first
./configure >/dev/null && make tccdefs_.h >/dev/null && cp tccdefs_.h /tmp/tccdefs_$$.h && make clean >/dev/null
./configure --cc="$TB/aarch64-linux-android26-clang" --ar="$TB/llvm-ar" --cpu=arm64 --extra-cflags=-fPIC --config-backtrace=no --config-bcheck=no >/dev/null
make c2str.exe >/dev/null 2>&1 || true
cp /tmp/tccdefs_$$.h tccdefs_.h && rm -f /tmp/tccdefs_$$.h && touch tccdefs_.h
make -j8 libtcc.a >/dev/null
mkdir -p "$P/android/tcc-arm64"; cp libtcc.a libtcc.h "$P/android/tcc-arm64/"
echo "android/tcc-arm64/: libtcc.a, libtcc.h"
