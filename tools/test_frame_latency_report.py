import tempfile
import unittest
from pathlib import Path
from frame_latency_report import summarize, quality

def e(k,w,a,b,t,end=None):
    return k,w,a,b,t,t if end is None else end

class FrameLatencyTests(unittest.TestCase):
    def test_edges_and_costs(self):
        rows=[e(35,1,7,0,10),e(36,1,7,0,110),
              e(35,2,7,0,120),e(36,2,8,0,160),
              e(25,9,42,0,200),e(22,8,42,1,400),
              e(25,9,43,0,500),e(22,8,43,0,600),
              e(38,4,5,3,100,150),e(37,4,5,1,125,140),
              e(23,8,17,0,300),e(12,8,1,17,350,450),
              e(12,8,2,18,350,450),e(44,8,0,0,460)]
        r=summarize(rows[::-1],"d3d12")
        self.assertEqual(r["ref_queue_to_publish"]["observed"]["p50_ms"],.1)
        self.assertEqual(r["ref_queue_to_publish"]["unmatched_or_ambiguous_keys"],1)
        self.assertEqual(r["flip_request_to_done"]["observed"]["p50_ms"],.2)
        self.assertEqual(r["flip_request_to_done"]["unmatched_or_ambiguous_keys"],1)
        self.assertEqual(r["job_phase_wall"]["image 0x5 run"]["p50_ms"],.05)
        self.assertEqual(r["signal_to_wait_return"]["submission_slot"]["p50_ms"],.15)
        self.assertEqual(r["unmatched_fence_waits"],1)
        self.assertEqual(r["present_results"],{"00000000":1})
        self.assertEqual(summarize(rows+[e(35,1,7,0,800)],"unknown")["ref_queue_to_publish"]["observed"]["count"],0)

    def test_record_loss(self):
        with tempfile.TemporaryDirectory() as d:
            p=Path(d)/"trace.txt"
            h="# ps3_ftrace start_us=0 end_us=100 spans=1 dropped=0\n"
            p.write_text(h+"# ps3_ftrace_end written=1 dropped=0 unpublished=0\n")
            self.assertTrue(quality(p,[e(31,1,4,0,1)],0)["no_record_loss_detected"])
            self.assertFalse(quality(p,[],0)["no_record_loss_detected"])
            p.write_text(h)
            self.assertFalse(quality(p,[e(31,1,4,0,1)],0)["no_record_loss_detected"])

if __name__=="__main__":
    unittest.main()
