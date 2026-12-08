#!/usr/bin/env python3
"""Verify exact callsite and fallback emission without title assets."""
import os
from types import SimpleNamespace
from ppu_lifter import PPULifter, LiftedFunction

def main():
    f=LiftedFunction(name="func_00001000",start_addr=0x1000,end_addr=0x1100)
    strong=PPULifter()
    strong.hle_stub_nids={0x2000:0x12345678}
    sc=SimpleNamespace(addr=0x1010,mnemonic="sc",operands="",raw=0x44000002)
    bl=SimpleNamespace(addr=0x1020,mnemonic="bl",operands="0x2000",raw=0x48000fe1)
    assert strong._translate_op(sc,f)=="PPU_LV2_SYSCALL_AT(ctx, 0x00001000u, 0x00001010u);"
    direct=strong._translate_op(bl,f)
    assert "ctx->lr = 0x00001024;" in direct
    assert "PPU_HLE_DIRECT_AT(func_00002000, 0x12345678u, ctx, 0x00001000u, 0x00001020u)" in direct
    assert "DRAIN_TRAMPOLINE(ctx)" in direct and 0x2000 in strong.call_targets
    stub=strong.lift_function([],0x2000,0x2010)
    assert "ps3_hle_call(0x12345678u, ctx)" in stub.body_lines[0]
    weak=PPULifter(weak_emit=True)
    weak.hle_stub_nids=strong.hle_stub_nids
    assert "PPU_HLE_DIRECT_AT" not in weak._translate_op(bl,f)
    indirect=SimpleNamespace(addr=0x1030,mnemonic="bctrl",operands="",raw=0x4e800421)
    saved=os.environ.get("PS3RECOMP_PPU_ICALL_SITES")
    try:
        os.environ["PS3RECOMP_PPU_ICALL_SITES"]="1"
        assert "ps3_indirect_call_site(ctx, 0x00001030u)" in strong._translate_op(indirect,f)
        os.environ["PS3RECOMP_PPU_ICALL_SITES"]="0"
        assert "ps3_indirect_call(ctx)" in strong._translate_op(indirect,f)
    finally:
        if saved is None: os.environ.pop("PS3RECOMP_PPU_ICALL_SITES",None)
        else: os.environ["PS3RECOMP_PPU_ICALL_SITES"]=saved
    print("PPU static callsites and indirect/weak fallback passed")
if __name__=="__main__":
    main()
