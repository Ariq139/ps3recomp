# JQ speed experiments

These launch-time switches default off. Test independently; neither changes
the worker count or turns a guest wait into a host-side completion.

- SPURS_JQ_DISPATCH_HEADS=1: maintain a FIFO per queue, choose the runnable
  head with the smallest original global sequence. A blocked head prevents
  all its later jobs from being runnable under the existing barrier predicates.
  Scans at most 16 heads rather than every queued task. The original scan
  remains the default. Pending/tag/barrier lists, locks, wakeups, SPU0 lease,
  synchronous fallback and completion semantics are unchanged. This can be
  slower when the original global head is already runnable; measure.
- SPURS_JQ_SHARED_FINGERPRINT=1: requires SPURS_JQ_SHARE_IMAGES=1. Associate
  the existing full-image fingerprint with the immutable snapshot, initialize
  before publication and compute lazily inside the first dispatch. The
  snapshot's existing refcount protects the cache. Concurrent first uses may
  hash twice, but neither blocks. Guest-byte comparisons at image capture are
  unchanged. No EA-only reuse or cached resolved function pointer. The existing
  registry and masked/raw fallback are unchanged. For images that never overlap
  in lifetime the existing TLS cache may be cheaper; compare lookup phase.

Offline report (does not require a game run or flip events):

    python tools/jq_trace_report.py trace.txt > jq-report.json

Uses JQ_ADMIT, JQ_EXEC, JQ_COMPLETE and optional SERIAL, FLAGS, IMAGE, SYNC
and TARGET events. Reports observed queue-delay, execution-wall and publication
latency percentiles by queue, per-job records and observed sync wall time.
Duplicate/reused keys and incomplete jobs are excluded. On POSIX the current
trace emits host tid 0, so image/target correlation is withheld. Queue lifetimes,
serial epochs, barrier eligibility and complete dependency edges are not
recorded; neither zero dropped events nor matching records prove the population
complete. The tool does not attribute exclusive critical-path time or add
overlapping waits as if serial. Extend only after seeing real captures.

Local isolated verification (Linux):
    python tools/test_jq_trace_report.py
    cc -std=c11 -O2 -Wall -Wextra -Werror -pthread tests/test_jq_speed_helpers.c -o jq-speed-test
    ./jq-speed-test

The two Python tests and combined C harness passed. The latter compares the
per-queue helper with a scan oracle over 4096 generated jobs with barriers and
out-of-order completion; checks concurrent first-use and image lifetime
replacement. These are synthetic helper tests, not a full runtime integration
build, Windows test run or performance measurement. The four Windows JQ
fixtures were updated to provide the new dispatch stub. Run them with each
flag disabled and enabled on the target checkout. In a representative XRD664
scene compare matched one-worker and two-worker captures, job-phase timings,
audio holes, underruns and p50/p95/p99 frame times. Keep guest descriptor
allocation, reset elision, interpreter changes, SIMD and reservation indexing
separate until measurements justify them. No default P5 settings changed.
