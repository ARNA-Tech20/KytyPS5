# random wave programs: EXEC masks, scalar state and branches; the reference runs them lane by lane
import random,sys,subprocess,re,pickle
random.seed(int(sys.argv[1])); N=int(sys.argv[2]) if len(sys.argv)>2 else 150; MODE=sys.argv[3] if len(sys.argv)>3 else 'mix'
M=0xffffffff; T=8; ALL=(1<<T)-1
def gen(rnd,wave):
    P=[]; lab=[0]
    masks=['vcc','m16','m18']
    def cond():
        r=rnd.random()
        k=rnd.choice(masks)
        if r<.5: return ('cmp',k,rnd.choice(['lt','ge','eq','ne']),rnd.choice([0,20,21]),rnd.randrange(12))
        if r<.7: return ('mm',k,rnd.choice(['and','or','xor','andn2']),rnd.choice(masks+['exec']),rnd.choice(masks+['exec']))
        return ('cmps',k,rnd.choice([0,20,21]),rnd.choice([20,21]))
    def simple():
        r=rnd.random()
        if r<.3: return cond()
        if r<.5: return ('addi',rnd.choice([20,21]),rnd.randrange(1,50))
        if r<.58: return ('movi',rnd.choice([20,21]),rnd.randrange(1,50))
        if r<.66: return ('sel',rnd.choice([20,21]),rnd.choice([20,21]),rnd.choice([0,20,21]),rnd.choice(masks))
        if r<.74: return ('sadd',rnd.choice([20,21]),rnd.randrange(1,9))
        if r<.80: return ('sbit',rnd.choice([20,21]),rnd.choice([20,21]),rnd.randrange(1,9))
        if r<.88: return ('vs',rnd.choice([20,21]),rnd.choice([20,21]))
        if r<.92: return ('bcnt',rnd.choice([20,21]),rnd.choice(masks+['exec']))
        if r<.96: return ('rfl',rnd.choice([20,21]),rnd.choice([20,21]))
        return ('mbc',rnd.choice([20,21]))
    def block(d,st):
        for _ in range(rnd.randrange(1,5)):
            r=rnd.random()
            if d<3 and r<.34:
                s='m%d'%(8+2*d); lab[0]+=1; L=lab[0]
                P.append(cond()); P.append(('save',rnd.choice(['and','and','and','andn1','andn2','xor','orn1','nor']) if rnd.random()<.5 else 'and',s,rnd.choice(masks)))
                skip=rnd.random()<.6
                if skip: P.append(('br','execz','E%d'%L))
                block(d+1,st)
                if rnd.random()<.5:
                    P.append(('lab','E%d'%L)); P.append(('ex','xor' if rnd.random()<.7 else 'andn2r',s))
                    if rnd.random()<.5: P.append(('br','execz','F%d'%L))
                    else: skip=None
                    block(d+1,st)
                    if skip is not None: P.append(('lab','F%d'%L))
                else: P.append(('lab','E%d'%L))
                P.append(('mex',s))
            elif d<3 and r<.50:
                # loop with a per-lane exit and a scalar limit
                s='m%d'%(8+2*d); c=22+d; lab[0]+=1; L=lab[0]
                P.append(('mexs',s)); P.append(('smov',c,rnd.randrange(1,5))); P.append(('lab','L%d'%L))
                block(d+1,st)
                P.append(cond())
                if rnd.random()<.7: P.append(('ex2','andn2',rnd.choice(masks))); P.append(('br','execz','X%d'%L))
                else: P.append(('br',rnd.choice(['vccz','vccnz']),'X%d'%L))
                P.append(('sdec',c)); P.append(('br','scc1','L%d'%L)); P.append(('lab','X%d'%L)); P.append(('mex',s))
            elif d<3 and r<.62:
                lab[0]+=1; L=lab[0]
                P.append(('scmp',rnd.choice([20,21]),rnd.choice([20,21]),rnd.choice(['lt','ge','eq'])))
                P.append(('br',rnd.choice(['scc0','scc1']),'S%d'%L)); block(d+1,st)
                if rnd.random()<.5: P.append(('br','','T%d'%L)); P.append(('lab','S%d'%L)); block(d+1,st); P.append(('lab','T%d'%L))
                else: P.append(('lab','S%d'%L))
            elif r<.66: P.append(('cmpx',rnd.choice(['lt','ge']),rnd.choice([0,20,21]),rnd.randrange(12)) if d else simple())
            else: P.append(simple())
    P.append(cond()); P.append(('cmp','m16','lt',0,rnd.randrange(8))); P.append(('cmp','m18','ge',0,rnd.randrange(8)))
    block(0,[]); P.append(('mex','m6'))
    return P
def run(P,inp):
    lab={p[1]:k for k,p in enumerate(P) if p[0]=='lab'}
    v={0:list(range(T)),20:[inp[l]&15 for l in range(T)],21:[(inp[l]>>8)&15 for l in range(T)]}
    s={20:inp[0]&7,21:(inp[1]>>4)&7,22:0,23:0,24:0,25:0}; m={'vcc':0,'m16':0,'m18':0,'m6':ALL,'exec':ALL,'m8':0,'m10':0,'m12':0}; scc=0; pc=0; n=0
    C={'lt':lambda a,b:a<b,'ge':lambda a,b:a>=b,'eq':lambda a,b:a==b,'ne':lambda a,b:a!=b}
    B={'and':lambda a,b:a&b,'or':lambda a,b:a|b,'xor':lambda a,b:a^b,'andn2':lambda a,b:a&~b}
    FULL=(1<<64)-1
    while pc<len(P):
        n+=1
        if n>4000: return None
        p=P[pc]; k=p[0]; ex=m['exec']; L=[l for l in range(T) if ex>>l&1]; pc+=1
        if k=='cmp': m[p[1]]=sum(1<<l for l in L if C[p[2]](v[p[3]][l],p[4]))
        elif k=='cmps': m[p[1]]=sum(1<<l for l in L if v[p[2]][l]<s[p[3]])
        elif k=='cmpx': m['exec']=sum(1<<l for l in L if C[p[1]](v[p[2]][l],p[3]))
        elif k=='mm': m[p[1]]=B[p[2]](m[p[3]],m[p[4]]); scc=int(m[p[1]]!=0)
        elif k=='addi':
            for l in L: v[p[1]][l]=(v[p[1]][l]+p[2])&M
        elif k=='movi':
            for l in L: v[p[1]][l]=p[2]
        elif k=='sel':
            for l in L: v[p[1]][l]=v[p[3]][l] if m[p[4]]>>l&1 else v[p[2]][l]
        elif k=='sadd': s[p[1]]=(s[p[1]]*3+p[2])&255; scc=int(s[p[1]]!=0)
        elif k=='sbit': scc=s[p[2]]&1; s[p[1]]=(s[p[1]]+(p[3] if scc else 0))&M; scc=0
        elif k=='vs':
            for l in L: v[p[1]][l]=(v[p[1]][l]+s[p[2]])&M
        elif k=='bcnt': s[p[1]]=bin(m[p[2]]&ALL).count('1'); scc=int(s[p[1]]!=0)
        elif k=='rfl': s[p[1]]=(v[p[2]][L[0] if L else 0])&255; scc=int(s[p[1]]!=0)
        elif k=='mbc':
            for l in L: v[p[1]][l]=(v[p[1]][l]+bin(ex&((1<<l)-1)).count('1'))&M
        elif k=='save':
            a=m[p[3]]; e=ex; f={'and':a&e,'andn1':~a&e,'andn2':a&~e,'xor':a^e,'orn1':~a|e,'nor':~(a|e)}[p[1]]&FULL
            if f>>T and p[1] in('orn1','nor'): f&=ALL  # masked again below
            m[p[2]]=e; m['exec']=f&ALL; scc=int(m['exec']!=0)
        elif k=='ex': o=m[p[2]]; m['exec']=(ex^o) if p[1]=='xor' else (o&~ex); scc=int(m['exec']!=0)
        elif k=='ex2': m['exec']=ex&~m[p[2]]; scc=int(m['exec']!=0)
        elif k=='mex': m['exec']=m[p[1]]
        elif k=='mexs': m[p[1]]=ex
        elif k=='smov': s[p[1]]=p[2]
        elif k=='sdec': s[p[1]]=(s[p[1]]-1)&M; scc=int(s[p[1]]!=0)
        elif k=='scmp': scc=int(C[p[3]](s[p[1]],s[p[2]]))
        elif k=='br':
            t={'execz':m['exec']==0,'vccz':m['vcc']==0,'vccnz':m['vcc']!=0,'scc0':not scc,'scc1':bool(scc),'':True}[p[1]]
            if t: pc=lab[p[2]]
    return [v[20][l] for l in range(T)]+[v[21][l] for l in range(T)]+[(s[20]+l*0)&M for l in range(T)]+[s[21] for l in range(T)]
def asm(P,wave):
    w=wave==64; b='b64' if w else 'b32'
    R=lambda x:{'vcc':'vcc' if w else 'vcc_lo','exec':'exec' if w else 'exec_lo'}.get(x) or ('s[%s:%d]'%(x[1:],int(x[1:])+1) if w else 's'+x[1:])
    A=['s_mov_%s %s, %s'%(b,R('m6'),R('exec')),'v_lshlrev_b32 v1, 2, v0','buffer_load_dword v2, v1, s[0:3], 0 offen','v_and_b32 v20, 15, v2','v_bfe_u32 v21, v2, 8, 4','buffer_load_dword v3, off, s[0:3], 0','buffer_load_dword v4, off, s[0:3], 0 offset:4','v_and_b32 v3, 7, v3','v_bfe_u32 v4, v4, 4, 3','v_readfirstlane_b32 s20, v3','v_readfirstlane_b32 s21, v4']+['s_mov_b32 s%d, 0'%k for k in(22,23,24,25)]+['s_mov_%s %s, 0'%(b,R(x)) for x in('vcc','m16','m18','m8','m10','m12')]
    for p in P:
        k=p[0]
        if k=='cmp': A.append('v_cmp_%s_u32_e64 %s, v%d, %d'%(p[2],R(p[1]),p[3],p[4]))
        elif k=='cmps': A.append('v_cmp_lt_u32_e64 %s, v%d, s%d'%(R(p[1]),p[2],p[3]))
        elif k=='cmpx': A.append('v_cmpx_%s_u32_e64 v%d, %d'%(p[1],p[2],p[3]))
        elif k=='mm': A.append('s_%s_%s %s, %s, %s'%(p[2],b,R(p[1]),R(p[3]),R(p[4])))
        elif k=='addi': A.append('v_add_nc_u32 v%d, %d, v%d'%(p[1],p[2],p[1]))
        elif k=='movi': A.append('v_mov_b32 v%d, %d'%(p[1],p[2]))
        elif k=='sel': A.append('v_cndmask_b32_e64 v%d, v%d, v%d, %s'%(p[1],p[2],p[3],R(p[4])))
        elif k=='sadd': A+=['s_mul_i32 s%d, s%d, 3'%(p[1],p[1]),'s_add_u32 s%d, s%d, %d'%(p[1],p[1],p[2]),'s_and_b32 s%d, s%d, 0xff'%(p[1],p[1])]
        elif k=='sbit': A+=['s_bitcmp1_b32 s%d, 0'%p[2],'s_cselect_b32 s26, %d, 0'%p[3],'s_add_u32 s%d, s%d, s26'%(p[1],p[1])]
        elif k=='vs': A.append('v_add_nc_u32 v%d, s%d, v%d'%(p[1],p[2],p[1]))
        elif k=='bcnt': A.append('s_bcnt1_i32_%s s%d, %s'%(b,p[1],R(p[2])))
        elif k=='rfl': A+=['v_readfirstlane_b32 s%d, v%d'%(p[1],p[2]),'s_and_b32 s%d, s%d, 0xff'%(p[1],p[1])]
        elif k=='mbc': A.append('v_mbcnt_lo_u32_b32 v%d, exec_lo, v%d'%(p[1],p[1]))
        elif k=='save':
            A.append('s_%s_saveexec_%s %s, %s'%(p[1],b,R(p[2]),R(p[3])))
            if p[1] in('orn1','nor'): A.append('s_and_%s %s, %s, %s'%(b,R('exec'),R('exec'),R('m6')))
        elif k=='ex': A.append('s_%s_%s %s, %s, %s'%('xor' if p[1]=='xor' else 'andn2',b,R('exec'),R(p[2]),R('exec')))
        elif k=='ex2': A.append('s_andn2_%s %s, %s, %s'%(b,R('exec'),R('exec'),R(p[2])))
        elif k=='mex': A.append('s_mov_%s %s, %s'%(b,R('exec'),R(p[1])))
        elif k=='mexs': A.append('s_mov_%s %s, %s'%(b,R(p[1]),R('exec')))
        elif k=='smov': A.append('s_mov_b32 s%d, %d'%(p[1],p[2]))
        elif k=='sdec': A+=['s_add_u32 s%d, s%d, -1'%(p[1],p[1]),'s_cmp_lg_u32 s%d, 0'%p[1]]
        elif k=='scmp': A.append('s_cmp_%s_u32 s%d, s%d'%({'lt':'lt','ge':'ge','eq':'eq'}[p[3]],p[1],p[2]))
        elif k=='br': A.append('s_%s %s'%('cbranch_'+p[1] if p[1] else 'branch',p[2]))
        elif k=='lab': A.append(p[1]+':')
    A+=['v_mov_b32 v22, s20','v_mov_b32 v23, s21']+['buffer_store_dword v%d, v1, s[48:51], 0 offen offset:%d'%(20+j,4*T*(j+1)) for j in range(4)]+['s_endpgm']
    return '\n'.join(A)+'\n'
out=[];meta=[]
while len(out)<N:
    wave=random.choice([32,64]); P=gen(random,wave); inp=[random.randrange(2**32) for _ in range(T)]
    e=run(P,inp)
    if e is None: continue
    src=asm(P,wave)
    p=subprocess.run(['llvm-mc-20','-triple=amdgcn','-mcpu=gfx1030','-mattr='+('+wavefrontsize64' if wave==64 else '+wavefrontsize32,-wavefrontsize64'),'-filetype=obj','-o','t.o'],input=src,capture_output=True,text=True)
    if p.returncode: print(p.stderr[:300]); sys.exit(1)
    subprocess.run(['llvm-objcopy-20','-O','binary','--only-section=.text','t.o','t.bin'],check=True)
    d=open('t.bin','rb').read(); n='w%d_%d'%(wave,len(out))
    out.append(';'.join([n,str(wave),str(T),' '.join('%x'%int.from_bytes(d[i:i+4],'little') for i in range(0,len(d),4)),' '.join('%x'%x for x in inp+[0xdead]*(4*T))]))
    meta.append((n,inp,e,src))
open('progs.txt','w').write('\n'.join(out)+'\n'); pickle.dump(meta,open('metaw.pkl','wb'))
