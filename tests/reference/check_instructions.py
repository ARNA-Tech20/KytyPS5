import pickle,struct,math,sys,re
meta=pickle.load(open('meta.pkl','rb'))
res={};cur=None
for l in open('out.txt',errors='replace'):
    if l.startswith('RUN '): cur=int(l.split()[1]); res[cur]='CRASH'
    elif l.startswith('BAD'): res[cur]=l.strip()
    elif l.startswith('OUT'): res[cur]=[int(x,16) for x in l.split()[1:]]
f32=lambda b:struct.unpack('<f',struct.pack('<I',b))[0]
f16=lambda b:struct.unpack('<e',struct.pack('<H',b&0xffff))[0]
f64=lambda p:struct.unpack('<d',struct.pack('<II',*p))[0]
def near(a,b,ulp,bits):
    m=(1<<(bits-1))
    k=lambda x:-(x&~m) if x&m else x
    return abs(k(a)-k(b))<=ulp
def eqf(a,b,F,bits,ulp):
    x,y=F(a),F(b)
    if x!=x or y!=y: return x!=x and y!=y
    if x==0 and y==0: return True
    return near(a,b,ulp,bits)
def ok(cmp,g,e,row):
    gm=g[4]
    if len(e)>2 and not isinstance(e[2],tuple) and e[2] is not None and gm!=e[2]: return False
    if len(e)>2 and isinstance(e[2],tuple) and tuple(g[2:4])!=e[2]:
        if not all(a==b or (eqf(a,b,f32,32,0)) for a,b in zip(g[2:4],e[2])): return False
    if cmp=='mn': return all(min((a-b)&0xffff,(b-a)&0xffff)<=1 for a,b in((g[0]&0xffff,e[0]&0xffff),(g[0]>>16,e[0]>>16),(g[1]&0xffff,e[1]&0xffff),(g[1]>>16,e[1]>>16)))
    if cmp in('u','m'): return all(b is None or a==b for a,b in zip(g[:2],e[:2]))
    ulp=1 if cmp.endswith('1') else 4 if cmp.endswith('~') else 0
    c=cmp[0]
    if cmp=='fd': return eqf(g[0],e[0],f32,32,0) or (abs(f32(e[0]))<2**-126 and abs(f32(g[0]))<2**-126)
    if cmp=='dn': return True
    if c=='P': return all(eqf(g[0]>>k&0xffff,e[0]>>k&0xffff,f16,16,ulp) for k in(0,16))
    if c=='f': return eqf(g[0],e[0],f32,32,ulp)
    if c=='d':
        q=lambda p:p[0]|p[1]<<32
        x,y=f64(g[:2]),f64(e[:2])
        if x!=x or y!=y: return x!=x and y!=y
        return (x==0 and y==0) or near(q(g),q(e),ulp,64)
    if c=='h': return g[0]>>16==e[0]>>16 and eqf(g[0]&0xffff,e[0]&0xffff,f16,16,ulp)
    if cmp=='H2': return all(eqf(g[0]>>k&0xffff,e[0]>>k&0xffff,f16,16,0) for k in(0,16))
    if c=='H': return g[0]&0xffff==e[0]&0xffff and eqf(g[0]>>16,e[0]>>16,f16,16,ulp)
    if c=='n':
        return all(min((a-b)&0xffff,(b-a)&0xffff)<=1 for a,b in((g[0]&0xffff,e[0]&0xffff),(g[0]>>16,e[0]>>16)))
bad=0;cr=0
for k,(name,rows,cmp,exp) in enumerate(meta):
    r=res.get(k)
    if not isinstance(r,list): cr+=1; print('FAIL',name,str(r)[:150]); continue
    fl=[(j,r[j*16+8:j*16+13],exp[j]) for j in range(len(rows)) if not ok(cmp,r[j*16+8:j*16+13],exp[j],rows[j])]
    if fl:
        bad+=1; j,g,e=fl[0]
        hx=lambda t:[hx(x) if isinstance(x,tuple) else x if x is None else hex(x) for x in t]
        print('DIFF %-28s %d/%d in %s old %s got %s exp %s'%(name,len(fl),len(rows),hx(rows[j][0]),hx(rows[j][1]),hx(g),hx(e)))
print(len(meta),'programs,',bad,'differ,',cr,'crash/refused')
