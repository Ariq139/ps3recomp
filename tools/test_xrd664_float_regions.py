import unittest
from register_regions import PureGprLine, promote_register_regions

class FloatRegions(unittest.TestCase):
    def test_float_opt_in_and_barriers(self):
        a=PureGprLine("ctx->gpr[4] = spu_fm(ctx->gpr[1], ctx->gpr[2]);","spu",0,"fm")
        b=PureGprLine("ctx->gpr[5] = spu_fma(ctx->gpr[4], ctx->gpr[2], ctx->gpr[3]);","spu",4,"fma")
        label="loc_00000008:"
        c=PureGprLine("ctx->gpr[7] = spu_fs(ctx->gpr[5], ctx->gpr[6]);","spu",8,"fs")
        self.assertEqual(promote_register_regions([a,b,label,c],"spu"),[a,b,label,c])
        result=promote_register_regions([a,b,label,c],"spu",float_regions=True,max_run=16)
        self.assertIn("u128 _rr5 = spu_fma(_rr4, ctx->gpr[2], ctx->gpr[3]);","\n".join(result))
        self.assertLess(result.index("        ctx->gpr[5] = _rr5;"),result.index(label))
        self.assertEqual(result[-1],c)
        self.assertEqual(promote_register_regions([str(a),b],"spu",float_regions=True),[a,b])
    def test_max_length(self):
        lines=[PureGprLine("ctx->gpr[1] = spu_fm(ctx->gpr[1], ctx->gpr[2]);","spu",i*4,"fm") for i in range(33)]
        result=promote_register_regions(lines,"spu",float_regions=True,max_run=16)
        self.assertEqual(result.count("    { /* straight-line GPR region */"),2)
        self.assertEqual(result[-1],lines[-1])

if __name__=="__main__":
    unittest.main()
