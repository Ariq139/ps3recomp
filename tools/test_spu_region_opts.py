import unittest
from register_regions import PureGprLine
from spu_region_opts import optimize_spu_regions

def tagged(code,pc,mn):
    return PureGprLine(code,"spu",pc,mn)

def write(ch,reg,pc):
    return tagged(f"spu_wrch(ctx, {ch}, ctx->gpr[{reg}]);",pc,"wrch")

class Regions(unittest.TestCase):
    def test_mfc_fusion(self):
        seq=[write(ch,i,i*4) for i,ch in enumerate(("MFC_LSA","17","MFC_EAL","MFC_Size","20","MFC_Cmd"))]
        self.assertEqual(optimize_spu_regions(seq),seq)
        text="\n".join(optimize_spu_regions(seq,dma=True))
        self.assertIn("spu_mfc_setup_fast_allowed(ctx)",text)
        self.assertIn("ctx->mfc_tag = ctx->gpr[4]._u32[0] & 31u;",text)
        self.assertEqual(text.count("spu_wrch(ctx, MFC_Cmd"),1)
        for broken in (seq[:3]+["loc_0000000C:"]+seq[3:],seq[:2]+seq[3:],list(map(str,seq))):
            self.assertEqual(optimize_spu_regions(broken,dma=True),broken)
    def test_ls_forward(self):
        store=tagged("spu_ls_write128(ctx, ctx->gpr[1]._u32[0] + 16, ctx->gpr[3]);",0,"stqd")
        arith=tagged("ctx->gpr[3] = spu_a(ctx->gpr[4], ctx->gpr[5]);",4,"a")
        load=tagged("ctx->gpr[6] = spu_ls_read128(ctx, ctx->gpr[1]._u32[0] + 0x10);",8,"lqd")
        seq=[store,arith,load]
        text="\n".join(optimize_spu_regions(seq,ls=True))
        self.assertIn("spu_ls_forward_allowed(ctx)",text)
        self.assertLess(text.index("const u128 _ls_saved"),text.index("spu_a("))
        self.assertIn("ctx->gpr[6] = _ls_saved;",text)
        self.assertIn(str(load),text)
        clobber=tagged("ctx->gpr[1] = spu_a(ctx->gpr[4], ctx->gpr[5]);",4,"a")
        for broken in ([store,clobber,load],[store,"loc_00000004:",arith,load],[store,load]):
            self.assertEqual(optimize_spu_regions(broken,ls=True),broken)
        first=tagged("ctx->gpr[1] = spu_ls_read128(ctx, ctx->gpr[1]._u32[0] + 16);",0,"lqd")
        second=tagged("ctx->gpr[7] = spu_ls_read128(ctx, ctx->gpr[1]._u32[0] + 16);",4,"lqd")
        self.assertEqual(optimize_spu_regions([first,second],ls=True),[first,second])
    def test_multi_address_ls_region(self):
        def load(reg,base,off,pc):
            return tagged(f"ctx->gpr[{reg}] = spu_ls_read128(ctx, ctx->gpr[{base}]._u32[0] + {off});",pc,"lqd")
        seq=[load(3,1,16,0),load(4,1,32,4),load(5,1,16,8),load(6,1,32,12)]
        text="\n".join(optimize_spu_regions(seq,ls_region=True))
        self.assertIn("ctx->gpr[5] = _ls_region_0;",text)
        self.assertIn("ctx->gpr[6] = _ls_region_1;",text)
        store=tagged("spu_ls_write128(ctx, ctx->gpr[2]._u32[0] + 0, ctx->gpr[7]);",8,"stqd")
        broken=seq[:2]+[store,load(6,1,16,12),load(8,1,32,16)]
        self.assertEqual(optimize_spu_regions(broken,ls_region=True),broken)
        self.assertEqual(optimize_spu_regions(list(map(str,seq)),ls_region=True),list(map(str,seq)))
    def test_disjoint_ls_stores(self):
        def load(reg,off,pc,base=1):
            return tagged(f"ctx->gpr[{reg}] = spu_ls_read128(ctx, ctx->gpr[{base}]._u32[0] + {off});",pc,"lqd")
        def store(off,base=1):
            return tagged(f"spu_ls_write128(ctx, ctx->gpr[{base}]._u32[0] + {off}, ctx->gpr[7]);",8,"stqd")
        seq=[load(3,16,0),load(4,32,4),store(48),load(5,16,12),load(6,32,16)]
        text="\n".join(optimize_spu_regions(seq,ls_region=True))
        self.assertIn("ctx->gpr[5] = _ls_region_0;",text)
        self.assertIn("ctx->gpr[6] = _ls_region_1;",text)
        for off,base in ((16,1),(16+0x40000,1),(17,1),(48,2)):
            bad=seq[:2]+[store(off,base)]+seq[3:]
            text="\n".join(optimize_spu_regions(bad,ls_region=True))
            self.assertNotIn("ctx->gpr[5] = _ls_region_0;",text)
        # A base write must invalidate even otherwise-disjoint saved blocks.
        clobber=tagged("ctx->gpr[1] = spu_ai(ctx->gpr[1], 16);",12,"ai")
        bad=seq[:3]+[clobber,load(5,16,16),load(6,32,20)]
        self.assertNotIn("ctx->gpr[5] = _ls_region_0;","\n".join(optimize_spu_regions(bad,ls_region=True)))
    def test_pair(self):
        a=tagged("ctx->gpr[1] = spu_fma(ctx->gpr[2], ctx->gpr[3], ctx->gpr[4]);",0,"fma")
        b=tagged("ctx->gpr[5] = spu_fma(ctx->gpr[6], ctx->gpr[7], ctx->gpr[8]);",4,"fma")
        result="\n".join(optimize_spu_regions([a,b],pair=True))
        self.assertIn("spu_fma_pair(0,",result)
        self.assertIn("ctx->gpr[5] = _pair.second;",result)
        dep=tagged(str(b).replace("gpr[6]","gpr[1]"),4,"fma")
        for broken in ([a,dep],[str(a),b],[a,"loc_00000004:",b]):
            self.assertEqual(optimize_spu_regions(broken,pair=True),broken)

if __name__=="__main__":
    unittest.main()
