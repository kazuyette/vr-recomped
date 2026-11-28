#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Analyse d operande du TGP et modele d adressage, valides sur la capture.

Grammaire relevee sur les 895 mots executes :
  $H            adresse directe (le bit de banc 0x200 est DANS H)
  $H (e)        idem, mais dans l espace externe (io)
  $H(x1)        adresse H + X1
  (x0) (x1)     adresse = X0 / X1
  (x0+k) (x1-k) adresse = X0/X1, PUIS X += k        (post-modification)
  (bx0+k)       adresse = B0+X0, PUIS X0 += k       (b = base)
  ...+H         ajoute H a l adresse (decalage de banc)
  ... (e)       espace externe
  {0} ...       prefixe non elucide
"""
import re

REGS = ('a','b','d','p','ah','al','bh','bl','dh','dl','x0','x1','b0','b1',
        'sft','mask','c0','c1','rf0','vsm','m','sp','i0','i1')

class Op:
    __slots__=('kind','reg','base','idx','post','off','ext','prefixe')
    def __init__(s,kind,reg=None,base=None,idx=None,post=0,off=0,ext=False,prefixe=None):
        s.kind=kind; s.reg=reg; s.base=base; s.idx=idx
        s.post=post; s.off=off; s.ext=ext; s.prefixe=prefixe
    def __repr__(s):
        return f"Op({s.kind},{s.reg},base={s.base},idx={s.idx},post={s.post},off={s.off:X},ext={s.ext})"

def parse_op(t):
    t=t.strip()
    pref=None
    m=re.match(r'^\{(\d+)\}\s+(.*)$', t)
    if m: pref=int(m.group(1)); t=m.group(2).strip()
    ext=False
    if t.endswith(' (e)'): ext=True; t=t[:-4].strip()
    # decalage de banc en suffixe : ")+0x200" ou ")+0x..."
    off=0
    m=re.match(r'^(.*\))\+(0x[0-9a-f]+|\d+)$', t)
    if m: t=m.group(1); off=int(m.group(2),16 if m.group(2).startswith('0x') else 10)
    if t in REGS: return Op('reg',reg=t,ext=ext,prefixe=pref)
    m=re.match(r'^\$(0x[0-9a-f]+|[0-9a-f]+)$', t)
    if m: return Op('dir',off=int(m.group(1),16),ext=ext,prefixe=pref)
    m=re.match(r'^\$(0x[0-9a-f]+|[0-9a-f]+)\((x0|x1)\)$', t)
    if m: return Op('idx',idx=m.group(2),off=int(m.group(1),16),ext=ext,prefixe=pref)
    m=re.match(r'^\((b?)(x0|x1)([+-]\d+|[+-]0x[0-9a-f]+)?\)$', t)
    if m:
        b=m.group(1)=='b'; idx=m.group(2); post=m.group(3)
        p=0
        if post:
            sgn=-1 if post[0]=='-' else 1
            p=sgn*int(post[1:],16 if post[1:].startswith('0x') else 10)
        return Op('ind',base=('b0' if idx=='x0' else 'b1') if b else None,
                  idx=idx,post=p,off=off,ext=ext,prefixe=pref)
    return Op('?',reg=t,ext=ext,prefixe=pref)

def adresse(op,S):
    if op.kind=='dir': return op.off
    if op.kind=='idx': return (op.off + S[op.idx.upper()]) & 0xFFFF
    if op.kind=='ind':
        a=S[op.idx.upper()]
        if op.base: a+=S[op.base.upper()]
        return (a+op.off)&0xFFFF
    return None

def coupe(t):
    """separe 'mov SRC, DST' en (SRC, DST) en respectant les parentheses"""
    prof=0
    for i in range(len(t)-1,-1,-1):
        c=t[i]
        if c==')': prof+=1
        elif c=='(': prof-=1
        elif c==',' and prof==0: return t[:i].strip(), t[i+1:].strip()
    return t.strip(), None
