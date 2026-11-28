#!/bin/sh
# vr-recomp: generates the game's recompiled sources from YOUR ROM set. Nothing generated here may be shared.
#   sh gen.sh /path/to/vr.zip
# -> recomp/gen_all_pc.c   the V60 program translated to C (one C function per V60 function)
#    tgp/tgp_prog.h        the TGP microprogram, decoded
# Needs: python3, a C++ compiler (g++ or clang++).
set -e
P=$(cd "$(dirname "$0")" && pwd)
[ -n "$1" ] || { echo "usage: sh gen.sh /path/to/vr.zip"; exit 1; }
W=$P/build/gen; mkdir -p "$P/build"
CXX=${CXX:-$(command -v g++ || command -v clang++)}
[ -n "$CXX" ] || { echo "missing: a C++ compiler (Debian/Ubuntu: sudo apt install build-essential)"; exit 1; }
command -v python3 >/dev/null || { echo "missing: python3"; exit 1; }
# 1. the disassemblers (MAME's V60 and MB86233 ones, built standalone)
D=$P/build/vrdasm
if [ ! -x "$D" ] || [ -n "$(find "$P/tools/dasm" -newer "$D" -type f)" ]; then
  echo "building the disassembler..."
  "$CXX" -O1 -std=c++17 -w -I"$P/tools/dasm" "$P/tools/dasm/vrdasm.cpp" "$P/tools/dasm/v60d.cpp" "$P/tools/dasm/mb86233d.cpp" -o "$D"
fi
# 2. disassembly, translation to C, TGP decoding: tools/genvr.py (the same script the program runs on a player's
#    machine at first start when it is built without the game's code, JEU=tcc)
rm -rf "$W/out"
python3 "$P/tools/genvr.py" "$1" --dasm "$D" --work "$W" --out "$W/out" || { echo "translation failed"; exit 1; }
cp "$W/out/gen_all_pc.c" "$P/recomp/gen_all_pc.c"
cp "$W/out/tgp_prog.h" "$P/tgp/tgp_prog.h"
echo "generated: recomp/gen_all_pc.c, tgp/tgp_prog.h"
