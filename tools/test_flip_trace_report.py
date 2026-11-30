import random
import tempfile
import unittest
from pathlib import Path
from flip_trace_report import analyze, load


def event(k, who, a, b, t, line, end=None):
    return k, who, a, b, t, t if end is None else end, line


def header(end=20_000_000):
    return dict(start_us=0, end_us=end, spans=0, dropped=0, parsed_spans=0, unaccounted_slots=0)


class FlipTraceTests(unittest.TestCase):
    def test_observations_and_unknown_edges(self):
        rows = [event(9, 0, 2, 1, 100, 1), event(25, 88, 123, 2, 100, 2),
                event(8, 0, 2, 0, 300, 3), event(8, 0, 2, 0, 400, 4),
                event(10, 99, 0, 0, 200, 5, 250), event(10, 99, 0, 0, 500, 6, 700),
                event(1, 7, 130, 0x100, 240, 7, 600),
                event(1, 8, 130, 0x200, 240, 8, 600),
                event(9, 0, 1, 0, 600, 9), event(9, 0, 0, 0, 800, 10),
                event(9, 0, 3, 0, 800, 11), event(22, 99, 123, 1, 900, 12),
                event(10, 99, 0, 0, 16_000_000, 13)]
        r = analyze(header(), rows[::-1], ppu_tid=7)
        self.assertEqual(r['requests'][0]['request_line'], 1)
        self.assertIsNone(r['requests'][0]['producer_guest_tid'])
        self.assertIsNone(r['requests'][0]['fifo_line'])
        self.assertEqual(r['presentations'][1]['fifo_lines_since_previous_start'], [3, 4])
        self.assertIsNone(r['presentations'][1]['associated_flip_sequences'])
        self.assertEqual(r['presentations'][1]['interval_from_previous_present_ms'], .3)
        self.assertEqual(len(r['receive_waits']), 1)
        w = r['receive_waits'][0]
        self.assertEqual(w['presents_started_during_wait'], 1)
        self.assertEqual(w['presents_overlapping_wait'], 2)
        self.assertEqual(w['requests_at_return'], 1)
        self.assertEqual(w['next_request_candidate_lines'], [10, 11])
        self.assertIsNone(w['dependent_flip_sequence'])
        self.assertIsNone(w['pending_flips_at_receive_end'])
        self.assertEqual(r['flip_done'][0]['sequence_low32'], 123)
        self.assertEqual([p['present_calls'] for p in r['phases']], [3, 2, 1, 1])
        self.assertEqual(r['phases'][-1]['presents_per_nominal_second'], .2)
        self.assertFalse(r['capture_population_complete'])
        self.assertEqual(r['phases'][0]['selected_receive_returns'], 1)
        self.assertEqual(r['phases'][0]['returns_with_overlapping_present'], 1)
        self.assertEqual(len(analyze(header(), rows, receive_lr=0x200)['receive_waits']), 1)
        self.assertEqual(analyze(header(), rows, min_wait_ms=1)['receive_waits'], [])

    def test_ambiguity_missing_and_wrap(self):
        rows = [event(9, 0, 2, 1, 100, 1), event(25, 88, 0xffffffff, 2, 100, 2),
                event(25, 89, 0, 2, 100, 3), event(25, 89, 0, 1, 200, 4),
                event(9, 0, 1, 0, 300, 5), event(10, 0, 0, 0, 400, 6),
                event(10, 0, 0, 0, 400, 7), event(8, 0, 2, 0, 390, 8)]
        r = analyze(header(), rows)
        self.assertEqual([x['pair_status'] for x in r['requests']], ['ambiguous', 'ambiguous', 'missing_legacy'])
        self.assertEqual([x['sequence_repeated'] for x in r['requests']], [False, True, True])
        self.assertEqual([x['line'] for x in r['unpaired_legacy_requests']], [1, 5])
        self.assertTrue(all(x['fifo_lines_since_previous_start'] is None for x in r['presentations']))

    def test_boundary_and_half_open_intervals(self):
        rows = [event(1, 7, 130, 0, -50, 1, 100), event(1, 7, 130, 0, 900, 2, 1050),
                event(10, 0, 0, 0, 0, 3), event(10, 0, 0, 0, 100, 4),
                event(10, 0, 0, 0, 900, 5, 950), event(10, 0, 0, 0, 1000, 6),
                event(9, 0, 1, 0, 1000, 7)]
        r = analyze(header(1000), rows)
        self.assertEqual(r['phases'][0]['present_calls'], 3)
        first, last = r['receive_waits']
        self.assertTrue(first['boundary_clipped'] and last['boundary_clipped'])
        self.assertEqual(first['presents_overlapping_wait'], 1)
        self.assertEqual(last['presents_overlapping_wait'], 1)
        self.assertEqual(last['next_request_candidate_lines'], [])
        self.assertIsNone(last['requests_at_return'])
        self.assertEqual(last['next_request_status'], 'return_outside_window')

    def test_randomized_overlap_oracle(self):
        rng = random.Random(77)
        spans = [(rng.randrange(-100, 1100), rng.randrange(0, 100)) for _ in range(300)]
        rows = [event(10, 99, 0, 0, t, i+1, t+d) for i, (t, d) in enumerate(spans)]
        for i in range(100):
            lo = rng.randrange(-100, 1000)
            hi = lo+rng.randrange(1, 200)
            rows.append(event(1, 7, 130, 0, lo, i+1000, hi))
        result = analyze(header(1000), rows)
        for w in result['receive_waits']:
            lo, hi = max(0, w['receive_begin_us']), min(1000, w['receive_end_us'])
            expected = sum((lo <= t < hi) if d == 0 else (t < hi and t+d > lo)
                           for t, d in spans)
            self.assertEqual(w['presents_overlapping_wait'], expected)

    def test_empty_and_raw_fifo(self):
        r = analyze(header(), [])
        self.assertEqual(r['phases'][0]['present_calls'], 0)
        self.assertEqual(r['receive_waits'], [])
        rows = [event(8, 0, 2, 0, 100, 1), event(9, 0, 2, 1, 101, 2),
                event(25, 99, 7, 2, 101, 3), event(10, 99, 0, 0, 102, 4)]
        r = analyze(header(), rows)
        self.assertIsNone(r['requests'][0]['fifo_line'])
        self.assertIsNone(r['presentations'][0]['fifo_lines_since_previous_start'])

    def test_parser_and_loss(self):
        with tempfile.TemporaryDirectory() as d:
            p = Path(d)/'trace.txt'
            prefix = '# ps3_ftrace start_us=0 end_us=1000 spans=4 dropped=2\nT 7 main thread\n'
            p.write_text(prefix+'1 7 82 1234 1.000 20.000\n18 88 0 1 5 6\n10 99 0 0 50 60\n')
            h, rows = load(p)
            self.assertEqual((h['dropped'], h['parsed_spans'], h['unaccounted_slots']), (2, 3, 1))
            self.assertEqual(len(rows), 2)
            self.assertEqual((h['first_record_begin_us'], h['last_record_end_us']), (1, 60))
            self.assertEqual(rows[0][2], 130)
            for bad in ('10 1 0 0 10 5\n', '10 1 0 0 nan 5\n', '10 1 0 0 5 inf\n'):
                p.write_text(prefix+bad)
                with self.assertRaises(ValueError):
                    load(p)
            p.write_text('10 1 0 0 5 10\n')
            with self.assertRaises(ValueError):
                load(p)


if __name__ == '__main__':
    unittest.main()
