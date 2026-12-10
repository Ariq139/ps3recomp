import random
import unittest
from spu_cfg_entry_loads import dead_entry_registers


class EntryLoadsTest(unittest.TestCase):
    def test_random_prefix(self):
        rng = random.Random(20489)
        for _ in range(50000):
            ops = [(rng.randrange(16), [rng.randrange(16) for _ in range(rng.randrange(4))])
                   for _ in range(rng.randrange(1, 32))]
            expected = set()
            for reg in range(16):
                for dest, reads in ops:
                    if reg in reads:
                        break
                    if dest == reg:
                        expected.add(reg)
                        break
            self.assertEqual(dead_entry_registers(ops), expected)

    def test_old_value_read(self):
        self.assertEqual(dead_entry_registers([(1, [1]), (2, [1]), (3, [4]), (4, [])]), {2, 3})


if __name__ == "__main__":
    unittest.main()
