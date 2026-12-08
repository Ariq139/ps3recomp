import unittest
from register_regions import PureGprLine
from ppu_memory_runs import fuse_adjacent_memory

def load(reg,base,off,pc,width=32):
    return PureGprLine(f"ctx->gpr[{reg}] = vm_read{width}(ctx->gpr[{base}] + {off});","ppu",pc,"lwz" if width==32 else "ld")

def store(reg,base,off,pc,width=32):
    return PureGprLine(f"vm_write{width}(ctx->gpr[{base}] + {off}, ctx->gpr[{reg}]);","ppu",pc,"stw" if width==32 else "std")

class AdjacentMemory(unittest.TestCase):
    def test_load(self):
        seq=[load(4,3,-8,0),load(5,3,-4,4)]
        text="\n".join(fuse_adjacent_memory(seq))
        self.assertIn("vm_mm_ok(&_mm,_run_ea,8u)",text)
        self.assertIn("_mm.poll-_run_ea<8u",text)
        self.assertEqual(text.count("__atomic_load_n"),2)
        self.assertIn(str(seq[0]),text)
        self.assertIn(str(seq[1]),text)
    def test_store(self):
        seq=[store(4,3,0,0,64),store(5,3,8,4,64)]
        text="\n".join(fuse_adjacent_memory(seq))
        self.assertEqual(text.count("__atomic_store_n"),2)
        self.assertEqual(text.count("g_spu_coh_bits"),2)
        self.assertNotIn("_mm.put",text)
    def test_fp_runs(self):
        a=PureGprLine("{ uint32_t tmp = vm_read32(ctx->gpr[3] + 0); float ftmp; memcpy(&ftmp, &tmp, 4); ctx->fpr[3] = ftmp; }","ppu",0,"lfs")
        b=PureGprLine(str(a).replace("+ 0","+ 4").replace("fpr[3]","fpr[4]"),"ppu",4,"lfs")
        text="\n".join(fuse_adjacent_memory([a,b]))
        self.assertIn("vm_mm_ok(&_mm,_run_ea,8u)",text)
        self.assertEqual(text.count("__atomic_load_n"),2)
        self.assertIn("ctx->fpr[3]=ftmp;",text)
        self.assertIn(str(a),text)
        c=PureGprLine("{ uint64_t tmp; memcpy(&tmp, &ctx->fpr[3], 8); vm_write64(ctx->gpr[3] + 0, tmp); }","ppu",0,"stfd")
        d=PureGprLine(str(c).replace("+ 0","+ 8").replace("fpr[3]","fpr[4]"),"ppu",4,"stfd")
        text="\n".join(fuse_adjacent_memory([c,d]))
        self.assertEqual(text.count("__atomic_store_n"),2)
        self.assertEqual(text.count("g_spu_coh_bits"),2)
        self.assertIn("memcpy(&tmp,&ctx->fpr[4],8)",text)
        self.assertEqual(fuse_adjacent_memory([a,load(5,3,4,4)]),[a,load(5,3,4,4)])
        self.assertEqual(fuse_adjacent_memory([a,PureGprLine(str(b),"ppu",4,"lfsu")]),[a,PureGprLine(str(b),"ppu",4,"lfsu")])
    def test_vmx_address_runs(self):
        a=PureGprLine("{ uint64_t ea = ((ctx->gpr[3] + ctx->gpr[4])) & ~0xFULL; vm_raw_ld16(&ctx->vr[5], ea); }","ppu",0,"lvx")
        b=PureGprLine("{ uint64_t ea = ((ctx->gpr[3] + ctx->gpr[4])) & ~0xFULL; vm_raw_st16(ea, &ctx->vr[6]); }","ppu",4,"stvx")
        text="\n".join(fuse_adjacent_memory([a,b]))
        self.assertIn("const uint64_t _vmx_ea=",text)
        self.assertIn("_vmx_p-_vmx_c>=sizeof(*ctx)",text)
        self.assertIn("vm_raw_ld16(&ctx->vr[5], _vmx_ea);",text)
        self.assertIn("vm_raw_st16(_vmx_ea, &ctx->vr[6]);",text)
        self.assertIn(str(a),text)
        for broken in ([a,str(b)],[a,PureGprLine(str(b),"ppu",8,"stvx")],
                       [a,"loc_00000004:",b],
                       [a,PureGprLine(str(b).replace("gpr[4]","gpr[7]"),"ppu",4,"stvx")]):
            self.assertEqual(fuse_adjacent_memory(broken),broken)
    def test_reject(self):
        for seq in ([load(3,3,0,0),load(5,3,4,4)],
                    [load(4,3,0,0),load(5,3,4,8)],
                    [load(4,3,0,0),"loc_00000004:",load(5,3,4,4)],
                    [load(4,3,0,0),load(5,3,8,4)],
                    [str(load(4,3,0,0)),load(5,3,4,4)]):
            self.assertEqual(fuse_adjacent_memory(seq),seq)
if __name__=="__main__": unittest.main()
