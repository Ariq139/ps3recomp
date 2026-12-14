"""Bounded register promotion across ordered private local-store accesses.

This pass never forwards or eliminates an LS access. The fast arm requires
probes compiled out and the existing private-job/interrupt guard. Preserve
all architectural writes on exit and the original slow-arm statements.
"""
import re
from register_regions import PureGprLine, SPU_PURE_GPR, SPU_EXTRA_GPR, _candidate

_REG = re.compile(r"ctx->gpr\[(\d+)\]")
_R32 = r"ctx->gpr\[\d+\]\._u32\[0\]"
_INT = r"-?(?:0[xX][0-9a-fA-F]+|\d+)"
_ADDRESS = re.compile(rf"(?:{_INT}|{_R32} \+ (?:{_INT}|{_R32}))")
_LOAD = re.compile(r"\s*ctx->gpr\[(\d+)\] = spu_ls_read128\(ctx, ([^,;]+)\);\s*")
_STORE = re.compile(r"\s*spu_ls_write128\(ctx, ([^,;]+), ctx->gpr\[(\d+)\]\);\s*")
LS_GPR_MNEMONICS = frozenset(("lqd", "lqa", "lqr", "lqx", "stqd", "stqa", "stqr", "stqx"))


def _effect(line, extra_spu):
    if not isinstance(line, PureGprLine) or line.arch != "spu":
        return None
    if any(int(r) >= 128 for r in _REG.findall(line)):
        return None
    if line.mnemonic in LS_GPR_MNEMONICS:
        load = line.mnemonic.startswith("l")
        m = (_LOAD if load else _STORE).fullmatch(line)
        if not m:
            return None
        dest, addr = (int(m[1]), m[2]) if load else (None, m[1])
        if not _ADDRESS.fullmatch(addr):
            return None
        if load:
            return dest, f"spu_ls_read128(ctx, {addr})", True
        return None, f"spu_ls_write128(ctx, {addr}, ctx->gpr[{m[2]}])", True
    if line.mnemonic not in SPU_PURE_GPR | (SPU_EXTRA_GPR if extra_spu else frozenset()):
        return None
    candidate = _candidate(line, "spu", extra_spu=extra_spu)
    return (*candidate, False) if candidate else None


def promote_spu_ls_gpr_regions(lines, *, extra_spu=False, max_run=16, max_regs=16):
    """Only contiguous proven integer/LS statements with useful local reuse.

    Do not cross labels, calls, untagged or rewritten text, PC gaps, or
    channel/interrupt checks. No memory alias inference: all reads/writes
    execute with the original addresses and ordering, including overlapping
    addresses, wrapping and register/address aliases.
    """
    if not 4 <= max_run <= 32 or not 2 <= max_regs <= 32:
        raise ValueError("invalid LS GPR region bounds")
    out, i = [], 0
    while i < len(lines):
        run, regs, defs = [], set(), {}
        accesses = useful = pure = 0
        chosen = 0
        for j in range(i, min(i + max_run, len(lines))):
            line = lines[j]
            effect = _effect(line, extra_spu)
            if effect is None or (j != i and line.guest_pc != lines[j-1].guest_pc + 4):
                break
            dest, rhs, ls = effect
            reads = set(map(int, _REG.findall(rhs)))
            involved = reads | ({dest} if dest is not None else set())
            if len(regs | involved) > max_regs:
                break
            regs |= involved
            # A useful read is of a local defined by an LS load, used by
            # an LS operation, or carried across at least one LS access.
            useful += sum(r in defs and (ls or defs[r][0] or defs[r][1] != accesses)
                          for r in reads)
            accesses += ls
            pure += not ls
            if dest is not None:
                defs[dest] = (ls, accesses)
            run.append(effect)
            if len(run) >= 4 and accesses >= 2 and pure and useful >= 2:
                chosen = len(run)
        if not chosen:
            out.append(lines[i]); i += 1
            continue
        out.extend(["    { /* bounded private LS/GPR region */",
                    "        if (!SPU_LS_PROBES && spu_ls_forward_allowed(ctx)) {"])
        written = set()
        for dest, rhs, _ in run[:chosen]:
            rhs = _REG.sub(lambda m: "_lsg" + m[1] if int(m[1]) in written else m[0], rhs)
            if dest is None:
                out.append(f"            {rhs};")
            else:
                decl = "u128 " if dest not in written else ""
                out.append(f"            {decl}_lsg{dest} = {rhs};")
                written.add(dest)
        for dest in sorted(written):
            out.append(f"            ctx->gpr[{dest}] = _lsg{dest};")
        out.append("        } else {")
        out.extend("            " + str(line).strip() for line in lines[i:i+chosen])
        out.extend(["        }", "    }"])
        i += chosen
    return out
