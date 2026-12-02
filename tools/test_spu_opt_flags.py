import argparse
from types import SimpleNamespace
import unittest

from spu_opt_flags import add_spu_optimization_arguments, apply_spu_optimization_arguments


class LifterOptions(unittest.TestCase):
    def settings(self, *argv):
        parser = argparse.ArgumentParser()
        add_spu_optimization_arguments(parser)
        lifter = SimpleNamespace()
        apply_spu_optimization_arguments(lifter, parser.parse_args(argv))
        return (lifter.float_regions, lifter.fuse_mfc_setup,
                lifter.forward_private_ls, lifter.pair_fma, lifter.gpr_region_length)

    def test_baseline_and_group(self):
        self.assertEqual(self.settings(), (False, False, False, False, 8))
        self.assertEqual(self.settings("--optimize"), (True, True, True, True, 8))
        self.assertEqual(self.settings("--optimize", "--gpr-region-length", "16"),
                         (True, True, True, True, 16))

    def test_legacy_flags_and_overrides(self):
        flags = ("--promote-float-regions", "--fuse-mfc-setup", "--forward-private-ls", "--pair-fma")
        for i, flag in enumerate(flags):
            self.assertEqual(self.settings(flag), tuple(j == i for j in range(4)) + (8,))
            off = "--no-" + flag[2:]
            expected = tuple(j != i for j in range(4)) + (8,)
            self.assertEqual(self.settings("--optimize", off), expected)
            self.assertEqual(self.settings(off, "--optimize"), expected)
            self.assertEqual(self.settings("--optimize", off, flag), (True, True, True, True, 8))


if __name__ == "__main__":
    unittest.main()
