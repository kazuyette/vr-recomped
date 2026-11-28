"""Descente recursive sur le code V60.

Le desassemblage lineaire d'unidasm derape des qu'il traverse des donnees :
il faut donc decoder chaque adresse atteignable a partir d'un point d'entree
sur. On accumule des passes lineaires demarrees a des adresses connues bonnes,
et on redemande une passe pour toute cible orpheline.
"""
import re, os, glob, collections

BASE = 0xFC0000
END  = 0x1000000
# NB: la colonne d octets est padee sur 8 octets max ; quand elle est pleine
# il ne reste qu UN espace apres le dernier octet. L ancien motif exigeait
# deux espaces et perdait donc silencieusement toutes les instructions de
# 8 octets d encodage.
LINE = re.compile(r'^([0-9a-f]{6,8}):\s+((?:[0-9a-f]{2} )+)\s*([a-z$][a-z0-9._]*)\s*(.*)$')
DIRECT = re.compile(r'^([0-9a-f]{4,8})(\[pc\])?$')

# mnemoniques qui terminent un flot
TERM = {'rsr', 'reti', 'ret', 'trapfl'}
UNCOND = {'br', 'jmp', 'bra'}
CALL = {'bsr', 'jsr'}
# 'call' n etait suivi par PERSONNE : sa cible est son PREMIER operande
# (call cible, pointeur_d_arguments), donc le motif DIRECT applique a la
# chaine entiere echouait et la cible n entrait jamais dans la carte.
CALL2 = {'call'}

def load():
    """addr -> (taille, mnemonique, operandes). Une adresse deja decodee par une
    passe anterieure n'est jamais ecrasee : la premiere passe qui l'atteint vient
    d'un point d'entree sur."""
    ins = {}
    for p in sorted(glob.glob('parts/*.asm')) + ['v60_full.asm']:
        if not os.path.exists(p): continue
        for ln in open(p, errors='replace'):
            m = LINE.match(ln.rstrip('\n'))
            if not m: continue
            a = int(m.group(1), 16)
            n = len(m.group(2).split())
            mn, op = m.group(3), m.group(4).strip()
            # unidasm cadre le mnemonique sur %-8s : un mnemonique de 8
            # caracteres n est donc suivi d AUCUNE espace et avale le debut
            # du premier operande (movcfu.b502500, updpsw.hr0...). Les seuls
            # mnemoniques de 8 caracteres du jeu V60 sont movcfu.b/h et
            # updpsw.h/w, donc la coupure est exactement a l offset 8.
            if len(mn) > 8:
                op = (mn[8:] + op).strip()
                mn = mn[:8]
            if a not in ins:
                ins[a] = (n, mn, op)
    return ins

def descend(ins, entries):
    seen = set()
    calls = collections.Counter()
    orphans = collections.Counter()
    stack = list(entries)
    while stack:
        a = stack.pop()
        while True:
            if a >= END or a < BASE: break
            if a in seen: break
            if a not in ins:
                orphans[a] += 1
                break
            seen.add(a)
            n, mn, op = ins[a]
            m = DIRECT.fullmatch(op)
            if mn in CALL2:
                m2 = DIRECT.fullmatch(op.split(',')[0].strip())
                if m2:
                    t = int(m2.group(1), 16)
                    calls[t] += 1
                    if t not in seen: stack.append(t)
                a += n
                continue
            if mn in CALL:
                if m:
                    t = int(m.group(1), 16)
                    calls[t] += 1
                    if t not in seen: stack.append(t)
                a += n
                continue
            if mn in TERM or mn == 'halt':
                break
            if mn in UNCOND:
                if m: a = int(m.group(1), 16); continue
                break                      # saut indirect : cible inconnue
            # tb = test-and-branch : c est aussi un branchement conditionnel,
            # il etait oublie ici et ses cibles n entraient pas dans la carte.
            if mn[0] == 'b' or mn.startswith('db') or mn == 'tb':
                if m:
                    t = int(m.group(1), 16)
                    if t not in seen: stack.append(t)
            a += n
    return seen, calls, orphans
