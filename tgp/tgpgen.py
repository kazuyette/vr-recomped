#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Genere tgp_prog.h : les 2048 mots du programme du TGP, decodes une fois pour
toutes a partir du desassemblage. Le programme est en ROM et ne change pas ;
decoder a l execution n aurait aucun interet."""
import re, sys
import os; sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from tgpops import parse_op, coupe

REG = ['a','b','d','p','ah','bh','dh','al','bl','dl','x0','x1','b0','b1',
       'sft','mask','c0','c1','vsm','m','sp','i0','i1','rf0']
# 'fned' et 'lsrd' figurent dans la ROM mais ne sont JAMAIS executees : elles
# sont codees ici pour que la table soit complete, et l interprete s arrete si
# elles surviennent -- leur semantique n a pas ete mesuree.
ALU = ['fml','fmsd','fmrd','fspd','fsmd','fsbd','fadd','fabd','d=b-a',
       'addd','subd','andd','orad','lsld','asrd','cfxd','cxfd','fned','lsrd']
COND= ['alw','zrd','!zrd','ged','!ged','led','!led','zc0','!zc0','!alw']

def code_reg(r):
    if r not in REG: raise SystemExit("registre inconnu : "+r)
    return REG.index(r)

def op_c(o):
    if o is None: return "{0,0,0,0,0,0,0}"
    if o.kind=='reg':  k,reg=1,code_reg(o.reg)
    elif o.kind=='dir':k,reg=2,0
    elif o.kind=='idx':k,reg=3,0
    elif o.kind=='ind':k,reg=4,0
    else: raise SystemExit("operande inconnu : "+repr(o))
    idx = 1 if (o.idx=='x1') else 0
    base = 0 if not o.base else (1 if o.base=='b0' else 2)
    return "{%d,%d,%d,%d,%d,%d,0x%X}" % (k,reg,idx,base,o.post&0xFF if o.post>=0 else (256+o.post)&0xFF,1 if o.ext else 0,o.off)

INS={}
for l in open('tgp_dasm.txt'):
    m=re.match(r'^([0-9a-f]{3}): ([0-9a-f]{8})  (.*)$',l)
    if m: INS[int(m.group(1),16)]=(int(m.group(2),16),m.group(3).strip())

lignes=[]
inconnus=set()
for pc in range(2048):
    if pc not in INS:
        lignes.append("  {0,0,%s,%s,0,0,0,0,0,0,0}" % (op_c(None),op_c(None))); continue
    txt=INS[pc][1]
    alu=0; move=0; src=dst=None; load=0; imm=0; br=0; cond=0; cible=0; rep=0; clrb=0
    for part in txt.split(' : '):
        part=part.strip(); w=part.split(None,1); o=w[0]
        if o=='mov' and len(w)>1:
            a,b=coupe(w[1]); move=1; src,dst=parse_op(a),parse_op(b)
        elif o=='lab' and len(w)>1:
            a,b=coupe(w[1]); move=2; src,dst=parse_op(a),parse_op(b)
        elif o=='lia': load=1+code_reg('a'); imm=int(w[1].lstrip('#'),16)
        elif o=='lid': load=1+code_reg('d'); imm=int(w[1].lstrip('#'),16)
        elif o=='lipl':load=1+code_reg('p'); imm=int(w[1].lstrip('#'),16)
        elif o=='ldi':
            i,r=[x.strip() for x in w[1].split(',')]
            load=1+code_reg(r); imm=int(i.lstrip('#'),16)
        elif o=='rep': rep=int(w[1].lstrip('#'),16)
        elif o == 'clr0':
            # mb86233.cpp : bits 0x4 -> a, 0x8 -> b, 0x10 -> d (masque : 1=b, 2=a, 4=d)
            op_=INS[pc][0]
            clrb=(1 if op_&0x8 else 0)|(2 if op_&0x4 else 0)|(4 if op_&0x10 else 0)
        elif o in ('clr1','set'): pass
        elif o in ('iret','stmh','nop','unk','ldif'): pass
        elif o in ('brif','bsif'):
            a=w[1].split(); br=1 if o=='brif' else 2
            cond=COND.index(a[0]); cible=int(a[1].lstrip('#'),16)
        elif o=='rtif': br=3; cond=COND.index(w[1].split()[0])
        elif o=='brul': br=4
        elif o=='bsul':
            br=5; m2=re.search(r'\((\$[^)]+)\)',w[1]); src=parse_op(m2.group(1)); move=3
        elif o in ALU: alu=1+ALU.index(o)
        else: inconnus.add(o)
    lignes.append("  {%d,%d,%s,%s,%d,0x%Xu,%d,%d,0x%X,%d,%d}" %
                  (alu,move,op_c(src),op_c(dst),load,imm,br,cond,cible,rep,clrb))
if inconnus: print("mnemoniques non traites :", sorted(inconnus), file=sys.stderr)
with open('tgp_prog.h','w') as f:
    f.write("/* Genere par tgpgen.py -- ne pas editer a la main. */\n")
    f.write("static const ins_t PROG[2048] = {\n" + ",\n".join(lignes) + "\n};\n")
print("tgp_prog.h ecrit :", len(lignes), "mots")
