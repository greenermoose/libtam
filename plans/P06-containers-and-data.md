# P06: Containers, arenas, and structured data (0.19.x)

- **Status:** not started (planned; awaits Fred's word)
- **Versions:** 0.19.0 to 0.19.3
- **Roadmap phase:** PH06 (was PH05 / 0.18.x until Fred accepted the
  W20 order on 2026-11-28)

## Goal

Give `tam-atom`, the nine `fred.*` desktop apps, and Tamlinux CLI/TUI
tools compact, allocation-hygienic data structures, bounded JSON reading,
and calendar/time helpers without pulling in GLib or external parsers
(`ideas/tam-atom.md`, `ideas/glib.md`, `ideas/ccan-and-small-c.md`,
`ideas/apr-and-gnulib.md`, `ideas/json-readers.md`,
`ideas/tzcode-and-civil-time.md`).

## Versions

- **0.19.0: Region arena (`tam_arena.h`) and string slices (`tam_sv.h`)**
  - Add `tam_arena`:
    - A chained-block bump allocator with `new`, `alloc`,
      `alloc_zero`, `dup`, `mark`/`rewind`, and O(1) bulk `free`.
    - Returns `NULL` with `ENOMEM` on failure, never aborts.
    - Every allocation is aligned to `max_align_t`, and sizes go through
      P04's `tam_size_*` helpers.
    - Under AddressSanitizer, free space is poisoned and `rewind`
      re-poisons, so use-after-rewind is caught in tests.
  - Add `tam_sv`, a non-owning `{ const char *ptr; size_t len; }` value
    type, with prefix/suffix/trim/split/equals helpers for zero-copy
    parsing, and `tam_parse_*` entry points that take one.
- **0.19.1: Compact containers (`tam_vec.h`, `tam_map.h`)**
  - Add `tam_vec`: overflow-checked dynamic array with explicit OOM
    returns, which leave the vector unchanged, and a clean C17 API (no
    giant token-pasting macros).
  - Add `tam_map`, an open-addressing hash map:
    - Power-of-two capacity, linear probing, backward-shift deletion, so
      there are no tombstones.
    - Keyed with SipHash-1-3 from `tam_random_bytes`, or an explicit seed
      for deterministic tests, so hostile keys (JSON from the network)
      cannot flood it.
    - For the string keys of themes, configs and `fred.*` apps.
- **0.19.2: Bounded JSON pull reader (`tam_json.h`)**
  - The shape is decided: a pull reader (pdjson's model) first, and a DOM
    only if callers later show they want one, built on `tam_arena`.
    - `tam_json_next` returns the next event (object/array start and end,
      key, string, number, true, false, null, end, error).
    - `tam_json_skip` skips the current value.
    - String values are unescaped into a caller buffer or the arena.
    - Numbers come back as their validated text, for `tam_parse_i64` or
      `tam_parse_f64`, never as a `double` through `strtod`.
  - **Limits.** The depth cap is set at open time (default 64), with
    nesting tracked in a bitset; the input is a bounded buffer (read it
    with `tam_fs_read` or `tam_fd_read_all`).
  - **Validation.** Strict UTF-8, including escaped surrogate pairs.
  - **Errors.** A stack-allocated error struct (`line`, `offset`,
    `reason`).
  - **JSONC.** An opt-in flag accepts `//` and `/* */` comments and
    trailing commas, for Tamlinux's `.jsonc` configuration. Strict JSON
    is the default.
  - Pairs with `tam_str_cat_json*` for `fred.weather`, `fred.tides`,
    `fred.agents`, `pending.json`, and IPC.
  - Consumer follow-ups: replace tam-keys' `src/json.c` (251 lines) and
    tam-edit's JSON5 pair parser (`src/config.c`), one slice each.
- **0.19.3: Time and calendar helpers (`tam_time.h`)**
  - **Civil dates.** Integer civil-date math on `int64_t` day counts
    (Hinnant's `days_from_civil` and `civil_from_days`): days in month,
    weekday, leap years and date arithmetic, with no time zone and no
    `struct tm`.
  - **RFC 3339.** Strict parse and format:
    `YYYY-MM-DDTHH:MM:SS[.frac](Z|+HH:MM)`, exact field ranges, UTC
    seconds computed from civil dates. No `strptime` and no `timegm`
    (C23 has `timegm`; POSIX.1-2024 does not).
  - **Local time.** Only the process's zone, through `localtime_r` and
    `mktime`.
  - For `fred.clock`'s month grid, `fred.tides`' day boundaries, and
    `tam-atom`'s calendar widget.
  - `tam_monotonic_ms` / `tam_monotonic_ns` stay in `tam_io.h`; the P07
    audit decides whether clocks move here before 1.0.

## Acceptance

- `make test` passes under ASan and UBSan, and in P04's Alpine container, with:
  - `tam_json`: all 95 JSONTestSuite `y_` files parse; all 188 `n_` files
    fail cleanly; each of the 35 `i_` files has a recorded decision; plus
    depth-cap, truncation and invalid-UTF-8 cases, and the P04 fuzz driver
    over a JSON corpus.
  - `tam_map`: collisions, resizes and deletions under a fixed seed.
  - `tam_arena`: alignment, rewinds, and ASan catching use after rewind.
  - `tam_time`: leap-year boundaries, years before 1970 and after 2038,
    and RFC 3339 rejects.
  - The OOM harness for `tam_vec`, `tam_map`, `tam_arena` and `tam_json`.
- JSONTestSuite files copied into `tests/` are recorded in `UPSTREAM.md`
  and `COPYRIGHT` (MIT).
- `tests/check-headers.sh` and `tests/deps.sh` pass.

## Dependencies

Core `libtam.a` remains libc-only. No external libraries added;
JSONTestSuite is test data.

## Risks

- **Scope creep into a miniature GLib.** Keep the container set strictly
  to `tam_arena`, `tam_sv`, `tam_vec`, and `tam_map`; refuse linked-list
  zoos, object systems, or generic iterator frameworks.
- **Stack overflow on malicious JSON under musl.** The pull reader keeps
  no recursion and its depth cap is mandatory.
- **Callers wanting a DOM after all.** Add an arena-backed tree as a
  separate small module only when two consumers ask for it.

## Open points

- Whether a `fred.*` app needs several time zones at once (world clocks,
  tide stations elsewhere). If so, a later version reads TZif files
  directly (`ideas/tzcode-and-civil-time.md`); until then, local time is
  the process's zone.
