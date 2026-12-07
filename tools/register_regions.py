"""Conservative, opt-in straight-line GPR promotion for generated C.

Only exact whole-register assignments with proven context-free integer RHSs
are accepted. All other lines (labels, branches, calls, memory, tracing,
architectural flags, preprocessor directives) are materialization barriers.
This is not a full CFG/liveness pass. Keep runs short to bound live registers.
"""
import re

_REG = re.compile(r"ctx->gpr\[(\d+)\]")
_ASSIGN = re.compile(r"\s*ctx->gpr\[(\d+)\] = ([^\n;]+);\s*")
_CAST = re.compile(r"\b(?:u?int(?:8|16|32|64)_t)\b")
_INT = re.compile(r"-?(?:0[xX][0-9a-fA-F]+|[0-9]+)[uUlL]*")
_SPU_CALL = re.compile(r"(spu_[a-z0-9]+)\(([^()]*)\)")
# By-value helpers in runtime/spu/spu_helpers.h; no guest context,
# memory, channel, floating-point or halt effects.
_SPU_PURE = frozenset("spu_" + n for n in (
    "a", "ah", "ai", "ahi", "sf", "sfh", "sfi", "sfhi",
    "and", "or", "xor", "nand", "nor", "andc", "orc", "eqv",
    "il", "ila", "ilh", "ilhu", "iohl", "andi", "ori", "xori",
    "ceq", "ceqh", "ceqb", "cgt", "cgth", "cgtb", "clgt",
    "clgth", "clgtb", "selb",
))
# Experimental extension: by-value exact single-precision helpers.
# Preserve statement order and materialize at all existing barriers.
_SPU_FLOAT_PURE = frozenset("spu_" + n for n in ("fa","fs","fm","fma","fms","fnms"))
SPU_FLOAT_GPR = frozenset(n[4:] for n in _SPU_FLOAT_PURE)


# Instruction-effect declarations: only non-record, non-OE PPU integer
# operations and by-value SPU integer helpers can establish eligibility.
# The generated C shape is a second independent check, not the source of
# permission. No instruction that can access memory, trap, update another
# architectural register, halt, or invoke context-aware code belongs here.
PPU_PURE_GPR = frozenset((
    "li", "lis", "addi", "addis", "add", "subf", "neg",
    "mr", "ori", "oris", "xori", "xoris", "and", "or", "xor",
    "nand", "nor", "eqv", "andc", "orc", "extsb", "extsh", "extsw",
))
SPU_PURE_GPR = frozenset(name[4:] for name in _SPU_PURE)


class PureGprLine(str):
    """One unchanged statement with provenance from the decoded instruction.

    The string-compatible interface lets legacy peepholes inspect statements.
    Rewriting/formatting a statement creates a plain str, conservatively
    discarding eligibility; moving the original object preserves provenance.
    Explicit pickle arguments preserve per-occurrence metadata in workers.
    """
    def __new__(cls, code, arch, guest_pc, mnemonic):
        obj = super().__new__(cls, code)
        obj.arch, obj.guest_pc, obj.mnemonic = arch, guest_pc, mnemonic
        return obj

    def __getnewargs__(self):
        return str(self), self.arch, self.guest_pc, self.mnemonic


def _candidate(line, arch, float_regions=False):
    m = _ASSIGN.fullmatch(line)
    if not m:
        return None
    dest, rhs = int(m[1]), m[2]
    limit = 32 if arch == "ppu" else 128
    if dest >= limit or any(int(r) >= limit for r in _REG.findall(rhs)):
        return None
    if arch == "ppu":
        # Only emitted integer expressions composed of registers, integral
        # casts, numeric literals and non-mutating arithmetic/bitwise tokens.
        # No helper calls, dereferences, division, state/flag access or comma.
        simple = _CAST.sub("T", _REG.sub("R", rhs))
        simple = re.sub(r"(?<![A-Za-z0-9_])(?:0[xX][0-9a-fA-F]+|[0-9]+)[uUlL]*(?![A-Za-z0-9_])",
                        "N", simple)
        if not re.fullmatch(r"[TRN\s()+*~&|^<>-]+", simple):
            return None
        if any(x in simple for x in ("++", "--", "&&", "||")):
            return None
        # Restrict multiplication to a binary operator, never pointer
        # dereference. The input is already well-formed lifter output.
        if re.search(r"(?:^|[(+\-~&|^<>])\s*\*", simple):
            return None
    else:
        call = _SPU_CALL.fullmatch(rhs)
        if not call or call[1] not in (_SPU_PURE | (_SPU_FLOAT_PURE if float_regions else frozenset())):
            return None
        args = [a.strip() for a in call[2].split(",")]
        if not all(_REG.fullmatch(a) or _INT.fullmatch(a) for a in args):
            return None
    return dest, rhs


def promote_register_regions(lines, arch, *, float_regions=False, max_run=8):
    """Promote runs of 2–8 assignments; always commit every written GPR.

    Only original PureGprLine occurrences from whitelisted decoded
    instructions are eligible. Rewritten or synthesized statements are
    barriers even if their text equals an eligible statement elsewhere.
    Reads before a first write remain reads of ctx. Once a local is assigned,
    later reads of that register use the local. Braces keep goto targets
    outside the lifetime of declarations. Do not change input statements
    beyond register substitution. Single statements retain original form.
    """
    if arch not in ("ppu", "spu"):
        raise ValueError(arch)
    if not 2 <= max_run <= 32 or (float_regions and arch!="spu"):
        raise ValueError("invalid register region options")
    typ = "uint64_t" if arch == "ppu" else "u128"
    out, run = [], []

    def flush():
        if len(run) < 2:
            out.extend(line for line, _, _ in run)
        else:
            out.append("    { /* straight-line GPR region */")
            defined = set()
            for _, dest, rhs in run:
                rhs = _REG.sub(lambda m: ("_rr" + m[1]
                               if int(m[1]) in defined else m[0]), rhs)
                decl = typ + " " if dest not in defined else ""
                out.append(f"        {decl}_rr{dest} = {rhs};")
                defined.add(dest)
            for dest in sorted(defined):
                out.append(f"        ctx->gpr[{dest}] = _rr{dest};")
            out.append("    }")
        run.clear()

    for line in lines:
        whitelist = PPU_PURE_GPR if arch == "ppu" else (
            SPU_PURE_GPR | (SPU_FLOAT_GPR if float_regions else frozenset()))
        eligible = (isinstance(line, PureGprLine) and line.arch == arch
                    and line.mnemonic in whitelist)
        candidate = _candidate(line, arch, float_regions) if eligible else None
        if candidate is None:
            flush()
            out.append(line)
        else:
            run.append((line, *candidate))
            if len(run) == max_run:
                flush()
    flush()
    return out


# Opt-in bounded closed CFG loop promotion. The entry label stays outside
# the local scope so any original incoming edge initializes the locals.
# All inner edges must stay in the region; no helper may observe ctx.
_CFG_LABEL = re.compile(r"\s*(loc_[0-9A-Fa-f]+):\s*")
_CFG_BRANCH = re.compile(
    r"\s*(?:if \((ctx->gpr\[(\d+)\]\._u(?:16|32)\[0\] (?:==|!=) 0)\) )?"
    r"goto (loc_[0-9A-Fa-f]+);\s*")


def promote_spu_cfg_loops(lines, *, max_lines=64, max_regs=16):
    """Keep integer GPRs local across closed internal branches and a backedge.

    Exact decoded pure-assignment provenance is required. Every written GPR
    is committed on fallthrough, so the compiler can eliminate dead local
    definitions without losing any externally observable architectural state.
    Unknown operations, gaps, external entries, calls, LS/channel access and
    interrupt-check statements are barriers. No floating-point reassociation.
    """
    if not 2 <= max_lines <= 128 or not 1 <= max_regs <= 32:
        raise ValueError("invalid CFG region bounds")
    # Generated direct goto labels are function-scoped. Reject exotic edges.
    joined = "\n".join(lines)
    if re.search(r"\bgoto\s*\*|&&\s*loc_|rr_cfg_loc_", joined):
        return lines
    incoming = {}
    for k, line in enumerate(lines):
        for target in re.findall(r"\bgoto\s+(loc_[0-9A-Fa-f]+)\s*;", line):
            incoming.setdefault(target, []).append(k)

    out, i = [], 0
    while i < len(lines):
        first = _CFG_LABEL.fullmatch(lines[i])
        if not first:
            out.append(lines[i])
            i += 1
            continue
        start = first[1]
        labels = {start}
        edges = set()
        reads, writes = set(), set()
        chosen = None
        for j in range(i + 1, min(len(lines), i + max_lines)):
            line = lines[j]
            label = _CFG_LABEL.fullmatch(line)
            branch = _CFG_BRANCH.fullmatch(line)
            if label:
                if label[1] in labels:
                    break
                labels.add(label[1])
            elif branch:
                if branch[2] is not None:
                    r = int(branch[2])
                    if r >= 128:
                        break
                    reads.add(r)
                edges.add(branch[3])
                if (branch[1] is not None and branch[3] == start
                        and writes and edges <= labels
                        and all(i <= k <= j for l in labels - {start}
                                for k in incoming.get(l, ()))):
                    if len(reads | writes) <= max_regs:
                        chosen = (j, set(labels), set(reads), set(writes))
                    break
            elif (isinstance(line, PureGprLine) and line.arch == "spu"
                    and line.mnemonic in SPU_PURE_GPR):
                candidate = _candidate(line, "spu")
                if candidate is None:
                    break
                dest, rhs = candidate
                writes.add(dest)
                reads.update(int(r) for r in _REG.findall(rhs))
            else:
                break
            if len(reads | writes) > max_regs:
                break
        if chosen is None:
            out.append(lines[i])
            i += 1
            continue
        end, labels, reads, writes = chosen
        out.extend([lines[i], "    ; { /* closed SPU integer CFG loop */"])
        for r in sorted(reads | writes):
            out.append(f"        u128 _cfg{r} = ctx->gpr[{r}];")
        out.append(f"rr_cfg_{start}: ;")
        for line in lines[i + 1:end + 1]:
            label = _CFG_LABEL.fullmatch(line)
            if label:
                out.append(f"rr_cfg_{label[1]}: ;")
            else:
                code = _REG.sub(lambda m: "_cfg" + m[1], line)
                code = re.sub(r"\bgoto (loc_[0-9A-Fa-f]+);",
                              lambda m: "goto rr_cfg_" + m[1] + ";", code)
                out.append(code)
        for r in sorted(writes):
            out.append(f"        ctx->gpr[{r}] = _cfg{r};")
        out.append("    }")
        i = end + 1
    return out
