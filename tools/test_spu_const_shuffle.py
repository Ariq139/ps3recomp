#!/usr/bin/env python3
import unittest
from spu_const_shuffle import ShuffleFacts, decode_control, word_permutation

class ShuffleProof(unittest.TestCase):
    def test_word(self):
        f=ShuffleFacts()
        f.rewrite("ilhu","ctx->gpr[7] = spu_ilhu(0x0001);",set())
        f.rewrite("iohl","ctx->gpr[7] = spu_iohl(ctx->gpr[7], 0x0203);",set())
        self.assertEqual(f.values[7],bytes(range(4))*4)
        s=f.rewrite("shufb","ctx->gpr[7] = spu_shufb(ctx->gpr[1], ctx->gpr[2], ctx->gpr[7]);",set())
        self.assertIn("SPU_SHUFB_WORD(",s)
        self.assertNotIn(7,f.values)
        self.assertEqual(word_permutation(bytes(range(16,32))), (1,228))
    def test_barriers(self):
        f=ShuffleFacts()
        for barrier in ("br", "lqd", "wrch", "unknown"):
            f.rewrite("il","ctx->gpr[7] = spu_il(0);",set())
            f.rewrite(barrier,"runtime_call(ctx);",set())
            self.assertNotIn(7,f.values)
        f.rewrite("il","ctx->gpr[7] = spu_il(4);",set())
        f.rewrite("cwd","ctx->gpr[8] = spu_cwd(ctx->gpr[7], 0);",set())
        self.assertEqual(f.values[8],bytes([16,17,18,19,0,1,2,3,*range(24,32)]))
        f.clear()
        self.assertFalse(f.values)
    def test_loaded_guess(self):
        f=ShuffleFacts()
        mask=bytes(range(4))*4
        f.remember_load(7,mask)
        self.assertNotIn(7,f.values)
        s=f.rewrite("shufb","ctx->gpr[8] = spu_shufb(ctx->gpr[1], ctx->gpr[2], ctx->gpr[7]);",set())
        self.assertIn("SPU_SHUFB_GUARDED_WORD",s)
        f.rewrite("iohl","ctx->gpr[7] = spu_iohl(ctx->gpr[7], 0x0100);",set())
        s=f.rewrite("shufb","ctx->gpr[8] = spu_shufb(ctx->gpr[1], ctx->gpr[2], ctx->gpr[7]);",set())
        self.assertNotIn("SPU_SHUFB_",s)
        f.remember_load(7,mask)
        f.clear()
        self.assertFalse(f.loaded)
    def test_all_selectors(self):
        for sel in range(256):
            a,b,k=decode_control(bytes([sel])*16)
            for h in range(16):
                if sel<128:
                    self.assertEqual((b if sel&16 else a)[h],(sel&15)^3)
                    self.assertEqual((a if sel&16 else b)[h],128)
                    self.assertEqual(k[h],0)
                else:
                    self.assertEqual((a[h],b[h]),(128,128))
                    self.assertEqual(k[h],128 if sel>=224 else 255 if sel>=192 else 0)
if __name__=="__main__":
    unittest.main()
