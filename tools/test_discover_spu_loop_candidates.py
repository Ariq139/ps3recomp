#!/usr/bin/env python3
import hashlib
import unittest

from discover_spu_loop_candidates import discover

SOURCE = b"""void kernel(spu_context* ctx) {
    goto loc_00000104;
loc_00000100:
    ctx->gpr[3] = spu_ai(ctx->gpr[3], 1);
loc_00000104:
    ctx->gpr[4] = spu_ai(ctx->gpr[3], 2);
    spu_ls_write128(ctx, 0, ctx->gpr[4]);
    if (ctx->gpr[4]._u32[0] < 5) goto loc_00000100;
    ctx->pc = 0x110; g_spu_trampoline_fn = after; return;
}
"""


class CandidateTests(unittest.TestCase):
    def test_capture_only(self):
        result = discover(SOURCE, {0x100: 3, 0x104: 7, 0x110: 100})
        self.assertEqual(len(result), 1)
        c = result[0]
        self.assertEqual((c['start'], c['entry'], c['exit']), (0x100, 0x104, 0x110))
        self.assertEqual(c['samples'], 10)
        self.assertEqual(c['mode'], 'CAPTURE')
        self.assertEqual(c['source_sha256'], hashlib.sha256(SOURCE).hexdigest())

    def test_head_entry(self):
        head=SOURCE.replace(b'    goto loc_00000104;',b'    ctx->gpr[3] = spu_il(1);')
        result=discover(head,{0x100:9,0x104:7})
        self.assertEqual(len(result),1)
        self.assertEqual((result[0]['start'],result[0]['entry'],result[0]['exit']),(0x100,0x100,0x110))
        self.assertEqual(result[0]['mode'],'CAPTURE')

    def test_no_samples_in_loop(self):
        self.assertEqual(discover(SOURCE, {0x110: 100}), [])

    def test_unsafe_channel(self):
        bad = SOURCE.replace(b'spu_ls_write128(ctx, 0, ctx->gpr[4])',
                             b'spu_wrch(ctx, 0, ctx->gpr[4])')
        self.assertEqual(discover(bad, {0x104: 100}), [])

    def test_inconsistent_label(self):
        bad = SOURCE.replace(b'00000104', b'00000108')
        self.assertEqual(discover(bad, {0x100: 100}), [])

    def test_rank(self):
        other = SOURCE.replace(b'kernel', b'other').replace(b'00000100', b'00000200').replace(b'00000104', b'00000204')
        result = discover(SOURCE + other, {0x104: 1, 0x204: 20})
        self.assertEqual([x['function'] for x in result], ['other', 'kernel'])


if __name__ == '__main__':
    unittest.main()
