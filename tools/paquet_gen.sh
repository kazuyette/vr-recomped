#!/bin/sh
# Assembles the generator that ships next to an executable built without the game's code (JEU=tcc): <dest>/gen/
#   sh tools/paquet_gen.sh <dest> <vrdasm executable> [<embedded Python folder>]
# gen/ holds the translator's scripts, the research addresses (no code of the game), vrdasm (MAME's
# disassemblers) and, for Windows, an embedded Python (python.org "embeddable package", PSF licence).
set -e
P=$(cd "$(dirname "$0")/.." && pwd)
[ -n "$2" ] || { echo "usage: sh tools/paquet_gen.sh <dest> <vrdasm> [<python folder>]"; exit 1; }
G=$1/gen; rm -rf "$G"; mkdir -p "$G/tools" "$G/recomp/addresses" "$G/tgp"
cp "$P/tools/genvr.py" "$P/tools/romcheck.py" "$P/tools/vr_sha1.txt" "$G/tools/"
cp "$P/recomp/genall.py" "$P/recomp/pcgen.py" "$P/recomp/recomp.py" "$P/recomp/rd.py" "$P/recomp/round.py" "$G/recomp/"
cp "$P"/recomp/addresses/* "$G/recomp/addresses/"
cp "$P/tgp/tgpgen.py" "$P/tgp/tgpops.py" "$G/tgp/"
case "$2" in *.exe) cp "$2" "$G/vrdasm.exe" ;; *) cp "$2" "$G/vrdasm" ;; esac
if [ -n "$3" ]; then
  mkdir -p "$G/python"; cp -r "$3"/. "$G/python/"
  # not needed by the generator (network, databases, OpenSSL: hashlib falls back to its built-in SHA-1)
  for f in libcrypto-3.dll libssl-3.dll sqlite3.dll _sqlite3.pyd _ssl.pyd _hashlib.pyd _msi.pyd _ctypes.pyd libffi-8.dll \
           _socket.pyd _overlapped.pyd _asyncio.pyd _uuid.pyd _wmi.pyd _multiprocessing.pyd _queue.pyd _zoneinfo.pyd \
           _elementtree.pyd pyexpat.pyd select.pyd winsound.pyd _decimal.pyd python.cat; do rm -f "$G/python/$f"; done
fi
echo "gen/ ready in $1"
