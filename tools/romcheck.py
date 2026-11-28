#!/usr/bin/env python3
"""Checks a MAME 'vr' ROM set (vr.zip) and extracts the two programs the build translates.

    romcheck.py <vr.zip> <work folder>

The archive must hold the files below with these exact contents (SHA-1, as listed by MAME). Only two of them
are needed to build: the V60 program (epr-14878a + epr-14879a, written as v60_code.bin) and the TGP program
(315-5573, written as tgp_program.bin), both into the work folder, which is never committed. At run time the
game reads the whole vr.zip itself, in place."""
import sys, zipfile, hashlib, os
NEEDED = {
    'epr-14878a.4': None, 'epr-14879a.5': None, '315-5573.bin': None,
}
def main():
    if len(sys.argv) != 3: sys.exit(__doc__)
    z, out = sys.argv[1], sys.argv[2]
    try: zf = zipfile.ZipFile(z)
    except Exception as e: sys.exit(f'{z}: not a zip archive ({e})')
    names = {os.path.basename(n).lower(): n for n in zf.namelist()}
    data = {}
    for n in NEEDED:
        if n not in names: sys.exit(f'{z}: {n} is missing - this is not the MAME "vr" (Virtua Racing) ROM set')
        data[n] = zf.read(names[n])
    # the game itself reads these at run time (pc/vr_romset.c): say now if one is missing
    for n in ('epr-14882.14', 'epr-14883.15', 'epr-14870a.7', 'mpr-14873.32', 'mpr-14876.4', 'opr14742.bin', 'opr14743.bin', '93c45.bin'):
        if n not in names: print(f'warning: {n} is missing from {z}: the game will refuse this ROM set')
    exp = {}
    for l in open(os.path.join(os.path.dirname(os.path.abspath(__file__)), 'vr_sha1.txt')):
        if l.strip() and not l.startswith('#'): h, n = l.split(); exp[n] = h
    for n, d in data.items():
        h = hashlib.sha1(d).hexdigest()
        if exp.get(n) != h: sys.exit(f'{z}: {n} has SHA-1 {h}, expected {exp.get(n)} (another version or a bad dump)')
    os.makedirs(out, exist_ok=True)
    open(os.path.join(out, 'v60_code.bin'), 'wb').write(data['epr-14878a.4'] + data['epr-14879a.5'])
    open(os.path.join(out, 'tgp_program.bin'), 'wb').write(data['315-5573.bin'])
    print(f'{z}: Virtua Racing (vr) ROM set recognised')
if __name__ == '__main__': main()
