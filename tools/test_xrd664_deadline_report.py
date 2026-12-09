#!/usr/bin/env python3
import unittest

from xrd664_deadline_report import coverage, summarize


class DeadlineTest(unittest.TestCase):
    def test_union(self):
        self.assertEqual(coverage([(0,10),(10,20),(30,40)],
                                  [(1,8),(3,14),(32,36)]), [9,4,4])

    def test_present_and_edges(self):
        def present(t, hr=0, result=True, tid=7):
            rows = [(10,tid,0,0,t-1000,t)]
            if result:
                rows.append((44,tid,hr,0,t,t))
            return rows
        rows = (present(1000) + present(41000) + present(61000) +
                present(81000,0x087a0001) + present(101000) +
                present(121000,result=False) + present(141000))
        rows += [(18,1,1,1,2000,22000),(18,2,1,2,12000,32000),
                 (18,1,1,3,42000,47000),
                 (35,4,42,0,2000,2000),(36,4,42,0,3000,3000),
                 (35,5,43,0,3000,3000),(36,5,44,0,4000,4000)]
        r = summarize(rows)
        self.assertEqual(r["present_return_intervals"]["count"], 2)
        self.assertEqual(r["intervals_excluded"], 4)
        self.assertEqual(r["over_budget"], 1)
        j = r["observed_overlap"]["jq_execute_wall"]
        self.assertEqual(j["late_intervals"]["p50_ms"],30)
        self.assertEqual(j["within_budget_intervals"]["p50_ms"],5)
        self.assertEqual(r["observed_edges"]["ref_queue_to_publish"]["observed"]["count"],1)
        self.assertEqual(r["observed_edges"]["ref_queue_to_publish"]["unmatched_or_ambiguous_keys"],1)

    def test_duplicate_results(self):
        e = [(10,7,0,0,0,1),(44,7,0,0,1,1),
             (10,7,0,0,2,3),(44,7,0,0,3,3),(44,7,0,0,3,3)]
        self.assertEqual(summarize(e)["present_return_intervals"]["count"],0)

    def test_empty(self):
        self.assertIsNone(summarize([])["over_budget_fraction"])
        with self.assertRaises(ValueError):
            summarize([],0)


if __name__ == "__main__":
    unittest.main()
