#!/usr/bin/env python3
"""Static/semantic fixtures for the opt-in register promotion pass."""
import pickle
from register_regions import (PureGprLine, promote_register_regions, promote_spu_cfg_loops,
                              promote_ppu_cfg_loops)


def test_occurrence_provenance():
    a = PureGprLine("    ctx->gpr[3] = ctx->gpr[4] + 1;", "ppu", 0x1000, "addi")
    b = PureGprLine("    ctx->gpr[4] = ctx->gpr[3] + 1;", "ppu", 0x1004, "addi")
    unknown = str(a)
    assert type(unknown) is str and unknown == a
    assert promote_register_regions([unknown, b], "ppu") == [unknown, b]
    assert promote_register_regions([a, unknown, b], "ppu") == [a, unknown, b]
    promoted = promote_register_regions([a, b], "ppu")
    assert "uint64_t _rr3" in "\n".join(promoted)
    assert "_rr4 = _rr3 + 1;" in "\n".join(promoted)
    assert promote_register_regions([a, "loc_00001004:", b], "ppu") == [a, "loc_00001004:", b]
    # Text produced by an unrelated peephole cannot inherit old eligibility.
    assert promote_register_regions([a.replace(" + 1", " + 1"), b], "ppu") == [a, b]
    restored = pickle.loads(pickle.dumps([a, b]))
    assert restored[0].guest_pc == 0x1000 and restored[1].mnemonic == "addi"
    assert promote_register_regions(restored, "ppu") == promoted
    assert promote_register_regions(restored, "spu") == restored


def test_cfg_loop():
    a = PureGprLine("    ctx->gpr[3] = spu_ai(ctx->gpr[3], -1);", "spu", 0x1000, "ai")
    b = PureGprLine("    ctx->gpr[4] = spu_a(ctx->gpr[4], ctx->gpr[3]);", "spu", 0x1004, "a")
    loop = ["loc_00001000:", a, "loc_00001004:", b,
            "    if (ctx->gpr[3]._u32[0] != 0) goto loc_00001000;"]
    promoted = "\n".join(promote_spu_cfg_loops(loop))
    assert "u128 _cfg3 = ctx->gpr[3];" in promoted
    assert "goto rr_cfg_loc_00001000;" in promoted
    assert "_cfg4 = spu_a(_cfg4, _cfg3);" in promoted
    assert "ctx->gpr[4] = _cfg4;" in promoted
    bad = ["    goto loc_00001004;"] + loop
    assert promote_spu_cfg_loops(bad) == bad
    bad = [loop[0], str(a), *loop[2:]]
    assert promote_spu_cfg_loops(bad) == bad
    bad = [*loop[:2], "    spu_wrch(ctx, 1, ctx->gpr[3]);", *loop[2:]]
    assert promote_spu_cfg_loops(bad) == bad
    assert promote_spu_cfg_loops(loop, max_regs=1) == loop


def test_cfg_entry_liveness():
    a = PureGprLine("    ctx->gpr[4] = spu_il(7);", "spu", 0x1000, "il")
    b = PureGprLine("    ctx->gpr[3] = spu_ai(ctx->gpr[3], -1);", "spu", 0x1004, "ai")
    c = PureGprLine("    ctx->gpr[5] = spu_a(ctx->gpr[4], ctx->gpr[3]);", "spu", 0x1008, "a")
    loop = ["loc_00001000:", a, b, "loc_00001008:", c,
            "    if (ctx->gpr[3]._u32[0] != 0) goto loc_00001000;"]
    baseline = "\n".join(promote_spu_cfg_loops(loop))
    promoted = "\n".join(promote_spu_cfg_loops(loop, elide_entry_loads=True))
    assert "u128 _cfg4 = ctx->gpr[4];" in baseline
    assert "u128 _cfg4;" in promoted
    assert "u128 _cfg3 = ctx->gpr[3];" in promoted
    assert "u128 _cfg5 = ctx->gpr[5];" in promoted  # beyond first internal label
    for reg in (3, 4, 5):
        assert f"ctx->gpr[{reg}] = _cfg{reg};" in promoted
    bad = ["    goto loc_00001008;"] + loop
    assert promote_spu_cfg_loops(bad, elide_entry_loads=True) == bad


def test_ppu_cfg():
    add = PureGprLine("    ctx->gpr[3] = ctx->gpr[3] + -1;", "ppu", 0x1000, "addi")
    carry = PureGprLine("    { uint64_t result = ctx->gpr[4] + ctx->gpr[5]; "
        "ctx->xer = (ctx->xer & ~(1u << 29)) | ((result < ctx->gpr[4]) ? (1u << 29) : 0); "
        "ctx->gpr[4] = result; }", "ppu", 0x1004, "addc")
    cmp = PureGprLine("    { int64_t a = (int32_t)ctx->gpr[3]; int64_t b = (int64_t)0; "
        "uint32_t cr_val = ((a < b) ? 8 : (a > b) ? 4 : 2) | ((ctx->xer >> 31) & 1u); "
        "ctx->cr = (ctx->cr & ~(0xFu << 28)) | (cr_val << 28); }", "ppu", 0x1008, "cmpwi")
    branch = "    if ((((ctx->cr >> 29) & 1) == 0)) goto loc_00001000;"
    loop = ["loc_00001000:", add, carry, "loc_00001008:", cmp, branch]
    result = "\n".join(promote_ppu_cfg_loops(loop))
    assert "goto rr_ppu_loc_00001000;" in result
    assert "ctx->xer = _pcfg_xer;" in result and "ctx->cr = _pcfg_cr;" in result
    assert "ctx->gpr[4] = _pcfg4;" in result
    for bad in (["    goto loc_00001008;"]+loop,
                [*loop[:2], "    vm_write32(4, 5);", *loop[2:]],
                [*loop[:4], str(cmp), branch],
                [*loop[:-1], branch.replace("loc_00001000", "loc_00001020")]):
        assert promote_ppu_cfg_loops(bad) == bad
    assert promote_ppu_cfg_loops(loop, max_regs=1) == loop


if __name__ == "__main__":
    test_occurrence_provenance()
    test_cfg_loop()
    test_cfg_entry_liveness()
    test_ppu_cfg()
    print("PASS: register-region occurrence provenance")
