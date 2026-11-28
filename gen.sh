#!/bin/sh
# vr-recomp: generates the game's recompiled sources from YOUR ROM set. Nothing generated here may be shared.
#   sh gen.sh /path/to/vr.zip
# -> recomp/gen_all_pc.c   the V60 program translated to C (one C function per V60 function)
#    tgp/tgp_prog.h        the TGP microprogram, decoded
# Needs: python3, a C++ compiler (g++ or clang++).
set -e
P=$(cd "$(dirname "$0")" && pwd)
[ -n "$1" ] || { echo "usage: sh gen.sh /path/to/vr.zip"; exit 1; }
W=$P/build/gen; rm -rf "$W"; mkdir -p "$W/parts"
CXX=${CXX:-$(command -v g++ || command -v clang++)}
[ -n "$CXX" ] || { echo "missing: a C++ compiler (Debian/Ubuntu: sudo apt install build-essential)"; exit 1; }
command -v python3 >/dev/null || { echo "missing: python3"; exit 1; }
python3 "$P/tools/romcheck.py" "$1" "$W"
# 1. the disassemblers (MAME's V60 and MB86233 ones, built standalone)
D=$P/build/vrdasm
if [ ! -x "$D" ] || [ -n "$(find "$P/tools/dasm" -newer "$D" -type f)" ]; then
  echo "building the disassembler..."
  "$CXX" -O1 -std=c++17 -w -I"$P/tools/dasm" "$P/tools/dasm/vrdasm.cpp" "$P/tools/dasm/v60d.cpp" "$P/tools/dasm/mb86233d.cpp" -o "$D"
fi
# 2. V60: one linear pass over the program, then a pass from every block start the research found (recursive
#    descent over the data in between; recomp/addresses/dasm_runs.json = start address and length, nothing else)
echo "disassembling the V60 program..."
"$D" v60 "$W/v60_code.bin" fc0000 0 300000 > "$W/v60_full.asm"
python3 - "$D" "$W" "$P/recomp/addresses/dasm_runs.json" <<'PY'
import json, subprocess, sys
d, w, runs = sys.argv[1], sys.argv[2], json.load(open(sys.argv[3]))
for start, n in runs:
    with open(f'{w}/parts/{start:06X}.asm', 'w') as f:
        subprocess.run([d, 'v60', f'{w}/v60_code.bin', format(start, 'x'), str(start - 0xFC0000), str(n)], stdout=f, check=True)
PY
# 3. translation to C
echo "translating the V60 program to C..."
cp "$P"/recomp/addresses/* "$W/"
( cd "$W" && VR_WORK="$W" python3 "$P/recomp/genall.py" > genall.log && VR_WORK="$W" python3 "$P/recomp/pcgen.py" > /dev/null ) || { echo "translation failed, see $W/genall.log"; exit 1; }
cp "$W/gen_all_pc.c" "$P/recomp/gen_all_pc.c"
# 4. TGP microprogram
"$D" tgp "$W/tgp_program.bin" > "$W/tgp_dasm.txt"
( cd "$W" && python3 "$P/tgp/tgpgen.py" > /dev/null )
cp "$W/tgp_prog.h" "$P/tgp/tgp_prog.h"
echo "generated: recomp/gen_all_pc.c, tgp/tgp_prog.h"
