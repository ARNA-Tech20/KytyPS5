import random,struct,math,subprocess,re,sys,os,pickle
from fractions import Fraction as Fr
random.seed(int(sys.argv[1]) if len(sys.argv)>1 else 1)
M=0xffffffff
f32=lambda b:struct.unpack('<f',struct.pack('<I',b&M))[0]
def b32(x):
    if x!=x: return 0x7fc00000
    try: return struct.unpack('<I',struct.pack('<f',x))[0]
    except OverflowError: return 0x7f800000 if x>0 else 0xff800000
f64=lambda lo,hi:struct.unpack('<d',struct.pack('<II',lo&M,hi&M))[0]
def b64(x): return struct.unpack('<II',struct.pack('<d',x))
f16=lambda b:struct.unpack('<e',struct.pack('<H',b&0xffff))[0]
def b16(x):
    if x!=x: return 0x7e00
    try: return struct.unpack('<H',struct.pack('<e',x))[0]
    except OverflowError: return 0x7c00 if x>0 else 0xfc00
s32=lambda x:((x&M)^0x80000000)-0x80000000
s16=lambda x:((x&0xffff)^0x8000)-0x8000
s8=lambda x:((x&0xff)^0x80)-0x80
s4=lambda x:((x&15)^8)-8
u64=lambda lo,hi:(lo&M)|((hi&M)<<32)
s64=lambda x:((x&(2**64-1))^(1<<63))-(1<<63)
sp64=lambda x:(x&M,(x>>32)&M)
F32=[0,0x80000000,0x3f800000,0xbf800000,0x40490fdb,0xc2f6e979,0x7f800000,0xff800000,0x7fc00000,0x7f7fffff,0xff7fffff,0x3f000000,0xbf000000,0x4b800001,0x33800000,0x00800000,0x40200000,0xc0200000,0x3eaaaaab]
F16=[0,0x8000,0x3c00,0xbc00,0x4248,0xc500,0x7c00,0xfc00,0x7e00,0x7bff,0xfbff,0x3800,0x0001,0x83ff,0x0400,0x3555,0x4100,0x5640,0xd640]
F64=[0.0,-0.0,1.0,-1.0,math.pi,-1234.5678,math.inf,-math.inf,math.nan,1.7976931348623157e308,5e-324,-2.5e-310,2.2250738585072014e-308,0.5,1.5,2.5,-2.5,4294967295.5,4294967296.0,-2147483648.9,-2147483649.0,2147483647.9,1e300,1e-300,123456789.75]
I32=[0,1,2,M,0x80000000,0x7fffffff,0x7ffffffe,0xffff,0x10000,0x12345678,0x89abcdef,0x00ff00ff,0xff00ff00,0x80017fff,0x7fff8000,31,32,63]
def rf32(): return random.choice(F32) if random.random()<.5 else b32(random.choice([1,-1])*random.uniform(1,2)*2.0**random.randint(-30,30))
def rf16(): return random.choice(F16) if random.random()<.5 else random.randrange(65536)
def rf64():
    x=random.choice(F64) if random.random()<.5 else random.choice([1,-1])*random.uniform(1,2)*2.0**random.randint(-400,400)
    return b64(x)
def ri(): return random.choice(I32) if random.random()<.5 else random.randrange(2**32)
def ty(t):
    if t=='f': return [rf32()]
    if t=='h': return [rf16()|(rf16()<<16)]
    if t=='d': return list(rf64())
    if t=='e': return [random.choice([0,1,M,10,-10&M,100,-100&M,1023,-1074&M,3000,-3000&M,0x7fffffff,0x80000000])]
    if t=='E': return [random.choice([0,1,0xffff,5,0xfffb,20,0xffec,0x7fff,0x8000,40])|(random.randrange(65536)<<16)]
    if t=='i': return [ri()]
    if t=='l': return [ri(),ri()]
    if t=='b': return [random.randrange(64)|(random.choice([0,1,5,31,32,33,63,64,127])<<16)]
    if t=='c': return [random.randrange(1024)]
    if t=='n': # normal div
        return [b32(random.choice([1,-1])*random.uniform(1,2)*2.0**random.choice([-126,-120,-60,0,1,60,100,120,126,127]))]
    if t=='N':
        return list(b64(random.choice([1,-1])*random.uniform(1,2)*2.0**random.choice([-1022,-1000,-600,-1,0,1,600,1000,1022,1023])))
    raise KeyError(t)
nan32=lambda b:(b&0x7fffffff)>0x7f800000
C=[]
def case(name,asm,types,ref,cmp='u',wave=64): C.append((name,asm.split('@') if isinstance(asm,str) else asm,types,ref,cmp,wave))
# registers: v1.. inputs; v10,v11 dst preset with v8,v9(old); mask in vcc
O=lambda f:(lambda *a:f(*a))
W=lambda w,lo:(w&0xffff0000)|(lo&0xffff)
def rnd(x): 
    if math.isinf(x) or x!=x: return x
    r=float(round(Fr(x))); return math.copysign(r,x)
def cvt(x,lo,hi): return 0 if x!=x else int(max(lo,min(hi,x))) if not math.isinf(x) else (hi if x>0 else lo)
d2=lambda x:b64(x)
def mul(a,b):
    try: return a*b
    except OverflowError: return math.inf
def fmt32(x): return b32(x)
case('v_cvt_i32_f64','v_cvt_i32_f64 v10, v[1:2]','d',lambda i,o:(cvt(f64(*i[:2]),-2**31,2**31-1)&M,))
case('v_cvt_u32_f64','v_cvt_u32_f64 v10, v[1:2]','d',lambda i,o:(cvt(f64(*i[:2]),0,2**32-1)&M,))
case('v_cvt_u32_f64 neg','v_cvt_u32_f64_e64 v10, -v[1:2]','d',lambda i,o:(cvt(-f64(*i[:2]),0,2**32-1)&M,))
case('v_rndne_f64','v_rndne_f64 v[10:11], v[1:2]','d',lambda i,o:d2(rnd(f64(*i[:2]))),'d')
case('v_sqrt_f64','v_sqrt_f64 v[10:11], v[1:2]','d',lambda i,o:(lambda x:d2(math.nan if x<0 else math.sqrt(x) if not math.isinf(x) else x))(f64(*i[:2])),'d~')
def rsq(x): return math.nan if x!=x or x<0 else math.copysign(math.inf,x) if x==0 else 0.0 if math.isinf(x) else 1/math.sqrt(x)
case('v_rsq_f64','v_rsq_f64 v[10:11], v[1:2]','d',lambda i,o:d2(rsq(f64(*i[:2]))),'d~')
def fre(x): return (0 if x==0 or x!=x or math.isinf(x) else math.frexp(x)[1])
def frm(x): return x if x==0 or x!=x or math.isinf(x) else math.frexp(x)[0]
case('v_frexp_exp_i32_f64','v_frexp_exp_i32_f64 v10, v[1:2]','d',lambda i,o:(fre(f64(*i[:2]))&M,))
case('v_frexp_mant_f64','v_frexp_mant_f64 v[10:11], v[1:2]','d',lambda i,o:d2(frm(f64(*i[:2]))),'d')
case('v_frexp_exp_i16_f16','v_frexp_exp_i16_f16 v10, v1','h',lambda i,o:(W(o[0],fre(f16(i[0]))),))
case('v_frexp_mant_f16','v_frexp_mant_f16 v10, v1','h',lambda i,o:(W(o[0],b16(frm(f16(i[0])))),),'h')
cl=lambda x,lo:0.0 if False else max(lo,min(1.0,x)) if x==x else 0.0
rh=lambda x:int(math.floor(x+.5)) if x>=0 else -int(math.floor(-x+.5))
case('v_cvt_norm_i16_f16','v_cvt_norm_i16_f16 v10, v1','h',lambda i,o:(W(o[0],rh(cl(f16(i[0]),-1.0)*32767)),),'n')
case('v_cvt_norm_u16_f16','v_cvt_norm_u16_f16 v10, v1','h',lambda i,o:(W(o[0],rh(cl(f16(i[0]),0.0)*65535)),),'n')
case('v_cvt_pknorm_i16_f16','v_cvt_pknorm_i16_f16 v10, v1, v2 op_sel:[1,0,0]','hh',lambda i,o:((rh(cl(f16(i[0]>>16),-1.0)*32767)&0xffff)|(rh(cl(f16(i[1]),-1.0)*32767)&0xffff)<<16,),'n')
case('v_cvt_pknorm_u16_f16','v_cvt_pknorm_u16_f16 v10, -v1, |v2|','hh',lambda i,o:((rh(cl(-f16(i[0]),0.0)*65535)&0xffff)|(rh(cl(abs(f16(i[1])),0.0)*65535)&0xffff)<<16,),'n')
sat8=lambda x:max(0,min(255,x))
case('v_sat_pk_u8_i16','v_sat_pk_u8_i16 v10, v1','i',lambda i,o:(W(o[0],sat8(s16(i[0]))|sat8(s16(i[0]>>16))<<8),))
case('v_swap_b32','v_swap_b32 v10, v1@v_mov_b32 v11, v1','i',lambda i,o:(i[0],o[0]))
def leg(a,b): 
    if a==0 or b==0: return 0.0
    return mul(a,b)
def F(x): return f32(b32(x))
def add(a,b): return a+b
case('v_mul_legacy_f32','v_mul_legacy_f32 v10, v1, v2','ff',lambda i,o:(b32(leg(f32(i[0]),f32(i[1]))),),'f')
case('v_mac_legacy_f32','v_mac_legacy_f32 v10, v1, v2','ff',lambda i,o:(b32(add(F(leg(f32(i[0]),f32(i[1]))),f32(o[0]))),),'f')
case('v_mac_legacy_f32_e64','v_mac_legacy_f32_e64 v10, -v1, |v2| mul:2','ff',lambda i,o:(b32(2*F(add(F(leg(-f32(i[0]),abs(f32(i[1])))),f32(o[0])))),),'f')
case('v_mad_legacy_f32','v_mad_legacy_f32 v10, v1, -v2, v3','fff',lambda i,o:(b32(add(F(leg(f32(i[0]),-f32(i[1]))),f32(i[2]))),),'f')
def mullit(a,b,c):
    lo=f32(0xff7fffff)
    if b!=b or b<=lo or c!=c or c<=0: return lo
    return leg(a,b)
case('v_mullit_f32','v_mullit_f32 v10, v1, v2, v3','fff',lambda i,o:(b32(mullit(*map(f32,i[:3]))),),'f')
def ldexp(x,e):
    if x!=x or x==0 or math.isinf(x): return x
    try: return math.ldexp(x,e)
    except OverflowError: return math.copysign(math.inf,x)
case('v_ldexp_f16','v_ldexp_f16 v10, v1, v2','hE',lambda i,o:(W(o[0],b16(ldexp(f16(i[0]),s16(i[1])))),),'h')
case('v_ldexp_f16_e64','v_ldexp_f16_e64 v10, -v1, v2 clamp','hE',lambda i,o:(W(o[0],b16(cl(ldexp(-f16(i[0]),s16(i[1])),0.0))),),'h')
case('v_ldexp_f64','v_ldexp_f64 v[10:11], v[1:2], v3','de',lambda i,o:d2(ldexp(f64(*i[:2]),s32(i[2]))),'d1')
case('v_ldexp_f64 mods','v_ldexp_f64 v[10:11], -|v[1:2]|, v3 mul:4','de',lambda i,o:d2(mul(4,ldexp(-abs(f64(*i[:2])),s32(i[2])))),'d1')
case('v_add_f64 clamp','v_add_f64 v[10:11], v[1:2], v[3:4] clamp','dd',lambda i,o:d2(cl(f64(*i[:2])+f64(*i[2:4]),0.0)),'d')
case('v_mul_f64 omod','v_mul_f64 v[10:11], v[1:2], v[3:4] div:2','dd',lambda i,o:d2(mul(f64(*i[:2]),f64(*i[2:4]))*.5),'d1')
# class
def cls(sign,exp,mant,emax,q):
    if exp==emax: return (2 if (mant&q) else 1) if mant else (4 if sign else 512)
    if exp==0: return ((16 if sign else 128) if mant else (32 if sign else 64))
    return 8 if sign else 256
def cls64(i): x=u64(*i[:2]); return cls(x>>63,(x>>52)&2047,x&(2**52-1),2047,1<<51)
BB=lambda b:(None,None,int(bool(b)))
case('v_cmp_class_f64','v_cmp_class_f64_e64 vcc, v[1:2], v3','dc',lambda i,o:BB(cls64(i)&i[2]))
case('v_cmpx_class_f64','v_cmpx_class_f64_e32 v[1:2], v3@s_mov_b64 vcc, exec@s_mov_b64 exec, s[30:31]','dc',lambda i,o:BB(cls64(i)&i[2]))
case('v_cmp_class_f64 snan',['v_mov_b32 v1, 1','v_mov_b32 v2, 0x7ff00000','v_cmp_class_f64_e64 vcc, v[1:2], v3'],'xxc'.replace('x','i'),lambda i,o:BB(i[2]&1))
fc={'f':lambda a,b:False,'lt':lambda a,b:a<b,'eq':lambda a,b:a==b,'le':lambda a,b:a<=b,'gt':lambda a,b:a>b,'lg':lambda a,b:a<b or a>b,'ge':lambda a,b:a>=b,'o':lambda a,b:a==a and b==b,'u':lambda a,b:a!=a or b!=b,'nge':lambda a,b:not a>=b,'nlg':lambda a,b:not(a<b or a>b),'ngt':lambda a,b:not a>b,'nle':lambda a,b:not a<=b,'neq':lambda a,b:not a==b,'nlt':lambda a,b:not a<b,'tru':lambda a,b:True}
for n,fn in fc.items():
    case('v_cmp_%s_f16'%n,'v_cmp_%s_f16 vcc, v1, v2'%n,'hh',lambda i,o,fn=fn:BB(fn(f16(i[0]),f16(i[1]))))
    case('v_cmp_%s_f16 opsel'%n,'v_cmp_%s_f16_e64 vcc, -v1, |v2|'%n+'#0x1000','hh',lambda i,o,fn=fn:BB(fn(-f16(i[0]),abs(f16(i[1]>>16)))))
    case('v_cmpx_%s_f16'%n,'v_cmpx_%s_f16_e32 v1, v2@s_mov_b64 vcc, exec@s_mov_b64 exec, s[30:31]'%n,'hh',lambda i,o,fn=fn:BB(fn(f16(i[0]),f16(i[1]))))
    case('v_cmpx_%s_f32'%n,'v_cmpx_%s_f32_e32 v1, v2@s_mov_b64 vcc, exec@s_mov_b64 exec, s[30:31]'%n,'ff',lambda i,o,fn=fn:BB(fn(f32(i[0]),f32(i[1]))))
ic={'lt':lambda a,b:a<b,'eq':lambda a,b:a==b,'le':lambda a,b:a<=b,'gt':lambda a,b:a>b,'ne':lambda a,b:a!=b,'ge':lambda a,b:a>=b,'f':lambda a,b:False,'t':lambda a,b:True}
for n,fn in ic.items():
    if n not in 'ft':
        case('v_cmpx_%s_u16'%n,'v_cmpx_%s_u16_e32 v1, v2@s_mov_b64 vcc, exec@s_mov_b64 exec, s[30:31]'%n,'ii',lambda i,o,fn=fn:BB(fn(i[0]&0xffff,i[1]&0xffff)))
        case('v_cmp_%s_i16 opsel'%n,'v_cmp_%s_i16_e64 vcc, v1, v2'%n+'#0x0800','ii',lambda i,o,fn=fn:BB(fn(s16(i[0]>>16),s16(i[1]))))
    case('v_cmpx_%s_i32'%n,'v_cmpx_%s_i32_e32 v1, v2@s_mov_b64 vcc, exec@s_mov_b64 exec, s[30:31]'%n,'ii',lambda i,o,fn=fn:BB(fn(s32(i[0]),s32(i[1]))))
    case('v_cmpx_%s_u32'%n,'v_cmpx_%s_u32_e32 v1, v2@s_mov_b64 vcc, exec@s_mov_b64 exec, s[30:31]'%n,'ii',lambda i,o,fn=fn:BB(fn(i[0],i[1])))
# F16 vop3
fmax=lambda a,b:b if a!=a else a if b!=b else max(a,b); fmin=lambda a,b:b if a!=a else a if b!=b else min(a,b)
for n,fn in {'add':lambda a,b:a+b,'sub':lambda a,b:a-b,'subrev':lambda a,b:b-a,'mul':lambda a,b:a*b,'max':fmax,'min':fmin}.items():
    def z(fn): return lambda a,b:(lambda x:x)(fn(a,b))
    case('v_%s_f16_e64'%n,'v_%s_f16_e64 v10, -v1, |v2|'%n,'hh',lambda i,o,fn=fn:(W(o[0],b16(fn(-f16(i[0]),abs(f16(i[1]))))),),'h')
    case('v_%s_f16 opsel'%n,'v_%s_f16_e64 v10, v1, v2'%n+'#0x4800','hh',lambda i,o,fn=fn:(o[0]&0xffff|b16(fn(f16(i[0]>>16),f16(i[1])))<<16,),'H')
    case('v_%s_f16 clamp'%n,'v_%s_f16_e64 v10, v1, v2 clamp mul:2'%n,'hh',lambda i,o,fn=fn:(W(o[0],b16(cl(2*F(fn(f16(i[0]),f16(i[1]))),0.0))),),'h')
case('v_fmac_f16_e64','v_fmac_f16_e64 v10, -v1, v2','hh',lambda i,o:(W(o[0],b16(-f16(i[0])*f16(i[1])+f16(o[0]))),),'h1')
for n,fn in {'floor':lambda x:x if math.isinf(x) or x!=x else math.copysign(math.floor(x),x),'ceil':lambda x:x if math.isinf(x) or x!=x else math.copysign(math.ceil(x),x),'rndne':rnd,'trunc':lambda x:x if math.isinf(x) or x!=x else math.copysign(math.trunc(x),x)}.items():
    case('v_%s_f16 opsel'%n,'v_%s_f16_e64 v10, -v1'%n+'#0x4800','h',lambda i,o,fn=fn:(o[0]&0xffff|b16(fn(-f16(i[0]>>16)))<<16,),'H')
case('v_cvt_f32_f16 opsel','v_cvt_f32_f16_e64 v10, v1#0x0800','h',lambda i,o:(b32(f16(i[0]>>16)),),'f')
case('v_cvt_f16_f32 opsel','v_cvt_f16_f32_e64 v10, v1#0x4000','f',lambda i,o:(o[0]&0xffff|b16(f32(i[0]))<<16,),'H1')
case('v_cvt_u16_f16 opsel','v_cvt_u16_f16_e64 v10, v1#0x4800','h',lambda i,o:(o[0]&0xffff|cvt(f16(i[0]>>16),0,65535)<<16,))
case('v_cvt_f16_i16 opsel','v_cvt_f16_i16_e64 v10, v1#0x4800','i',lambda i,o:(o[0]&0xffff|b16(float(s16(i[0]>>16)))<<16,),'H1')
# integer
a8=lambda x,k:(x>>(8*k))&255
case('v_lerp_u8','v_lerp_u8 v10, v1, v2, v3','iii',lambda i,o:(sum(((a8(i[0],k)+a8(i[1],k)+(a8(i[2],k)&1))>>1)<<(8*k) for k in range(4)),))
sad=lambda a,b:sum(abs(a8(a,k)-a8(b,k)) for k in range(4))
case('v_sad_u8','v_sad_u8 v10, v1, v2, v3','iii',lambda i,o:((sad(i[0],i[1])+i[2])&M,))
case('v_sad_hi_u8','v_sad_hi_u8 v10, v1, v2, v3','iii',lambda i,o:(((sad(i[0],i[1])<<16)+i[2])&M,))
case('v_sad_u16','v_sad_u16 v10, v1, v2, v3','iii',lambda i,o:((abs((i[0]&0xffff)-(i[1]&0xffff))+abs((i[0]>>16)-(i[1]>>16))+i[2])&M,))
case('v_mad_i64_i32','v_mad_i64_i32 v[10:11], vcc, v1, v2, v[3:4]','iil',lambda i,o:(lambda p:sp64(p)+(((p>>64)&1),))((s32(i[0])*s32(i[1])+s64(u64(*i[2:4])))))
case('v_mad_u64_u32','v_mad_u64_u32 v[10:11], vcc, v1, v2, v[3:4]','iil',lambda i,o:(lambda p:sp64(p)+(((p>>64)&1),))(i[0]*i[1]+u64(*i[2:4])))
case('v_mad_u32_u16','v_mad_u32_u16 v10, v1, v2, v3 op_sel:[1,0,0,0]','iii',lambda i,o:(((i[0]>>16)*(i[1]&0xffff)+i[2])&M,))
case('v_mad_i32_i16','v_mad_i32_i16 v10, v1, v2, v3 op_sel:[0,1,0,0]','iii',lambda i,o:((s16(i[0])*s16(i[1]>>16)+s32(i[2]))&M,))
cs=lambda x:max(-2**31,min(2**31-1,x))&M; cu=lambda x:max(0,min(M,x))
case('v_mad_u32_u16 clamp','v_mad_u32_u16 v10, v1, v2, v3 clamp','iii',lambda i,o:(cu((i[0]&0xffff)*(i[1]&0xffff)+i[2]),))
case('v_mad_i32_i16 clamp','v_mad_i32_i16 v10, v1, v2, v3 clamp','iii',lambda i,o:(cs(s16(i[0])*s16(i[1])+s32(i[2])),))
s24=lambda x:((x&0xffffff)^0x800000)-0x800000
case('v_mad_u32_u24 clamp','v_mad_u32_u24 v10, v1, v2, v3 clamp','iii',lambda i,o:(cu((i[0]&0xffffff)*(i[1]&0xffffff)+i[2]),))
case('v_mad_i32_i24 clamp','v_mad_i32_i24 v10, v1, v2, v3 clamp','iii',lambda i,o:(cs(s24(i[0])*s24(i[1])+s32(i[2])),))
for c in('',' clamp'):
    k=bool(c)
    case('v_add_nc_i32'+c,'v_add_nc_i32 v10, v1, v2'+c,'ii',lambda i,o,k=k:(cs(s32(i[0])+s32(i[1])) if k else (i[0]+i[1])&M,))
    case('v_sub_nc_i32'+c,'v_sub_nc_i32 v10, v1, v2'+c,'ii',lambda i,o,k=k:(cs(s32(i[0])-s32(i[1])) if k else (i[0]-i[1])&M,))
    case('v_add_nc_u32'+c,'v_add_nc_u32_e64 v10, v1, v2'+c,'ii',lambda i,o,k=k:(cu(i[0]+i[1]) if k else (i[0]+i[1])&M,))
    case('v_sub_nc_u32'+c,'v_sub_nc_u32_e64 v10, v1, v2'+c,'ii',lambda i,o,k=k:(cu(i[0]-i[1]) if k else (i[0]-i[1])&M,))
    case('v_subrev_nc_u32'+c,'v_subrev_nc_u32_e64 v10, v1, v2'+c,'ii',lambda i,o,k=k:(cu(i[1]-i[0]) if k else (i[1]-i[0])&M,))
    c16=lambda x:max(-32768,min(32767,x))&0xffff; cu16=lambda x:max(0,min(65535,x))
    L=lambda x,h:(x>>(16*h))&0xffff
    for n,sg,op in(('add_nc_u16',0,1),('sub_nc_u16',0,-1),('add_nc_i16',1,1),('sub_nc_i16',1,-1)):
        g=(s16 if sg else lambda x:x&0xffff); cc=(c16 if sg else cu16)
        case('v_'+n+c,'v_%s v10, v1, v2 op_sel:[1,0,1]%s'%(n,c),'ii',lambda i,o,k=k,g=g,cc=cc,op=op:(o[0]&0xffff|((cc(g(i[0]>>16)+op*g(i[1])) if k else (i[0]>>16)+op*i[1])&0xffff)<<16,))
        case('v_pk_'+n.replace('nc_','')+c,'v_pk_%s v10, v1, v2 op_sel:[0,1] op_sel_hi:[1,0]%s'%(n.replace('nc_',''),c),'ii',lambda i,o,k=k,g=g,cc=cc,op=op:(((cc(g(L(i[0],0))+op*g(L(i[1],1))) if k else L(i[0],0)+op*L(i[1],1))&0xffff)|((cc(g(L(i[0],1))+op*g(L(i[1],0))) if k else L(i[0],1)+op*L(i[1],0))&0xffff)<<16,))
    for n,g,cc in(('u16',lambda x:x&0xffff,cu16),('i16',s16,c16)):
        case('v_pk_mad_'+n+c,'v_pk_mad_%s v10, v1, v2, v3%s'%(n,c),'iii',lambda i,o,k=k,g=g,cc=cc:(sum(((cc if k else lambda x:x)(g(i[0]>>s)*g(i[1]>>s)+g(i[2]>>s))&0xffff)<<s for s in(0,16)),))
def dot(a,b,n,g): return sum(g(a>>(n*k))*g(b>>(n*k)) for k in range(32//n))
for n,b,g in(('dot2_i32_i16',16,s16),('dot2_u32_u16',16,lambda x:x&0xffff),('dot4_i32_i8',8,s8),('dot4_u32_u8',8,lambda x:x&255),('dot8_i32_i4',4,s4),('dot8_u32_u4',4,lambda x:x&15)):
    case('v_'+n,'v_%s v10, v1, v2, v3'%n,'iii',lambda i,o,b=b,g=g:((dot(i[0],i[1],b,g)+i[2])&M,))
case('v_dot4c_i32_i8','v_dot4c_i32_i8 v10, v1, v2','ii',lambda i,o:((dot(i[0],i[1],8,s8)+o[0])&M,))
# div
def quiet(b): return b|0x400000
def fix32(q,d,n):
    sg=(d^n)&0x80000000
    if nan32(n): return quiet(n)
    if nan32(d): return quiet(d)
    dz=(d&0x7fffffff)==0; nz=(n&0x7fffffff)==0; di=(d&0x7fffffff)==0x7f800000; ni=(n&0x7fffffff)==0x7f800000
    if (dz and nz) or(di and ni): return 0xffc00000
    if dz or ni: return sg|0x7f800000
    if di or nz: return sg
    if ((n>>23)&255)-((d>>23)&255)<-150: return sg
    if nan32(q): return sg|0x7f800000
    return sg|(q&0x7fffffff)
case('v_div_fixup_f32','v_div_fixup_f32 v10, v1, v2, v3','fff',lambda i,o:(fix32(*i[:3]),),'f')
def fixg(q,d,n,lim=None):
    if n!=n or d!=d: return math.nan
    sg=math.copysign(1,d)*math.copysign(1,n)
    if (d==0 and n==0) or(math.isinf(d) and math.isinf(n)): return math.nan
    if d==0 or math.isinf(n): return sg*math.inf
    if math.isinf(d) or n==0: return sg*0.0
    if lim is not None and max(-1022,math.frexp(n)[1]-1)-(max(-1022,math.frexp(d)[1]-1))<lim: return sg*0.0
    if q!=q: return sg*math.inf
    return math.copysign(abs(q),sg)
case('v_div_fixup_f16','v_div_fixup_f16 v10, v1, v2, v3','hhh',lambda i,o:(W(o[0],b16(fixg(*map(f16,i[:3])))),),'h')
case('v_div_fixup_f64','v_div_fixup_f64 v[10:11], v[1:2], v[3:4], v[5:6]','ddd',lambda i,o:d2(fixg(f64(*i[:2]),f64(*i[2:4]),f64(*i[4:6]),-1075)),'d')
# full division sequence as LLVM emits it
seq32='''v_div_scale_f32 v12, s20, v2, v2, v1
v_div_scale_f32 v13, vcc, v1, v2, v1
v_rcp_f32 v14, v12
v_fma_f32 v15, -v12, v14, 1.0
v_fmac_f32 v14, v15, v14
v_mul_f32 v15, v13, v14
v_fma_f32 v16, -v12, v15, v13
v_fmac_f32 v15, v16, v14
v_fma_f32 v12, -v12, v15, v13
v_div_fmas_f32 v12, v12, v14, v15
v_div_fixup_f32 v10, v12, v2, v1'''.replace('s20','s[20:21]').split('\n')
def dv(a,b):
    if a!=a or b!=b: return math.nan
    if b==0: return math.nan if a==0 else math.copysign(math.inf,a)*math.copysign(1,b)
    if math.isinf(a): return math.nan if math.isinf(b) else math.copysign(math.inf,a)*math.copysign(1,b)
    if math.isinf(b): return math.copysign(0.0,a)*math.copysign(1,b)
    try: return a/b
    except OverflowError: return math.copysign(math.inf,a)*math.copysign(1,b)
case('fdiv32',seq32,'nn',lambda i,o:(b32(dv(f32(i[0]),f32(i[1]))),),'f1')
case('fdiv32 b',seq32,'ff',lambda i,o:(b32(dv(f32(i[0]),f32(i[1]))),),'f1')
seq64='''v_div_scale_f64 v[12:13], s[20:21], v[3:4], v[3:4], v[1:2]
v_rcp_f64 v[14:15], v[12:13]
v_fma_f64 v[16:17], -v[12:13], v[14:15], 1.0
v_fma_f64 v[14:15], v[14:15], v[16:17], v[14:15]
v_fma_f64 v[16:17], -v[12:13], v[14:15], 1.0
v_fma_f64 v[14:15], v[14:15], v[16:17], v[14:15]
v_div_scale_f64 v[16:17], vcc, v[1:2], v[3:4], v[1:2]
v_mul_f64 v[18:19], v[16:17], v[14:15]
v_fma_f64 v[12:13], -v[12:13], v[18:19], v[16:17]
v_div_fmas_f64 v[12:13], v[12:13], v[14:15], v[18:19]
v_div_fixup_f64 v[10:11], v[12:13], v[3:4], v[1:2]'''.split('\n')
case('fdiv64',seq64,'NN',lambda i,o:d2(dv(f64(*i[:2]),f64(*i[2:4]))),'d1')
case('fdiv64 b',seq64,'dd',lambda i,o:d2(dv(f64(*i[:2]),f64(*i[2:4]))),'d1')
# sdwa
sel=lambda x,s:{0:x&255,1:(x>>8)&255,2:(x>>16)&255,3:x>>24,4:x&0xffff,5:x>>16,6:x}[s]
SN=['BYTE_0','BYTE_1','BYTE_2','BYTE_3','WORD_0','WORD_1','DWORD']
def ins(old,v,s,mode):
    if s==6: return v&M
    off,wd=((8*s,8) if s<4 else (16*(s-4),16)); m=((1<<wd)-1)
    if mode=='UNUSED_PRESERVE': return (old&~(m<<off)&M)|((v&m)<<off)
    if mode=='UNUSED_PAD': return (v&m)<<off
    v&=m; v=v-(1<<wd) if v>>(wd-1) else v
    return (v<<off)&M
def sext(x,s): 
    if s<4: return s8(sel(x,s))&M
    if s<6: return s16(sel(x,s))&M
    return x
for t in range(40):
    a,b,d=random.randrange(7),random.randrange(7),random.randrange(7); u=random.choice(['UNUSED_PRESERVE','UNUSED_PAD','UNUSED_SEXT']); sx=random.random()<.4
    op,fn=random.choice([('v_lshrrev_b32',lambda x,y:y>>(x&31)),('v_ashrrev_i32',lambda x,y:(s32(y)>>(x&31))&M),('v_add_nc_u32',lambda x,y:(x+y)&M),('v_and_b32',lambda x,y:x&y),('v_max_i32',lambda x,y:max(s32(x),s32(y))&M),('v_lshlrev_b32',lambda x,y:(y<<(x&31))&M)])
    A='sext(v1)' if sx else 'v1'
    case('%s sdwa %d%d%d%s%d'%(op,a,b,d,u[7:],sx),'%s_sdwa v10, %s, v2 dst_sel:%s dst_unused:%s src0_sel:%s src1_sel:%s'%(op,A,SN[d],u,SN[a],SN[b]),'ii',lambda i,o,fn=fn,a=a,b=b,d=d,u=u,sx=sx:(ins(o[0],fn(sext(i[0],a) if sx else sel(i[0],a),sel(i[1],b)),d,u),))
for t in range(16):
    a,d=random.randrange(7),random.randrange(7); u=random.choice(['UNUSED_PRESERVE','UNUSED_PAD','UNUSED_SEXT'])
    op,fn=random.choice([('v_cvt_f32_ubyte1',lambda x:b32(float((x>>8)&255))),('v_ffbh_i32',lambda x:(lambda y:M if y==0 else 32-y.bit_length())(x^(M if x>>31 else 0))),('v_bfrev_b32',lambda x:int('{:032b}'.format(x)[::-1],2)),('v_cvt_f32_u32',lambda x:b32(float(x)))])
    case('%s sdwa %d%d%s'%(op,a,d,u[7:]),'%s_sdwa v10, v1 dst_sel:%s dst_unused:%s src0_sel:%s'%(op,SN[d],u,SN[a]),'i',lambda i,o,fn=fn,a=a,d=d,u=u:(ins(o[0],fn(sel(i[0],a)),d,u),))
# scalar: inputs moved to s1.. (s[2:3] = in0,in1; s[4:5] = in2,in3); out s[10:11] preset old; scc -> v12
def sc(name,asm,types,ref,wave=64):
    pre=['v_readfirstlane_b32 s%d, v%d'%(4+k,1+k) for k in range(6)]+['v_readfirstlane_b32 s10, v8','v_readfirstlane_b32 s11, v9']
    post=['s_cselect_b32 s12, 1, 0','v_mov_b32 v10, s10','v_mov_b32 v11, s11','v_cmp_ne_u32 vcc, 0, s12']
    C.append((name,pre+asm.split('@')+post,types,ref,'u',wave))
sc('s_cmov_b32 1','s_cmp_eq_u32 0,0@s_cmov_b32 s10, s4','i',lambda i,o:(i[0],o[1],1))
sc('s_cmov_b32 0','s_cmp_eq_u32 0,1@s_cmov_b32 s10, s4','i',lambda i,o:(o[0],o[1],0))
sc('s_cmovk_i32 1','s_cmp_eq_u32 0,0@s_cmovk_i32 s10, 0x8001','i',lambda i,o:(0xffff8001,o[1],1))
sc('s_cmovk_i32 0','s_cmp_eq_u32 0,1@s_cmovk_i32 s10, 0x8001','i',lambda i,o:(o[0],o[1],0))
X=2**64-1
def bfe64(i,sg):
    off=i[2]&63; w=(i[2]>>16)&127
    if w==0: v=0
    else:
        x=u64(*i[:2]); x=s64(x) if sg else x
        v=x>>off
        if w<64:
            v&=(1<<w)-1
            if sg and off+w<=64 and v>>(w-1): v-=1<<w
            elif sg and off+w>64: v=s64(u64(*i[:2]))>>off
    v&=2**64-1
    return sp64(v)+(int(v!=0),)
sc('s_bfe_i64','s_bfe_i64 s[10:11], s[4:5], s6','lb',lambda i,o:bfe64(i,1))
sc('s_bfe_u64','s_bfe_u64 s[10:11], s[4:5], s6','lb',lambda i,o:bfe64(i,0))
SV={'and':lambda s,e:s&e,'or':lambda s,e:s|e,'xor':lambda s,e:s^e,'andn2':lambda s,e:s&~e,'orn2':lambda s,e:s|~e,'nand':lambda s,e:~(s&e),'nor':lambda s,e:~(s|e),'xnor':lambda s,e:~(s^e),'andn1':lambda s,e:~s&e,'orn1':lambda s,e:~s|e}
for n,fn in SV.items():
    for wd in(64,32):
        if wd==64:
            a='s_mov_b64 exec, s[6:7]@s_%s_saveexec_b64 s[10:11], s[4:5]@s_cselect_b32 s13,1,0@s_mov_b64 s[14:15], exec@s_mov_b64 exec, s[30:31]@s_mov_b32 s16, s14'%n
            sc('s_%s_saveexec_b64 D'%n,a+'@s_cmp_lg_u32 s13, 0','ll',lambda i,o,fn=fn:sp64(u64(*i[2:4]))+(int(fn(u64(*i[:2]),u64(*i[2:4]))&X!=0),))
            sc('s_%s_saveexec_b64 E'%n,a+'@s_mov_b64 s[10:11], s[14:15]@s_cmp_lg_u32 s13, 0','ll',lambda i,o,fn=fn:sp64(fn(u64(*i[:2]),u64(*i[2:4]))&X)+(int(fn(u64(*i[:2]),u64(*i[2:4]))&X!=0),))
        else:
            a='s_mov_b32 exec_lo, s6@s_%s_saveexec_b32 s10, s4@s_cselect_b32 s13,1,0@s_mov_b32 s14, exec_lo@s_mov_b32 exec_lo, s30@s_mov_b32 s11, s14@s_cmp_lg_u32 s13, 0'%n
            sc('s_%s_saveexec_b32'%n,a,'ll',lambda i,o,fn=fn:(i[2],fn(i[0],i[2])&M,int(fn(i[0],i[2])&M!=0)),32)
for n in('andn1','andn2'):
    fn=SV[n]
    a='s_mov_b64 exec, s[6:7]@s_%s_wrexec_b64 s[10:11], s[4:5]@s_cselect_b32 s13,1,0@s_mov_b64 s[14:15], exec@s_mov_b64 exec, s[30:31]@s_xor_b64 s[14:15], s[14:15], s[10:11]@s_or_b32 s14, s14, s15@s_add_u32 s10, s10, s14@s_cmp_lg_u32 s13, 0'%n
    sc('s_%s_wrexec_b64'%n,a,'ll',lambda i,o,fn=fn:sp64(fn(u64(*i[:2]),u64(*i[2:4]))&X)+(int(fn(u64(*i[:2]),u64(*i[2:4]))&X!=0),))
    a='s_mov_b32 exec_lo, s6@s_%s_wrexec_b32 s10, s4@s_cselect_b32 s13,1,0@s_mov_b32 s11, exec_lo@s_mov_b32 exec_lo, s30@s_cmp_lg_u32 s13, 0'%n
    sc('s_%s_wrexec_b32'%n,a,'ll',lambda i,o,fn=fn:(fn(i[0],i[2])&M,fn(i[0],i[2])&M,int(fn(i[0],i[2])&M!=0)),32)
sc('sopp nops','s_mov_b32 s10, s4@s_round_mode 0@s_denorm_mode 0@s_wait_idle@s_icache_inv@s_incperflevel 1@s_decperflevel 1@s_ttracedata_imm 1@s_wakeup@s_cmp_eq_u32 0, 0','i',lambda i,o:(i[0],o[1],1))

# ---- instructions the engine already had
def I2(n,fn,e=''): case(n+e,'%s%s v10, v1, v2'%(n,e),'ii',lambda i,o:(fn(i[0],i[1])&M,))
def I3(n,fn): case(n,'%s v10, v1, v2, v3'%n,'iii',lambda i,o:(fn(i[0],i[1],i[2])&M,))
def I1(n,fn): case(n,'%s v10, v1'%n,'i',lambda i,o:(fn(i[0])&M,))
u24=lambda x:x&0xffffff
I2('v_mul_i32_i24',lambda a,b:s24(a)*s24(b)); I2('v_mul_u32_u24',lambda a,b:u24(a)*u24(b)); I2('v_mul_hi_i32_i24',lambda a,b:(s24(a)*s24(b))>>32); I2('v_mul_hi_u32_u24',lambda a,b:(u24(a)*u24(b))>>32)
for n,fn in {'v_min_i32':lambda a,b:min(s32(a),s32(b)),'v_max_i32':lambda a,b:max(s32(a),s32(b)),'v_min_u32':min,'v_max_u32':max,'v_lshrrev_b32':lambda a,b:b>>(a&31),'v_ashrrev_i32':lambda a,b:s32(b)>>(a&31),'v_lshlrev_b32':lambda a,b:b<<(a&31),'v_and_b32':lambda a,b:a&b,'v_or_b32':lambda a,b:a|b,'v_xor_b32':lambda a,b:a^b,'v_xnor_b32':lambda a,b:~(a^b),'v_mul_lo_u32':lambda a,b:a*b,'v_mul_hi_u32':lambda a,b:(a*b)>>32,'v_mul_hi_i32':lambda a,b:(s32(a)*s32(b))>>32,'v_bfm_b32':lambda a,b:((1<<(a&31))-1)<<(b&31),'v_bcnt_u32_b32':lambda a,b:bin(a).count('1')+b,'v_cvt_pk_u16_u32':lambda a,b:min(a,65535)|min(b,65535)<<16,'v_cvt_pk_i16_i32':lambda a,b:(max(-32768,min(32767,s32(a)))&0xffff)|(max(-32768,min(32767,s32(b)))&0xffff)<<16}.items(): I2(n,fn)
bfx=lambda s,o,w,sg:0 if (w&31)==0 else (lambda v,ww:(v-(1<<ww) if sg and v>>(ww-1) else v))((s>>(o&31))&((1<<min(w&31,32-(o&31)))-1),min(w&31,32-(o&31)))
def perm(hi,lo,sel):
    q=(hi<<32)|lo; r=0
    for k in range(4):
        x=(sel>>(8*k))&255
        if x<8: v=(q>>(8*x))&255
        elif x<12: v=255 if (q>>(16*(x-8)+15))&1 else 0
        else: v=0 if x==12 else 255
        r|=v<<(8*k)
    return r
for n,fn in {'v_mad_i32_i24':lambda a,b,c:s24(a)*s24(b)+c,'v_mad_u32_u24':lambda a,b,c:u24(a)*u24(b)+c,'v_bfe_u32':lambda a,b,c:bfx(a,b,c,0),'v_bfe_i32':lambda a,b,c:bfx(a,b,c,1),'v_bfi_b32':lambda a,b,c:(a&b)|(~a&c),'v_alignbit_b32':lambda a,b,c:((a<<32|b)>>(c&31)),'v_alignbyte_b32':lambda a,b,c:((a<<32|b)>>(8*(c&3))),'v_min3_i32':lambda a,b,c:min(s32(a),s32(b),s32(c)),'v_max3_i32':lambda a,b,c:max(s32(a),s32(b),s32(c)),'v_med3_i32':lambda a,b,c:sorted((s32(a),s32(b),s32(c)))[1],'v_min3_u32':min,'v_max3_u32':max,'v_med3_u32':lambda a,b,c:sorted((a,b,c))[1],'v_sad_u32':lambda a,b,c:abs(a-b)+c,'v_msad_u8':lambda a,b,c:sum(abs(a8(a,k)-a8(b,k)) if a8(b,k) else 0 for k in range(4))+c,'v_xor3_b32':lambda a,b,c:a^b^c,'v_xad_u32':lambda a,b,c:(a^b)+c,'v_lshl_add_u32':lambda a,b,c:((a<<(b&31))&M)+c,'v_add_lshl_u32':lambda a,b,c:((a+b)&M)<<(c&31),'v_add3_u32':lambda a,b,c:a+b+c,'v_lshl_or_b32':lambda a,b,c:(a<<(b&31))|c,'v_and_or_b32':lambda a,b,c:(a&b)|c,'v_or3_b32':lambda a,b,c:a|b|c}.items(): I3(n,fn)
case('v_perm_b32','v_and_b32 v3, 0x0f0f0f0f, v3@v_perm_b32 v10, v1, v2, v3','iii',lambda i,o:(perm(i[0],i[1],i[2]&0x0f0f0f0f),))
for n,fn in {'v_not_b32':lambda a:~a,'v_bfrev_b32':lambda x:int('{:032b}'.format(x)[::-1],2),'v_ffbh_u32':lambda a:M if a==0 else 32-a.bit_length(),'v_ffbl_b32':lambda a:M if a==0 else (a&-a).bit_length()-1,'v_ffbh_i32':lambda x:(lambda y:M if y==0 else 32-y.bit_length())(x^(M if x>>31 else 0)),'v_cvt_f32_i32':lambda a:b32(float(s32(a))),'v_cvt_f32_u32':lambda a:b32(float(a)),'v_cvt_f32_ubyte0':lambda a:b32(float(a&255)),'v_cvt_f32_ubyte1':lambda a:b32(float(a>>8&255)),'v_cvt_f32_ubyte2':lambda a:b32(float(a>>16&255)),'v_cvt_f32_ubyte3':lambda a:b32(float(a>>24)),'v_cvt_off_f32_i4':lambda a:b32(s4(a)/16.0)}.items(): I1(n,fn)
for n,fn in {'v_lshlrev_b64':lambda a,b:(b<<(a&63)),'v_lshrrev_b64':lambda a,b:b>>(a&63),'v_ashrrev_i64':lambda a,b:s64(b)>>(a&63)}.items(): case(n,n+' v[10:11], v3, v[1:2]','iii',lambda i,o,fn=fn:sp64(fn(i[2],u64(*i[:2]))))
for n,fn in {'v_mul_lo_u16':lambda a,b:a*b,'v_max_u16':max,'v_min_u16':min,'v_max_i16':lambda a,b:max(s16(a),s16(b)),'v_min_i16':lambda a,b:min(s16(a),s16(b)),'v_lshlrev_b16':lambda a,b:b<<(a&15),'v_lshrrev_b16':lambda a,b:b>>(a&15),'v_ashrrev_i16':lambda a,b:s16(b)>>(a&15)}.items():
    case(n,n+'_e64 v10, v1, v2#0x5000' if 0 else n+' v10, v1, v2#0x5000','ii',lambda i,o,fn=fn:(o[0]&0xffff|(fn(i[0]&0xffff,i[1]>>16)&0xffff)<<16,))
    p='v_pk_'+n[2:]
    case(p,p+' v10, v1, v2 op_sel:[1,0] op_sel_hi:[0,1]','ii',lambda i,o,fn=fn:((fn(i[0]>>16,i[1]&0xffff)&0xffff)|(fn(i[0]&0xffff,i[1]>>16)&0xffff)<<16,))
for n,fn in {'min3_i16':lambda a,b,c:min(s16(a),s16(b),s16(c)),'max3_u16':max,'med3_i16':lambda a,b,c:sorted((s16(a),s16(b),s16(c)))[1],'med3_u16':lambda a,b,c:sorted((a,b,c))[1],'mad_u16':lambda a,b,c:a*b+c,'mad_i16':lambda a,b,c:a*b+c}.items():
    case('v_'+n,'v_%s v10, v1, v2, v3 op_sel:[1,0,1,0]'%n,'iii',lambda i,o,fn=fn:(W(o[0],fn(i[0]>>16,i[1]&0xffff,i[2]>>16)&0xffff),))
# carries
case('v_add_co_u32','v_add_co_u32 v10, vcc, v1, v2','ii',lambda i,o:((i[0]+i[1])&M,o[1],(i[0]+i[1])>>32))
case('v_sub_co_u32','v_sub_co_u32 v10, vcc, v1, v2','ii',lambda i,o:((i[0]-i[1])&M,o[1],int(i[1]>i[0])))
case('v_subrev_co_u32','v_subrev_co_u32 v10, vcc, v1, v2','ii',lambda i,o:((i[1]-i[0])&M,o[1],int(i[0]>i[1])))
case('v_add_co_ci_u32','v_cmp_lt_i32 vcc, v3, 0@v_add_co_ci_u32 v10, vcc, v1, v2, vcc'.replace('v3, 0','0, v3'),'iii',lambda i,o:(lambda t:(t&M,o[1],t>>32))(i[0]+i[1]+int(s32(i[2])>0)))
case('v_sub_co_ci_u32','v_cmp_lt_i32 vcc, 0, v3@v_sub_co_ci_u32 v10, vcc, v1, v2, vcc','iii',lambda i,o:(lambda t:(t&M,o[1],int(t<0)))(i[0]-i[1]-int(s32(i[2])>0)))
case('v_cndmask_b32','v_cmp_lt_i32 vcc, 0, v3@v_cndmask_b32 v10, v1, v2, vcc@v_mov_b32 v13, 0','iii',lambda i,o:(i[1] if s32(i[2])>0 else i[0],))
# float
fl=lambda f:(lambda x:x if x!=x or math.isinf(x) else math.copysign(float(f(x)),x))
def rcp(x): return math.nan if x!=x else math.copysign(math.inf,x) if x==0 else 1/x
F1={'v_rcp_f32':(rcp,'f~'),'v_rsq_f32':(rsq,'f~'),'v_sqrt_f32':(lambda x:math.nan if x<0 else x if math.isinf(x) or x!=x else math.sqrt(x),'f~'),'v_floor_f32':(fl(math.floor),'f'),'v_ceil_f32':(fl(math.ceil),'f'),'v_trunc_f32':(fl(math.trunc),'f'),'v_rndne_f32':(rnd,'f'),'v_fract_f32':(lambda x:math.nan if x!=x or math.isinf(x) else min(x-math.floor(x),f32(0x3f7fffff)),'f'),'v_frexp_mant_f32':(frm,'f')}
def tiny(x): return x==x and x!=0 and abs(x)<2.0**-126
for n,(fn,c) in F1.items():
    case(n,n+' v10, v1','f',lambda i,o,fn=fn:(b32(fn(f32(i[0]))),),c)
    case(n+' mods',n+'_e64 v10, -|v1| clamp mul:2','f',lambda i,o,fn=fn:(b32(cl(2*F(fn(-abs(f32(i[0])))),0.0)),),c)
case('v_frexp_exp_i32_f32','v_frexp_exp_i32_f32 v10, v1','f',lambda i,o:(fre(f32(i[0]))&M,))
case('v_cvt_u32_f32','v_cvt_u32_f32 v10, v1','f',lambda i,o:(cvt(f32(i[0]),0,M)&M,)); case('v_cvt_i32_f32','v_cvt_i32_f32 v10, v1','f',lambda i,o:(cvt(f32(i[0]),-2**31,2**31-1)&M,))
case('v_cvt_flr_i32_f32','v_cvt_flr_i32_f32 v10, v1','f',lambda i,o:(cvt(fl(math.floor)(f32(i[0])),-2**31,2**31-1)&M,))
case('v_cvt_f16_f32','v_cvt_f16_f32 v10, v1','f',lambda i,o:(W(o[0],b16(f32(i[0]))),),'h')
case('v_cvt_f32_f16','v_cvt_f32_f16 v10, v1','h',lambda i,o:(b32(f16(i[0])),),'f')
case('v_cvt_f64_f32','v_cvt_f64_f32 v[10:11], v1','f',lambda i,o:d2(f32(i[0])),'d'); case('v_cvt_f32_f64','v_cvt_f32_f64 v10, v[1:2]','d',lambda i,o:(b32(f64(*i[:2])),),'f')
case('v_cvt_f64_i32','v_cvt_f64_i32 v[10:11], v1','i',lambda i,o:d2(float(s32(i[0]))),'d'); case('v_cvt_f64_u32','v_cvt_f64_u32 v[10:11], v1','i',lambda i,o:d2(float(i[0])),'d')
for n,f_ in (('floor',math.floor),('ceil',math.ceil),('trunc',math.trunc)): case('v_%s_f64'%n,'v_%s_f64 v[10:11], v[1:2]'%n,'d',lambda i,o,f_=f_:d2(fl(f_)(f64(*i[:2]))),'d')
F2={'v_add_f32':lambda a,b:a+b,'v_sub_f32':lambda a,b:a-b,'v_subrev_f32':lambda a,b:b-a,'v_mul_f32':mul,'v_min_f32':fmin,'v_max_f32':fmax}
for n,fn in F2.items():
    case(n,n+' v10, v1, v2','ff',lambda i,o,fn=fn:(b32(fn(f32(i[0]),f32(i[1]))),),'f')
    case(n+' mods',n+'_e64 v10, -v1, |v2| div:2','ff',lambda i,o,fn=fn:(b32(F(fn(-f32(i[0]),abs(f32(i[1]))))/2),),'f')
def fma(a,b,c,r=b32,un=f32):
    if a!=a or b!=b or c!=c: return math.nan
    if math.isinf(a) or math.isinf(b) or math.isinf(c):
        return a*b+c
    v=Fr(a)*Fr(b)+Fr(c)
    if v==0: return a*b+c if a*b+c==0 else 0.0
    # round once to F32
    import numpy as np
    x=float(v)  # double rounding is possible but rare
    return x
nn=lambda f:f
for n,fn in {'v_fma_f32':fma,'v_mad_f32':lambda a,b,c:F(mul(a,b))+c,'v_min3_f32':lambda a,b,c:fmin(a,fmin(b,c)),'v_max3_f32':lambda a,b,c:fmax(a,fmax(b,c))}.items(): case(n,n+' v10, v1, v2, v3','fff',lambda i,o,fn=fn:(b32(fn(*map(f32,i[:3]))),),'f1')
case('v_med3_f32','v_med3_f32 v10, v1, v2, v3','fff',lambda i,o:(lambda t:(b32(fmin(t[0],fmin(t[1],t[2])) if any(x!=x for x in t) else sorted(t)[1]),))([f32(x) for x in i[:3]]),'f')
case('v_fmac_f32','v_fmac_f32 v10, v1, v2','ff',lambda i,o:(b32(fma(f32(i[0]),f32(i[1]),f32(o[0]))),),'f1')
for n,fn in {'v_add_f64':lambda a,b:a+b,'v_mul_f64':mul,'v_min_f64':fmin,'v_max_f64':fmax}.items(): case(n,n+' v[10:11], v[1:2], -v[3:4]','dd',lambda i,o,fn=fn:d2(fn(f64(*i[:2]),-f64(*i[2:4]))),'d')
case('v_rcp_f64','v_rcp_f64 v[10:11], v[1:2]','d',lambda i,o:d2(rcp(f64(*i[:2]))),'d~')
def cube(x,y,z):
    ax,ay,az=abs(x),abs(y),abs(z)
    if az>=ax and az>=ay: return (5 if z<0 else 4),(-x if z<0 else x),-y,z*2
    if ay>=ax: return (3 if y<0 else 2),x,(-z if y<0 else z),y*2
    return (1 if x<0 else 0),(z if x<0 else -z),-y,x*2
fin=lambda t:all(x==x and not math.isinf(x) for x in t)
for k,n in enumerate(('id','sc','tc','ma')): case('v_cube%s_f32'%n,'v_cube%s_f32 v10, v1, v2, v3'%n,'nnn',lambda i,o,k=k:(b32(cube(*map(f32,i[:3]))[k]),),'f')
case('v_cvt_pkrtz_f16_f32','v_cvt_pkrtz_f16_f32 v10, v1, v2','ff',lambda i,o:(rtz(i[0])|rtz(i[1])<<16,),'H2')
def rtz(b):
    x=f32(b)
    if x!=x: return 0x7e00
    r=b16(x)
    if math.isinf(x): return r
    if abs(f16(r))>abs(x): r-=1
    return r
case('v_cvt_pknorm_i16_f32','v_cvt_pknorm_i16_f32 v10, v1, v2','ff',lambda i,o:((rh(cl(f32(i[0]),-1.0)*32767)&0xffff)|(rh(cl(f32(i[1]),-1.0)*32767)&0xffff)<<16,),'n')
case('v_cvt_pknorm_u16_f32','v_cvt_pknorm_u16_f32 v10, v1, v2','ff',lambda i,o:((rh(cl(f32(i[0]),0.0)*65535)&0xffff)|(rh(cl(f32(i[1]),0.0)*65535)&0xffff)<<16,),'n')
case('v_cvt_pk_u8_f32','v_cvt_pk_u8_f32 v10, v1, v2, v3','fii',lambda i,o:(lambda k:((i[2]&~(255<<(8*k))&M)|cvt(f32(i[0]),0,255)<<(8*k),))(i[1]&3))
case('v_pack_b32_f16','v_pack_b32_f16 v10, -v1, v2 op_sel:[1,0,0]','hh',lambda i,o:(((i[0]>>16)^0x8000)|(i[1]&0xffff)<<16,))
case('v_ldexp_f32','v_ldexp_f32 v10, v1, v2','fi',lambda i,o:(b32(ldexp(f32(i[0]),max(-300,min(300,s32(i[1]))))),),'fd')
P16={'add':lambda a,b:a+b,'mul':mul,'min':fmin,'max':fmax}
for n,fn in P16.items(): case('v_pk_%s_f16'%n,'v_pk_%s_f16 v10, v1, v2 op_sel:[1,0] op_sel_hi:[0,1] neg_lo:[1,0] neg_hi:[0,1]'%n,'hh',lambda i,o,fn=fn:(b16(fn(-f16(i[0]>>16),f16(i[1])))|b16(fn(f16(i[0]),-f16(i[1]>>16)))<<16,),'P')
def fma16(a,b,c): return fma(a,b,c)
case('v_pk_fma_f16','v_pk_fma_f16 v10, v1, v2, v3','hhh',lambda i,o:(b16(fma(f16(i[0]),f16(i[1]),f16(i[2])))|b16(fma(f16(i[0]>>16),f16(i[1]>>16),f16(i[2]>>16)))<<16,),'P1')
case('v_fma_mix_f32','v_fma_mix_f32 v10, v1, -v2, |v3| op_sel:[1,0,0] op_sel_hi:[1,0,1]','hfh',lambda i,o:(b32(fma(f16(i[0]>>16),-f32(i[1]),abs(f16(i[2])))),),'f1')
case('v_fma_mixlo_f16','v_fma_mixlo_f16 v10, v1, v2, v3 op_sel_hi:[1,1,1]','hhh',lambda i,o:(W(o[0],b16(fma(f16(i[0]),f16(i[1]),f16(i[2])))),),'h1')
case('v_fma_mixhi_f16','v_fma_mixhi_f16 v10, v1, v2, v3 op_sel_hi:[1,1,1]','hhh',lambda i,o:(o[0]&0xffff|b16(fma(f16(i[0]),f16(i[1]),f16(i[2])))<<16,),'H1')
for n in ('rcp','sqrt','rsq'):
    fn=F1['v_%s_f32'%n][0]; case('v_%s_f16'%n,'v_%s_f16 v10, v1'%n,'h',lambda i,o,fn=fn:(W(o[0],b16(fn(f16(i[0])))),),'h1')
# compares that already existed
for n,fn in fc.items():
    case('v_cmp_%s_f32'%n,'v_cmp_%s_f32_e64 vcc, -v1, v2'%n,'ff',lambda i,o,fn=fn:BB(fn(-f32(i[0]),f32(i[1]))),'dn')
    case('v_cmp_%s_f64'%n,'v_cmp_%s_f64_e64 vcc, v[1:2], |v[3:4]|'%n,'dd',lambda i,o,fn=fn:BB(fn(f64(*i[:2]),abs(f64(*i[2:4])))))
for n,fn in ic.items():
    for t,g,ty_ in(('i32',s32,'ii'),('u32',lambda x:x,'ii')): case('v_cmp_%s_%s'%(n,t),'v_cmp_%s_%s vcc, v1, v2'%(n,t),ty_,lambda i,o,fn=fn,g=g:BB(fn(g(i[0]),g(i[1]))))
    for t,g in(('i64',s64),('u64',lambda x:x)): case('v_cmp_%s_%s'%(n,t),'v_cmp_%s_%s vcc, v[1:2], v[3:4]'%(n,t),'ll',lambda i,o,fn=fn,g=g:BB(fn(g(u64(*i[:2])),g(u64(*i[2:4])))))
cls32=lambda b:cls(b>>31,(b>>23)&255,b&0x7fffff,255,1<<22); cls16=lambda b:cls((b>>15)&1,(b>>10)&31,b&1023,31,1<<9)
case('v_cmp_class_f32','v_cmp_class_f32 vcc, v1, v2','fc',lambda i,o:BB(cls32(i[0])&i[1])); case('v_cmp_class_f16','v_cmp_class_f16 vcc, v1, v2','hc',lambda i,o:BB(cls16(i[0])&i[1]))
# scalar
def S2(n,fn,scc,wide=0):
    d='s[10:11]' if wide else 's10'; a='s[4:5], s[6:7]' if wide else 's4, s5'
    def r(i,o):
        x,y=(u64(*i[:2]),u64(*i[2:4])) if wide else(i[0],i[1]); v=fn(x,y); vv=v&(X if wide else M)
        c=scc(x,y,v) if scc else 0
        return (sp64(vv) if wide else (vv,o[1]))+(int(bool(c)),)
    sc(n,('' if scc else 's_cmp_eq_u32 0, 1@')+'%s %s, %s'%(n,d,a),'ll' if wide else 'ii',r)
nz32=lambda x,y,v:(v&M)!=0; nz64=lambda x,y,v:(v&X)!=0
S2('s_add_u32',lambda a,b:a+b,lambda a,b,v:v>>32); S2('s_sub_u32',lambda a,b:a-b,lambda a,b,v:v<0)
ov=lambda f:(lambda a,b,v:not -2**31<=f(s32(a),s32(b))<2**31)
S2('s_add_i32',lambda a,b:a+b,ov(lambda a,b:a+b)); S2('s_sub_i32',lambda a,b:a-b,ov(lambda a,b:a-b))
S2('s_min_i32',lambda a,b:min(s32(a),s32(b)),lambda a,b,v:s32(a)<s32(b)); S2('s_max_u32',max,lambda a,b,v:a>b); S2('s_min_u32',min,lambda a,b,v:a<b); S2('s_max_i32',lambda a,b:max(s32(a),s32(b)),lambda a,b,v:s32(a)>s32(b))
for n,fn in {'and':lambda a,b:a&b,'or':lambda a,b:a|b,'xor':lambda a,b:a^b,'andn2':lambda a,b:a&~b,'orn2':lambda a,b:a|~b,'nand':lambda a,b:~(a&b),'nor':lambda a,b:~(a|b),'xnor':lambda a,b:~(a^b)}.items(): S2('s_%s_b32'%n,fn,nz32); S2('s_%s_b64'%n,fn,nz64,1)
S2('s_lshl_b32',lambda a,b:a<<(b&31),nz32); S2('s_lshr_b32',lambda a,b:a>>(b&31),nz32); S2('s_ashr_i32',lambda a,b:s32(a)>>(b&31),nz32); S2('s_bfm_b32',lambda a,b:((1<<(a&31))-1)<<(b&31),None); S2('s_mul_i32',lambda a,b:a*b,None); S2('s_mul_hi_u32',lambda a,b:(a*b)>>32,None); S2('s_mul_hi_i32',lambda a,b:(s32(a)*s32(b))>>32,None)
S2('s_absdiff_i32',lambda a,b:abs(s32((s32(a)-s32(b))&M)),nz32)
for k in(1,2,3,4): S2('s_lshl%d_add_u32'%k,lambda a,b,k=k:((a<<k)+b),lambda a,b,v:v>>32)
S2('s_pack_ll_b32_b16',lambda a,b:(a&0xffff)|(b&0xffff)<<16,None); S2('s_pack_lh_b32_b16',lambda a,b:(a&0xffff)|(b&0xffff0000),None); S2('s_pack_hh_b32_b16',lambda a,b:(a>>16)|(b&0xffff0000),None)
for n,fn in {'lshl_b64':lambda a,b:a<<(b&63),'lshr_b64':lambda a,b:a>>(b&63),'ashr_i64':lambda a,b:s64(a)>>(b&63)}.items(): sc('s_'+n,'s_%s s[10:11], s[4:5], s6'%n,'lb',lambda i,o,fn=fn:(lambda v:sp64(v)+(int(v!=0),))(fn(u64(*i[:2]),i[2])&X))
def bfe32(s,f,sg):
    off=f&31; w=min((f>>16)&127,32-off); v=(s>>off)&((1<<w)-1) if w else 0
    return v-(1<<w) if sg and w and v>>(w-1) else v
for sg,n in((0,'u32'),(1,'i32')): sc('s_bfe_'+n,'s_bfe_%s s10, s4, s5'%n,'ib',lambda i,o,sg=sg:(lambda v:(v,o[1],int(v!=0)))(bfe32(i[0],i[1],sg)&M))
def S1(n,fn,scc=None,wi=0,wo=0):
    def r(i,o):
        x=u64(*i[:2]) if wi else i[0]; v=fn(x)&(X if wo else M)
        return (sp64(v) if wo else (v,o[1]))+(int(bool(scc(v))) if scc else 0,)
    sc(n,('' if scc else 's_cmp_eq_u32 0, 1@')+'%s %s, %s'%(n,'s[10:11]' if wo else 's10','s[4:5]' if wi else 's4'),'l',r)
nz=lambda v:v!=0
S1('s_not_b32',lambda a:~a,nz); S1('s_not_b64',lambda a:~a,nz,1,1); S1('s_brev_b32',lambda x:int('{:032b}'.format(x)[::-1],2)); S1('s_brev_b64',lambda x:int('{:064b}'.format(x)[::-1],2),None,1,1)
S1('s_bcnt0_i32_b32',lambda a:32-bin(a).count('1'),nz); S1('s_bcnt1_i32_b32',lambda a:bin(a).count('1'),nz); S1('s_bcnt0_i32_b64',lambda a:64-bin(a).count('1'),nz,1); S1('s_bcnt1_i32_b64',lambda a:bin(a).count('1'),nz,1)
ffs=lambda a:-1 if a==0 else (a&-a).bit_length()-1
S1('s_ff0_i32_b32',lambda a:ffs(~a&M)); S1('s_ff1_i32_b32',ffs); S1('s_ff0_i32_b64',lambda a:ffs(~a&X),None,1); S1('s_ff1_i32_b64',ffs,None,1)
S1('s_flbit_i32_b32',lambda a:-1 if a==0 else 32-a.bit_length()); S1('s_flbit_i32_b64',lambda a:-1 if a==0 else 64-a.bit_length(),None,1)
S1('s_flbit_i32',lambda x:(lambda y:-1 if y==0 else 32-y.bit_length())(x^(M if x>>31 else 0))); S1('s_flbit_i32_i64',lambda x:(lambda y:-1 if y==0 else 64-y.bit_length())(x^(X if x>>63 else 0)),None,1)
S1('s_sext_i32_i8',s8); S1('s_sext_i32_i16',s16); S1('s_abs_i32',lambda a:abs(s32(a)),nz)
S1('s_wqm_b32',lambda a:sum((15<<k) if (a>>k)&15 else 0 for k in range(0,32,4)),nz); S1('s_wqm_b64',lambda a:sum((15<<k) if (a>>k)&15 else 0 for k in range(0,64,4)),nz,1,1)
S1('s_quadmask_b32',lambda a:sum(1<<(k//4) if (a>>k)&15 else 0 for k in range(0,32,4)),nz); S1('s_quadmask_b64',lambda a:sum(1<<(k//4) if (a>>k)&15 else 0 for k in range(0,64,4)),nz,1,1)
S1('s_bitreplicate_b64_b32',lambda a:sum(3<<(2*k) for k in range(32) if (a>>k)&1),None,0,1)
sc('s_bitset1_b32','s_cmp_eq_u32 0, 1@s_bitset1_b32 s10, s4','i',lambda i,o:(o[0]|1<<(i[0]&31),o[1],0)); sc('s_bitset0_b32','s_cmp_eq_u32 0, 1@s_bitset0_b32 s10, s4','i',lambda i,o:(o[0]&~(1<<(i[0]&31)),o[1],0))
for n,fn in {'lt':lambda a,b:a<b,'le':lambda a,b:a<=b,'gt':lambda a,b:a>b,'ge':lambda a,b:a>=b,'eq':lambda a,b:a==b,'lg':lambda a,b:a!=b}.items():
    for t,g in(('i32',s32),('u32',lambda x:x)): sc('s_cmp_%s_%s'%(n,t),'s_cmp_%s_%s s4, s5'%(n,t),'ii',lambda i,o,fn=fn,g=g:(o[0],o[1],int(fn(g(i[0]),g(i[1])))))
sc('s_cmp_eq_u64','s_cmp_eq_u64 s[4:5], s[6:7]','ll',lambda i,o:(o[0],o[1],int(i[:2]==i[2:4]))); sc('s_bitcmp1_b32','s_bitcmp1_b32 s4, s5','ii',lambda i,o:(o[0],o[1],(i[0]>>(i[1]&31))&1)); sc('s_bitcmp0_b64','s_bitcmp0_b64 s[4:5], s6','li',lambda i,o:(o[0],o[1],1^(u64(*i[:2])>>(i[2]&63))&1))
sc('s_addc_u32','s_cmp_gt_i32 s6, 0@s_addc_u32 s10, s4, s5','iii',lambda i,o:(lambda t:(t&M,o[1],t>>32))(i[0]+i[1]+int(s32(i[2])>0))); sc('s_subb_u32','s_cmp_gt_i32 s6, 0@s_subb_u32 s10, s4, s5','iii',lambda i,o:(lambda t:(t&M,o[1],int(t<0)))(i[0]-i[1]-int(s32(i[2])>0)))
# LDS: v7 = address const, memory preset from in0..in3
def ds(name,asm,types,ref): # inputs: old value(s) in0,in1 ; operands in2,in3 ; in4,in5
    pre=['s_mov_b32 m0, -1','v_mov_b32 v7, 16','ds_write_b32 v7, v1 offset:8','ds_write_b32 v7, v2 offset:12']
    post=['ds_read_b32 v12, v7 offset:8','ds_read_b32 v13, v7 offset:12','v_cmp_ne_u32 vcc, 0, 0']
    C.append((name,pre+asm.split('@')+post,types,ref,'m',64))
def A(fn,wide,rtn,flt=0):
    def r(i,o):
        old=u64(*i[:2]) if wide else i[0]; v=fn(old,i)
        ro=sp64(old) if wide else (i[0],o[1])
        return (ro if rtn else (o[0],o[1]))+((sp64(v) if wide else (v&M,i[1])),)
    return r
v2=lambda i:u64(*i[2:4]); v4=lambda i:u64(*i[4:6])
ff=lambda fn:lambda a,i:b32(fn(f32(a),f32(i[2])))
D1={'rsub_u32':lambda a,i:i[2]-a,'mskor_b32':lambda a,i:(a&~i[2])|i[4],'cmpst_b32':lambda a,i:i[4] if a==i[2] else a,'min_f32':ff(fmin),'max_f32':ff(fmax),'add_u32':lambda a,i:a+i[2],'inc_u32':lambda a,i:0 if a>=i[2] else a+1,'dec_u32':lambda a,i:i[2] if a==0 or a>i[2] else a-1,'add_f32':ff(lambda a,b:a+b)}
D2={'add_u64':lambda a,i:a+v2(i),'sub_u64':lambda a,i:a-v2(i),'min_i64':lambda a,i:min(s64(a),s64(v2(i))),'max_i64':lambda a,i:max(s64(a),s64(v2(i))),'min_u64':lambda a,i:min(a,v2(i)),'max_u64':lambda a,i:max(a,v2(i)),'and_b64':lambda a,i:a&v2(i),'or_b64':lambda a,i:a|v2(i),'xor_b64':lambda a,i:a^v2(i),'cmpst_b64':lambda a,i:v4(i) if a==v2(i) else a}
for n,fn in D1.items():
    ex=', v5' if n[:5] in('cmpst','mskor') else ''
    t='ifif' if 0 else ('ff' if 'f32' in n else 'ii')
    ds('ds_'+n,'ds_%s v7, v3%s offset:8'%(n,ex),t[0]+'i'+t[0]+'iii',A(fn,0,0)); p,q=n.split('_')
    ds('ds_%s_rtn_%s'%(p,q),'ds_%s_rtn_%s v10, v7, v3%s offset:8'%(p,q,ex),t[0]+'i'+t[0]+'iii',A(fn,0,1))
ds('ds_wrxchg_rtn_b32','ds_wrxchg_rtn_b32 v10, v7, v3 offset:8','iiiiii',A(lambda a,i:i[2],0,1))
ds('ds_wrxchg_rtn_b64','ds_wrxchg_rtn_b64 v[10:11], v7, v[3:4] offset:8','iiiiii',A(lambda a,i:v2(i),1,1))
ds('ds_wrxchg2_rtn_b32','ds_wrxchg2_rtn_b32 v[10:11], v7, v3, v4 offset0:2 offset1:3','iiiiii',lambda i,o:(i[0],i[1],(i[2],i[3])))
ds('ds_wrxchg2st64_rtn_b32','v_mov_b32 v14, 24@ds_write_b32 v14, v6 offset:256@ds_wrxchg2st64_rtn_b32 v[10:11], v14, v3, v4 offset0:0 offset1:1@ds_read_b32 v14, v14 offset:256@ds_write_b32 v7, v14 offset:12','iiiiii',lambda i,o:(i[0],i[5],(i[2],i[3])))
ds('ds_cmpst_f32','ds_cmpst_f32 v7, v3, v5 offset:8','iiiiii',A(lambda a,i:i[4] if a==i[2] else a,0,0))
for n,fn in D2.items():
    ex=', v[5:6]' if 'cmpst' in n else ''; p,q=n.split('_')
    ds('ds_'+n,'ds_%s v7, v[3:4]%s offset:8'%(n,ex),'iiiiii',A(fn,1,0))
    ds('ds_%s_rtn_%s'%(p,q),'ds_%s_rtn_%s v[10:11], v7, v[3:4]%s offset:8'%(p,q,ex),'iiiiii',A(fn,1,1))
# make compares succeed half the time
for n,g,sh in(('u8',lambda x:x&255,0),('i8',lambda x:s8(x)&0xffff,0)):
    ds('ds_read_%s_d16'%n,'ds_read_%s_d16 v10, v7 offset:9'%n,'iiiiii',lambda i,o,g=g:(o[0]&0xffff0000|g(i[0]>>8),o[1],(i[0],i[1])))
    ds('ds_read_%s_d16_hi'%n,'ds_read_%s_d16_hi v10, v7 offset:11'%n,'iiiiii',lambda i,o,g=g:(o[0]&0xffff|g(i[0]>>24)<<16,o[1],(i[0],i[1])))
# buffer: target = spare dwords of the row ({T} byte offset), preset from in0,in1
def bf(name,asm,types,ref,cmp='m'):
    pre=['buffer_store_dwordx2 v[1:2], off, s[48:51], 0 offset:{T}']
    post=['s_waitcnt_vscnt null, 0','buffer_load_dwordx2 v[12:13], off, s[48:51], 0 offset:{T} glc','v_cmp_ne_u32 vcc, 0, 0']
    C.append((name,pre+asm.split('@')+post,types,ref,cmp,64))
B1={'swap':lambda a,i:i[2],'add':lambda a,i:a+i[2],'sub':lambda a,i:a-i[2],'inc':lambda a,i:0 if a>=i[2] else a+1,'dec':lambda a,i:i[2] if a==0 or a>i[2] else a-1,'cmpswap':lambda a,i:i[2] if a==i[3] else a,'fcmpswap':lambda a,i:i[2] if a==i[3] else a,'smin':lambda a,i:min(s32(a),s32(i[2])),'umax':lambda a,i:max(a,i[2])}
B2={'swap':lambda a,i:v2(i),'add':lambda a,i:a+v2(i),'sub':lambda a,i:a-v2(i),'smin':lambda a,i:min(s64(a),s64(v2(i))),'umin':lambda a,i:min(a,v2(i)),'smax':lambda a,i:max(s64(a),s64(v2(i))),'umax':lambda a,i:max(a,v2(i)),'and':lambda a,i:a&v2(i),'or':lambda a,i:a|v2(i),'xor':lambda a,i:a^v2(i),'cmpswap':lambda a,i:v2(i) if a==v4(i) else a}
for n,fn in B1.items():
    d='v[10:11]' if 'cmp' in n else 'v10'; k='v_mov_b32 v10, v3@v_mov_b32 v11, v4@'
    for g in(0,1): bf('buffer_atomic_%s%s'%(n,' cmpst' if 'cmp' in n else '')+' glc'*g,k+'buffer_atomic_%s %s, off, s[48:51], 0 offset:{T}'%(n,d)+' glc'*g,'iiiiii',(lambda i,o,fn=fn,g=g:(i[0] if g else i[2],i[3],(fn(i[0],i)&M,i[1]))))
for n,fn in B2.items():
    d='v[14:17]' if 'cmp' in n else 'v[14:15]'; k='v_mov_b32 v14, v3@v_mov_b32 v15, v4@v_mov_b32 v16, v5@v_mov_b32 v17, v6@'
    for g in(0,1): bf('buffer_atomic_%s_x2%s'%(n,' cmpst' if 'cmp' in n else '')+' glc'*g,k+'buffer_atomic_%s_x2 %s, off, s[48:51], 0 offset:{T}'%(n,d)+' glc'*g+'@v_mov_b32 v10, v14@v_mov_b32 v11, v15','iiiiii',(lambda i,o,fn=fn,g=g:((i[0],i[1]) if g else (i[2],i[3]))+(sp64(fn(u64(*i[:2]),i)),)))
Hh=lambda i,k:(i[k//2]>>(16*(k&1)))&0xffff
for k,n in enumerate(('x','xy','xyz','xyzw')):
    r=['v10','v10','v[10:11]','v[10:11]'][k]
    def ld(i,o,k=k,g=Hh):
        w=[Hh(o,j) for j in range(4)]
        for j in range(k+1): w[j]=g(i,j)
        return (w[0]|w[1]<<16,w[2]|w[3]<<16,(i[0],i[1]))
    bf('tbuffer_load_format_d16_%s uint'%n,'tbuffer_load_format_d16_%s %s, off, s[48:51], 0 format:[BUF_FMT_16_16_16_16_UINT] offset:{T}'%(n,r),'iiiiii',ld)
    bf('tbuffer_load_format_d16_%s unorm8'%n,'tbuffer_load_format_d16_%s %s, off, s[48:51], 0 format:[BUF_FMT_8_8_8_8_UNORM] offset:{T}'%(n,r),'iiiiii',lambda i,o,ld=ld:ld(i,o,g=lambda i,j:b16(a8(i[0],j)/255.0)),'mn')
    def st(i,o,k=k):
        w=[Hh(i[2:4],j) if j<=k else 0 for j in range(4)]
        return (o[0],o[1],(w[0]|w[1]<<16,w[2]|w[3]<<16))
    bf('tbuffer_store_format_d16_%s uint'%n,'tbuffer_store_format_d16_%s %s, off, s[48:51], 0 format:[BUF_FMT_16_16_16_16_UINT] offset:{T}'%(n,r.replace('10:11','3:4').replace('v10','v3')),'iiiiii',st)
# 64-bit minima and maxima on bits: a buffer keeps what it has unless the operand is better; LDS
# prefers numbers to NaN and quiets a signaling one.
isn=lambda q:(q&(X>>1))>0x7ff<<52
key=lambda q:(X-q) if q>>63 else q|1<<63
def bmin(mx): return lambda a,b:a if isn(a) or isn(b) or not(a&(X>>1)|b&(X>>1)) else b if (key(b)>key(a) if mx else key(b)<key(a)) else a
def lmin(mx):
    def r(a,b):
        Q=1<<51
        if isn(a) and not a&Q: return a|Q
        if isn(b) and not b&Q: return b|Q
        if isn(b): return a
        if isn(a): return b
        return b if (key(b)>key(a) if mx else key(b)<=key(a)) else a
    return r
D3={'rsub_u64':lambda a,i:v2(i)-a,'inc_u64':lambda a,i:0 if a>=v2(i) else a+1,'dec_u64':lambda a,i:v2(i) if a==0 or a>v2(i) else a-1,'mskor_b64':lambda a,i:(a&~v2(i))|v4(i),'cmpst_f64':lambda a,i:v4(i) if a==v2(i) else a,'min_f64':lambda a,i:lmin(0)(a,v2(i)),'max_f64':lambda a,i:lmin(1)(a,v2(i))}
for n,fn in D3.items():
    ex=', v[5:6]' if n[:5] in('cmpst','mskor') else ''; p,q=n.split('_'); t='ddii' if n[1:]!='' and n[:3] in('min','max') else 'iiiiii'
    ds('ds_'+n,'ds_%s v7, v[3:4]%s offset:8'%(n,ex),t,A(lambda a,i,fn=fn:fn(a,i)&X,1,0))
    ds('ds_%s_rtn_%s'%(p,q),'ds_%s_rtn_%s v[10:11], v7, v[3:4]%s offset:8'%(p,q,ex),t,A(lambda a,i,fn=fn:fn(a,i)&X,1,1))
ds('ds_wrap_rtn_b32','ds_wrap_rtn_b32 v10, v7, v3, v5 offset:8','iiiiii',A(lambda a,i:a-i[2] if a>=i[2] else a+i[4],0,1))
ds('ds_wrxchg2_rtn_b64','ds_write_b64 v7, v[5:6] offset:16@ds_wrxchg2_rtn_b64 v[14:17], v7, v[3:4], v[1:2] offset0:1 offset1:2@ds_read_b64 v[18:19], v7 offset:16@v_xor_b32 v10, v14, v16@v_xor_b32 v11, v15, v17@v_xor_b32 v10, v10, v18@v_xor_b32 v11, v11, v19','iiiiii',lambda i,o:(i[4],i[5],(i[2],i[3])))
ds('ds_wrxchg2st64_rtn_b64','v_mov_b32 v20, 24@ds_write_b64 v20, v[5:6] offset:512@ds_wrxchg2st64_rtn_b64 v[14:17], v20, v[3:4], v[1:2] offset0:0 offset1:1@ds_read_b64 v[18:19], v20 offset:512@v_xor_b32 v10, v16, v18@v_xor_b32 v11, v17, v19','iiiiii',lambda i,o:(i[4]^i[0],i[5]^i[1],(i[2],i[3])))
cx=lambda a,d:d&0x7fffffff if d>>31 else a
ds('ds_condxchg32_rtn_b64','ds_condxchg32_rtn_b64 v[10:11], v7, v[3:4] offset:8','iiiiii',lambda i,o:(i[0],i[1],(cx(i[0],i[2]),cx(i[1],i[3]))))
ds('ds_nop','ds_nop','iiiiii',lambda i,o:(o[0],o[1],(i[0],i[1])))
for g in(0,1): bf('buffer_atomic_csub glc'+' '*g,'v_mov_b32 v10, v3@buffer_atomic_csub v10, off, s[48:51], 0 offset:{T} glc','iiiiii',lambda i,o:(i[0],o[1],(max(i[0]-i[2],0),i[1])))
for n,fn,t in(('inc',lambda a,i:0 if a>=v2(i) else a+1,'iiiiii'),('dec',lambda a,i:v2(i) if a==0 or a>v2(i) else a-1,'iiiiii'),('fcmpswap',lambda a,i:v2(i) if a==v4(i) else a,'iiiiii'),('fmin',lambda a,i:bmin(0)(a,v2(i)),'ddii'),('fmax',lambda a,i:bmin(1)(a,v2(i)),'ddii')):
    d='v[14:17]' if 'cmp' in n else 'v[14:15]'; k='v_mov_b32 v14, v3@v_mov_b32 v15, v4@v_mov_b32 v16, v5@v_mov_b32 v17, v6@'
    for g in(0,1): bf('buffer_atomic_%s_x2%s'%(n,' cmpst' if 'cmp' in n else '')+' glc'*g,k+'buffer_atomic_%s_x2 %s, off, s[48:51], 0 offset:{T}'%(n,d)+' glc'*g+'@v_mov_b32 v10, v14@v_mov_b32 v11, v15',t,(lambda i,o,fn=fn,g=g:((i[0],i[1]) if g else (i[2],i[3]))+(sp64(fn(u64(*i[:2]),i)),)))
# sums of byte differences over a window
def sads(i,mask):
    w=u64(i[0],i[1]); r=[]
    for k in range(4):
        x=w>>(8*k); r.append(sum(abs(((x>>b)&255)-((i[2]>>b)&255)) for b in(0,8,16,24) if not mask or (i[2]>>b)&255))
    return r
def qs(mask): return lambda i,o:(lambda s:sp64(sum((((i[4+k//2]>>(16*(k&1)))+s[k])&0xffff)<<(16*k) for k in range(4))))(sads(i,mask))
case('v_qsad_pk_u16_u8','v_qsad_pk_u16_u8 v[10:11], v[1:2], v3, v[5:6]','iiiiii',qs(0)); case('v_mqsad_pk_u16_u8','v_and_b32 v3, 0xff00ffff, v3@v_mqsad_pk_u16_u8 v[10:11], v[1:2], v3, v[5:6]','iiiiii',lambda i,o:qs(1)(i[:2]+[i[2]&0xff00ffff]+i[3:],o))
def mqu(i,o):
    s=sads(i,1); a=(i[3],i[4],i[5],o[0]); r=[(x+y)&M for x,y in zip(s,a)]
    return (r[0],r[1],(r[2],r[3]))
case('v_mqsad_u32_u8','v_mov_b32 v20, v4@v_mov_b32 v21, v5@v_mov_b32 v22, v6@v_mov_b32 v23, v8@v_mqsad_u32_u8 v[16:19], v[1:2], v3, v[20:23]@v_mov_b32 v10, v16@v_mov_b32 v11, v17@v_mov_b32 v12, v18@v_mov_b32 v13, v19','iiiiii',mqu,'m')
def two_by_pi(bits): # floor(2 / pi * 2^bits), with Machin's formula
    n=bits+64; at=lambda k:sum((-1)**j*((1<<n)//((2*j+1)*k**(2*j+1))) for j in range(0,n//4))
    pi=4*(4*at(5)-at(239)); return (2<<(bits+n))//pi
TP=two_by_pi(1300)
def preop(i,o):
    e=(i[1]>>20)&2047; sh=(i[2]&31)*53+max(e-1077,0)
    if sh>1100: return None
    v=(TP>>(1300-sh-53))&((1<<53)-1); return b64(math.ldexp(v,-53-sh+(128 if e>=1968 else 0)))
def preop_row(i,o): r=preop(i,o); return r if r else (None,None)
case('v_trig_preop_f64','v_trig_preop_f64 v[10:11], v[1:2], v3','dc',lambda i,o:preop_row([i[0],i[1],i[2]&3],o),'u'); C[-1]=(C[-1][0],['v_and_b32 v3, 3, v3']+C[-1][1])+C[-1][2:]
case('v_trig_preop_f64 large','v_trig_preop_f64 v[10:11], v[1:2], v3','ic',lambda i,o:preop_row([0,0x7a100000|(i[0]&0x3fffff),(i[1]&3)],o),'u'); C[-1]=(C[-1][0],['v_and_b32 v3, 3, v2','v_and_b32 v2, 0x3fffff, v1','v_or_b32 v2, 0x7a100000, v2','v_mov_b32 v1, 0']+C[-1][1])+C[-1][2:]
# registers picked by M0
def mix(v): return (v[0]*1+v[1]*3+v[2]*5+v[3]*7)&M
PRE4='s_mov_b32 s12, 0x11111111@s_mov_b32 s13, 0x22222222@s_mov_b32 s14, 0x33333333@s_mov_b32 s15, 0x44444444@'
P4=[0x11111111,0x22222222,0x33333333,0x44444444]
MIX='@s_mul_i32 s13, s13, 3@s_mul_i32 s14, s14, 5@s_mul_i32 s15, s15, 7@s_add_u32 s10, s12, s13@s_add_u32 s10, s10, s14@s_add_u32 s10, s10, s15@s_cmp_eq_u32 0, 1'
sc('s_movrels_b32','s_and_b32 m0, s9, 3@s_movrels_b32 s10, s4@s_cmp_eq_u32 0, 1','iiiiii',lambda i,o:(i[i[5]&3],o[1],0))
sc('s_movrels_b64','s_and_b32 m0, s9, 2@s_movrels_b64 s[10:11], s[4:5]@s_cmp_eq_u32 0, 1','iiiiii',lambda i,o:(i[i[5]&2],i[(i[5]&2)+1],0))
sc('s_movrels_b32 constant','s_mov_b32 m0, 3@s_movrels_b32 s10, s5@s_cmp_eq_u32 0, 1','iiiiii',lambda i,o:(i[4],o[1],0))
def put(i,vals,at): v=list(P4); v[at:at+len(vals)]=vals; return v
sc('s_movreld_b32',PRE4+'s_and_b32 m0, s9, 3@s_movreld_b32 s12, s4'+MIX,'iiiiii',lambda i,o:(mix(put(i,[i[0]],i[5]&3)),o[1],0))
sc('s_movreld_b64',PRE4+'s_and_b32 m0, s9, 2@s_movreld_b64 s[12:13], s[4:5]'+MIX,'iiiiii',lambda i,o:(mix(put(i,i[:2],i[5]&2)),o[1],0))
sc('s_movreld_b32 constant',PRE4+'s_mov_b32 m0, 2@s_movreld_b32 s12, s4'+MIX,'iiiiii',lambda i,o:(mix(put(i,[i[0]],2)),o[1],0))
sc('s_movrelsd_2_b32',PRE4+'s_and_b32 m0, s9, 0x30003@s_movrelsd_2_b32 s12, s4'+MIX,'iiiiii',lambda i,o:(mix(put(i,[i[i[5]&3]],(i[5]>>16)&3)),o[1],0))
VP='v_mov_b32 v16, 0x11111111@v_mov_b32 v17, 0x22222222@v_mov_b32 v18, 0x33333333@v_mov_b32 v19, 0x44444444@v_readfirstlane_b32 s9, v6@'
VM='@v_mul_lo_u32 v17, v17, 3@v_mul_lo_u32 v18, v18, 5@v_mul_lo_u32 v19, v19, 7@v_add_nc_u32 v10, v16, v17@v_add_nc_u32 v10, v10, v18@v_add_nc_u32 v10, v10, v19'
VS='@v_mul_lo_u32 v2, v2, 3@v_mul_lo_u32 v3, v3, 5@v_mul_lo_u32 v4, v4, 7@v_add_nc_u32 v11, v1, v2@v_add_nc_u32 v11, v11, v3@v_add_nc_u32 v11, v11, v4'
case('v_movrelsd_b32',VP+'s_and_b32 m0, s9, 3@v_movrelsd_b32_e32 v16, v1'+VM,'iiiiii',lambda i,o:(mix(put(i,[i[i[5]&3]],i[5]&3)),))
case('v_movrelsd_2_b32',VP+'s_and_b32 m0, s9, 0x30003@v_movrelsd_2_b32_e32 v16, v1'+VM,'iiiiii',lambda i,o:(mix(put(i,[i[i[5]&3]],(i[5]>>16)&3)),))
def swaprel(i,o):
    a,b=i[5]&3,(i[5]>>16)&3; src=list(i[:4]); dst=list(P4); src[a],dst[b]=dst[b],src[a]
    return (mix(dst),mix(src))
case('v_swaprel_b32',VP+'s_and_b32 m0, s9, 0x30003@v_swaprel_b32 v16, v1'+VM+VS,'iiiiii',swaprel)
sc('no effect','s_gl1_inv@s_atc_probe 4, s[4:5], 0@s_version 3@s_cmp_eq_u32 0, 1','iiiiii',lambda i,o:(o[0],o[1],0))
ROWS=20
def asm(lines,cpu):
    raw=[l.split('#') for l in lines]
    p=subprocess.run(['llvm-mc-20','-triple=amdgcn','-mcpu='+cpu,'-show-encoding','-mattr=+wavefrontsize64' if W_==64 else '-mattr=+wavefrontsize32,-wavefrontsize64'],input='\n'.join(r[0] for r in raw)+'\n',capture_output=True,text=True)
    e=re.findall(r'encoding: \[(.*?)\]',p.stdout)
    if len(e)!=len(raw): return p.stderr
    out=[]
    for r,x in zip(raw,e):
        b=[int(v,16) for v in x.split(',')]; w=[b[k]|b[k+1]<<8|b[k+2]<<16|b[k+3]<<24 for k in range(0,len(b),4)]
        if len(r)>1: w[0]|=int(r[1],16)
        out+=w
    return out
out=[];meta=[]
for name,lines,types,ref,cmp,wave in C:
    W_=wave
    rows=[]
    prog=['s_mov_b64 s[30:31], exec' if wave==64 else 's_mov_b32 s30, exec_lo']
    mem=[]
    for r in range(ROWS):
        i=[]
        for t in types: i+=ty(t)
        if cmp[0]=='m' and 'cmpst' in name and random.random()<.5:
            if 'buffer' in name: i[4 if 'x2' in name else 3:]=(i[0:2] if 'x2' in name else [i[0]])+i[5:]
            else: i[2:4]=i[0:2]
        i=(i+[0]*8)[:6]
        assert len(i)==6
        o=[ri(),ri()]
        if name.startswith('v_mac_legacy'): o[0]=rf32()
        if 'fmac_f16' in name: o[0]=rf16()|(o[0]&0xffff0000)
        base=r*16
        mem+=i+o+[0]*8
        prog+=['buffer_load_dwordx4 v[1:4], off, s[0:3], 0 offset:%d'%(base*4),'buffer_load_dwordx2 v[5:6], off, s[0:3], 0 offset:%d'%(base*4+16),'buffer_load_dwordx2 v[8:9], off, s[0:3], 0 offset:%d'%(base*4+24),'v_mov_b32 v10, v8','v_mov_b32 v11, v9','s_mov_b64 vcc, 0' if wave==64 else 's_mov_b32 vcc_lo, 0']
        prog+=['v_mov_b32 v12, 0','v_mov_b32 v13, 0']+[l.replace('{T}',str(base*4+56)) for l in lines]+['v_cndmask_b32 v14, 0, 1, vcc' if wave==64 else 'v_cndmask_b32 v14, 0, 1, vcc_lo','buffer_store_dwordx4 v[10:13], off, s[48:51], 0 offset:%d'%(base*4+32),'buffer_store_dword v14, off, s[48:51], 0 offset:%d'%(base*4+48)]
        rows.append((i,o))
    prog.append('s_endpgm')
    if wave==32: prog=[re.sub(r'\bvcc\b','vcc_lo',p) if not p.startswith('s_mov_b64') else p for p in prog]
    w=None;err=''
    for cpu in('gfx1030','gfx1013','gfx1011'):
        w=asm(prog,cpu)
        if isinstance(w,list): break
        err+=w[:300]
    if not isinstance(w,list): print('ASM FAIL',name,err[:160].replace('\n',' ')); continue
    out.append(';'.join([name.replace(';',','),str(wave),'1',' '.join('%x'%x for x in w),' '.join('%x'%x for x in mem)]))
    meta.append((name,rows,cmp,[ref(i,o) for i,o in rows]))
open('progs.txt','w').write('\n'.join(out)+'\n')
pickle.dump(meta,open('meta.pkl','wb'))
print(len(out),'programs')
