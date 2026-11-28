"""Recompilateur statique V60 -> C.

Principe de sûreté : tout ce qui n'est pas explicitement reconnu leve une
exception. Aucune instruction n'est traduite "au mieux" ; on refuse plutot que
d'emettre du code faux silencieusement.
"""
import re, sys, os
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import rd

SIZE = {'b':1, 'h':2, 'w':4}
WR   = {1:'W8', 2:'W16', 4:'W32'}
RDF  = {1:'Rd8', 2:'Rd16', 4:'Rd32'}

RE_IMM   = re.compile(r'^#([0-9a-f]+)$')
RE_REG   = re.compile(r'^r(\d+)$')
RE_SPFP  = re.compile(r'^(sp|fp|ap)$')
REGN     = r'(?:r(?:\d+)|sp|ap|fp)'
RE_PINC  = re.compile(r'^\[(' + REGN + r')\+\]$')
RE_IND   = re.compile(r'^\[(' + REGN + r')\]$')
RE_DISPR = re.compile(r'^(-?)([0-9a-f]+)\[(' + REGN + r')\]$')
RE_ABSPC = re.compile(r'^(-?)([0-9a-f]+)\[pc\]$')
RE_ABS   = re.compile(r'^(-?)([0-9a-f]+)$')
RE_PCIDX = re.compile(r'^(-?)([0-9a-f]+)\[pc\]\((' + REGN + r')\)$')
RE_PREDEC= re.compile(r'^\[-(' + REGN + r')\]$')
# base indexee : [base](index) et depl[base](index)
# Mesure a l oracle : EA = base + index * taille_operande, comme pour
# depl[pc](index). Verifie en .w (x4) et en .b (x1).
RE_IDX   = re.compile(r'^(?:(-?)([0-9a-f]+))?\[(' + REGN + r')\]\((' + REGN + r')\)$')
# Modes mesures a l oracle d adresse effective (oracle_ea_one.lua) :
#   abs(rN)              -> abs + R[N]*taille          (site FC4F68, x1/x4 verifie)
#   [d1[rN]]             -> Rd32(R[N]+d1)              (site FE14EC)
#   d2[d1[rN]]           -> Rd32(R[N]+d1) + d2         (site FEA5ED)
#   [abs](rN)            -> Rd32(abs) + R[N]*taille    (sites FED567 .h et FF8461 .w)
#   [d1[rN]](rM)         -> Rd32(R[N]+d1) + R[M]*taille(site FF6872)
RE_ABSIDX    = re.compile(r'^(-?)([0-9a-f]+)\((' + REGN + r')\)$')
RE_IND2      = re.compile(r'^(?:(-?)([0-9a-f]+))?\[(-?)([0-9a-f]+)\[(' + REGN + r')\]\]$')
RE_ABSIND    = re.compile(r'^\[(-?)([0-9a-f]+)\]$')
RE_ABSINDIDX = re.compile(r'^\[(-?)([0-9a-f]+)\]\((' + REGN + r')\)$')
RE_IND2IDX   = re.compile(r'^\[(-?)([0-9a-f]+)\[(' + REGN + r')\]\]\((' + REGN + r')\)$')

# Bases de champ de bits (extbfz/extbfl). Transcrit de am1.hxx :
#   d@[rN]  -> mot = Rd32(R[N] + d/8), decalage = d & 7   (bam1Displacement*)
#   @adr    -> mot = Rd32(adr),        decalage = 0        (bam1DirectAddress)
# Le deplacement est lu NON signe par le coeur.
RE_BITREG = re.compile(r'^(?:([0-9a-f]+))?@\[(' + REGN + r')\]$')
RE_BITABS = re.compile(r'^@([0-9a-f]+)$')

def _sd(sign, hexs):
    return (-int(hexs,16) if sign=='-' else int(hexs,16)) & 0xFFFFFFFF

class Unsupported(Exception): pass

_IMG = None
def rom32(addr):
    """Mot de 32 bits lu dans l image ROM (base FC0000)."""
    global _IMG
    if _IMG is None:
        _IMG = open(os.path.join(os.environ['VR_WORK'], 'v60_code.bin'),'rb').read()
    o = addr - 0xFC0000
    if o < 0 or o + 4 > len(_IMG): return None
    return int.from_bytes(_IMG[o:o+4], 'little')

def table_targets(ins, base, step, limit=256):
    """Deroule une table de pointeurs tant que l entree est un debut
    d instruction connu de la carte. Une entree douteuse arrete la table."""
    out = []
    for i in range(limit):
        t = rom32(base + i*step)
        if t is None or t not in ins: break
        out.append(t)
    return out

def regnum(name):
    """sp, ap et fp sont des registres nommes ; on leur donne un index fixe."""
    if name in ('sp','ap','fp'): return {'sp':31,'ap':29,'fp':30}[name]
    return int(name[1:])

# conditions transcrites du coeur CPU (voir v60hal.h)
DBCC = {'dbe':'C_E','dbne':'C_NE','dbgt':'C_GT','dbge':'C_GE','dblt':'C_LT',
        'dble':'C_LE','dbh':'C_H','dbnh':'C_NH','dbl':'C_L','dbnl':'C_NL',
        'dbv':'C_V','dbnv':'C_NV','dbn':'C_N','dbp':'C_P'}
CC = {'be':'C_E','bne':'C_NE','bge':'C_GE','bgt':'C_GT','blt':'C_LT','ble':'C_LE',
      'bh':'C_H','bnh':'C_NH','bl':'C_L','bnl':'C_NL','bv':'C_V','bnv':'C_NV',
      'bn':'C_N','bp':'C_P'}

def split_ops(s):
    return [x.strip() for x in s.split(',')] if s else []

class Op:
    """Un operande, avec son mode d'adressage resolu."""
    def __init__(self, txt):
        self.txt = txt
        m = RE_SPFP.fullmatch(txt)
        if m:
            self.kind = 'reg'
            self.v = {'sp':31,'fp':30,'ap':29}[m.group(1)]
            return
        m = RE_BITREG.fullmatch(txt)
        if m:
            self.kind='bitreg'
            self.d = 0 if m.group(1) is None else int(m.group(1),16)
            self.v = regnum(m.group(2)); return
        m = RE_BITABS.fullmatch(txt)
        if m:
            self.kind='bitabs'; self.a = int(m.group(1),16); return
        m = RE_IND2IDX.fullmatch(txt)
        if m:
            self.kind='ind2idx'; self.d2=0
            self.d1=_sd(m.group(1), m.group(2))
            self.v=regnum(m.group(3)); self.i=regnum(m.group(4)); return
        m = RE_ABSINDIDX.fullmatch(txt)
        if m:
            self.kind='absindidx'
            self.a=_sd(m.group(1), m.group(2)); self.i=regnum(m.group(3)); return
        m = RE_IND2.fullmatch(txt)
        if m:
            self.kind='ind2'
            self.d2=0 if m.group(2) is None else _sd(m.group(1), m.group(2))
            self.d1=_sd(m.group(3), m.group(4)); self.v=regnum(m.group(5)); return
        m = RE_ABSIND.fullmatch(txt)
        if m:
            self.kind='absind'; self.a=_sd(m.group(1), m.group(2)); return
        m = RE_ABSIDX.fullmatch(txt)
        if m:
            # meme forme que depl[pc](index) : constante + index * taille
            self.kind='pcidx'
            self.d=_sd(m.group(1), m.group(2)); self.v=regnum(m.group(3)); return
        m = RE_IDX.fullmatch(txt)
        if m:
            self.kind='baseidx'
            self.d = 0 if m.group(2) is None else \
                     ((-int(m.group(2),16) if m.group(1)=='-' else int(m.group(2),16)) & 0xFFFFFFFF)
            self.v = regnum(m.group(3)); self.i = regnum(m.group(4)); return
        m = RE_PCIDX.fullmatch(txt)
        if m:
            self.kind='pcidx'
            self.d=(-int(m.group(2),16) if m.group(1)=='-' else int(m.group(2),16)) & 0xFFFFFFFF
            self.v=regnum(m.group(3)); return
        m = RE_PREDEC.fullmatch(txt)
        if m:
            self.kind='predec'
            self.v = regnum(m.group(1)); return
        for rx, kind in ((RE_IMM,'imm'), (RE_REG,'reg'), (RE_PINC,'pinc'),
                         (RE_IND,'ind'), (RE_DISPR,'dispr'),
                         (RE_ABSPC,'abs'), (RE_ABS,'abs')):
            m = rx.fullmatch(txt)
            if m:
                self.kind = kind
                g = m.groups()
                if kind == 'imm':           self.v = int(g[0], 16) & 0xFFFFFFFF
                elif kind == 'abs':         self.v = (-int(g[1],16) if g[0]=='-' else int(g[1],16)) & 0xFFFFFFFF
                elif kind == 'reg':         self.v = int(g[0])
                elif kind in ('pinc','ind'):self.v = regnum(g[0])
                else:
                    self.d = (-int(g[1],16) if g[0]=='-' else int(g[1],16)) & 0xFFFFFFFF
                    self.v = regnum(g[2])
                return
        raise Unsupported(f'operande non gere: {txt!r}')

    def rmw(self, sz, tmpaddr, tmpval):
        """Destination lue puis reecrite. Le mode post-incremente ne doit etre
        incremente QU UNE FOIS : on fige l adresse dans un temporaire."""
        if self.kind == 'pinc':
            return ([f'uint32_t {tmpaddr} = R[{self.v}];',
                     f'R[{self.v}] += {sz};',
                     f'uint32_t {tmpval} = {RDF[sz]}({tmpaddr});'],
                    tmpval,
                    lambda e: [f'{WR[sz]}({tmpaddr}, {e});'])
        pre, cur = self.read(sz, tmpval)
        if pre: raise Unsupported(f'destination a effet de bord non geree: {self.txt!r}')
        return [], cur, (lambda e: self.write(sz, e))

    def read_pure(self, sz):
        """Lecture SANS effet de bord. Refuse si le mode en a un : les chemins
        qui appellent ceci jettent les lignes prealables, donc un post-increment
        y serait silencieusement perdu."""
        pre, e = self.read(sz, '_unused')
        if pre: raise Unsupported(f'lecture a effet de bord dans un contexte qui ne le gere pas: {self.txt!r}')
        return e

    def read(self, sz, tmp):
        """Renvoie (lignes a emettre avant, expression). Les modes a effet de
        bord sont materialises dans un temporaire pour que l ordre d evaluation
        soit explicite -- il ne l est pas en C."""
        if self.kind == 'imm':   return [], f'0x{self.v:X}u'
        if self.kind == 'reg':
            # Un operande de taille .b ou .h ne vaut que 8 ou 16 bits, meme
            # dans un registre. Sans ce masque, movz.bw r2, dst recopiait les
            # 32 bits de r2 au lieu de son octet bas (constate sur FF7C28,
            # apres un xor.b r2,r2 qui ne remet a zero QUE l octet bas).
            if sz == 4: return [], f'R[{self.v}]'
            m = 0xFF if sz == 1 else 0xFFFF
            return [], f'(R[{self.v}] & 0x{m:X}u)'
        if self.kind == 'abs':   return [], f'{RDF[sz]}(0x{self.v:X}u)'
        if self.kind == 'ind':   return [], f'{RDF[sz]}(R[{self.v}])'
        if self.kind == 'dispr': return [], f'{RDF[sz]}(R[{self.v}] + 0x{self.d:X}u)'
        if self.kind == 'pinc':
            return ([f'uint32_t {tmp} = {RDF[sz]}(R[{self.v}]);',
                     f'R[{self.v}] += {sz};'], tmp)
        if self.kind == 'pcidx':
            # mesure : l index est multiplie par la taille de l operande
            return [], f'{RDF[sz]}(0x{self.d:X}u + R[{self.v}] * {sz})'
        if self.kind == 'baseidx':
            return [], f'{RDF[sz]}(R[{self.v}] + 0x{self.d:X}u + R[{self.i}] * {sz})'
        if self.kind in ('ind2','ind2idx','absind','absindidx'):
            return [], f'{RDF[sz]}({self.addr(sz)})'
        if self.kind == 'predec':
            return ([f'R[{self.v}] -= {sz};',
                     f'uint32_t {tmp} = {RDF[sz]}(R[{self.v}]);'], tmp)
        raise Unsupported(self.kind)

    def bit_word(self):
        if self.kind == 'bitreg': return f'Rd32(R[{self.v}] + {self.d // 8}u)'
        if self.kind == 'bitabs': return f'Rd32(0x{self.a:X}u)'
        raise Unsupported(f'base de champ de bits non geree: {self.txt!r}')

    def bit_off(self):
        if self.kind == 'bitreg': return self.d & 7
        if self.kind == 'bitabs': return 0
        raise Unsupported(f'base de champ de bits non geree: {self.txt!r}')

    def io_addr(self):
        if self.kind == 'ind':   return f'R[{self.v}]'
        if self.kind == 'abs':   return f'0x{self.v:X}u'
        if self.kind == 'dispr': return f'(R[{self.v}] + 0x{self.d:X}u)'
        raise Unsupported(f'adresse d E/S non geree: {self.txt!r}')

    def addr(self, sz=4):
        """Adresse effective (pour movea, call, movcu...)."""
        if self.kind == 'ind2':      return f'(Rd32(R[{self.v}] + 0x{self.d1:X}u) + 0x{self.d2:X}u)'
        if self.kind == 'ind2idx':   return f'(Rd32(R[{self.v}] + 0x{self.d1:X}u) + R[{self.i}] * {sz})'
        if self.kind == 'absind':    return f'Rd32(0x{self.a:X}u)'
        if self.kind == 'absindidx': return f'(Rd32(0x{self.a:X}u) + R[{self.i}] * {sz})'
        if self.kind == 'baseidx': return f'(R[{self.v}] + 0x{self.d:X}u + R[{self.i}] * {sz})'
        if self.kind == 'pcidx':   return f'(0x{self.d:X}u + R[{self.v}] * {sz})'
        if self.kind == 'abs':   return f'0x{self.v:X}u'
        if self.kind == 'dispr': return f'(R[{self.v}] + 0x{self.d:X}u)'
        if self.kind == 'ind':   return f'R[{self.v}]'
        raise Unsupported(f'pas d adresse effective pour {self.txt!r}')

    def write(self, sz, expr):
        if self.kind == 'reg':
            if sz == 4: return [f'R[{self.v}] = {expr};']
            # L oracle le montre : add.b sur 0xFFFFFFFF donne 0xFFFFFF00, et
            # mulu.h sur 0x7FFFFFFF donne 0x7FFF0001. Une operation etroite
            # n ecrit que sa largeur et laisse les bits hauts du registre.
            m = 0xFF if sz == 1 else 0xFFFF
            return [f'R[{self.v}] = (R[{self.v}] & ~0x{m:X}u) | ({expr} & 0x{m:X}u);']
        if self.kind == 'abs':   return [f'{WR[sz]}(0x{self.v:X}u, {expr});']
        if self.kind == 'ind':   return [f'{WR[sz]}(R[{self.v}], {expr});']
        if self.kind == 'dispr': return [f'{WR[sz]}(R[{self.v}] + 0x{self.d:X}u, {expr});']
        if self.kind == 'pinc':  return [f'{WR[sz]}(R[{self.v}], {expr});',
                                         f'R[{self.v}] += {sz};']
        if self.kind == 'pcidx': return [f'{WR[sz]}(0x{self.d:X}u + R[{self.v}] * {sz}, {expr});']
        if self.kind == 'baseidx': return [f'{WR[sz]}(R[{self.v}] + 0x{self.d:X}u + R[{self.i}] * {sz}, {expr});']
        if self.kind in ('ind2','ind2idx','absind','absindidx'):
            return [f'{WR[sz]}({self.addr(sz)}, {expr});']
        if self.kind == 'predec':return [f'R[{self.v}] -= {sz};',
                                         f'{WR[sz]}(R[{self.v}], {expr});']
        raise Unsupported(self.kind)

PUSHED = set()      # adresses de code empilees par movea X[pc], [-sp] (fonction courante)
def body(ins, entry, limit=20000):
    """Parcourt la fonction et renvoie (adresses ordonnees, cibles de saut)."""
    PUSHED.clear()
    order, targets, seen = [], set(), set()
    stack = [entry]
    while stack:
        a = stack.pop()
        while a in ins and a not in seen:
            seen.add(a); order.append(a)
            n, mn, op = ins[a]
            m = rd.DIRECT.fullmatch(op.split(',')[-1].strip())
            # halt/brk/brkv terminent le flot : sans cela le parcours
            # continuait dans les donnees qui suivent la fonction.
            if mn in ('rsr','brk','brkv','halt'): break
            if mn.startswith('movea') and op.replace(' ', '').endswith(',[-sp]'):
                # « appel boucle » : on empile une adresse de CE code puis
                # un rsr y reviendra (FE6F08, FE6F33). C est une cible.
                ms = re.fullmatch(r'([0-9a-f]+)\[pc\]', op.split(',')[0].strip())
                if ms and int(ms.group(1), 16) in seen:
                    # seulement une adresse DEJA parcourue (tete de boucle en
                    # arriere) : ailleurs, movea X[pc], [-sp] empile souvent
                    # l adresse d une DONNEE comme argument
                    t = int(ms.group(1), 16); targets.add(t); PUSHED.add(t)
            if mn in ('br','jmp'):
                # jmp prend une ADRESSE EFFECTIVE : quand l assembleur la resout
                # en absolu (forme 'xxxxxx[pc]'), c est un branchement
                # inconditionnel ordinaire. Une forme calculee termine le flot
                # ici : c est l emission qui decidera (table resolue
                # statiquement, ou repartiteur indirect).
                if not m:
                    if mn == 'jmp': break
                    raise Unsupported(f'{a:X}: {mn} indirect')
                t = int(m.group(1),16); targets.add(t)
                if t not in seen: stack.append(t)
                break
            if mn == 'tb' or mn.startswith('db') or (mn[0]=='b' and mn not in ('bsr','br')):
                if not m: raise Unsupported(f'{a:X}: {mn} indirect')
                t = int(m.group(1),16); targets.add(t)
                if t not in seen: stack.append(t)
            a += n
        if len(order) > limit: raise Unsupported('fonction trop longue')
    return sorted(order), targets

FLAG_SET   = {'cmp','and','sub','add','or','xor','test','test1','set1','clr1','dec','inc','mul','mulu','shl','sha','div','divu','rem','remu','neg','not','cvt','divx','divux','cmpf'}
FLAG_UNMOD = {'push','pop','popm'}

def check_flags(ins, order):
    """Refuse de traduire si une instruction dont l effet sur les drapeaux n est
    pas modelise est suivie d un branchement conditionnel avant qu une
    instruction modelisee n ait repositionne les drapeaux."""
    for i, a in enumerate(order):
        base = ins[a][1].split('.')[0]
        if base not in FLAG_UNMOD: continue
        for b in order[i+1:]:
            nb = ins[b][1].split('.')[0]
            if nb in FLAG_SET: break
            # dbr est inconditionnel (il ne teste que le registre) : pas un consommateur
            if nb in CC or (nb.startswith('db') and nb != 'dbr'):
                raise Unsupported(
                    f'{b:X}: {nb} consomme les drapeaux laisses par {a:X} {base} '
                    f'-- effet sur les drapeaux non modelise, traduction refusee')

def emit(ins, entry, calls_out, once=False, suffix=''):
    """once=True : le branchement de retour vers l entree devient un RETOUR au
    lieu d une boucle. Sert au harnais qui veut executer UNE iteration de la
    boucle de trame -- sur le materiel elle tourne indefiniment."""
    order, targets = body(ins, entry)
    manquantes = targets - set(order)
    if manquantes:
        raise Unsupported('cibles de saut non decodees: '
                          + ', '.join(f'{t:X}' for t in sorted(manquantes)))
    check_flags(ins, order)
    prev_of = {}
    for i in range(1, len(order)):
        if order[i-1] + ins[order[i-1]][0] == order[i]:
            prev_of[order[i]] = order[i-1]
    L = [f'/* {entry:06X} : recompile depuis le desassemblage V60'
         + (' (une seule iteration)' if once else '') + ' */',
         f'void fn_{entry:06X}{suffix}(void)', '{']
    # Le corps est emis dans l ordre des ADRESSES ; si le parcours a ramene du
    # code situe AVANT le point d entree (branchement arriere), la fonction ne
    # doit pas demarrer par la. On saute explicitement a l entree.
    if order and order[0] != entry:
        targets = set(targets) | {entry}
        L.append(f'    goto L_{entry:06X};')
    for a in order:
        n, mn, ops = ins[a]
        o = split_ops(ops)
        if a in targets: L.append(f'L_{a:06X}:;')
        L.append(f'    /* {a:06X}  {mn} {ops} */')
        base = mn.split('.')[0]
        sz = SIZE[mn.split('.')[1]] if '.' in mn and mn.split('.')[1] in SIZE else 4
        if base == 'nop':
            pass
        elif base in ('ldpr','stpr'):
            # registres privilegies : mise en route de la machine, pas logique
            # de jeu. On expose un point d ancrage plutot que de simuler.
            s_, d = Op(o[0]), Op(o[1])
            if d.kind != 'imm':
                raise Unsupported(f'{a:X}: numero de registre privilegie non constant')
            if base == 'ldpr':
                e = s_.read_pure(4)
                L.append(f'    v60_ldpr(0x{d.v:X}u, {e});')
            else:
                L.append(f'    v60_stpr(0x{d.v:X}u);')
        elif base == 'rsr':
            # si la fonction a empile une de ses propres adresses, rsr peut
            # y revenir : on depile et on saute ; sinon retour normal
            if PUSHED:
                L.append('    { uint32_t rt_ = Rd32(SPREG); switch (rt_) {')
                for t in sorted(PUSHED):
                    L.append(f'        case 0x{t:X}u: SPREG += 4; goto L_{t:06X};')
                L.append('    } }')
            L.append('    return;')
        elif base in ('retis','retiu'):
            # MESURE (site FE0343) : le cadre d interruption fait 8 octets --
            # [SP] = PC interrompu, [SP+4] = PSW sauve -- et retis les depile.
            # Le PSW restaure n est pas modelise : nos drapeaux sont des
            # variables separees, et le gestionnaire les a deja remis en place
            # par son popm.
            p = Op(o[0]) if o else None
            if p is not None and p.kind != 'imm':
                raise Unsupported(f'{a:X}: {base} a operande variable')
            L.append(f'    SPREG += {8 + (p.v if p else 0)};')
            L.append('    return;')
        elif base == 'halt':
            L.append('    v60_halt();')
            L.append('    return;')
        elif base == 'brk':
            L.append('    v60_brk();')
            L.append('    return;')
        elif base == 'brkv':
            L.append('    v60_brkv();')
            L.append('    return;')
        elif base == 'mov':
            s_, d = Op(o[0]), Op(o[1])
            pre, e = s_.read(sz, f't{a:06X}')
            L += ['    ' + x for x in pre]
            L += ['    ' + x for x in d.write(sz, e)]
        elif base == 'add':
            s_, d = Op(o[0]), Op(o[1])
            pre, e = s_.read(sz, f't{a:06X}')
            L += ['    ' + x for x in pre]
            # mesure (site FF6B59, add.h [r0+], [r0+]) : la source est lue et
            # son registre incremente, PUIS l adresse de destination est figee
            # et son registre incremente, PUIS l ecriture a l adresse figee.
            pre2, cur, wr = d.rmw(sz, f'ad{a:06X}', f'c{a:06X}')
            L += ['    ' + x for x in pre2]
            sfx = {1:'b',2:'h',4:'w'}[sz]
            L += ['    ' + x for x in wr(f'add_{sfx}({cur}, {e})')]
        elif base == 'inc':
            d = Op(o[0])
            pre, cur, wr = d.rmw(sz, f'ad{a:06X}', f'c{a:06X}')
            L += ['    ' + x for x in pre]
            L += ['    ' + x for x in wr(f'inc_{ {1:"b",2:"h",4:"w"}[sz] }({cur})')]
        elif base in ('cmp','and','sub'):
            s_, d = Op(o[0]), Op(o[1])
            pre, e = s_.read(sz, f's{a:06X}')
            L += ['    ' + x for x in pre]
            if base == 'cmp':
                # mesure (site FE6A05, cmp.b [r1+], [r2+]) : la source est
                # evaluee d abord, puis la destination -- les deux registres
                # sont post-incrementes de la taille de l operande.
                pre2, cur = d.read(sz, f'c{a:06X}')
                L += ['    ' + x for x in pre2]
                wr = None
            else:
                pre2, cur, wr = d.rmw(sz, f'ad{a:06X}', f'c{a:06X}')
                L += ['    ' + x for x in pre2]
            sfx = {1:'b',2:'h',4:'w'}[sz]
            if base == 'cmp':
                L.append(f'    (void)sub_{sfx}({cur}, {e});')
            elif base == 'sub':
                L += ['    ' + x for x in wr(f'sub_{sfx}({cur}, {e})')]
            elif base == 'and':
                L += ['    ' + x for x in wr(f'and_{sfx}({cur}, {e})')]
            else:
                raise Unsupported(f'{a:X}: {base} pas encore modelise')
        elif base.startswith('movz'):
            s_, d = Op(o[0]), Op(o[1])
            ssz = SIZE[mn[5]]                       # movz.bw : source .b, dest .w
            pre, e = s_.read(ssz, f'z{a:06X}')
            L += ['    ' + x for x in pre]
            L += ['    ' + x for x in d.write(SIZE[mn[6]], e)]
        elif base == 'push':
            r = Op(o[0])
            L.append(f'    SPREG -= 4; W32(SPREG, {r.read(4,"p")[1]});')
        elif base == 'pop':
            d = Op(o[0])
            L += ['    ' + x for x in d.write(4, 'Rd32(SPREG)')]
            L.append('    SPREG += 4;')
        elif base == 'tb':
            r = Op(o[0]); t = int(rd.DIRECT.fullmatch(o[1]).group(1), 16)
            if r.kind != 'reg': raise Unsupported(f'{a:X}: tb sur non-registre')
            # opTB du coeur CPU : if (m_reg[reg] == 0) brancher
            L.append(f'    if (R[{r.v}] == 0) goto L_{t:06X};')
        elif base == 'shl':
            s_, d = Op(o[0]), Op(o[1])
            pre, e = s_.read(sz, f's{a:06X}')
            L += ['    ' + x for x in pre]
            cur = d.read_pure(sz)
            L += ['    ' + x for x in d.write(sz, f'shl_{ {1:"b",2:"h",4:"w"}[sz] }({cur}, {e})')]
        elif base in CC:
            t = int(rd.DIRECT.fullmatch(o[-1]).group(1), 16)
            L.append(f'    if ({CC[base]}()) goto L_{t:06X};')
        elif base == 'test' and mn != 'test1':
            d = Op(o[0]); pre, cur = d.read(sz, f't{a:06X}')     # [rN+] permis (FE6F47)
            L += ['    ' + x for x in pre]
            L.append(f'    test_{ {1:"b",2:"h",4:"w"}[sz] }({cur});')
        elif base == 'test1':
            s_, d = Op(o[0]), Op(o[1])
            e = s_.read_pure(4); cur = d.read_pure(4)
            L.append(f'    test1({e}, {cur});')
        elif base in ('set1','clr1'):
            s_, d = Op(o[0]), Op(o[1])
            e = s_.read_pure(4); cur = d.read_pure(4)
            L += ['    ' + x for x in d.write(4, f'{base}({e}, {cur})')]
        elif base == 'dec':
            # mesure (site FF6B28, dec.w [r0+]) : l adresse est figee avant
            # l increment, le registre avance de la taille de l operande, et
            # l ecriture se fait a l adresse figee.
            d = Op(o[0])
            pre, cur, wr = d.rmw(sz, f'ad{a:06X}', f'c{a:06X}')
            L += ['    ' + x for x in pre]
            L += ['    ' + x for x in wr(f'dec_{ {1:"b",2:"h",4:"w"}[sz] }({cur})')]
        elif base in ('or','mul','mulu'):
            s_, d = Op(o[0]), Op(o[1])
            pre, e = s_.read(sz, f's{a:06X}')
            L += ['    ' + x for x in pre]
            pre2, cur, wr = d.rmw(sz, f'ad{a:06X}', f'c{a:06X}')
            L += ['    ' + x for x in pre2]
            L += ['    ' + x for x in wr(f'{base}_{ {1:"b",2:"h",4:"w"}[sz] }({cur}, {e})')]
        elif base == 'xor':
            s_, d = Op(o[0]), Op(o[1])
            pre, e = s_.read(sz, f's{a:06X}')
            L += ['    ' + x for x in pre]
            cur = d.read_pure(sz)
            L += ['    ' + x for x in d.write(sz, f'xor_{ {1:"b",2:"h",4:"w"}[sz] }({cur}, {e})')]
        elif base == 'sha':
            s_, d = Op(o[0]), Op(o[1])
            pre, e = s_.read(sz, f's{a:06X}')
            L += ['    ' + x for x in pre]
            cur = d.read_pure(sz)
            L += ['    ' + x for x in d.write(sz, f'sha_{ {1:"b",2:"h",4:"w"}[sz] }({cur}, {e})')]
        elif base in ('pushm','popm'):
            m = Op(o[0])
            if m.kind != 'imm': raise Unsupported(f'{a:X}: {base} a masque non immediat')
            L.append(f'    {base}(0x{m.v:X}u);')
        elif base == 'call':
            tgt, argp = Op(o[0]), Op(o[1])
            if tgt.kind != 'abs': raise Unsupported(f'{a:X}: call a cible indirecte')
            calls_out.add(tgt.v)
            L.append(f'    v60_call_frame(0x{a+n:X}u, {argp.addr()});')
            L.append(f'    fn_{tgt.v:06X}();')
        elif base == 'ret':
            p = Op(o[0]) if o else None
            if p is not None and p.kind != 'imm': raise Unsupported(f'{a:X}: ret a operande variable')
            L.append(f'    v60_ret_frame({p.v if p else 0});')
            L.append('    return;')
        elif base in ('movcu','movcfu'):
            if len(o) != 4: raise Unsupported(f'{a:X}: {mn} a {len(o)} operandes')
            src, ls, dst, ld = (Op(x) for x in o)
            e_ls = ls.read_pure(4); e_ld = ld.read_pure(4)
            # MAME op7a : MOVSTRUB/UB dim 0, MOVSTRUH/DH dim 1 -> l index est mis a
            # l echelle de l ELEMENT (1 ou 2), pas du mot.
            L.append(f'    movblk({src.addr(sz)}, {e_ls}, {dst.addr(sz)}, {e_ld}, {sz}, '
                     f'{1 if base=="movcfu" else 0});')
        elif base == 'cvt':
            if mn not in ('cvt.sw','cvt.ws'): raise Unsupported(f'{a:X}: {mn} non caracterise')
            s_, d = Op(o[0]), Op(o[1])
            e = s_.read_pure(4)
            fn = 'cvt_sw' if mn=='cvt.sw' else 'cvt_ws'
            L += ['    ' + x for x in d.write(4, f'{fn}({e})')]
        elif base in ('divx', 'divux'):
            s_, d = Op(o[0]), Op(o[1])
            if d.kind != 'reg': raise Unsupported(f'{a:X}: {base} vers non-registre')
            e = s_.read_pure(4)
            L.append(f'    {base}({d.v}, {e});')
        elif base == 'neg':
            s_, d = Op(o[0]), Op(o[1])
            e = s_.read_pure(sz)
            L += ['    ' + x for x in d.write(sz, f'neg_{ {1:"b",2:"h",4:"w"}[sz] }({e})')]
        elif base in ('div','divu','rem','remu'):
            if not (sz == 4 or (sz == 2 and base in ('div','divu','rem','remu'))
                    or (sz == 1 and base in ('divu','remu','rem'))):
                raise Unsupported(f'{a:X}: {mn} non caracterise a l oracle')
            s_, d = Op(o[0]), Op(o[1])
            pre, e = s_.read(sz, f's{a:06X}')
            L += ['    ' + x for x in pre]
            pre2, cur, wr = d.rmw(sz, f'ad{a:06X}', f'c{a:06X}')
            L += ['    ' + x for x in pre2]
            L += ['    ' + x for x in wr(f'{base}_{ {1:"b",2:"h",4:"w"}[sz] }({cur}, {e})')]
        elif base == 'not':
            s_, d = Op(o[0]), Op(o[1])
            pre, e = s_.read(sz, f's{a:06X}')
            L += ['    ' + x for x in pre]
            L += ['    ' + x for x in d.write(sz, f'not_{ {1:"b",2:"h",4:"w"}[sz] }({e})')]
        elif base == 'cmpf':
            if mn != 'cmpf.s': raise Unsupported(f'{a:X}: {mn} non caracterise')
            s_, d = Op(o[0]), Op(o[1])
            e = s_.read_pure(4); cur = d.read_pure(4)
            L.append(f'    cmpf_s({cur}, {e});')
        elif base.startswith('movs'):
            if mn not in ('movs.hw','movs.bw','movs.bh'):
                raise Unsupported(f'{a:X}: {mn} non caracterise a l oracle')
            s_, d = Op(o[0]), Op(o[1])
            ssz = SIZE[mn[5]]
            pre, e = s_.read(ssz, f'z{a:06X}')
            L += ['    ' + x for x in pre]
            fn = 'movs_' + mn[5] + mn[6]
            L += ['    ' + x for x in d.write(SIZE[mn[6]], f'{fn}({e})')]
        elif base == 'out':
            # ecriture sur un port : frontiere materielle, comme 'in'.
            s_, d = Op(o[0]), Op(o[1])
            pre, e = s_.read(sz, f's{a:06X}')
            L += ['    ' + x for x in pre]
            L.append(f'    IOW{sz*8}({d.io_addr()}, {e});')
        elif base == 'in':
            s_, d = Op(o[0]), Op(o[1])
            L.append(f'    uint32_t io{a:06X} = IOR{sz*8}({s_.io_addr()});')
            L += ['    ' + x for x in d.write(sz, f'io{a:06X}')]
        elif base == 'movea':
            # movea range une adresse effective ; la destination peut etre un
            # registre comme une case memoire.
            s_, d = Op(o[0]), Op(o[1])
            # MAME op12 : MOVEAB/H/W lisent l adresse avec dim 0/1/2 : l index est mis
            # a l echelle du SUFFIXE (mesure aussi en FE3CB1, movea.h -> x2).
            L += ['    ' + x for x in d.write(4, s_.addr(sz))]
        elif base in ('extbfz','extbfl'):
            if len(o) != 3: raise Unsupported(f'{a:X}: {base} a {len(o)} operandes')
            src, ln, d = Op(o[0]), Op(o[1]), Op(o[2])
            if ln.kind != 'imm':
                raise Unsupported(f'{a:X}: longueur de champ non constante')
            if not (1 <= ln.v <= 31):
                raise Unsupported(f'{a:X}: longueur de champ {ln.v} hors du domaine mesure')
            L += ['    ' + x for x in d.write(4,
                  f'{base}({src.bit_word()}, {src.bit_off()}u, {ln.v}u)')]
        elif base in ('insbfr','insbfl'):
            # op7a.hxx opINSBFR/opINSBFL : mot = Rd32(base + dep/8), decalage
            # dep & 7 ; masque (1<<long)-1 ; INSBFL cadre d abord la valeur a
            # gauche (op1 >>= 32 - long). Aucun drapeau touche (F7CEND).
            if len(o) != 3: raise Unsupported(f'{a:X}: {base} a {len(o)} operandes')
            src, fld, ln = Op(o[0]), Op(o[1]), Op(o[2])
            if ln.kind != 'imm' or not (1 <= ln.v <= 31):
                raise Unsupported(f'{a:X}: longueur de champ non geree')
            if fld.kind == 'bitreg': adr, off = f'(R[{fld.v}] + {fld.d // 8}u)', fld.d & 7
            elif fld.kind == 'bitabs': adr, off = f'0x{fld.a:X}u', 0
            else: raise Unsupported(f'{a:X}: base de champ de bits non geree')
            pre, v = src.read(4, f'i{a:06X}')
            L += ['    ' + x for x in pre]
            if base == 'insbfl': v = f'(({v}) >> {32 - ln.v}u)'
            m = (1 << ln.v) - 1
            L.append(f'    {{ uint32_t a_ = {adr}; uint32_t w_ = Rd32(a_);')
            L.append(f'      w_ = (w_ & ~(0x{m:X}u << {off}u)) | ((({v}) & 0x{m:X}u) << {off}u); W32(a_, w_); }}')
        elif mn in ('subf.s','sclf.s','addf.s','mulf.s','divf.s'):
            s_, d = Op(o[0]), Op(o[1])
            e = s_.read_pure(2 if mn == 'sclf.s' else 4)
            cur = d.read_pure(4)
            fn = mn.replace('.', '_')
            L += ['    ' + x for x in d.write(4, f'{fn}({cur}, {e})')]
        elif mn in ('negf.s','absf.s'):
            s_, d = Op(o[0]), Op(o[1])
            e = s_.read_pure(4)
            fn = mn.replace('.', '_')
            L += ['    ' + x for x in d.write(4, f'{fn}({e})')]
        elif mn == 'movf.s':
            # simple recopie de 32 bits, aucun drapeau
            s_, d = Op(o[0]), Op(o[1])
            pre, e = s_.read(4, f's{a:06X}')
            L += ['    ' + x for x in pre]
            L += ['    ' + x for x in d.write(4, e)]
        elif base == 'rot':
            # le compte est TOUJOURS lu sur un octet, quelle que soit la taille
            s_, d = Op(o[0]), Op(o[1])
            pre, e = s_.read(1, f's{a:06X}')
            L += ['    ' + x for x in pre]
            pre2, cur, wr = d.rmw(sz, f'ad{a:06X}', f'c{a:06X}')
            L += ['    ' + x for x in pre2]
            L += ['    ' + x for x in wr(f'rot_{ {1:"b",2:"h",4:"w"}[sz] }({cur}, {e})')]
        elif mn == 'subc.w':
            s_, d = Op(o[0]), Op(o[1])
            pre, e = s_.read(4, f's{a:06X}')
            L += ['    ' + x for x in pre]
            pre2, cur, wr = d.rmw(4, f'ad{a:06X}', f'c{a:06X}')
            L += ['    ' + x for x in pre2]
            L += ['    ' + x for x in wr(f'subc_w({cur}, {e})')]
        elif mn == 'rvbyt':
            s_, d = Op(o[0]), Op(o[1])
            pre, e = s_.read(4, f's{a:06X}')
            L += ['    ' + x for x in pre]
            L += ['    ' + x for x in d.write(4, f'rvbyt({e})')]
        elif base.startswith('movt'):
            # transcrit de opMOVTWH/WB/HB : seul OV est ecrit.
            if mn not in ('movt.wh','movt.wb','movt.hb'):
                raise Unsupported(f'{a:X}: {mn} non transcrit')
            s_, d = Op(o[0]), Op(o[1])
            ssz = SIZE[mn[5]]; dsz = SIZE[mn[6]]
            pre, e = s_.read(ssz, f's{a:06X}')
            L += ['    ' + x for x in pre]
            L += ['    ' + x for x in d.write(dsz, f'movt_{mn[5]}{mn[6]}({e})')]
        elif base == 'xch':
            # echange pur, aucun drapeau touche. On refuse les modes a effet de
            # bord : l ordre exact des increments n a pas ete mesure.
            s_, d = Op(o[0]), Op(o[1])
            e1 = s_.read_pure(sz); e2 = d.read_pure(sz)
            L.append(f'    uint32_t x{a:06X}a = {e1};')
            L.append(f'    uint32_t x{a:06X}b = {e2};')
            L += ['    ' + x for x in s_.write(sz, f'x{a:06X}b')]
            L += ['    ' + x for x in d.write(sz, f'x{a:06X}a')]
        elif base == 'mulx':
            # la destination est une PAIRE de registres (bas, haut).
            s_, d = Op(o[0]), Op(o[1])
            if d.kind != 'reg':
                raise Unsupported(f'{a:X}: mulx vers une destination memoire non modelisee')
            pre, e = s_.read(4, f's{a:06X}')
            L += ['    ' + x for x in pre]
            L.append(f'    mulx_reg({d.v}, {e});')
        elif base == 'addc':
            s_, d = Op(o[0]), Op(o[1])
            pre, e = s_.read(sz, f's{a:06X}')
            L += ['    ' + x for x in pre]
            pre2, cur, wr = d.rmw(sz, f'ad{a:06X}', f'c{a:06X}')
            L += ['    ' + x for x in pre2]
            L += ['    ' + x for x in wr(f'addc_{ {1:"b",2:"h",4:"w"}[sz] }({cur}, {e})')]
        elif base == 'not1':
            s_, d = Op(o[0]), Op(o[1])
            e = s_.read_pure(4); cur = d.read_pure(4)
            L += ['    ' + x for x in d.write(4, f'not1({e}, {cur})')]
        elif base == 'setf':
            s_, d = Op(o[0]), Op(o[1])
            pre, e = s_.read(1, f's{a:06X}')
            L += ['    ' + x for x in pre]
            L += ['    ' + x for x in d.write(1, f'setf({e})')]
        elif base == 'schcu':
            if mn not in ('schcu.h','schcu.b'):
                raise Unsupported(f'{a:X}: {mn} non transcrit')
            if len(o) != 3: raise Unsupported(f'{a:X}: schcu a {len(o)} operandes')
            esz = 2 if mn == 'schcu.h' else 1
            adr = Op(o[0]).addr(esz)
            ln  = Op(o[1]).read_pure(4)
            # le caractere cherche peut etre lu en post-increment ([r21+],
            # FFECBB) : l effet est materialise avant l appel
            pre, val = Op(o[2]).read(esz, f'v{a:06X}')
            L += ['    ' + x for x in pre]
            L.append(f'    schcu_{mn[6]}({adr}, {ln}, {val});')
        elif base == 'movcd':
            if mn != 'movcd.h':
                raise Unsupported(f'{a:X}: {mn} non transcrit')
            if len(o) != 4: raise Unsupported(f'{a:X}: movcd a {len(o)} operandes')
            src = Op(o[0]).addr(2); ls = Op(o[1]).read_pure(4)
            dst = Op(o[2]).addr(2); ld = Op(o[3]).read_pure(4)
            L.append(f'    movcd_h({src}, {ls}, {dst}, {ld});')
        elif base == 'updpsw':
            if mn != 'updpsw.w':
                raise Unsupported(f'{a:X}: {mn} non transcrit')
            s_, d = Op(o[0]), Op(o[1])
            if d.kind != 'imm':
                raise Unsupported(f'{a:X}: masque updpsw non constant')
            if d.v & 0xF:
                raise Unsupported(f'{a:X}: updpsw touche les bits de condition '
                                  f'(position non mesuree)')
            e = s_.read_pure(4)
            L.append(f'    updpsw_w({e}, 0x{d.v:X}u);')
        elif base in DBCC:
            r = Op(o[0]); t = int(rd.DIRECT.fullmatch(o[1]).group(1), 16)
            if r.kind != 'reg': raise Unsupported(f'{a:X}: {base} sur non-registre')
            L.append(f'    if (--R[{r.v}] != 0 && {DBCC[base]}()) goto L_{t:06X};')
        elif base == 'dbr':
            r = Op(o[0]); t = int(rd.DIRECT.fullmatch(o[1]).group(1), 16)
            if r.kind != 'reg': raise Unsupported(f'{a:X}: dbr sur non-registre')
            # semantique verifiee sur le coeur CPU : decrement PUIS test != 0
            L.append(f'    if (--R[{r.v}] != 0) goto L_{t:06X};')
        elif base in ('br','jmp'):
            m2 = rd.DIRECT.fullmatch(o[-1])
            if m2:
                t = int(m2.group(1), 16)
                if once and t == entry:
                    L.append('    return;   /* fin d iteration */')
                else:
                    L.append(f'    goto L_{t:06X};')
            elif base == 'jmp':
                op = Op(o[-1])
                # Motif de table de sauts : mov.w TABLE(rN), rN puis jmp [rN].
                # L echelle x4 du mode TABLE(rN) est mesuree (site FC4F68).
                prev = prev_of.get(a)
                done = False
                if op.kind == 'ind' and prev is not None:
                    pn, pmn, pops = ins[prev]
                    if pmn == 'mov.w':
                        po = split_ops(pops)
                        ps, pd = Op(po[0]), Op(po[1])
                        if (ps.kind == 'pcidx' and pd.kind == 'reg'
                                and pd.v == op.v and ps.v == op.v):
                            tb = table_targets(ins, ps.d, 4)
                            if tb:
                                L.append(f'    switch (R[{op.v}]) {{')
                                for i, t in enumerate(tb):
                                    calls_out.add(t)
                                    L.append(f'        case 0x{t:X}u: fn_{t:06X}(); return;')
                                L.append(f'        default: v60_unknown_target(R[{op.v}]); return;')
                                L.append('    }')
                                done = True
                # Motif de table de BRANCHEMENTS : movea.h [rN](rN), rN (rN = 3k)
                # puis jmp T[pc](rN) ; en T+3k, un br disp16 (octet 7A) de
                # 3 octets. MESURE : FE3CB5 saute en FE3CBC pour k = 1.
                if (not done and op.kind == 'pcidx' and prev is None):
                    prev = prev_of.get(a)
                if (not done and op.kind == 'pcidx' and prev is not None):
                    pn, pmn, pops = ins[prev]
                    po = split_ops(pops)
                    if pmn == 'movea.h' and len(po) == 2:
                        ps, pd = Op(po[0]), Op(po[1])
                        if (ps.kind == 'baseidx' and ps.v == op.v and ps.i == op.v
                                and ps.d == 0 and pd.kind == 'reg' and pd.v == op.v):
                            tb = []
                            fin = None
                            for k in range(256):
                                e = op.d + 3 * k
                                if fin is not None and e >= fin: break
                                w = rom32(e)
                                if w is None or (w & 0xFF) != 0x7A: break
                                d16 = (w >> 8) & 0xFFFF
                                if d16 & 0x8000: d16 -= 0x10000
                                t = (e + d16) & 0xFFFFFF
                                # cible pas encore dans la carte (chaines en
                                # ligne avant elle : FC6B50) : on la garde, elle
                                # sort en fonction externe et la descente MAME
                                # (v60/descente.lua) la decodera
                                if t < 0xFC0000: break
                                tb.append(t)
                                # la table s arrete au plus tot a la premiere
                                # cible situee APRES elle ; une cible en arriere
                                # (FFEB6E : br ffeb5c) ne borne rien
                                if t > op.d: fin = t if fin is None else min(fin, t)
                            if tb:
                                L.append(f'    switch (R[{op.v}]) {{')
                                for k, t in enumerate(tb):
                                    calls_out.add(t)
                                    L.append(f'        case {3*k}u: fn_{t:06X}(); return;')
                                L.append(f'        default: v60_unknown_target(0x{op.d:X}u + R[{op.v}]); return;')
                                L.append('    }')
                                done = True
                if not done:
                    L.append(f'    v60_jump_indirect({op.addr(1)});')   # opJMP : m_moddim = 0, index x1 (mesure FE3CB5)
                    L.append('    return;')
            else:
                raise Unsupported(f'{a:X}: {base} indirect')
        elif base in ('bsr','jsr'):
            # MESURE (site FFE2A8) : bsr/jsr empilent QUATRE octets, l adresse
            # de retour seule -- et le rsr de la fonction appelee les depile.
            # Le traducteur rend rsr par un retour C, donc c est le site
            # d appel qui defait l empilement. Sans cela l image memoire de la
            # pile differe du materiel (constate sur FFE0E0).
            L.append(f'    SPREG -= 4; W32(SPREG, 0x{a+n:X}u);')
            m = rd.DIRECT.fullmatch(o[-1])
            if m:
                t = int(m.group(1),16); calls_out.add(t)
                L.append(f'    fn_{t:06X}();')
                L.append('    SPREG += 4;')
            else:
                op = Op(o[-1])
                # Table de sauts : [D[rN]] avec D juste apres l instruction.
                # MESURE (sites FE1CA0 et FE9906) : la cible vaut Rd32(D + rN),
                # rN etant un decalage en OCTETS non mis a l echelle -- c est
                # exactement la semantique generale du mode [d[r]], le
                # desassembleur ne se trompe pas. La table est donc deroulee
                # statiquement a partir de D.
                if op.kind == 'ind2' and op.d2 == 0 and a + n <= op.d1 <= a + n + 4:
                    tb = table_targets(ins, op.d1, 4)
                    if not tb:
                        raise Unsupported(f'{a:X}: table de sauts vide en {op.d1:X}')
                    L.append(f'    switch (R[{op.v}]) {{')
                    for i, t in enumerate(tb):
                        calls_out.add(t)
                        L.append(f'        case {i*4}: fn_{t:06X}(); break;')
                    L.append(f'        default: v60_unknown_target(R[{op.v}]); break;')
                    L.append('    }')
                    L.append('    SPREG += 4;')
                else:
                    L.append(f'    v60_call_indirect({op.addr(1)});')   # opJSR : m_moddim = 0, index x1
                    L.append('    SPREG += 4;')
        else:
            raise Unsupported(f'{a:X}: mnemonique non gere: {mn} {ops}')
    L.append('}')
    return '\n'.join(L)

if __name__ == '__main__':
    os.chdir(os.environ['VR_WORK'])
    ins = rd.load()
    os.chdir(os.environ['VR_WORK'])
    out, calls = [], set()
    for e in (int(x,16) for x in sys.argv[1:]):
        out.append(emit(ins, e, calls))
    src = '#include "v60hal.h"\n\n' + '\n\n'.join(out) + '\n'
    open('gen.c','w').write(src)
    print(f'{len(out)} fonction(s) ecrites dans gen.c ; appels externes: '
          + (', '.join(f'{c:X}' for c in sorted(calls)) or 'aucun'))
