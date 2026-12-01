# XRD664 frame-latency investigation

This change builds on merged PR #53 (same-queue service capacity). It does not assume that worker occupancy establishes the frame's critical path.

## Capture

Use the same warmed battle scene, executable, graphics backend, worker count, draw count and settings for paired runs. Record PPU PUT kick off (0) and on (1; now default), with tracing disabled for FPS comparisons. Then repeat with PS3_FTRACE=<start seconds>:<duration seconds>:<file>. Set PS3_FTRACE_CAP sufficiently high; reject dropped or boundary-incomplete tuples. A trace can perturb FIFO packet pairing and the tag snapshot path, so compare trace-on and trace-off separately. Use `python tools/ftrace_report.py trace.txt --backend d3d12` and `python tools/jq_trace_report.py trace.txt`. Host present API return is not scanout; guest flip request intervals are not present intervals.

Use job ID + queue slot and tag serial with the existing snapshot targets, rejecting ambiguous/reused slot or wrapped serial epochs. PREP and CAPACITY are keyed by original descriptor EA and host thread; do not uniquely join reused EAs without time and lifecycle evidence. FIFO BEGIN/END sample walker offset and observed PUT; they are not proof that every byte was executed, especially across ring jumps or resync. PUT_STORE records the vm_write32 store, including HLE-origin writes; SPU DMA PUT publications are not covered by that event. REF_QUEUE/REF_PUBLISH use the FIFO reference queue position and value; reject duplicates and incomplete pairs. FIFO_IDLE distinguishes event return from timeout; these spans overlap drain and PPU work. MFC_LOCK records contended teardown registry acquisition. Do not sum overlapping thread durations into a frame's critical path.

## Next measurements and guardrails

- Use SPU_JOBPROF=5 and SPU_JOBPHASE=1 in a separate run to split job lookup, reset, staging, lifted execution and teardown. Compare CPU samples with execution wall time, including channel waits and reservation-lock contention.
- Existing SPU_JOB_RESET_RANGES, SPU_JOB_RESET_TAIL, SPU_JOB_COALESCE_DMA, SPURS_JQ_ALLOC_RECYCLE, SPURS_JQ_DESCRIPTOR_RECYCLE, SPURS_JQ_SHARE_IMAGES, SPURS_JQ_PERSIST_IMAGES, SPURS_JQ_SHARED_FINGERPRINT, SPU_MFC_RECYCLE and SPU_MFC_LOOKUP_CACHE modes should be evaluated individually, accounting for runner defaults. Do not change them all at once. Compare one/two workers while checking barriers, tag snapshot semantics, logical SPU lane identity, audio and output.
- REF pacing, semaphore releases, guest memory visibility, DMA reservation semantics and resource retirement are unchanged. Do not skip reference values, relax guest ordering, move DMA reads to submission, or release GPU storage early. Consider a context-owned MFC fast path only after proving ownership across nested runs and cleanup; current code retains the validated generation cache.
- Split VP snapshot mode (RSX_SPLIT_VP_SNAPSHOT=1) now copies directly from the bank and epilogue to the upload/cache. No revision-only shortcut: it requires auditing every mutation and parity/lifetime boundary. The JQ port hint validates the authoritative entry under the existing lock; collisions only cause a scan.
- Prior reported same-scene one-worker FPS: 11.25/11.08 enabled, 9.01/9.03 disabled. Prior lookup and constant-copy benchmarks were isolated; no gameplay claim for these new changes. This PR requires native integration tests and controlled XRD664 A/B before further tuning.

