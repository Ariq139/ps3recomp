"""Extra by-value SPU helper eligibility and generated-dataflow checks."""
import random
import re
import unittest
from register_regions import PureGprLine, SPU_EXTRA_GPR, promote_register_regions


def line(pc, op, dest, args):
    return PureGprLine(f"    ctx->gpr[{dest}] = spu_{op}({', '.join(args)});", "spu", pc, op)


def reg(n):
    return f"ctx->gpr[{n}]"


class ExtraRegionsTest(unittest.TestCase):
    def test_shuffles_and_compares(self):
        a = line(0x1000, "shufb", 3, [reg(1), reg(2), reg(4)])
        b = line(0x1004, "shufb", 5, [reg(3), reg(2), reg(4)])
        c = line(0x1008, "fcgt", 6, [reg(3), reg(5)])
        original = [a,b,c]
        self.assertEqual(promote_register_regions(original, "spu"), original)
        out = "\n".join(promote_register_regions(original, "spu", extra_spu=True))
        self.assertIn("_rr5 = spu_shufb(_rr3, ctx->gpr[2], ctx->gpr[4]);", out)
        self.assertIn("_rr6 = spu_fcgt(_rr3, _rr5);", out)
        for r in (3,5,6):
            self.assertIn(f"ctx->gpr[{r}] = _rr{r};", out)
        for barrier in (
            "loc_00001004:", "    spu_wrch(ctx, 1, ctx->gpr[3]);", str(b),
            PureGprLine(str(b), "spu", 0x1004, "ai"),
            PureGprLine("    ctx->gpr[5] = SPU_SHUFB_CONST(ctx->gpr[1], ctx->gpr[2], ctx->gpr[4], mask);", "spu", 0x1004, "shufb"),
            line(0x1004,"cflts",5,[reg(3),"0"]),
            line(0x1004,"shufb",128,[reg(1),reg(2),reg(4)]),
        ):
            sequence = [a,barrier,line(0x100c,"fcgt",6,[reg(3),reg(5)])]
            self.assertEqual(promote_register_regions(sequence,"spu",extra_spu=True),sequence)
        gap = [a,line(0x1008,"shufb",5,[reg(3),reg(2),reg(4)])]
        self.assertEqual(promote_register_regions(gap,"spu",extra_spu=True),gap)

    def test_randomized_dataflow(self):
        # Exercise register aliases and run boundaries. Abstract deterministic
        # pure functions check register substitution/commit, not ISA math.
        rng = random.Random(20489)
        reg_token = re.compile(r"ctx->gpr\[(\d+)\]|_rr(\d+)|(-?\d+)")
        assign = re.compile(r"\s*(?:u128 )?(ctx->gpr\[\d+\]|_rr\d+) = (.+);")
        call = re.compile(r"spu_(\w+)\((.*)\)")
        ops = sorted(SPU_EXTRA_GPR | {"a","or","ai"})
        unary_imm = {"shli","shlhi","roti","rothi","rotmi","rotmhi","shlqbyi","rotqbyi","shlqbii","rotqbii","ceqi","cgti","clgti","ai"}

        def evaluate(lines, initial):
            state, locals_ = initial[:], {}
            def read(token):
                m = reg_token.fullmatch(token)
                assert m, token
                return state[int(m[1])] if m[1] is not None else locals_[int(m[2])] if m[2] is not None else int(m[3])
            for text in lines:
                match = assign.fullmatch(text)
                if not match:
                    continue
                dst, expr = match.groups()
                f = call.fullmatch(expr)
                if f:
                    values = [read(v.strip()) for v in f[2].split(",")]
                    result = ops.index(f[1]) + 1
                    for value in values:
                        result = (result*0x9e3779b1 + value) & 0xffffffff
                else:
                    result = read(expr)
                m = reg_token.fullmatch(dst)
                if m[1] is not None:
                    state[int(m[1])] = result
                else:
                    locals_[int(m[2])] = result
            return state

        for _ in range(20000):
            initial = [rng.getrandbits(32) for _ in range(16)]
            seq = []
            pc = 0x1000
            for _ in range(rng.randrange(2,24)):
                if rng.randrange(8)==0:
                    pc += 4  # no fusion across an omitted/gap PC
                op = rng.choice(ops)
                args = [reg(rng.randrange(16)), str(rng.randrange(-64,64)) if op in unary_imm else reg(rng.randrange(16))]
                if op == "shufb":
                    args.append(reg(rng.randrange(16)))
                seq.append(line(pc,op,rng.randrange(16),args))
                pc += 4
            promoted = promote_register_regions(seq,"spu",extra_spu=True,max_run=rng.randrange(2,17))
            self.assertEqual(evaluate(seq,initial),evaluate(promoted,initial))


if __name__ == "__main__":
    unittest.main()
