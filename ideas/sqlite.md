# SQLite: how a small C library proves it is robust

Notes from SQLite's published testing documentation ("How SQLite Is
Tested", sqlite.org/testing.html) and its known design (2026-11-28).
Documentation notes; no clone is kept. Added by the 2026-11-28 review of
the W19 survey: the lesson here is test discipline, not code.

## What it is

- **Language:** C, public domain.
- **Size:** about 150k lines of library code, with test code many times
  larger.
- **Scope:** an embedded SQL database, but its relevance to libtam is
  how it tests: a C library used everywhere, which must never crash, leak
  or corrupt state when memory or I/O fails.

## Ideas worth taking

- **Out-of-memory fault injection** (adopt, P04). SQLite's test harness
  swaps in a `malloc` that fails on the Nth call, then reruns each test
  with N = 1, 2, 3, ... until the operation completes, checking every
  time that the library returned an error, leaked nothing, and left the
  database intact. libtam promises the same thing ("returns ENOMEM and
  leaves caller state intact", README and `ideas/synthesis.md`) but tests
  it only for `tam_str` (P01 acceptance). The `-Wl,--wrap=` linker trick
  that the display tests already use (`Makefile`, `--wrap=tam_display_*`)
  extends directly to `--wrap=malloc,realloc,calloc` with a countdown.
- **I/O fault injection** (adopt, P04). The same countdown idea applied
  to `read`, `write`, `fsync` and `rename` shows that
  `tam_fs_write_atomic` really leaves the old file in place when any step
  fails.
- **Fuzzing parsers with a kept corpus** (adopt, P04 for `tam_parse_*`,
  P06 for `tam_json`). SQLite runs its SQL parser under fuzzers
  continuously and keeps every crashing input as a regression test.
  libtam's parsers (`tam_ini`, `tam_rec`, `tam_key_feed`, `tam_b64`,
  later `tam_json` and `tam_parse_*`) take untrusted bytes. A small
  dependency-free driver that mutates a seed corpus under ASan/UBSan
  belongs in `make test`; AFL++ (Arch `extra`) can drive the same entry
  points by hand.
- **Assertions as documentation of invariants** (adopt, principle).
  SQLite's `assert()` calls state what must be true, are compiled in for
  tests and out for release. libtam's test builds already enable
  sanitizers; internal `assert` on invariants costs nothing in release.
- **Measure branch coverage** (consider, P07). `gcov` comes with GCC.
  A coverage report before the 1.0 freeze shows which error paths no test
  reaches.

## Things to avoid

- **The amalgamation** (one generated `sqlite3.c`). It suits a library
  copied into other projects; libtam is a static archive with one `.c`
  per module, which keeps dead-code stripping and readable diffs.
- **A private test language.** SQLite's TCL harness predates its C
  tests; libtam keeps plain C tests run by `make test`.
- **100% MC/DC as a goal.** SQLite's aviation-grade coverage target is
  far beyond what libtam needs; aim for every error path being reached.

## Where to look

- sqlite.org/testing.html: "Anomaly Testing" (out-of-memory, I/O error
  and crash tests) and "Fuzz Testing"
- `libtam/Makefile` (`--wrap` use in the display tests)
- `libtam/tests/test_primitives.c` (`tam_str` allocation-failure test)
