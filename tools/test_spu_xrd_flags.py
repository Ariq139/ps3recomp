import unittest
from spu_xrd_flags import XRD_REGION_FLAGS, xrd_region_enabled


class XrdRegionFlags(unittest.TestCase):
    def test_defaults_and_precedence(self):
        master = "PS3RECOMP_XRD_OPTIMIZE"
        for name in XRD_REGION_FLAGS:
            for group in (None, "", "0", "1", "bad"):
                for individual in (None, "", "0", "1", "bad"):
                    env = {}
                    if group is not None:
                        env[master] = group
                    if individual is not None:
                        env[name] = individual
                    self.assertEqual(xrd_region_enabled(name, env),
                                     (individual if individual is not None else group) == "1")

    def test_diagnostics_not_grouped(self):
        for name in ("PS3RECOMP_SPU_BLOCK_TRACE", "SPU_DMA_POLL_TRACE", "PS3_FTRACE"):
            with self.assertRaises(ValueError):
                xrd_region_enabled(name, {"PS3RECOMP_XRD_OPTIMIZE": "1"})


if __name__ == "__main__":
    unittest.main()
