# B5: nested Markdown links crash the renderer by stack overflow

- **Status:** Confirmed
- **Severity:** critical
- **Affected versions:** up to 0.20.2 (libtam-render.a)
- **Fixed in:**
- **Reported:** 2026-11-29, Claude Opus 5.5
- **Found by:** R4

## What happens

tam_render_markdown (and so tam-view and tam-knox) dies with SIGSEGV on
a document of deeply nested links. inline_md recurses once per nested
link label, image label or emphasis span, with no limit.

## What should happen

Any input up to TAM_RENDER_MAX_INPUT renders, with spans past a fixed
depth shown as plain text.

## Steps to reproduce

Render `[` x N, then `x`, then `](u)` x N. N = 50,000 renders;
N = 200,000 (1 MB) dumps core on the default 8 MiB stack. A thread with
musl's 128 KiB default stack would fail at a few KB.

## Cause

Unbounded recursion in src/render/render_md.c inline_md.

## Fix and verification

Not yet fixed. Plan: carry a depth through inline_md and stop nesting
past a small limit (for example 32); add a renderer target to
tests/fuzz.c and a regression test at N = 200,000.
