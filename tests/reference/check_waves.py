import pickle
meta=pickle.load(open('metaw.pkl','rb')); res={};cur=None
for l in open('out.txt',errors='replace'):
    if l.startswith('RUN '): cur=int(l.split()[1]); res[cur]='CRASH'
    elif l.startswith('BAD'): res[cur]=l.strip()
    elif l.startswith('OUT'): res[cur]=[int(x,16) for x in l.split()[1:]]
bad=0;cr=0;sm=None
for k,(n,inp,e,src) in enumerate(meta):
    r=res.get(k)
    if not isinstance(r,list): cr+=1; print('FAIL',n,str(r)[:200]); open('crash.s','w').write(src); continue
    if r[8:8+len(e)]!=e:
        bad+=1
        if sm is None or len(src)<len(sm[0]): sm=(src,n,inp,r[8:8+len(e)],e)
if sm: open('bad.s','w').write(sm[0]); print('smallest',sm[1],'lines',sm[0].count('\n')); print('got',sm[3]); print('exp',sm[4])
print(len(meta),'programs,',bad,'differ,',cr,'crash')
