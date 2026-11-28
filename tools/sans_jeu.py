#!/usr/bin/env python3
"""Checks that release folders hold nothing of the game before they are archived.

    sans_jeu.py <folder> [<folder>...]        (VR_ZIP=/path/to/vr.zip: also search the programs for the game's code)

Refuses ROM images, archives, generated sources and disassembly listings. With VR_ZIP, every 32-byte block of
the V60 and TGP programs is searched for in every file (the translated program would not match it byte for
byte, but tables or a stray copy of the image would)."""
import sys, os, zipfile
N = 32                  # block size searched for
BAD_EXT = ('.bin', '.zip', '.7z', '.chd', '.asm', '.ppm')
BAD_NAMES = ('gen_all_pc.c', 'gen_all.c', 'tgp_prog.h', 'tgp_dasm.txt', 'v60_full.asm', 'gen.stamp')
def main():
    fichiers = []
    for d in sys.argv[1:]:
        for r, _, fs in os.walk(d):
            for f in fs:
                p = os.path.join(r, f); fichiers.append(p)
                if f.lower() == 'python312.zip' and os.path.basename(r) == 'python': continue   # Python's library
                if f.lower().endswith(BAD_EXT) or f in BAD_NAMES or f.startswith(('epr-', 'mpr-', 'opr')):
                    sys.exit(f'refused in a release: {p}')
    z = os.environ.get('VR_ZIP')
    if z:
        zf = zipfile.ZipFile(z); n = {os.path.basename(x).lower(): x for x in zf.namelist()}
        blocs = set()
        # standard tables found in the game and in libraries (CRC-16-CCITT, CRC-32): not the game's own
        def crc16(): return [(lambda c: [c := ((c << 1) ^ 0x1021 if c & 0x8000 else c << 1) & 0xFFFF for _ in range(8)][-1])(i << 8) for i in range(256)]
        def crc32():
            t = []
            for i in range(256):
                c = i
                for _ in range(8): c = (c >> 1) ^ 0xEDB88320 if c & 1 else c >> 1
                t.append(c)
            return t
        standard = b''.join(v.to_bytes(2, o) for o in ('little', 'big') for v in crc16()) + \
                   b''.join(v.to_bytes(4, o) for o in ('little', 'big') for v in crc32())
        def regulier(b):        # tables any program may hold: text, counters, arithmetic or geometric progressions
            if all(32 <= c < 127 or c == 0 for c in b): return True
            for t in (1, 2, 4):
                v = [int.from_bytes(b[i:i + t], 'little') for i in range(0, len(b), t)]
                if len({(v[i + 1] - v[i]) % (1 << 8 * t) for i in range(len(v) - 1)}) <= 2: return True
                if all(v) and all(v[i + 1] % v[i] == 0 for i in range(len(v) - 1)) and \
                   len({v[i + 1] // v[i] for i in range(len(v) - 1)}) == 1: return True     # powers (1, 10, 100...)
            return len(set(b)) < 10
        for k in ('epr-14878a.4', 'epr-14879a.5', '315-5573.bin'):
            d = zf.read(n[k])
            for i in range(0, len(d) - N, N):
                b = d[i:i + N]
                if not regulier(b) and b not in standard: blocs.add(b)
        for p in fichiers:
            data = open(p, 'rb').read()
            for i in range(len(data) - N + 1):
                if data[i:i + N] in blocs: sys.exit(f'game code found in {p} at {i:#x}')
        print(f'checked: {len(fichiers)} files, no 32-byte block of the game\'s programs')
    else:
        print(f'checked: {len(fichiers)} files (set VR_ZIP to search them for the game\'s code too)')
if __name__ == '__main__': main()
