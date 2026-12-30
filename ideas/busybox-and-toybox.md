# BusyBox libbb and toybox lib/

BusyBox `libbb/` read from source on 2026-11-28 (`~/Code/busybox`,
`9c79b6b`); toybox `lib/` and its option-string format from its
documentation (no clone kept). Added by the 2026-11-28 review of the W19
survey: these are the two C libraries built for exactly libtam's first
job, hundreds of small command-line programs sharing one library.

## What it is

- **BusyBox libbb:** C, GPL-2.0. The shared library under BusyBox's 300+
  applets: option parsing (`getopt32`), strict number parsing
  (`bb_strtonum.c`, `xatonum.c`), die-on-error wrappers (`xfuncs.c`),
  line reading, and so on.
- **toybox lib/:** C, 0BSD. The same job for Android's command-line
  tools; every command declares its options in one string in its
  `NEWTOY()` line, and the generated parser fills a per-command struct.
- **Address:** BusyBox `https://busybox.net/`; toybox
  `https://landley.net/toybox/`.
- **Latest release:** BusyBox 1.38.0 (2026-05-13, labelled unstable in
  its news); toybox 0.8.15 (2026-10-03). Both are still maintained.
- **Rechecked:** 2026-12-29, BusyBox 1.38.0 / toybox 0.8.15

## Evidence from Tamlinux

Across 12 consumer repositories (2026-11-28 counts) there are about 126
hand-written `strcmp(argv[i], ...)` comparisons and only one `getopt`
user (tam-pane). Each program spells `--help`, `--version`, unknown
options and missing arguments its own way.

## Ideas worth taking

- **Declarative options: one table per command** (consider, P03).
  `getopt32(argv, "a:b:c", &a, &b)` returns a bitmask of seen flags and
  fills arguments; toybox writes the whole command line as one string
  (`"<1>2n#v"`: at least 1, at most 2 arguments, `-n` takes a number,
  `-v` a flag). For libtam, a plain C17 table of
  `{ long name, short name, kind, pointer }` entries plus one
  `tam_args_parse()` would give every `tam-*` command the same error
  messages, `--` handling and `--help` text. It changes every command's
  behaviour, so it needs a tam-idol convention for options and help
  first; until then it stays queued.
- **Strict numbers that say why they failed** (adopt, P04, as
  `tam_parse_*`). `bb_strtoull()` sets `ERANGE` on overflow or trailing
  letters and `EINVAL` on a "suspicious terminator", which is the
  distinction a command needs for a useful message.
- **Count-the-arguments checks in the declaration** (consider, P03).
  toybox's `<1>2` prefixes remove a whole class of `argv[1]` NULL
  dereferences.

## Things to avoid

- **Die-on-error wrappers (`xmalloc`, `xopen`, `xatoi`).** Fine for a
  one-shot applet, wrong for a library shared with daemons and GUI apps
  (`ideas/apr-and-gnulib.md`). libtam returns errors.
- **Bitmask results tied to option order.** `getopt32`'s bit positions
  follow the option string, so reordering options silently changes
  meaning. Name the destination instead.
- **Build-time code generation for the parser (toybox).** A table read
  at run time is a few dozen lines and needs no generator.
- **Global option state (`optind`, `toys.optflags`).** Pass a context.

## Where to look

- `~/Code/busybox/libbb/getopt32.c` (format notes at the top),
  `libbb/bb_strtonum.c`, `libbb/xatonum.c`, `libbb/xfuncs.c`
- toybox: `lib/args.c` and the "option string" section of its
  `code.html`
