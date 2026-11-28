#!/usr/bin/env python3
"""Generates the game's translated sources from YOUR ROM set (the same steps on a developer's machine and,
at first start, on a player's machine). Nothing generated here may be shared.

    genvr.py <vr.zip> --dasm <vrdasm> --work <work folder> --out <folder> [--stamp <text>]

Writes <out>/gen_all_pc.c (the V60 program translated to C) and <out>/tgp_prog.h (the TGP microprogram,
decoded), with LF line ends on every system, then <out>/gen.stamp holding <text> when given (the program
compares it with its own version to know whether to generate again).
Progress goes to stdout as lines "@ <percent> <message>"; any other line is information. Exit status 0 = done.
The scripts come from the folder above this one (recomp/, tgp/, tools/), as in the repository."""
import sys, os, subprocess, shutil, json, argparse, time

P = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PY = sys.executable


def progres(pct, msg):
    print(f'@ {pct} {msg}', flush=True)


def lancer(args, **kw):
    r = subprocess.run(args, capture_output=True, text=True, **kw)
    if r.returncode:
        sys.stdout.write(r.stdout[-2000:] + r.stderr[-2000:])
        sys.exit(f'failed: {os.path.basename(args[1] if args[0] == PY else args[0])}')
    return r


def main():
    a = argparse.ArgumentParser()
    a.add_argument('zip'); a.add_argument('--dasm', required=True); a.add_argument('--work', required=True)
    a.add_argument('--out', required=True); a.add_argument('--stamp')
    o = a.parse_args()
    w, t0 = os.path.abspath(o.work), time.time()
    o.dasm, o.out = os.path.abspath(o.dasm), os.path.abspath(o.out)
    shutil.rmtree(w, ignore_errors=True); os.makedirs(os.path.join(w, 'parts'))
    env = dict(os.environ, VR_WORK=w, PYTHONUTF8='1', PYTHONDONTWRITEBYTECODE='1')
    progres(2, 'Checking the ROM set')
    r = lancer([PY, os.path.join(P, 'tools', 'romcheck.py'), o.zip, w])
    sys.stdout.write(r.stdout)
    # V60: one linear pass over the program, then a pass from every block start the research found (recursive
    # descent over the data in between; recomp/addresses/dasm_runs.json = start address and length, nothing else)
    progres(8, 'Disassembling the V60 program')
    r = subprocess.run([o.dasm, 'v60', os.path.join(w, 'v60_code.bin'), 'fc0000', '0', '300000'],
                       capture_output=True)
    if r.returncode: sys.exit('failed: disassembler')
    open(os.path.join(w, 'v60_full.asm'), 'wb').write(r.stdout.replace(b'\r\n', b'\n'))
    runs = json.load(open(os.path.join(P, 'recomp', 'addresses', 'dasm_runs.json')))
    with open(os.path.join(w, 'runs.txt'), 'w') as f:
        for s, n in runs: f.write(f'{s} {n}\n')
    lancer([o.dasm, 'v60runs', os.path.join(w, 'v60_code.bin'), 'fc0000', os.path.join(w, 'runs.txt'),
            os.path.join(w, 'parts')])
    progres(25, 'Translating the V60 program to C')
    for f in os.listdir(os.path.join(P, 'recomp', 'addresses')):
        shutil.copy(os.path.join(P, 'recomp', 'addresses', f), w)
    lancer([PY, os.path.join(P, 'recomp', 'genall.py')], cwd=w, env=env)
    progres(85, 'Writing the translated program')
    lancer([PY, os.path.join(P, 'recomp', 'pcgen.py')], cwd=w, env=env)
    progres(90, 'Decoding the TGP microprogram')
    r = subprocess.run([o.dasm, 'tgp', os.path.join(w, 'tgp_program.bin')], capture_output=True)
    if r.returncode: sys.exit('failed: disassembler (TGP)')
    open(os.path.join(w, 'tgp_dasm.txt'), 'wb').write(r.stdout.replace(b'\r\n', b'\n'))
    lancer([PY, os.path.join(P, 'tgp', 'tgpgen.py')], cwd=w, env=env)
    os.makedirs(o.out, exist_ok=True)
    for f in ('gen_all_pc.c', 'tgp_prog.h'):     # LF everywhere: the same bytes on every system
        d = open(os.path.join(w, f), 'rb').read().replace(b'\r\n', b'\n')
        tmp = os.path.join(o.out, f + '.tmp')
        open(tmp, 'wb').write(d); os.replace(tmp, os.path.join(o.out, f))
    shutil.rmtree(w, ignore_errors=True)        # the work folder holds disassembly listings: not kept
    if o.stamp is not None:
        open(os.path.join(o.out, 'gen.stamp'), 'w').write(o.stamp + '\n')
    progres(100, f'Done in {time.time() - t0:.0f} s')


if __name__ == '__main__':
    main()
