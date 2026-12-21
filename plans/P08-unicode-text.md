# P08: Unicode text (0.17.x)

- **Status:** done (`0.17.0` and `0.17.1` on 2026-11-28)
- **Versions:** 0.17.0 to 0.17.1
- **Roadmap phase:** PH04 (added by the W20 review; Fred accepted it on
  2026-11-28)

## Goal

Make text measurement the same on every Tamlinux system: libtam's own
display-width table and grapheme-cluster breaks, generated from one
pinned Unicode version, with no dependence on the C library or the
process locale. tam-last and every terminal program inside it then
agree, by construction, on where each character starts and ends
(`ideas/unicode-text.md`).

## Why now

Measured on 2026-11-28 (`ideas/unicode-text.md`):

- Under glibc's `C` locale, `tam_uni_width(U+4E00)` returns 1 instead
  of 2, because `wcwidth` returns -1 there.
- musl's width tables are Unicode 12.1, so emoji from Unicode 13 to 15
  measure 1 cell on musl and 2 on glibc.
- No Tamlinux program handles grapheme clusters: flags and emoji ZWJ
  sequences are measured one code point at a time.

Every terminal program shares this through `tam_uni_width`: tam-last,
tam-edit, tam-clam, tam-view, tam-knox and libtam-render. tam also calls
`wcwidth` directly (`tam/src/display.c`).

## Versions

- **0.17.0: Own width table**
  - Add `tools/gen-unicode`, a small generator (C or POSIX shell plus
    `awk`, no new build dependency) that reads `EastAsianWidth.txt`,
    `emoji-data.txt` and `DerivedGeneralCategory.txt` for one pinned
    Unicode version and writes `src/tam_uni_tables.h`. The generated
    file is checked in; the build never downloads anything.
  - Reimplement `tam_uni_width` on the table:
    - 2 for East Asian Wide/Fullwidth and for `Extended_Pictographic`
      with default emoji presentation.
    - 0 for combining marks (Mn, Me), format characters (Cf) and
      ZWJ/variation selectors.
    - 1 otherwise.
    - Control characters keep today's 0.
    Document the rules in `tam_uni.h`.
  - `tam_locale_init` keeps its job for `mbrtowc`-style callers but no
    longer changes any width.
  - Tests: every code point's width compared against the UCD
    properties; the five code points from the measurement table; the
    same answers under `LC_ALL=C` and `C.UTF-8`.
  - Record the Unicode data licence in `UPSTREAM.md` and `COPYRIGHT`.
- **0.17.1: Grapheme clusters**
  - Add `tam_uni_grapheme_next(const char *s, size_t len)` (bytes in the
    next extended grapheme cluster, UAX #29) and a caller-held state form
    for byte-at-a-time callers, following libgrapheme's
    `grapheme_is_character_break(cp1, cp2, &state)` shape.
  - Add `tam_uni_cluster_width` (a regional-indicator pair or an emoji ZWJ
    sequence is 2, a base plus combining marks is the base's width) and
    make `tam_uni_str_width` and `tam_uni_fit` cluster-aware, so a
    cut never splits a cluster.
  - Tests: every line of the pinned `GraphemeBreakTest.txt`.
  - Migration notes for consumers, in this order:
    - **tam-last.** Cells hold whole clusters; it should advertise this to
      programs the way DEC private mode 2027 does in other terminals.
    - **tam-edit and tam-clam.** Cursor movement and deletion by cluster.
    - **tam-view and libtam-render.** Wrapping and table cells.
    - **tam.** Replace its direct `wcwidth` call.

## Acceptance

- `make test` passes under ASan and UBSan, including the UCD-driven
  tests; `tests/check-headers.sh` and `tests/deps.sh` pass.
- `tam_uni_width` and `tam_uni_str_width` give identical results under
  `LC_ALL=C`, `C.UTF-8`, and in P04's Alpine container.
- Rerunning `tools/gen-unicode` for the pinned version reproduces the
  checked-in table byte for byte.
- Fred's hands-on check: an emoji, a flag and a CJK line display with a
  correct cursor in tam-edit inside tam-last.

## Dependencies

Core `libtam.a` remains libc-only. Unicode Character Database files are
inputs to a committed generator, not build or runtime dependencies.

## Risks

- **Width changes reach every terminal program at once.** That is the
  point, but a terminal that disagrees (an older tam-last, another
  terminal over SSH) will misplace cursors. Land 0.17.0 with tam-last
  in the same slice, and say in the version notes which code points
  changed width.
- **Table size.** A two-level table is a few kilobytes; check with
  `size` that static binaries grow by no more than that.
- **Ambiguous-width characters** (East Asian Ambiguous). Treat them as 1
  (what glibc and musl do outside CJK locales); revisit only if Fred
  asks.

## Open points

- Decided (Fred, 2026-11-28): pin Unicode `17.0.0` (matching `libgrapheme 3.0.0`).
  Generated width table (10,498 bytes) + UAX #29 grapheme property table
  (32,016 bytes) in `src/tam_uni_tables.h` (`build/tam_uni.o`: 2,414 -> 12,944
  -> 47,608 bytes).
- Decided (Fred, 2026-11-28): `tam_uni_cluster_width` gives width `2` to
  Regional Indicator pairs, emoji ZWJ sequences, `Extended_Pictographic` +
  VS16 (`U+FE0F`), and keycaps (`U+FE0F` + `U+20E3`); Hangul Jamo `L+V+T`
  and base + combining marks take the first non-zero code point's width.
- Whether `tam-last` should show a cluster that its font cannot draw as
  one glyph at its cluster width or fall back to per-code-point cells
  (to decide when `tam-last`'s cluster-cell slice begins).

## Consumer migration notes (follow-up slices)

Land in this order so the terminal and the programs running inside it agree
at every step:

1. **tam-last.**
   - Store whole grapheme clusters per cell (base code point + overflow
     table for multi-code-point clusters) and segment incoming UTF-8 using
     `tam_uni_grapheme_break(prev_cp, cp, &state)` with `uint16_t` state
     reset on CSI/control/cursor jumps.
   - Size cells with `tam_uni_cluster_width` (2 cells for flags, ZWJ emoji,
     VS16 pictographs, keycaps, CJK, default emoji).
   - Advertise cluster-aware width via DEC private mode `2027` (`CSI ? 2027 h/l`
     and `DECRQM` `CSI ? 2027 $ p`) so programs inside `tam-last` know
     cluster widths are active.
2. **tam-edit and tam-clam.**
   - Replace code-point stepping (`tam_utf8_decode` / `tam_utf8_prev`) in
     cursor movement, horizontal selection, and backspace/delete with
     `tam_uni_grapheme_next` (forward) and scanning from line start or
     previous ASCII/control boundary (backward).
   - Width and horizontal scroll/truncation already benefit automatically
     from cluster-aware `tam_uni_str_width` and `tam_uni_fit` once rebuilt
     against `libtam 0.17.1`.
3. **tam-view and libtam-render (done in `0.32.1`, W63).**
   - `libtam-render`'s `tam_uni_str_width` calls were already cluster-aware
     as of `0.17.1`, and `0.24.0` added cluster-aware layout for retained
     HTML reader text (`tam_html_document_from_text`).
   - `0.32.1` extended grapheme-aware stepping (`tam_uni_grapheme_break` /
     `tam_uni_grapheme_next` + `tam_uni_cluster_width`) to streamed
     `tam_source` row layout (`tam_render_row*` wrapped and horizontal
     scroll/chop modes), `tam_html_document_open`, `tam_render_label`, and
     Markdown/HTML table cell wrapping (`wrap_table_cell` in
     `src/render/render.c`).
4. **tam.**
   - Replace the direct `wcwidth()` call in `tam/src/display.c` with
     `tam_uni_cluster_width` / `tam_uni_str_width` and `tam_uni_grapheme_next`.
