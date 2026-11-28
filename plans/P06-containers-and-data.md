# P06: Containers, arenas, and structured data (0.18.x)

- **Status:** not started (planned; awaits Fred's word)
- **Versions:** 0.18.0 to 0.18.3

## Goal

Give `tam-atom`, the nine `fred.*` desktop apps, and Tamlinux CLI/TUI
tools compact, allocation-hygienic data structures, bounded JSON reading,
and calendar/time helpers without pulling in GLib or external parsers
(`ideas/tam-atom.md`, `ideas/glib.md`, `ideas/ccan-and-small-c.md`,
`ideas/apr-and-gnulib.md`).

## Versions

- **0.18.0: Region arena (`tam_arena.h`) and string slices (`tam_sv.h`)**
  - Add `tam_arena`: a small chained-block bump allocator with `init`,
    `alloc`, `alloc_zero`, `dup`, `mark`/`rewind`, and O(1) bulk `free`,
    returning `NULL` with `ENOMEM` on failure (never aborting).
  - Add `tam_sv` (non-owning `{ const char *ptr; size_t len; }` value
    type) with prefix/suffix/trim/split/equals helpers for zero-copy
    parsing.
- **0.18.1: Compact containers (`tam_vec.h`, `tam_map.h`)**
  - Add `tam_vec`: overflow-checked dynamic array with explicit OOM
    returns and clean C17 API (no giant token-pasting macros).
  - Add `tam_map`: open-addressing hash map (power-of-two probing,
    seeded with `tam_random_bytes` or explicit test seed) for string and
    key lookups in themes, configs, and `fred.*` apps.
- **0.18.2: Bounded JSON reader (`tam_json.h`)**
  - Add a streaming/tokenized JSON parser (inspired by `jsmn`'s
    compactness) with strict UTF-8 and number validation, a fixed
    nesting-depth cap (safe on musl's 128 KiB thread stack), and a
    stack-allocated error struct (`line`, `offset`, `reason`), pairing
    with `tam_str_cat_json*` for `fred.weather`, `fred.tides`,
    `fred.agents`, `pending.json`, and IPC.
- **0.18.3: Time and calendar helpers (`tam_time.h`)**
  - Add ISO-8601 UTC/local parsing and formatting plus civil calendar
    math (days in month, weekday, leap years, date arithmetic) for
    `fred.clock`, `fred.tides`, and `tam-atom`'s calendar widget.

## Acceptance

- `make test` passes under ASan and UBSan, including fuzz/edge-case
  tests for `tam_json` (deep nesting, invalid UTF-8, truncated inputs,
  escaped surrogates), `tam_map` collisions/resizes, `tam_arena`
  alignment/rewinds, and `tam_time` leap-year boundaries.
- `tests/check-headers.sh` and `tests/deps.sh` pass.

## Dependencies

Core `libtam.a` remains libc-only. No external libraries added.

## Risks

- **Scope creep into a miniature GLib.** Keep the container set strictly
  to `tam_arena`, `tam_sv`, `tam_vec`, and `tam_map`; refuse linked-list
  zoos, object systems, or generic iterator frameworks.
- **Stack overflow on malicious JSON under musl.** Enforce an explicit
  nesting cap (e.g., 64) and iterative tokenization.

## Open points

- Whether `tam_json` should also offer an optional arena-backed DOM
  helper on top of the tokenizer, or stay tokenizer-only until `fred.*`
  apps show which is cleaner.
