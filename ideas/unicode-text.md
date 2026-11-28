# Unicode text: libgrapheme, utf8proc, and libc wcwidth

Read from source on 2026-11-28: suckless libgrapheme at `bf20d2f`
(3.0.0, 2025-12-24), utf8proc at `f72a402` (2.12.0), and musl's
`src/ctype/wcwidth.c` at `7813e91` (1.2.6). glibc 2.44 measured on this
machine (Arch). Added by the 2026-11-28 review of the W19 survey.

## What it is

- **libgrapheme:** C99, ISC licence, freestanding (no libc calls, no
  locale). Grapheme cluster, word, sentence and line break detection,
  case mapping and bidirectional text, from tables generated out of the
  Unicode Character Database (UCD) by programs in `gen/`. Its Makefile
  pins `UNICODE_VERSION = 17.0.0` and downloads the UCD files for that
  version. It has no display-width function.
- **utf8proc:** C99, MIT licence, maintained by the Julia developers.
  Normalization, case folding, grapheme breaks, and
  `utf8proc_charwidth()`, a terminal width from its own generated tables
  (`utf8proc_unicode_version()` reports which Unicode version).
- **libc `wcwidth()`:** what libtam's `tam_uni_width` calls today
  (`src/tam_uni.c:97`).

## Why this matters to libtam now

`tam_uni_width` is how tam-last (the terminal), tam-edit, tam-clam,
tam-view, tam-knox and libtam-render measure text. Its answer depends
on the C library and on the process locale. Two measurements:

1. **Locale (glibc).** With `LC_CTYPE=C`, glibc's `wcwidth(U+4E00)` is
   -1, which `tam_uni_width` turns into 1; under `C.UTF-8` it is 2. A
   program that skips `tam_locale_init`, or runs where `setlocale` fails
   (a service, a bare VT), measures every CJK character and emoji as one
   cell. musl's `wcwidth` ignores the locale.
2. **Unicode version (glibc vs musl).** musl's width tables were last
   regenerated for Unicode 12.1 (commit `e95538f`, 2019-10-25). Compiling
   musl's `wcwidth.c` beside glibc's on this machine:

   | Code point | musl 1.2.6 | glibc 2.44 |
   |---|---|---|
   | U+4E00 (CJK) | 2 | 2 |
   | U+1F600 (emoji, Unicode 6.1) | 2 | 2 |
   | U+1FA77 (emoji, Unicode 15.0) | 1 | 2 |
   | U+1F6DC (emoji, Unicode 15.0) | 1 | 2 |
   | U+1FAE8 (emoji, Unicode 15.0) | 1 | 2 |
   | U+1F1E6 (regional indicator) | 1 | 1 |

   A tam-edit built on Alpine and run inside a tam-last built on Arch
   would disagree with the terminal about where every newer emoji ends.

Neither libc knows about grapheme clusters: a flag is two regional
indicators (each width 1 above, displayed as one 2-cell glyph), and an
emoji ZWJ sequence is several code points shown as one glyph. Today no
Tamlinux program handles either (no `grapheme`, ZWJ or regional
indicator code in tam-last, tam-clam or tam-edit).

## Ideas worth taking

- **Own the tables, pinned to one Unicode version** (adopt, P08).
  Generate libtam's width table from the UCD (`EastAsianWidth.txt`,
  `emoji-data.txt`, `DerivedGeneralCategory.txt`) with a committed
  generator, as libgrapheme and utf8proc do. The width then depends on
  neither libc nor locale, and tam-last and every program inside it
  agree by construction. A Unicode upgrade becomes one reviewed commit.
- **Generators, not hand-edited tables** (adopt, P08). libgrapheme's
  `gen/` programs read the UCD and write C arrays; the generated files
  are checked in so a build needs no network. This matches the
  "derived state is generated" rule.
- **Test against the UCD's own test files** (adopt, P08).
  libgrapheme's `test/` runs `GraphemeBreakTest.txt` and
  `LineBreakTest.txt`; libtam should do the same for grapheme clusters.
- **Grapheme clusters as the unit of cursor movement and width**
  (adopt, P08). libgrapheme's `grapheme_is_character_break(cp1, cp2,
  &state)` shows the right shape: a tiny caller-held state, no
  allocation, one code point at a time, which fits `tam_key`, tam-edit's
  buffer walk and tam-last's cell grid.
- **Line breaking (UAX #14)** (consider, after P08). libtam-render wraps
  table cells and paragraphs (0.15.2); proper break opportunities would
  improve CJK and URL wrapping. Only if render shows real need.

## Things to avoid

- **Linking libgrapheme or utf8proc.** Either would break the libc-only
  core rule. Their tables are generated data; libtam generates its own
  from the UCD, under the Unicode licence (record it in `UPSTREAM.md`
  and `COPYRIGHT` when the generated tables land).
- **Normalization, case folding, bidi in the core.** utf8proc and
  libgrapheme carry them; no Tamlinux program has asked. Large tables
  for unused features cost every static binary nothing (dead-stripped)
  but cost review time and Unicode-upgrade churn.
- **Chasing every terminal's width quirks.** Pick the Unicode answer
  (East Asian Wide/Fullwidth and emoji presentation are 2, combining
  and format characters are 0), make tam-last follow it, and treat other
  terminals as best effort.

## Where to look

- `~/Code/libgrapheme`: `Makefile` (UCD pinning), `gen/character.c`,
  `src/character.c`, `test/character.c`, `man/grapheme_is_character_break.sh`
- `~/Code/utf8proc`: `utf8proc.h` (`utf8proc_charwidth`), `data/`
  (table generator)
- `~/Code/musl/src/ctype/wcwidth.c`, `wide.h`, `nonspacing.h`
- `libtam/src/tam_uni.c` (`tam_uni_width`, `tam_locale_init`)
