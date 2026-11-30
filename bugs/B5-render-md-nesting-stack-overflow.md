# B5: nested Markdown links crash the renderer by stack overflow

- **Status:** Fix available
- **Severity:** critical
- **Affected versions:** up to 0.20.2 (libtam-render.a)
- **Fixed in:** 0.20.3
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

Fixed in 0.20.3. inline_span carries a depth and renders spans nested
deeper than MD_MAX_NEST (32) as plain text; the Mermaid depth-first
search, which also recursed once per node, is iterative. 3,000,000
nested links (15 MB) and a 1,000,000-node Mermaid chain render on a
128 KiB stack. Regression test: test_deep_nesting in tests/test_render.c
renders 100,000-deep links and emphasis and a 50,000-node chain on a
256 KiB thread stack; on the old code it overflows the stack.
