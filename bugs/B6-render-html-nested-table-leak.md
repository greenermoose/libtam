# B6: a nested HTML table leaks and drops the outer table

- **Status:** Confirmed
- **Severity:** low
- **Affected versions:** up to 0.20.2 (libtam-render.a)
- **Fixed in:**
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

Not yet fixed. Plan: flush or free the open table first, and close an
open cell on a new `<td>`, `<th>` or `<tr>`, and on `</tr>` or
`</table>`. A LeakSanitizer test with both inputs.
