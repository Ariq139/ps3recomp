"""Conservative opt-in rewrites of validated, promoted outlined SPU code."""
import json
import re
from pathlib import Path
from spu_const_shuffle import decode_control, word_permutation, _mask_words

FEATURES={'masks','fusion','loads','arithmetic','division','pair'}
REG=re.compile(r'kr(\d+)')
IMM=re.compile(r'-?(?:0x[0-9a-fA-F]+|\d+)')
ASSIGN=re.compile(r'\s*kr(\d+) = spu_([a-z0-9_]+)\(([^()]*)\);\s*')
PURE=set('a ai and andbi andi andc ceq ceqbi cgti clgt cflts csflt cuflt fa fs fm fma fms fnms fcgt fi frest frsqest il ila ilh ilhu mpya or ori rotm rotqby rotqbyi rotqmby rotqmbii selb sf sfi shl shlqby shufb xsbh xor'.split())

def load_plan(path):
    p=json.loads(Path(path).read_text(encoding='utf-8'))
    if not isinstance(p,dict) or set(p)-{'features','masks'}:
        raise ValueError('invalid geometry plan')
    fs=p.get('features')
    if not isinstance(fs,list) or not fs or any(not isinstance(x,str) or x not in FEATURES for x in fs) or len(fs)!=len(set(fs)):
        raise ValueError('invalid geometry features')
    masks={}
    if not isinstance(p.get('masks',{}),dict):
        raise ValueError('invalid mask map')
    for key,val in p.get('masks',{}).items():
        a=int(key,0)
        if not 0<=a<=0x3fff0 or a&15 or a in masks or not isinstance(val,str) or not re.fullmatch('[0-9a-fA-F]{32}',val):
            raise ValueError('invalid geometry mask')
        masks[a]=bytes.fromhex(val)
    return frozenset(fs),masks

def parse(line):
    m=ASSIGN.fullmatch(line)
    if not m: return None
    d,op,a=int(m[1]),m[2],[x.strip() for x in m[3].split(',')]
    if op=='ls_read128':
        if len(a)!=2 or a[0]!='ctx' or not re.fullmatch(r'(?:kr\d+\._u32\[0\] \+ )?-?(?:0x[0-9a-fA-F]+|\d+)',a[1]):
            return None
    elif op not in PURE or not all(REG.fullmatch(x) or IMM.fullmatch(x) for x in a):
        return None
    reads=set(map(int,REG.findall(m[3])))
    return (d,op,a,reads) if d<128 and all(r<128 for r in reads) else None

def reg(a):
    m=REG.fullmatch(a)
    return int(m[1]) if m else None

def mask_expr(m):
    return _mask_words(bytes(m[i^3] for i in range(16)))

def decoded(m):
    return ', '.join(_mask_words(x) for x in decode_control(m))

def stmt(d,rhs):
    return '    kr%d = %s;\n'%(d,rhs)

def half(m,h):
    p=h*8
    if any(s&0xc0!=0x80 for s in m[:p]+m[p+8:]): return None
    a,b=m[p:p+4],m[p+4:p+8]
    if a[0] not in (0,4,8,12) or b[0]!=a[0]+16: return None
    if a==bytes(range(a[0],a[0]+4)) and b==bytes(range(b[0],b[0]+4)): return a[0]//4

def complementary(m,n):
    z=lambda x:x&0xc0==0x80
    return all((not a&0x80 or z(a)) and (not b&0x80 or z(b)) and (z(a) or z(b)) for a,b in zip(m,n))

def block(lines,fs,masks):
    ins=[parse(l) for l in lines]
    out=list(lines)
    facts,defs,guesses,cache,expr={},{},{},{},{}
    removed=set()
    for i,x in enumerate(ins):
        if x is None: continue
        d,op,a,reads=x
        value=None
        if op in ('il','ila','ilh','ilhu') and len(a)==1 and IMM.fullmatch(a[0]):
            n=int(a[0],0)
            if op=='ilh': v=(n&65535).to_bytes(2,'big')*8
            else:
                n=n&0x3ffff if op=='ila' else (n&65535)<<16 if op=='ilhu' else n&0xffffffff
                v=n.to_bytes(4,'big')*4
            value=(v,False)
        elif op=='ori' and len(a)==2 and a[1]=='0':
            value=facts.get(reg(a[0]))
        elif op=='ls_read128' and IMM.fullmatch(a[1]):
            addr=int(a[1],0)&0x3fff0
            if addr in masks: value=(masks[addr],True)
            if 'loads' in fs and addr in cache:
                out[i]=stmt(d,'spu_ls_forward_allowed(ctx) ? kr%d : spu_ls_read128(ctx, %s)'%(cache[addr],a[1]))
        if op=='shufb' and len(a)==3 and all(REG.fullmatch(t) for t in a):
            fact=facts.get(reg(a[2]))
            if fact:
                m,guarded=fact
                guesses[i]=m
                if 'masks' in fs:
                    word=word_permutation(m)
                    if word:
                        src,imm=word
                        out[i]=stmt(d,'SPU_GEOM_WORD(%s, %s, %d, %s)'%(', '.join(a),a[src],imm,mask_expr(m)))
                    else:
                        out[i]=stmt(d,'spu_geom_mask(%s, %s, %s)'%(', '.join(a),mask_expr(m),decoded(m)))
        if 'fusion' in fs and op=='or' and len(a)==2:
            sites=[defs.get(reg(t)) for t in a]
            if sites[0]!=sites[1] and all(j in guesses and j not in removed for j in sites):
                ma,mb=(guesses[j] for j in sites)
                def dead(r):
                    if d==r: return True
                    for x2 in ins[i+1:]:
                        if x2 is None: continue
                        if r in x2[3]: return False
                        if x2[0]==r: return True
                    return False
                def movable(j):
                    dest,_,_,inputs=ins[j]
                    return dest not in inputs and dead(dest) and all(
                        x2 is None or (dest not in x2[3] and x2[0]!=dest and x2[0] not in inputs)
                        for x2 in ins[j+1:i])
                if complementary(ma,mb) and all(movable(j) for j in sites):
                    aa,bb=(ins[j][2] for j in sites)
                    lo,hi=half(ma,0),half(mb,1)
                    if lo is None or hi is None:
                        lo,hi=half(mb,0),half(ma,1)
                        if lo is not None and hi is not None: aa,bb,ma,mb=bb,aa,mb,ma
                    if lo is not None and hi is not None:
                        rhs='spu_geom_pack(%s, %s, %s, %s, %d, %d)'%(', '.join(aa),', '.join(bb),mask_expr(ma),mask_expr(mb),lo,hi)
                    else:
                        rhs='spu_geom_fuse(%s, %s, %s, %s, %s, %s)'%(', '.join(aa),', '.join(bb),mask_expr(ma),mask_expr(mb),decoded(ma),decoded(mb))
                    out[i]=stmt(d,rhs)
                    for j in sites:
                        out[j]='    /* fused dead shuffle */;\n'
                        removed.add(j)
        if 'arithmetic' in fs and op in ('fma','fms') and len(a)==3 and facts.get(reg(a[2]))==(bytes(16),False):
            out[i]=stmt(d,'spu_fm(%s, %s) /* zero addend */'%tuple(a[:2]))
        key=(op,tuple(a))
        if 'arithmetic' in fs and op=='rotqmby' and key in expr:
            out[i]=stmt(d,'kr%d /* repeated rotate */'%expr[key])
        facts.pop(d,None)
        cache={k:v for k,v in cache.items() if v!=d}
        expr={k:v for k,v in expr.items() if v!=d and d not in {reg(t) for t in k[1]}}
        if value is not None: facts[d]=value
        if op=='ls_read128' and IMM.fullmatch(a[1]): cache[int(a[1],0)&0x3fff0]=d
        if op=='rotqmby' and d not in reads: expr[key]=d
        defs[d]=i
    return out

def division(code):
    lines=code.splitlines(keepends=True)
    core=[(i,l.strip()) for i,l in enumerate(lines) if l.strip() and not re.fullmatch(r'\s*/\* nop \*/;\s*',l)]
    jump=re.fullmatch(r'goto (loc_[0-9A-Fa-f]+);',core[0][1]) if len(core)>=10 else None
    if not jump or core[1][1]!=jump[1]+':': raise ValueError('division requires exact head-entry loop')
    ins=[parse(l) for _,l in core[2:9]]
    if any(x is None for x in ins): raise ValueError('division requires canonical assignments')
    t,m,c,f,b,q,r=[x[0] for x in ins]
    R=lambda x:'kr%d'%x
    expected=[('or',[R(q),R(m)]),('rotqmbii',[R(m),'-1']),('clgt',[R(b),R(r)]),
              ('sf',[R(b),R(r)]),('rotqmbii',[R(b),'-1']),('selb',[R(t),R(q),R(c)]),('selb',[R(f),R(r),R(c)])]
    if len({t,m,c,f,b,q,r})!=7 or [(x[1],x[2]) for x in ins]!=expected or core[9][1]!='if (%s._u32[0] != 0) goto %s;'%(R(m),jump[1]) or any('goto ' in l or re.match(r'loc_',l) for _,l in core[10:]):
        raise ValueError('unsupported restoring division loop')
    args=', '.join('&'+R(x) for x in (q,r,m,b,t,c,f))
    lines[core[0][0]]=('    unsigned geom_div_iterations = spu_geom_divide(%s);\n'
        '    if (geom_div_iterations) goto geom_div_done;\n'%args)+lines[core[0][0]]
    lines[core[9][0]]+='geom_div_done:;\n'
    return ''.join(lines)

def optimize(code,plan):
    fs,masks=plan
    if 'division' in fs:
        if len(fs)!=1: raise ValueError('division must be a separate experiment')
        return division(code)
    out,run=[],[]
    for l in code.splitlines(keepends=True):
        if parse(l) is not None or not l.strip() or re.fullmatch(r'\s*/\* (?:nop|branch hint \(ignored\)) \*/;\s*',l):
            run.append(l)
        else:
            out.extend(block(run,fs,masks));run=[];out.append(l)
    out.extend(block(run,fs,masks))
    return ''.join(out)
