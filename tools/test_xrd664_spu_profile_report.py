import unittest
from xrd664_spu_profile_report import summarize_log, summarize_trace


class ProfileReportTest(unittest.TestCase):
    def test_periodic_delta_and_identity(self):
        lines = [
            "[jobprof] image=20489 fp=A96F7BFCEB376D57 size=8192 runs=10 misses=1 failed=0 total=1.00s avg=1.00ms max=3.00ms",
            "[jobphase] image=20489 fp=A96F7BFCEB376D57 runs=10 lookup=1ms reset=2ms stage=3ms execute=30ms teardown=4ms",
            "[jobphase] image=20489 fp=A96F7BFCEB376D57 runs=5 lookup=1ms reset=1ms stage=2ms execute=15ms teardown=1ms",
            "[jobcpu] image=20489 fp=A96F7BFCEB376D57 samples=2 execute_wall=6ms execute_cpu=3ms",
            "[jobcpu] image=20489 fp=A96F7BFCEB376D57 samples=1 execute_wall=4ms execute_cpu=2ms",
            "[jobcpu] image=20489 fp=DEAD samples=1 execute_wall=2ms execute_cpu=1ms",
            "[jobphase] image=20489 fp=A96F7BFCEB376D57 runs=5 lookup=1ms reset=1ms stage=2ms execute=nanms teardown=1ms",
        ]
        result = summarize_log(lines)
        self.assertEqual(result["malformed_records"], 1)
        self.assertEqual(len(result["images"]), 2)
        r = result["images"][0]
        self.assertEqual(r["jobphase_runs"], 15)
        self.assertEqual(r["mean_execute_ms"], 3)
        self.assertEqual(r["jobcpu_samples"], 3)
        self.assertEqual(r["sample_cpu_wall_ratio"], .5)

    def test_checkpoint_and_wait_modes(self):
        result = summarize_trace([
            (45, 1, 20489, 0x658, 1, 1), (45, 2, 20489, 0x658, 2, 2),
            (45, 1, 20489, 0x910, 3, 3), (45, 1, 20489, 0x659, 3, 3),
            (46, 1, 20489, 0, 10, 1010), (46, 2, 20489, 1, 20, 1020),
            (46, 2, 20489, 2, 30, 130), (38, 1, 20489, 3, 0, 4000),
            (37, 1, 20489, 1, 100, 150), (45, 1, 20483, 0x40, 5, 5),
        ], 1)
        self.assertEqual(result["malformed_records"], 1)
        r = result["images"][1]
        self.assertEqual(r["recorded_checkpoint_visits"], 3)
        self.assertEqual(r["top_checkpoints"], [{"pc": "0x658", "recorded_visits": 2}])
        self.assertEqual(r["repeat_poll_waits"]["watch_notified_wall_ms"], .1)
        self.assertEqual(r["repeat_poll_waits"]["sleep_wall_ms"], 1)
        self.assertEqual(r["job_phases"]["execute_wall_ms"], 4)
        self.assertEqual(r["mfc_locks"]["mfc_lock_wall_ms"], .05)

    def test_empty(self):
        self.assertEqual(summarize_log([])["images"], [])
        self.assertEqual(summarize_trace([])["images"], [])


if __name__ == "__main__":
    unittest.main()
