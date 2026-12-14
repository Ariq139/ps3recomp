"""Conservative, opt-in straight-line GPR promotion for generated C.

Only exact whole-register assignments with proven context-free integer RHSs
are accepted. All other lines (labels, branches, calls, memory, tracing,
architectural flags, preprocessor directives) are materialization barriers.
This is not a full CFG/liveness pass. Keep runs short to bound live registers.
"""
import re
from spu_cfg_entry_loads import dead_entry_registers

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
# Optional straight-line extension. These by-value helpers do not touch
# guest context, memory, channels or host FP status. Float comparisons use
# integer bit patterns even for SPU exponent-255 values. Do not admit
# conversion instructions (some emitted forms can halt) or synthesized
# SHUFB macros. The latter keep the original materialization boundary.
SPU_EXTRA_GPR = frozenset((
    "shufb", "ceqi", "cgti", "clgti", "shli", "shlhi", "roti", "rothi",
    "rotmi", "rotmhi", "shlqbyi", "rotqbyi", "shlqbii", "rotqbii",
    "fceq", "fcgt", "fcmeq", "fcmgt",
))
_SPU_EXTRA_PURE = frozenset("spu_" + n for n in SPU_EXTRA_GPR)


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


def _candidate(line, arch, float_regions=False, extra_spu=False):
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
        allowed = (_SPU_PURE | (_SPU_FLOAT_PURE if float_regions else frozenset())
                   | (_SPU_EXTRA_PURE if extra_spu else frozenset()))
        if not call or call[1] not in allowed:
            return None
        if call[1] in _SPU_EXTRA_PURE and not (
                isinstance(line, PureGprLine) and line.arch == "spu"
                and call[1] == "spu_" + line.mnemonic):
            return None
        args = [a.strip() for a in call[2].split(",")]
        if not all(_REG.fullmatch(a) or _INT.fullmatch(a) for a in args):
            return None
    return dest, rhs


def promote_register_regions(lines, arch, *, float_regions=False, max_run=8, extra_spu=False):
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
    if not 2 <= max_run <= 32 or ((float_regions or extra_spu) and arch!="spu"):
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

    whitelist = PPU_PURE_GPR if arch == "ppu" else (
        SPU_PURE_GPR | (SPU_FLOAT_GPR if float_regions else frozenset())
        | (SPU_EXTRA_GPR if extra_spu else frozenset()))
    for line in lines:
        eligible = (isinstance(line, PureGprLine) and line.arch == arch
                    and line.mnemonic in whitelist)
        candidate = _candidate(line, arch, float_regions, extra_spu) if eligible else None
        if candidate is None:
            flush()
            out.append(line)
        else:
            # The extension also makes decoded PC discontinuities explicit
            # boundaries, even when adjacent emitted text has no label.
            if extra_spu and run and line.guest_pc != run[-1][0].guest_pc + 4:
                flush()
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


def promote_spu_cfg_loops(lines, *, max_lines=64, max_regs=16, elide_entry_loads=False):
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
        dead = set()
        if elide_entry_loads:
            # Only the unconditional first-entry prefix, not later blocks.
            # The existing region validator has excluded external entries.
            prefix = []
            for line in lines[i + 1:end + 1]:
                if _CFG_LABEL.fullmatch(line) or _CFG_BRANCH.fullmatch(line):
                    break
                dest, rhs = _candidate(line, "spu")
                prefix.append((dest, [int(r) for r in _REG.findall(rhs)]))
            dead = dead_entry_registers(prefix)
        for r in sorted(reads | writes):
            if r in dead:
                out.append(f"        u128 _cfg{r};")
            else:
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


# Decoded non-record integer compares and carry arithmetic. These are the
# only extra architectural effects admitted to the PPU closed-region pass.
PPU_CFG_COMPARE = frozenset(("cmpwi", "cmpdi", "cmplwi", "cmpldi",
                            "cmpw", "cmpd", "cmplw", "cmpld"))
PPU_CFG_CARRY = frozenset(("adde", "addze", "subfe", "addc", "subfc",
                          "addme", "subfme", "subfze"))
PPU_CFG_GPR = PPU_PURE_GPR | PPU_CFG_COMPARE | PPU_CFG_CARRY
_PPU_CR_BRANCH = re.compile(
    r"\s*if \(\(\(\(ctx->cr >> (\d+)\) & 1\) == ([01])\)\) "
    r"goto (loc_[0-9A-Fa-f]{8});\s*")
_PPU_GOTO = re.compile(r"\s*goto (loc_[0-9A-Fa-f]{8});\s*")
_PPU_CMP = re.compile(
    r"\s*\{ (int64_t|uint64_t) a = \((?:u?int(?:32|64)_t)\)"
    r"ctx->gpr\[(\d+)\]; (int64_t|uint64_t) b = "
    r"\((?:u?int(?:32|64)_t)\)(?:ctx->gpr\[(\d+)\]|-?\d+); "
    r"uint32_t cr_val = \(\(a < b\) \? 8 : \(a > b\) \? 4 : 2\) "
    r"\| \(\(ctx->xer >> 31\) & 1u\); "
    r"ctx->cr = \(ctx->cr & ~\(0xFu << (\d+)\)\) \| \(cr_val << (\d+)\); \}\s*")
# Carry blocks are produced by the existing lifter from decoded non-OE,
# non-record instructions. Check every identifier and restrict writes to
# the exact two architectural fields permitted by this effect declaration.
_PPU_CARRY_WORDS = frozenset(("uint64_t", "uint32_t", "ca", "a", "b",
                             "s1", "co", "result", "R", "X", "N"))


def _ppu_cfg_effect(line):
    if not isinstance(line, PureGprLine) or line.arch != "ppu":
        return None
    regs = set(map(int, _REG.findall(line)))
    if any(r >= 32 for r in regs):
        return None
    if line.mnemonic in PPU_PURE_GPR:
        c = _candidate(line, "ppu")
        return (regs, {c[0]}, False, False) if c else None
    if line.mnemonic in PPU_CFG_COMPARE:
        m = _PPU_CMP.fullmatch(line)
        if m and m[1] == m[3] and m[5] == m[6] and int(m[5]) in range(0, 29, 4):
            return regs, set(), True, False
    if line.mnemonic in PPU_CFG_CARRY:
        m = re.fullmatch(r"\s*\{ .*ctx->xer = .*; ctx->gpr\[(\d+)\] = result; \}\s*", line)
        if not m:
            return None
        simple = _REG.sub("R", line).replace("ctx->xer", "X")
        simple = re.sub(r"(?<![\w])(?:0[xX][0-9a-fA-F]+|\d+)[uUlL]*(?![\w])", "N", simple)
        if (not set(re.findall(r"\b[A-Za-z_][A-Za-z_0-9]*\b", simple)) <= _PPU_CARRY_WORDS
                or not re.fullmatch(r"[\w\s{}();,=+~&|<>?:!-]+", simple)
                or "++" in simple or "--" in simple):
            return None
        return regs, {int(m[1])}, False, True
    return None


def promote_ppu_cfg_loops(lines, *, max_lines=96, max_regs=16):
    """Promote a bounded closed loop, including CR and XER when used.

    Only decoded effect declarations and exact generated shapes qualify.
    Internal entries from outside the region, indirect branches, calls,
    memory accesses, tracing and unknown effects force the original path.
    All possibly written architectural values are materialized on the sole
    fallthrough exit; the host compiler handles dead local assignments.
    """
    if not 2 <= max_lines <= 256 or not 1 <= max_regs <= 32:
        raise ValueError("invalid PPU CFG bounds")
    if re.search(r"\bgoto\s*\*|&&\s*loc_|rr_ppu_loc_", "\n".join(lines)):
        return lines
    incoming = {}
    for k, line in enumerate(lines):
        for target in re.findall(r"\bgoto\s+(loc_[0-9A-Fa-f]+)\s*;", line):
            incoming.setdefault(target, []).append(k)
    out, i = [], 0
    while i < len(lines):
        first = _CFG_LABEL.fullmatch(lines[i])
        if not first:
            out.append(lines[i]); i += 1; continue
        start = first[1]
        labels, edges, regs, written = {start}, set(), set(), set()
        cr_write = xer_write = False
        chosen = None
        for j in range(i+1, min(len(lines), i+max_lines)):
            line = lines[j]
            lab = _CFG_LABEL.fullmatch(line)
            cond = _PPU_CR_BRANCH.fullmatch(line)
            jump = _PPU_GOTO.fullmatch(line)
            if lab:
                if lab[1] in labels: break
                labels.add(lab[1])
            elif cond:
                if int(cond[1]) >= 32: break
                edges.add(cond[3])
                if (cond[3] == start and written and edges <= labels
                        and all(i <= k <= j for l in labels - {start}
                                for k in incoming.get(l, ()))):
                    chosen = (j, set(regs), set(written), cr_write, xer_write)
                    break
            elif jump:
                edges.add(jump[1])
            else:
                eff = _ppu_cfg_effect(line)
                if eff is None: break
                r, w, cr, xer = eff
                regs |= r; written |= w
                cr_write |= cr; xer_write |= xer
            if len(regs) > max_regs: break
        if chosen is None:
            out.append(lines[i]); i += 1; continue
        end, regs, written, cr_write, xer_write = chosen
        out.extend([lines[i], "    ; { /* closed PPU integer CFG loop */"])
        for r in sorted(regs):
            out.append(f"        uint64_t _pcfg{r} = ctx->gpr[{r}];")
        out += ["        uint32_t _pcfg_cr = ctx->cr;",
                "        uint32_t _pcfg_xer = ctx->xer;",
                f"rr_ppu_{start}: ;"]
        for line in lines[i+1:end+1]:
            lab = _CFG_LABEL.fullmatch(line)
            if lab:
                out.append(f"rr_ppu_{lab[1]}: ;")
                continue
            code = _REG.sub(lambda m: "_pcfg"+m[1], line)
            code = code.replace("ctx->cr", "_pcfg_cr").replace("ctx->xer", "_pcfg_xer")
            out.append(re.sub(r"\bgoto (loc_[0-9A-Fa-f]+);",
                              lambda m: "goto rr_ppu_"+m[1]+";", code))
        for r in sorted(written):
            out.append(f"        ctx->gpr[{r}] = _pcfg{r};")
        if cr_write: out.append("        ctx->cr = _pcfg_cr;")
        if xer_write: out.append("        ctx->xer = _pcfg_xer;")
        out.append("    }")
        i = end + 1
    return out
