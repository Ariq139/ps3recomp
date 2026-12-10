"""Generator and compiled mock-runtime differential fixtures for LS/GPR regions."""
import os
import random
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path
from register_regions import PureGprLine
from spu_ls_gpr_regions import promote_spu_ls_gpr_regions


def tag(pc, op, text):
    return PureGprLine(text, "spu", pc, op)


def sample():
    return [tag(0x40,"lqd","ctx->gpr[3] = spu_ls_read128(ctx, ctx->gpr[1]._u32[0] + -16);"),
            tag(0x44,"ai","ctx->gpr[1] = spu_ai(ctx->gpr[3], 16);"),
            tag(0x48,"stqx","spu_ls_write128(ctx, ctx->gpr[1]._u32[0] + ctx->gpr[3]._u32[0], ctx->gpr[1]);"),
            tag(0x4c,"lqd","ctx->gpr[3] = spu_ls_read128(ctx, ctx->gpr[1]._u32[0] + 0);")]


C_PREFIX = r'''
#include <stdint.h>
#include <string.h>
#include <assert.h>
#include <stdio.h>
typedef union {uint32_t _u32[4];uint8_t _u8[16];} u128;
typedef struct {uint32_t addr, write;u128 value;uint32_t diagnostic[5];} access;
typedef struct {u128 gpr[128];uint8_t ls[262144];unsigned allow,n;access accesses[32];} spu_context;
static inline int spu_ls_forward_allowed(const spu_context* ctx){return ctx->allow;}
static inline void record(spu_context* ctx,uint32_t addr,int w,u128 v){
    assert(ctx->n<32);access* a=&ctx->accesses[ctx->n++];a->addr=addr;a->write=w;a->value=v;
    if(SPU_LS_PROBES)for(unsigned j=0;j<5;j++)a->diagnostic[j]=ctx->gpr[j]._u32[0];
}
static inline u128 spu_ls_read128(spu_context* ctx,uint32_t addr){
    u128 v;uint32_t p=addr&0x3fff0u;for(unsigned i=0;i<16;i++)v._u8[i]=ctx->ls[p+(i^3u)];record(ctx,addr,0,v);return v;
}
static inline void spu_ls_write128(spu_context* ctx,uint32_t addr,u128 v){
    uint32_t p=addr&0x3fff0u;for(unsigned i=0;i<16;i++)ctx->ls[p+(i^3u)]=v._u8[i];record(ctx,addr,1,v);
}
static inline u128 spu_ai(u128 a,int n){for(unsigned i=0;i<4;i++)a._u32[i]+=(uint32_t)n;return a;}
static inline u128 spu_a(u128 a,u128 b){for(unsigned i=0;i<4;i++)a._u32[i]+=b._u32[i];return a;}
static inline u128 spu_xor(u128 a,u128 b){for(unsigned i=0;i<4;i++)a._u32[i]^=b._u32[i];return a;}
static inline u128 spu_shufb(u128 a,u128 b,u128 c){u128 r;for(unsigned i=0;i<16;i++){
    unsigned s=c._u8[i];r._u8[i]=s>=224?128:s>=192?255:s>=128?0:(s&16?b:a)._u8[(s&15)^3u];}return r;}
static uint32_t rng=0xa96f7bfcu;
static uint32_t next(void){rng^=rng<<13;rng^=rng>>17;rng^=rng<<5;return rng;}
static spu_context a,b;
'''


class LsGprRegions(unittest.TestCase):
    def test_provenance_and_barriers(self):
        original = sample()
        promoted = "\n".join(promote_spu_ls_gpr_regions(original))
        self.assertIn("if (!SPU_LS_PROBES && spu_ls_forward_allowed(ctx))", promoted)
        self.assertIn("_lsg1 = spu_ai(_lsg3, 16)", promoted)
        self.assertIn("spu_ls_write128(ctx, _lsg1._u32[0] + _lsg3._u32[0], _lsg1)", promoted)
        self.assertIn("ctx->gpr[3] = _lsg3;", promoted)
        self.assertIn(str(original[2]), promoted)
        for barrier in ("loc_00000048:",str(original[2]),
                        tag(0x48,"wrch","spu_wrch(ctx, 21, ctx->gpr[3]);"),
                        tag(0x48,"stqx","spu_ls_write128(ctx, get_addr(ctx), ctx->gpr[1]);"),
                        tag(0x48,"stqx","spu_ls_write128(ctx, ctx->gpr[128]._u32[0] + 0, ctx->gpr[1]);"),
                        tag(0x50,"stqx",str(original[2]))):
            seq = original[:2]+[barrier]+original[3:]
            self.assertEqual(promote_spu_ls_gpr_regions(seq),seq)
        self.assertEqual(promote_spu_ls_gpr_regions(original,max_regs=2),promote_spu_ls_gpr_regions(original))
        self.assertEqual(promote_spu_ls_gpr_regions(original[:3]),original[:3])
        floating = original[:2]+[tag(0x48,"fm","ctx->gpr[1] = spu_fm(ctx->gpr[1], ctx->gpr[3]);")]+original[3:]
        self.assertEqual(promote_spu_ls_gpr_regions(floating,extra_spu=True),floating)

    def test_compiled_regions(self):
        cc = os.environ.get("CC", "clang")
        if not shutil.which(cc):
            self.skipTest("C compiler unavailable")
        rng = random.Random(20489)
        seqs = [sample()]
        for _ in range(64):
            # Seed with a useful load/compute/store chain; vary aliasing,
            # addresses and instruction shapes in the remainder.
            seq = [tag(0x40,"lqd","ctx->gpr[3] = spu_ls_read128(ctx, ctx->gpr[1]._u32[0] + 0);"),
                   tag(0x44,"shufb","ctx->gpr[2] = spu_shufb(ctx->gpr[3], ctx->gpr[3], ctx->gpr[4]);"),
                   tag(0x48,"stqd","spu_ls_write128(ctx, ctx->gpr[1]._u32[0] + 0, ctx->gpr[2]);"),
                   tag(0x4c,"lqa","ctx->gpr[3] = spu_ls_read128(ctx, 0x3fff0);")]
            for pc in range(0x50,0x40+4*rng.randrange(5,17),4):
                d,x,y,z=(rng.randrange(8) for _ in range(4));n=rng.randrange(-64,65)*16
                op=rng.choice(("ai","a","xor","shufb","lqd","stqd","lqx","stqx"))
                addr=f"ctx->gpr[{x}]._u32[0] + "+(f"ctx->gpr[{y}]._u32[0]" if op.endswith("x") else str(n))
                if op.startswith("l"): text=f"ctx->gpr[{d}] = spu_ls_read128(ctx, {addr});"
                elif op.startswith("st"): text=f"spu_ls_write128(ctx, {addr}, ctx->gpr[{d}]);"
                else:
                    args=f"ctx->gpr[{x}], "+(str(n) if op=="ai" else f"ctx->gpr[{y}]")
                    if op=="shufb":args+=f", ctx->gpr[{z}]"
                    text=f"ctx->gpr[{d}] = spu_{op}({args});"
                seq.append(tag(pc,op,text))
            seqs.append(seq)
        bodies = [C_PREFIX]
        for i,seq in enumerate(seqs):
            out=promote_spu_ls_gpr_regions(seq,extra_spu=True)
            self.assertIn("bounded private LS/GPR region","\n".join(out))
            for name,lines in (("old",seq),("new",out)):
                bodies.append(f"static void {name}{i}(spu_context* ctx) {{\n"+"\n".join(lines)+"\n}")
        for name in ("old","new"):
            bodies.append(f"static void (*{name}_fn[])(spu_context*)={{"+",".join(name+str(i) for i in range(len(seqs)))+"};")
        bodies.append(r'''
int main(void){unsigned cases=0;
    for(unsigned i=0;i<sizeof(old_fn)/sizeof(old_fn[0]);i++)for(unsigned j=0;j<8;j++)for(unsigned guard=0;guard<2;guard++){
        memset(&a,0,sizeof(a));a.allow=guard;
        for(unsigned r=0;r<128;r++)for(unsigned k=0;k<4;k++)a.gpr[r]._u32[k]=next();
        if(j&1)a.gpr[1]._u32[0]=0xfffffff0u+(j&15u);
        for(unsigned k=0;k<sizeof(a.ls);k++)a.ls[k]=(uint8_t)next();
        b=a;old_fn[i](&a);new_fn[i](&b);
        assert(!memcmp(a.gpr,b.gpr,sizeof(a.gpr)));assert(!memcmp(a.ls,b.ls,sizeof(a.ls)));
        assert(a.n==b.n&&!memcmp(a.accesses,b.accesses,a.n*sizeof(access)));++cases;
    }
    printf("PASS: %u compiled region cases, probes=%d\n",cases,SPU_LS_PROBES);return 0;
}
''')
        with tempfile.TemporaryDirectory() as tmp:
            src=Path(tmp)/"fixture.c";src.write_text("\n".join(bodies))
            exe=Path(tmp)/"fixture"
            for probes in (0,1):
                subprocess.run([cc,"-std=c17","-O2","-UNDEBUG",f"-DSPU_LS_PROBES={probes}",
                                "-fsanitize=address,undefined",str(src),"-o",str(exe)],check=True)
                subprocess.run([str(exe)],check=True)


if __name__ == "__main__":
    unittest.main()
