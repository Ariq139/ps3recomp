# Offline flip/presentation trace report

Run against an existing PS3_FTRACE text capture; no game restart or runtime
configuration changes are needed:

```sh
python tools/flip_trace_report.py trace.txt --ppu-tid 7 --min-wait-ms 10 > flip-report.json
python -m unittest discover -s tools -p test_flip_trace_report.py -v
```

Replace 7 with the observed main PPU guest thread ID. Optionally select a
specific event-receive call site with `--receive-lr 0x1234`. Without a thread
filter the report includes all recorded syscall 130 spans. This is not a list
of matched event deliveries. The report uses microseconds relative to the
trace clock origin, milliseconds for intervals, and source line numbers as
stable record identifiers within that input file.

## What the current trace can establish

At the inspected runtime revision, `gcm_flip_request` in
`libs/video/cellGcmSys.c` emits FLIP_REQ (buffer, in_fifo) and FLIP_SEQ_REQ
(host thread, low-32-bit request sequence, buffer) at the same timestamp. A
unique observed timestamp/buffer pair can attach the legacy request fields to
a sequence record. Multiple records at the same key remain ambiguous. Reused
sequence values are flagged, not silently merged into a global identity.

The FIFO walker emits FLIP_FIFO with only the display buffer. It decodes
both queued markers and raw FEAD words; the latter call the request path at
execution time, so the FIFO event can precede the request event. Direct
requests need not traverse a FIFO marker at all. A resync or catch-up may
skip or combine work. Buffer IDs recur; neither buffer equality nor ordinal
position identifies the request. FLIP_DONE describes the ticker's completion
state, not the consumed FIFO marker or swap-chain present.

The D3D12 renderer calls Present when its display gate permits it, and emits
PS3_FT_PRESENT with no flip sequence. Metal also emits a PRESENT span for its
engine path. A PRESENT span is not proof of a successful display of a new
frame; the current trace does not identify the consumed flip or set of flips.
The offline report deliberately does not guess either missing join.

## Reading the JSON

- `requests`: sequence records with uniquely paired legacy fields when
  available; `unpaired_legacy_requests` preserves the remaining requests.
- `fifo`, `flip_done`, `presentations`: independent observed records. A
  presentation's FIFO line list is a **time bin** between consecutive distinct
  present start times, not a causal or coalesced flip set. The first present
  and tied present start times have unknown bins. Present intervals are
  between call starts, not display intervals.
- `receive_waits`: observed, selected event queue receives; presentation
  starts, positive-duration overlaps and FIFO markers in each wait clipped
  to the nominal capture window. Instantaneous events use half-open bounds.
  The earliest strictly later request time (including all tied records) is
  a chronological candidate only. Equal-time requests are counted separately.
  A missing candidate does not prove that no new rendering work was submitted.
- `phases`: full nominal window, first 10 seconds, last 10 seconds and last 5
  seconds where duration permits. Presentation rates count calls starting in
  each half-open window divided by nominal seconds; selected receive returns
  are classified by end time, with overlap counts from their entire clipped
  waits. The phases can overlap and must not be summed. An early exit can make
  the header end later than actual coverage; inspect the first/last recorded
  timestamps and do not call these rates measured display FPS.
- `capture`: nominal header bounds, dropped count, number of parsed rows
  (including other trace kinds), and unaccounted slots (e.g. a writer racing
  the dump). Even zero drops and zero unaccounted slots cannot establish
  full coverage because events can cross the capture boundary and short
  syscall spans may be filtered. The report keeps observed counts, not a
  reconstruction of events outside the capture.

Null fields mean unknown, not zero. The current format cannot establish
pending flip counts or FIFO emptiness from request minus FIFO counts, an
exact JQ target-to-event-to-receive match, guest submission producer identity,
nor starvation duration. A PRESENT during a receive wait is compatible with
pipelining; it is not proof for or against a later production dependency.

## Next evidence needed

If the actual capture has richer event identities, validate their producer,
consumer, context and lifetime semantics before adding joins. Otherwise use
opt-in diagnostics to identify the exact guest wakeup and downstream PUT
publication (producer guest TID, submission identity and handoff), its logical
FIFO range/flip identity (including wrap and resync), and the consumed flip
set at presentation. Distinguish work that drains before the next publication
from a renderer-side stall. Do not infer frame starvation from a pending
flip proxy. No scheduling, concurrency, callback or renderer changes are made
by this offline tool, and no FPS improvement is claimed.
