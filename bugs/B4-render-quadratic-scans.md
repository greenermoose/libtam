# B4: the HTML, Markdown and Mermaid renderers take quadratic time

- **Status:** Fix available
- **Severity:** medium
- **Affected versions:** up to 0.20.2 (libtam-render.a)
- **Fixed in:** 0.20.3
- **Reported:** 2026-11-29, Claude Opus 5.5
- **Found by:** R4

## What happens

Viewing a crafted or malformed document hangs the viewer. In HTML,
every `<` with no later `>` rescans to the end of the input; in
Markdown, every `[` with no matching `]` does the same; Mermaid walks
every node and edge once per layer.

## What should happen

Rendering time grows in proportion to the input, up to
TAM_RENDER_MAX_INPUT (16 MiB).

## Steps to reproduce

Render 10, 20 and 40 KB of `<` with tam_render_html, or of `[` with
tam_render_markdown: they take 0.035, 0.139 and 0.557 s on Arch (each
doubling quadruples the time). That extrapolates to about six minutes
for 1 MB. A Mermaid chain of 8,000 nodes (`N0-->N1 ...`) takes 0.35 s.

## Cause

The scanners search forward from each candidate opener without
remembering that an earlier search already reached the end.

## Fix and verification

Fixed in 0.20.3. Markdown inline runs build one table of bracket and
parenthesis partners (src/render/render_md.c pair_pass) and remember
where failed code-span, autolink and emphasis searches ended; a backtick
run longer than 32 never opens a code span. HTML treats `<` before
anything but a letter, `/`, `!` or `?` as text, and after one quoted
scan runs off the end it matches tags to the next `>` only. Mermaid
looks node ids up in a tam_map, builds its edge index once, and draws
from per-layer buckets. Every case above now renders 1 MiB in under
0.04 s on Arch, doubling with the input; a 1,000,000-node chain takes
1.1 s. Regression test: test_linear_time in tests/test_render.c (512 KiB
per case, bounded at 5 s; it ran past 200 s on the old code).
