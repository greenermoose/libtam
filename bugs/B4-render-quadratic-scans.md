# B4: the HTML, Markdown and Mermaid renderers take quadratic time

- **Status:** Confirmed
- **Severity:** medium
- **Affected versions:** up to 0.20.2 (libtam-render.a)
- **Fixed in:**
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

Not yet fixed. Plan: record the furthest point known to have no closer
and emit the rest as text; layer Mermaid in one pass over the edges. A
timing test that doubles the input should show linear growth.
