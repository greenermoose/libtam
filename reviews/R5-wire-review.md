# R5 — Compositor dependencies and wire ownership

Codex 0.177.3, gpt-6.3-astra, 2026-12-12. Reviewed 1ee86c8.
Structural inventory covered 77 source and internal header files, 33
public headers, 40 test sources and scripts, five tool sources,
generated protocols, examples, build rules and manuals. Detailed review
followed the wire map, send queue, loop and compositor-facing archives.

## Addressed in 0.29.1

* High. Explicit insertion of a recycled local ID left it on the free
  list, allowing a later allocation to replace a live object. The new
  middle-slot regression runs in both roles. Index links share the
  storage of inactive objects. See [wire ownership](../arch/wire.md).
* High. An unqueued delete acknowledgement could strand a client ID.
  A full-queue test now requires a terminal error on that path.
* Medium. A short write moved every remaining byte. The offset approach
  preserves FIFO order across partial writes, blocking and appending.
  Interoperability passed 25 checks, regular and reduced-capacity wire
  tests passed 681 and 683, and protocol parity passed 386.

At -O2, a mock sender drained 16 KiB 30,000 times in each of 11 rounds.
Two runs in before/after/after/before order yielded these median ns per
flush. With a 64-byte limit, 16,789 and 16,807 became 665 and 665.
With 1,024 bytes, 981 and 981 became 44.6 and 44.5. A single full send
regressed from 5.3 and 5.3 to 5.5 and 6.7. No sockets or frame timing
were included in that microbenchmark.

## Other findings and limits

Keep the loop's dense poll arrays and separate running job batch. They
permit cancellation during dispatch. Linear duplicate checks could
matter with many independently scheduled jobs. Profile actual queue
depth before adding an index. KMS routing uses bounded backtracking
and plane matching at configuration time. Avoid moving that work into
presentation. Keep keymap compilation separate from state updates.

The generic vector, map, arena and string-view modules already separate
storage lifetime from parsing. Filesystem, terminal, process, JSON,
D-Bus, session, portal, console display and document rendering modules
have different consumers. The logind and renderer translation units
exceed 1,000 lines each. Split by protocol or format as those change.
Keep generated Unicode and wire tables under generator checks.
No source-level review proves all branches. The automated checks here
do not exercise physical KMS, real VT transitions or other distributions.
