"""Proven adjacent PPU memory runs. No widening of guest atomic accesses."""
import re
from register_regions import PureGprLine

_VMX_MNEMONICS=frozenset(("lvx","lvxl","stvx","stvxl"))
MEMORY_MNEMONICS=frozenset(("lwz","ld","stw","std","lfs","lfd","stfs","stfd")) | _VMX_MNEMONICS
_LOAD=re.compile(r"\s*ctx->gpr\[(\d+)\] = vm_read(32|64)\(ctx->gpr\[(\d+)\] \+ (-?(?:0[xX][0-9a-fA-F]+|[0-9]+))\);\s*")
_STORE=re.compile(r"\s*vm_write(32|64)\(ctx->gpr\[(\d+)\] \+ (-?(?:0[xX][0-9a-fA-F]+|[0-9]+)), ctx->gpr\[(\d+)\]\);\s*")

# Match the exact emitted conversion/copy sequences, not arbitrary C.
_FLOAD32=re.compile(r"\s*\{ uint32_t tmp = vm_read32\(ctx->gpr\[(\d+)\] \+ (-?\d+)\); float ftmp; memcpy\(&ftmp, &tmp, 4\); ctx->fpr\[(\d+)\] = ftmp; \}\s*")
_FLOAD64=re.compile(r"\s*\{ uint64_t tmp = vm_read64\(ctx->gpr\[(\d+)\] \+ (-?\d+)\); memcpy\(&ctx->fpr\[(\d+)\], &tmp, 8\); \}\s*")
_FSTORE32=re.compile(r"\s*\{ float ftmp = \(float\)ctx->fpr\[(\d+)\]; uint32_t tmp; memcpy\(&tmp, &ftmp, 4\); vm_write32\(ctx->gpr\[(\d+)\] \+ (-?\d+), tmp\); \}\s*")
_FSTORE64=re.compile(r"\s*\{ uint64_t tmp; memcpy\(&tmp, &ctx->fpr\[(\d+)\], 8\); vm_write64\(ctx->gpr\[(\d+)\] \+ (-?\d+), tmp\); \}\s*")

def _memory(line):
    if not isinstance(line,PureGprLine) or line.arch!="ppu" or line.mnemonic not in MEMORY_MNEMONICS: return None
    fp={"lfs":(_FLOAD32,"load",32),"lfd":(_FLOAD64,"load",64),
        "stfs":(_FSTORE32,"store",32),"stfd":(_FSTORE64,"store",64)}.get(line.mnemonic)
    if fp:
        pattern,op,width=fp
        m=pattern.fullmatch(line)
        if not m: return None
        if op=="load": base,off,reg=map(int,m.groups())
        else: reg,base,off=map(int,m.groups())
        if not 1<=base<32 or not 0<=reg<32: return None
        return op,width,base,off,reg,"fp"
    m=_LOAD.fullmatch(line)
    if m:
        reg,width,base,off=m.groups()
        op="load"
    else:
        m=_STORE.fullmatch(line)
        if not m: return None
        width,base,off,reg=m.groups()
        op="store"
    width,base,reg=int(width),int(base),int(reg)
    if base<1 or base>=32 or reg>=32 or (op=="load" and reg==base): return None
    if line.mnemonic!={("load",32):"lwz",("load",64):"ld",("store",32):"stw",("store",64):"std"}[op,width]: return None
    return op,width,base,int(off,0),reg,"gpr"

# Exact indexed VMX addresses, including rA=0's literal-zero rule.
# No vector access widening, memory-value forwarding, or GPR updates.
_VMX_EA=r"(ctx->gpr\[\d+\]|\(ctx->gpr\[\d+\] \+ ctx->gpr\[\d+\]\))"
_VMX_LOAD=re.compile(r"\s*\{ uint64_t ea = \("+_VMX_EA+r"\) & ~0xFULL; vm_raw_ld16\(&ctx->vr\[(\d+)\], ea\); \}\s*")
_VMX_STORE=re.compile(r"\s*\{ uint64_t ea = \("+_VMX_EA+r"\) & ~0xFULL; vm_raw_st16\(ea, &ctx->vr\[(\d+)\]\); \}\s*")

def _vmx_access(line):
    if not isinstance(line,PureGprLine) or line.arch!="ppu" or line.mnemonic not in _VMX_MNEMONICS:
        return None
    load=line.mnemonic.startswith("l")
    m=(_VMX_LOAD if load else _VMX_STORE).fullmatch(line)
    if not m or int(m[2])>=32 or any(int(r)>=32 for r in re.findall(r"gpr\[(\d+)\]",m[1])):
        return None
    return m[1],int(m[2]),load

def _vmx_run(lines,i):
    first=_vmx_access(lines[i])
    if first is None: return None
    ea=first[0]
    j=i
    body=[]
    while j<min(i+8,len(lines)):
        a=_vmx_access(lines[j])
        if a is None or a[0]!=ea or lines[j].guest_pc!=lines[i].guest_pc+4*(j-i): break
        _,reg,load=a
        body.append(f"vm_raw_ld16(&ctx->vr[{reg}], _vmx_ea);" if load else
                    f"vm_raw_st16(_vmx_ea, &ctx->vr[{reg}]);")
        j+=1
    if j-i<2: return None
    # The guest VM is separate from the architectural context. Check
    # that the accessed quadword does not alias it before reusing the
    # address across stores, even in unusual host-side fixture layouts.
    return j,["{ /* adjacent indexed VMX address reuse */",
              "#if !defined(PPU_NO_INLINE_LOADS) && !defined(PPU_NO_INLINE_STORES)",
              f"const uint64_t _vmx_ea=({ea}) & ~0xFULL;",
              "const uintptr_t _vmx_p=(uintptr_t)(vm_base+(uint32_t)_vmx_ea);",
              "const uintptr_t _vmx_c=(uintptr_t)ctx;",
              "if ((_vmx_p>=_vmx_c && _vmx_p-_vmx_c>=sizeof(*ctx)) ||",
              "    (_vmx_p<_vmx_c && _vmx_c-_vmx_p>=16u)) {",
              *body,"} else","#endif","{",*[str(x).strip() for x in lines[i:j]],"}","}"]

def fuse_adjacent_memory(lines):
    result=[]
    i=0
    while i<len(lines):
        vmx=_vmx_run(lines,i)
        if vmx is not None:
            i,body=vmx
            result.extend(body)
            continue
        a=_memory(lines[i])
        if a is None: result.append(lines[i]);i+=1;continue
        op,width,base,off,reg,bank=a
        stride=width//8
        run=[reg]
        j=i+1
        while j<min(i+8,len(lines)):
            b=_memory(lines[j])
            if b is None or b[:3]!=a[:3] or b[5]!=bank or b[3]!=off+stride*(j-i) or lines[j].guest_pc!=lines[i].guest_pc+4*(j-i): break
            run.append(b[4]);j+=1
        if len(run)<2: result.append(lines[i]);i+=1;continue
        total=len(run)*stride
        cond="!defined(PPU_NO_INLINE_LOADS)"
        if op=="store": cond+=" && !defined(PPU_NO_INLINE_STORES)"
        result.extend(["{ /* adjacent PPU memory run: original word order */",
                       "#if "+cond,
                       f"const uint32_t _run_ea=(uint32_t)(ctx->gpr[{base}] + ({off}));"])
        if op=="load":
            check=f"vm_mm_ok(&_mm,_run_ea,{total}u)"
        else:
            check=f"vm_mm_in(_mm.st_span,_run_ea,{total}u)"
        if width==32:
            special="poll" if op=="load" else "put"
            check+=f" && !(_mm.{special}>=_run_ea && _mm.{special}-_run_ea<{total}u)"
        result.append(f"if (!(_run_ea&{stride-1}u) && {check}) {{")
        for k,r in enumerate(run):
            at=f"_run_ea+{k*stride}u"
            if op=="load":
                value=f"__builtin_bswap{width}(__atomic_load_n((const uint{width}_t*)(_mm.vb+{at}),__ATOMIC_RELAXED))"
                if bank=="gpr":
                    result.append(f"    ctx->gpr[{r}]={value};")
                elif width==32:
                    result.append(f"    {{ uint32_t tmp={value}; float ftmp; memcpy(&ftmp,&tmp,4); ctx->fpr[{r}]=ftmp; }}")
                else:
                    result.append(f"    {{ uint64_t tmp={value}; memcpy(&ctx->fpr[{r}],&tmp,8); }}")
            else:
                # Keep the per-access reservation/watch checks and original
                # fallback, rather than widening stores or caching coherence.
                result.extend(["    {",f"    const uint32_t _at={at};"])
                value=f"ctx->gpr[{r}]"
                if bank=="fp":
                    if width==32:
                        result.append(f"    float ftmp=(float)ctx->fpr[{r}]; uint32_t tmp; memcpy(&tmp,&ftmp,4);")
                    else:
                        result.append(f"    uint64_t tmp; memcpy(&tmp,&ctx->fpr[{r}],8);")
                    value="tmp"
                result.extend(["    const unsigned char* _bits=__atomic_load_n(&g_spu_coh_bits,__ATOMIC_ACQUIRE);",
                               "    const uint32_t _line=_at>>7;",
                               "    if ((g_barrier_sync_watch|g_null_sweep_hi) ||",
                               "        (_bits && (__atomic_load_n(&_bits[_line>>3],__ATOMIC_ACQUIRE)&(1u<<(_line&7u)))))",
                               f"        vm_write{width}(_at,{value});",
                               f"    else __atomic_store_n((uint{width}_t*)(_mm.vb+_at),__builtin_bswap{width}((uint{width}_t){value}),__ATOMIC_RELAXED);",
                               "    }"])
        result.extend(["} else","#endif","{",*[str(x).strip() for x in lines[i:j]],"}","}"])
        i=j
    return result
