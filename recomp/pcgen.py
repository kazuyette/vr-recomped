# -*- coding: utf-8 -*-
"""Variante instrumentee de gen_all.c : une trace de PC par instruction.

Purement mecanique : chaque ligne de commentaire "    /* AAAAAA  mnemonique */"
produite par le generateur est suivie d un PCL(0xAAAAAA). Le fichier reste
compilable tel quel (PCL est vide sans V60_PCLOG), et le generateur d origine
n est pas touche."""
import re
src = open('gen_all.c').read().splitlines(True)
out = []
pat = re.compile(r'^    /\* ([0-9A-F]{6})  ')
n = 0
for i, l in enumerate(src):
    out.append(l)
    m = pat.match(l)
    if m:
        out.append('    PCL(0x%su);\n' % m.group(1))
        n += 1
txt = ''.join(out)
txt = txt.replace('#include "v60hal.h"', '#include "v60hal.h"\n#include "pclog.h"', 1)
assert '#include "pclog.h"' in txt
# Surcharges : fn_X devient fn_X_orig ; fn_X appelle un crochet s il est pose
# (ameliorations du portage, ex. distance d affichage), sinon l original.
SURCHARGES = ['FF8450']
for a in SURCHARGES:
    d = 'void fn_%s(void)\n{' % a
    assert txt.count(d) == 1, a
    txt = txt.replace(d, 'void fn_%s_orig(void)\n{' % a, 1)
    # with VR_JEU_TCC (game code compiled by libtcc, pc/vr_jeu.c) the runtime owns the hook pointer
    txt += ('\n#ifdef VR_JEU_TCC\nextern VR_IMPORT void (*v60_crochet_%s)(void);\n#else\nvoid (*v60_crochet_%s)(void) = 0;\n#endif\n'
            'void fn_%s(void){ if (v60_crochet_%s) v60_crochet_%s(); else fn_%s_orig(); }\n') % (a, a, a, a, a, a)
    txt = txt.replace('#include "pclog.h"', '#include "pclog.h"\nvoid fn_%s_orig(void);' % a, 1)
open('gen_all_pc.c', 'w').write(txt)
print('instructions instrumentees :', n)
