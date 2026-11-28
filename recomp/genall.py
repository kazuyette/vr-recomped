#!/usr/bin/env python3
"""Genere gen_all.c : traduit toutes les fonctions de la carte, met un stub
pour celles qui butent, et publie l inventaire des blocages restants."""
import sys, os, json, re, collections
# vr-recomp: everything is read and written in the work folder VR_WORK (gen.sh), scripts come from here
V60 = REC = os.environ['VR_WORK']
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
os.chdir(V60)
import rd
import importlib
rnd = importlib.import_module('round')
ins = rd.load()
S = rnd.seeds()
seen, calls, orph = rd.descend(ins, sorted(S))
fns = sorted(set(calls) | {0xFE0000})
gt = {int(l.strip(), 16) for l in open('pcs_all.txt') if l.strip()}
confirmed = sorted(f for f in fns if f in gt)
inside = set()
for a in seen:
    n = ins[a][0]
    for k in range(1, n):
        if a + k in gt: inside.add(a + k)
missing = sorted(p for p in gt if p not in seen)
print(f'carte : {len(seen)} instructions, {len(fns)} fonctions')
print(f'verite terrain : {len(gt)} PC ; hors carte {len(missing)} ; mal alignes {len(inside)}')

os.chdir(REC)
import recomp
bodies, stubs, why = [], [], collections.Counter()
def cat(msg):
    for p in ('trop longue','mode adressage','halt','effet de bord',
              'cible manquante','appel indirect'):
        if p in msg: return p
    m = re.search(r'mnemonique non gere: (\S+)', msg)
    if m: return m.group(1)
    m = re.search(r': (\S+) non caracterise', msg)
    if m: return m.group(1)
    return msg[:40]
# Point fixe : traduire une fonction fait apparaitre de nouvelles cibles
# (tables de sauts resolues statiquement, notamment). Celles qui sont dans la
# carte sont de vraies fonctions et doivent etre emises, pas bouchonnees.
extern = set()
# Cibles d appel INDIRECT observees a l execution (le repartiteur s arrete
# bruyamment sur une adresse inconnue, ce qui les revele une par une).
extra = []
for fname in ('extra_entries.txt', 'auto_entries.txt'):
    if os.path.exists(fname):
        extra += [int(x, 16) for x in open(fname).read().split() if x.strip()]
todo = list(fns) + [e for e in extra if e in ins]
emitted = set()
raisons = {}
while todo:
    f = todo.pop(0)
    if f in emitted: continue
    emitted.add(f)
    before = set(extern)
    try:
        bodies.append(recomp.emit(ins, f, extern))
    except recomp.Unsupported as e:
        why[cat(str(e))] += 1
        stubs.append(f); raisons[f] = str(e)
    except Exception as e:
        why['exception:' + type(e).__name__] += 1
        stubs.append(f); raisons[f] = 'exception ' + type(e).__name__ + ': ' + str(e)
    for t in extern - before:
        if t in ins and t not in emitted:
            todo.append(t)
fns = sorted(emitted)
with open('stubs_raisons.txt','w') as fr:
    for f in sorted(raisons): fr.write(f'{f:06X} {raisons[f]}\n')
done = {f for f in fns if f not in stubs}
src = ['#include "v60hal.h"', '']
for f in sorted(set(fns) | extern):
    src.append(f'void fn_{f:06X}(void);')
src.append('')
# Un bouchon doit defaire EXACTEMENT ce que la convention d appel a empile :
# 'call' pose un cadre de 8 octets (adresse de retour + AP) et se termine par
# 'ret' ; 'bsr'/'jsr' sont traduits en appel C sans effet de pile. Un bouchon
# unique pour les deux ferait deriver SP de 8 octets a chaque appel.
kind = {}
for a in sorted(seen):
    n, mn, opd = ins[a]
    # 'call' a DEUX operandes (cible, pointeur d arguments) : sa cible est le
    # premier, pas la chaine entiere.
    txt = opd.split(',')[0].strip() if mn == 'call' else opd.strip()
    m = rd.DIRECT.fullmatch(txt)
    if not m: continue
    t = int(m.group(1), 16)
    if mn == 'call': kind.setdefault(t, set()).add('call')
    elif mn in ('bsr', 'jsr'): kind.setdefault(t, set()).add('bsr')
def stub(f, why):
    k = kind.get(f, set())
    if 'call' in k and 'bsr' in k:
        return (f'void fn_{f:06X}(void) {{ v60_stub(0x{f:X}u); v60_mixed_convention(0x{f:X}u); }}'
                f'   /* {why}, appelee des DEUX facons */')
    if 'call' in k:
        return f'void fn_{f:06X}(void) {{ v60_stub(0x{f:X}u); v60_ret_frame(0); }}   /* {why} (call) */'
    return f'void fn_{f:06X}(void) {{ v60_stub(0x{f:X}u); }}   /* {why} (bsr/jsr : pas de cadre) */'
for f in stubs:
    src.append(stub(f, 'non traduite'))
for f in sorted(extern - set(fns)):
    src.append(stub(f, 'hors carte'))
src.append('')
# --- repartiteur d appels indirects ---------------------------------------
# Construit a partir des fonctions REELLEMENT emises ; toute autre adresse
# tombe sur v60_unknown_target, qui doit s arreter bruyamment.
src.append('typedef void (*v60fn)(void);')
src.append('static const struct { uint32_t a; v60fn f; } V60_FN[] = {')
for f in sorted(done):
    src.append(f'    {{ 0x{f:X}u, fn_{f:06X} }},')
src.append('};')
src.append('''
static v60fn v60_lookup(uint32_t addr){
    unsigned lo = 0, hi = sizeof V60_FN / sizeof V60_FN[0];
    while (lo < hi) {
        unsigned mid = (lo + hi) / 2;
        if (V60_FN[mid].a == addr) return V60_FN[mid].f;
        if (V60_FN[mid].a <  addr) lo = mid + 1; else hi = mid;
    }
    return 0;
}
void v60_call_indirect(uint32_t addr){
    v60fn f = v60_lookup(addr);
    if (f) f(); else v60_unknown_target(addr);
}
void v60_jump_indirect(uint32_t addr){
    v60fn f = v60_lookup(addr);
    if (f) f(); else v60_unknown_target(addr);
}
''')
# Variantes "une seule iteration" pour les boucles de trame : le branchement
# de retour vers l entree devient un retour, ce qui permet au harnais
# d executer exactement une trame la ou le materiel boucle sans fin.
once_list = []
if os.path.exists('once_entries.txt'):
    once_list = [int(x, 16) for x in open('once_entries.txt').read().split() if x.strip()]
for f in once_list:
    if f in ins:
        try:
            b = recomp.emit(ins, f, extern, once=True, suffix='_once')
            src.insert(1, f'void fn_{f:06X}_once(void);')
            bodies.append(b)
            print(f'variante une-iteration emise pour {f:06X}')
        except Exception as e:
            print(f'variante une-iteration impossible pour {f:06X} : {e}')

src.append('')
src += bodies
open('gen_all.c', 'w').write('\n'.join(src) + '\n')
nc = len([f for f in confirmed if f in done])
print(f'fonctions traduites : {len(done)}/{len(fns)}  ({100*len(done)//len(fns)}%)')
print(f'  fonctions CONFIRMEES (executees) : {len(confirmed)}')
print(f'  parmi les confirmees : {nc}/{len(confirmed)}  ({100*nc//len(confirmed)}%)')
print('blocages :', dict(why.most_common()))
# Un gestionnaire d interruption se termine par retis/retiu : son cadre de
# 8 octets est depile par l instruction elle-meme, contrairement a bsr/jsr dont
# c est le site d appel qui defait l empilement.
irq = set()
for b in bodies:
    m = re.match(r'/\* ([0-9A-F]{6}) :', b)
    if m and ('    SPREG += 8;' in b or 'retis' in b or 'retiu' in b):
        if re.search(r'/\* [0-9A-F]{6}  reti[su]\b', b): irq.add(int(m.group(1), 16))
with open('conv.txt','w') as fh:
    for f in sorted(set(fns) | extern):
        k = kind.get(f, set())
        fh.write(f'{f:06X} ' + ('irq' if f in irq else 'call' if 'call' in k else 'bsr') + '\n')
json.dump({'fns': len(fns), 'done': len(done), 'confirmed': len(confirmed),
           'confirmed_done': nc, 'why': dict(why)}, open('genall.json', 'w'))
