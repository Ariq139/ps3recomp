"""Provenance-gated straight-line SPU transforms.

The decoder supplies tagged statements. Labels, gaps, synthesized text,
uncertain operands and side effects terminate matches.
"""
import re
from register_regions import PureGprLine, SPU_PURE_GPR, SPU_FLOAT_GPR, _candidate

_CHANNELS = {
    "16": "mfc_lsa", "MFC_LSA": "mfc_lsa",
    "17": "mfc_eah", "MFC_EAH": "mfc_eah",
    "18": "mfc_eal", "MFC_EAL": "mfc_eal",
    "19": "mfc_size", "MFC_Size": "mfc_size",
    "20": "mfc_tag", "MFC_TagID": "mfc_tag",
    "21": "cmd", "MFC_Cmd": "cmd",
}
_WR = re.compile(r"\s*spu_wrch\(ctx, (\w+), ctx->gpr\[(\d+)\]\);\s*")
_STORE = re.compile(r"\s*spu_ls_write128\(ctx, ([^,;]+), ctx->gpr\[(\d+)\]\);\s*")
_LOAD = re.compile(r"\s*ctx->gpr\[(\d+)\] = spu_ls_read128\(ctx, ([^,;]+)\);\s*")
_ADDR = re.compile(r"(?:ctx->gpr\[(\d+)\]\._u32\[0\] \+ )?(-?(?:0[xX][\da-fA-F]+|\d+))")
_FMA = re.compile(r"\s*ctx->gpr\[(\d+)\] = spu_(fma|fms|fnms)\(ctx->gpr\[(\d+)\], ctx->gpr\[(\d+)\], ctx->gpr\[(\d+)\]\);\s*")
REGION_MNEMONICS = frozenset(("wrch","lqd","stqd","lqa","stqa","lqr","stqr")) | SPU_PURE_GPR | SPU_FLOAT_GPR

def _tag(line, allowed):
    return isinstance(line,PureGprLine) and line.arch=="spu" and line.mnemonic in allowed

def _next(lines,i,j):
    return j<len(lines) and isinstance(lines[i],PureGprLine) and isinstance(lines[j],PureGprLine) and lines[j].guest_pc==lines[i].guest_pc+4*(j-i)

def _wr(line):
    if not _tag(line,("wrch",)): return None
    m=_WR.fullmatch(line)
    if not m or m[1] not in _CHANNELS or int(m[2])>=128: return None
    return _CHANNELS[m[1]],int(m[2])

def _dma(lines,i):
    fields=[]
    j=i
    while j<len(lines) and (j==i or _next(lines,i,j)):
        v=_wr(lines[j])
        if v is None: return None
        field,reg=v
        if field=="cmd":
            if not {"mfc_lsa","mfc_eal","mfc_size","mfc_tag"}.issubset({x[0] for x in fields}):
                return None
            body=["{ /* fused MFC latches; command remains ordered */",
                  "    if (spu_mfc_setup_fast_allowed(ctx)) {"]
            for name,r in fields:
                rhs=f"ctx->gpr[{r}]._u32[0]"
                if name=="mfc_tag": rhs+=" & 31u"
                body.append(f"        ctx->{name} = {rhs};")
            body.append("    } else {")
            body.extend("        "+str(line).strip() for line in lines[i:j])
            body.extend(["    }","    "+str(lines[j]).strip(),"}"])
            return j+1,body
        if field in {x[0] for x in fields}: return None
        fields.append(v)
        j+=1
    return None

def _address(expr):
    m=_ADDR.fullmatch(expr)
    if not m: return None
    base=int(m[1]) if m[1] is not None else None
    if base is not None and base>=128: return None
    try: offset=int(m[2],0)
    except ValueError: return None
    # The accessor masks and aligns. For base-relative expressions only
    # identical displacement is proven; the base may be unaligned.
    return base, (offset&0x3fff0) if base is None else offset

def _ls(lines,i):
    first=lines[i]
    write=_tag(first,("stqd","stqa","stqr"))
    if write:
        m=_STORE.fullmatch(first)
        if not m: return None
        expr,reg=m[1],int(m[2])
    elif _tag(first,("lqd","lqa","lqr")):
        m=_LOAD.fullmatch(first)
        if not m: return None
        reg,expr=int(m[1]),m[2]
    else: return None
    addr=_address(expr)
    if addr is None or reg>=128 or (not write and addr[0]==reg): return None
    j=i+1
    # At most four intervening proven pure assignments, no base clobber.
    while _next(lines,i,j) and j-i<=5:
        line=lines[j]
        if _tag(line,("lqd","lqa","lqr")):
            m=_LOAD.fullmatch(line)
            if not m or int(m[1])>=128 or _address(m[2])!=addr: return None
            body=["{ /* private LS value forwarding */",str(first).strip(),
                  f"    const u128 _ls_saved = ctx->gpr[{reg}];"]
            body.extend("    "+str(l).strip() for l in lines[i+1:j])
            body.extend(["    if (spu_ls_forward_allowed(ctx))",
                         f"        ctx->gpr[{m[1]}] = _ls_saved;",
                         "    else","        "+str(line).strip(),"}"])
            return j+1,body
        if not _tag(line,SPU_PURE_GPR|SPU_FLOAT_GPR): return None
        candidate=_candidate(line,"spu",True)
        if candidate is None or candidate[0]==addr[0]: return None
        j+=1
    return None

def _ls_disjoint(a,b):
    """Prove distinct aligned 16-byte LS blocks, including modulo-256K wrap.

    Only identical stable bases (or two absolute addresses) qualify.
    A multiple-of-16 displacement difference has the same alignment for
    every possible base. Different bases and unaligned differences may alias.
    """
    if a[0] != b[0]:
        return False
    delta = (a[1] - b[1]) & 0x3ffff
    return bool(delta and not (delta & 15))

def _ls_region(lines,i):
    """Bounded straight-line multi-address LS forwarding. Preserve every
    store and first read; retain only facts proven disjoint from a store,
    and invalidate base-relative facts whenever their base is written."""
    if not _tag(lines[i],("lqd","lqa","lqr","stqd","stqa","stqr")): return None
    facts={}
    fast=[]
    used=0
    end=i
    last_forward=i
    for j in range(i,min(i+32,len(lines))):
        if not _next(lines,i,j): break
        line=lines[j]
        if _tag(line,("stqd","stqa","stqr")):
            m=_STORE.fullmatch(line)
            if not m or int(m[2])>=128: break
            addr=_address(m[1])
            if addr is None: break
            facts={a:v for a,v in facts.items() if _ls_disjoint(a,addr)}
            fast.append(str(line).strip())
            name=f"_ls_region_{j-i}"
            fast.append(f"const u128 {name} = ctx->gpr[{m[2]}];")
            facts[addr]=name
        elif _tag(line,("lqd","lqa","lqr")):
            m=_LOAD.fullmatch(line)
            if not m or int(m[1])>=128: break
            dest=int(m[1]); addr=_address(m[2])
            if addr is None: break
            saved=facts.get(addr)
            if saved is not None:
                fast.append(f"ctx->gpr[{dest}] = {saved};")
                used+=1
                last_forward=j
            else:
                fast.append(str(line).strip())
                if addr[0]!=dest:
                    saved=f"_ls_region_{j-i}"
                    fast.append(f"const u128 {saved} = ctx->gpr[{dest}];")
                    facts[addr]=saved
            facts={a:v for a,v in facts.items() if a[0]!=dest}
        elif _tag(line,SPU_PURE_GPR|SPU_FLOAT_GPR):
            candidate=_candidate(line,"spu",True)
            if candidate is None: break
            fast.append(str(line).strip())
            facts={a:v for a,v in facts.items() if a[0]!=candidate[0]}
        else: break
        end=j+1
    # Leave the existing small two-access peephole its original cases.
    if not used or (used==1 and last_forward-i<=5): return None
    return end,["{ /* bounded private LS region */",
                "    if (spu_ls_forward_allowed(ctx)) {",
                *["        "+x for x in fast],
                "    } else {",
                *["        "+str(x).strip() for x in lines[i:end]],
                "    }","}"]

def _pair(lines,i):
    if not _next(lines,i,i+1): return None
    if not all(_tag(line,("fma","fms","fnms")) for line in lines[i:i+2]): return None
    a,b=(_FMA.fullmatch(line) for line in lines[i:i+2])
    if not a or not b or a[2]!=b[2] or a[1]==b[1] or a[1] in b.groups()[2:]: return None
    if any(int(r)>=128 for m in (a,b) for r in (m[1],*m.groups()[2:])): return None
    op={"fma":0,"fms":1,"fnms":2}[a[2]]
    args=", ".join(f"ctx->gpr[{r}]" for m in (a,b) for r in m.groups()[2:])
    return i+2,["{ /* independent FMA pair */",
                f"    const spu_fma_pair_result _pair = spu_fma_pair({op}, {args});",
                f"    ctx->gpr[{a[1]}] = _pair.first;",
                f"    ctx->gpr[{b[1]}] = _pair.second;","}"]

def optimize_spu_regions(lines,*,dma=False,ls=False,pair=False,ls_region=False):
    result=[]
    i=0
    while i<len(lines):
        found=None
        for enabled,fn in ((dma,_dma),(ls_region,_ls_region),(ls,_ls),(pair,_pair)):
            if enabled:
                found=fn(lines,i)
                if found is not None: break
        if found is None:
            result.append(lines[i])
            i+=1
        else:
            i,body=found
            result.extend(body)
    return result
