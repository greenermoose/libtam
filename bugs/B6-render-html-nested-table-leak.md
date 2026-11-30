# B6: a nested HTML table leaks and drops the outer table

- **Status:** Fix available
- **Severity:** low
- **Affected versions:** up to 0.20.2 (libtam-render.a)
- **Fixed in:** 0.20.3
- **Reported:** 2026-11-29, Claude Opus 5.5
- **Found by:** R4

## What happens

A `<table>` that opens while another is open overwrites the open table
without freeing it: the outer rows leak and their text is not shown. A
long-running viewer grows with each such document. Separately, cells
are kept only when `</td>` or `</th>` appears, so HTML that omits those
optional end tags renders empty tables.

## What should happen

Nested tables render (or the inner one renders as text) without leaking,
and implied end tags close cells as HTML defines.

## Steps to reproduce

Render `<table><tr><td>a</td><table><tr><td>b</td></tr></table>` under
LeakSanitizer; the leak is reported at the row realloc in
src/render/render_html.c (line 511 at d499689).

## Cause

The `<table>` branch assigns a zeroed struct to `table` even when
in_table is already true.

## Fix and verification

Fixed in 0.20.3. A `<table>` inside an open table first shows the outer
table so far; a new `<td>`, `<th>` or `<tr>`, a `</tr>` or `</table>`,
or the end of input closes an open cell; a cell before any `<tr>` opens
a row. Rows and cells grow geometrically (tam__rtable_add_row and
tam__rtable_add_cell). Regression test: test_html_table_structure in
tests/test_render.c, under LeakSanitizer; the tables seed in
tests/fuzz-corpus/html covers both inputs.
