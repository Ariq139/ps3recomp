import tempfile
import unittest
from pathlib import Path
from jq_trace_report import analyze, load


def event(k, who, a, b, t, end=None):
    return k, who, a, b, t, t if end is None else end


class TraceTests(unittest.TestCase):
    def test_complete_and_boundary_records(self):
        events = [event(16, 0, 1, 3, 100), event(17, 0, 1, 7, 101),
                  event(27, 0, 1, 0, 102), event(18, 99, 0, 1, 200, 600),
                  event(19, 99, 12, 0x1400, 201), event(26, 0, 1, 0, 620),
                  event(16, 0, 2, 3, 700), event(20, 22, 0, 8, 150, 630),
                  event(21, 22, 3, 7, 151)]
        r = analyze(events[::-1], 0)
        self.assertEqual(r['complete_job_records'], 1)
        self.assertEqual(r['excluded_job_keys'], 1)
        self.assertEqual(r['jobs'][0]['image'], 12)
        self.assertEqual(r['queues']['0']['queue_delay']['p50_ms'], .1)
        self.assertEqual(r['queues']['0']['execution_wall']['p99_ms'], .4)
        self.assertEqual(r['queues']['0']['publication_delay']['max_ms'], .02)
        self.assertEqual(r['sync_wall']['0']['p95_ms'], .48)
        self.assertFalse(r['capture_population_complete'])
        self.assertEqual(r['target_records']['observed'], 1)
        # Reused ID / duplicate records must not fabricate a latency.
        self.assertEqual(analyze(events + [event(16, 0, 1, 3, 900)], 4)['complete_job_records'], 0)

    def test_file_and_bad_span(self):
        with tempfile.TemporaryDirectory() as d:
            p = Path(d)/'trace.txt'
            p.write_text('# ps3_ftrace start_us=0 end_us=1000 spans=1 dropped=2\nT 1 thread\n18 99 0 1 200.000 600.000\n')
            events, dropped = load(p)
            self.assertEqual(dropped, 2)
            self.assertEqual(events, [event(18, 99, 0, 1, 200, 600)])
            p.write_text('18 99 0 1 600 200\n')
            with self.assertRaises(ValueError):
                load(p)


if __name__ == '__main__':
    unittest.main()
