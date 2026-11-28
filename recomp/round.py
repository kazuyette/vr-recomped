import sys, os, struct, json
sys.path.insert(0,'.')
import rd
BASE=0xFC0000
def seeds():
    import json,os
    s={0xFE0000,0xFE0008,0xFE0235,0xFED5A9}
    if os.path.exists('table_seeds.json'): s.update(json.load(open('table_seeds.json')))
    # graines de verite terrain : PC reellement executes (trace debogueur MAME)
    if os.path.exists('pc_seeds.json'): s.update(json.load(open('pc_seeds.json')))
    img=open('v60_code.bin','rb').read()
    w=struct.unpack('<%dI'%(len(img)//4),img)
    ok=lambda v: 0xFC0000<=v<0x1000000
    i=0
    while i<len(w):
        if ok(w[i]):
            j=i
            while j<len(w) and ok(w[j]): j+=1
            if j-i>=4: s.update(w[i:j])
            i=j
        else: i+=1
    return s
if __name__=='__main__':
    ins=rd.load()
    S=seeds()
    seen,calls,orph=rd.descend(ins,sorted(S))
    todo={a for a in orph}
    print(f'graines={len(S)}  instructions={len(seen)}  fonctions={len(calls)}  orphelins={len(orph)}')
    # les cibles d appel non encore decodees comptent aussi
    todo |= {t for t in calls if t not in ins}
    todo = {a for a in todo if not os.path.exists(f'parts/{a:06X}.asm')}
    json.dump({'instr':len(seen),'fn':len(calls),'orph':len(orph)},open('round.json','w'))
