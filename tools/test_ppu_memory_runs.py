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
    def test_reject(self):
        for seq in ([load(3,3,0,0),load(5,3,4,4)],
                    [load(4,3,0,0),load(5,3,4,8)],
                    [load(4,3,0,0),"loc_00000004:",load(5,3,4,4)],
                    [load(4,3,0,0),load(5,3,8,4)],
                    [str(load(4,3,0,0)),load(5,3,4,4)]):
            self.assertEqual(fuse_adjacent_memory(seq),seq)
if __name__=="__main__": unittest.main()
