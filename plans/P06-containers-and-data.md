# P06: Containers, arenas, and structured data (0.19.x)

- **Status:** in progress (0.19.0–0.19.1 landed 2026-11-29; 0.19.2 next)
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

- **0.19.0: Region arena (`tam_arena.h`) and string slices (`tam_sv.h`)** — **Done (2026-11-29, W29)**
  - Added `include/tam_arena.h` and `src/tam_arena.c`:
    - Chained-block bump allocator with `tam_arena_new`, `tam_arena_alloc`,
      `tam_arena_alloc_zero`, `tam_arena_dup`, `tam_arena_strdup`,
      `tam_arena_strndup`, `tam_arena_mark`/`tam_arena_rewind`,
      `tam_arena_reset`, and bulk `tam_arena_free`.
    - Returns `NULL` with `ENOMEM` on failure (or `EINVAL` on bad args),
      never aborts, and leaves existing allocations intact.
    - Every allocation is aligned to `max_align_t`, and all size math uses
      `tam_chk.h`.
    - Under AddressSanitizer, unused and rewound space is poisoned (and
      unpoisoned before `free`), verified by `tests/test_arena.c` including
      a forked use-after-rewind death test and `tests/oom.c`.
  - Added `include/tam_sv.h` and `src/tam_sv.c`:
    - Non-owning `{ const char *ptr; size_t len; }` value type (`tam_sv_t`)
      with `TAM_SV_EMPTY`, `TAM_SV_LIT`, `TAM_SV_FMT`/`TAM_SV_ARG`,
      comparison, prefix/suffix/strip, bounded slice, locale-independent
      ASCII trim and `trim_chars`, `find_byte`/`rfind_byte`,
      `tam_sv_split_byte`, and `tam_sv_next_line`.
    - Added `tam_parse_sv_i64`, `tam_parse_sv_u64`, `tam_parse_sv_f64`, and
      `tam_parse_sv_bool` in `include/tam_parse.h` / `src/tam_parse.c`,
      verified by `tests/test_sv.c`.
- **0.19.1: Compact containers (`tam_vec.h`, `tam_map.h`)** — **Done (2026-11-29, W30)**
  - Added `include/tam_vec.h` and `src/tam_vec.c`:
    - Overflow-checked dynamic array (`tam_vec_t`) with `TAM_VEC_INIT`,
      `tam_vec_init`, `tam_vec_free`, `tam_vec_clear`, `tam_vec_reserve`,
      `tam_vec_shrink`, `tam_vec_resize`, `tam_vec_push`,
      `tam_vec_push_sized`, `tam_vec_push_uninit`, `tam_vec_extend`,
      `tam_vec_insert`, `tam_vec_pop`, `tam_vec_remove`,
      `tam_vec_swap_remove`, `tam_vec_at`, `tam_vec_back`, and thin
      typed helpers (`TAM_VEC_DATA`, `TAM_VEC_GET`, `TAM_VEC_PUSH`).
    - All capacity and byte-size math uses `tam_chk.h` and
      `tam_reallocarray()`; OOM or overflow returns `-1`/`NULL` with
      `ENOMEM` leaving the vector unchanged; self-aliasing across
      `realloc` is handled in `push`/`extend`/`insert`.
    - Verified by `tests/test_vec.c` and `tests/oom.c`.
  - Added `include/tam_map.h` and `src/tam_map.c`:
    - Opaque open-addressing hash map (`tam_map_t`) with power-of-two
      capacity (`<= 75%` load), linear probing, and backward-shift
      deletion (no tombstones).
    - Keyed with SipHash-1-3 (`tam_siphash13`) seeded from
      `tam_random_bytes()` via `tam_map_new`, or an explicit 128-bit
      seed via `tam_map_new_seeded` for deterministic tests.
    - Binary-safe `tam_sv_t` keys copied (NUL-terminated) on insert with
      `_cstr` convenience wrappers, `void *` values, `tam_map_put`
      returning `1` (insert), `0` (update + optional `out_prev`), or
      `-1` with `errno` leaving the map unchanged, plus `tam_map_next`
      stack-allocated iteration.
    - Verified by `tests/test_map.c` (official SipHash-1-3 test vectors,
      fixed-seed collision chains across wraparound, resizes, churn) and
      `tests/oom.c`.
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
