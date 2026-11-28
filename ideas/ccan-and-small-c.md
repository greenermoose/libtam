# CCAN and Small C Libraries (SDS, klib, libowfat, arenas, jsmn/yyjson, Monocypher)

Evaluated from upstream documentation and known design (2026-11-28).
Starter/documentation notes covering focused, zero-dependency C
libraries and idioms that match `libtam`'s size and philosophy.

## What it is

- **Language:** C (C99/C11/C17), zero external dependencies.
- **Licenses:** MIT / BSD / CC0 / GPLv2+ (varies by project; ideas only,
  no code copied).
- **Scope:** Small, self-contained C modules solving one problem well:
  - **CCAN (Comprehensive C Archive Network):** Single-purpose modules
    (`tal` hierarchical allocator, `htable`, `array_size`, `container_of`,
    `typesafe_cb`, `str`).
  - **SDS (Simple Dynamic Strings):** Binary-safe dynamic strings with
    hidden header (already the design ancestor of `tam_str`).
  - **klib / uthash:** Compact open-addressing hash tables (`khash`)
    and dynamic vectors (`kvec`).
  - **libowfat:** Overflow-checked integer math (`add_of`, `mul_of`),
    zero-copy `scan`/`fmt` parsers, safe buffers.
  - **Region/bump arenas (talloc / arena idioms):** Linear allocation
    with O(1) bulk reset/free and optional scratch checkpoints.
  - **jsmn / yyjson:** Minimalist zero-allocation JSON tokenizers
    (`jsmn`, about 470 lines) and fast bounded JSON parsers (`yyjson`).
    `ideas/json-readers.md` (2026-11-28 review) compares JSON readers
    in more depth and picks a pull reader over jsmn's token array.
  - **Monocypher:** Small, auditable, constant-time C cryptography
    (single `.c`/`.h` pair) when crypto beyond SHA-256 is ever needed.

## Ideas worth taking

- **Region / bump arena allocator (`tam_arena`)** (adopt, P06).
  A ~150-line chained-block bump allocator with `init`, `alloc`,
  `alloc_zero`, `dup_str`, `mark`/`rewind`, and `free`. Eliminates
  dozens of individual `free()` error paths during JSON/INI/layout
  parsing and per-request work in CLI tools and `tam-atom` apps, and
  avoids glibc vs. musl `malloc` differences.
- **Zero-copy string slices (`tam_sv` / `tam_slice`)** (adopt, P06).
  Pointer + length value type with prefix/suffix/split/trim/equals
  helpers; pairs naturally with `tam_arena`, `tam_json`, and `tam_ini`.
- **Compact open-addressing hash map (`tam_map`) and typed vector
  (`tam_vec`)** (adopt, P06). Inspired by `khash`/`CCAN htable` and
  `kvec`, but written in clean, debuggable C17 (avoiding unreadable
  multi-page token-pasting macros): power-of-two linear/Robin-Hood
  probing, explicit OOM returns, and a seeded hash. The 2026-11-28
  review picks SipHash-1-3 (keyed, small, the default in Rust's
  `HashMap` for the same flooding reason) over FNV-1a, which an attacker
  can collide at will; deletion by backward shift avoids tombstones.
- **Bounded, streaming/tokenized JSON reader (`tam_json`)** (adopt,
  P06). Inspired by `jsmn`'s simplicity (~400–600 lines, zero recursion
  beyond a bounded depth cap, strict UTF-8 and number validation,
  explicit size cap), paired directly with `libtam`'s existing
  `tam_str_cat_json*` writers. Directly serves `fred.weather`,
  `fred.tides`, `fred.agents`, `pending.json`, and compositor IPC.
- **Overflow-checked arithmetic (`libowfat` / C23 `<stdckdint.h>`)**
  (adopt, P04). Tiny inline helpers (`tam_add_overflow`,
  `tam_mul_overflow`) used across `tam_vec`, `tam_arena`, `tam_str`,
  and `tam_fs`.
- **`ARRAY_SIZE` / `TAM_ARRAY_LEN` and compile-time static assertions**
  (adopt, P04). C17 `_Static_assert` plus safe array-length macro.
- **Monocypher-style single-file auditable crypto** (consider, future).
  `libtam` already has `tam_sha256`; if Tamlinux ever needs HMAC,
  AEAD, or Ed25519 signatures, follow Monocypher's small, constant-time,
  zero-dependency C style rather than linking OpenSSL.

## Things to avoid

- **Giant header-only token-pasting macro libraries (`klib`, `uthash`) in
  public APIs.** Unreadable compiler errors, poor debugger stepping,
  and code bloat across translation units. Keep public `libtam` APIs as
  normal C17 functions (with tiny type-safe wrapper macros only where
  they stay obvious and short).
- **Single-header `#define FOO_IMPLEMENTATION` distribution.** `libtam`
  is already a clean static archive (`libtam.a`); separate `.h` and `.c`
  files keep compile times fast and `tests/check-headers.sh` strict.
- **Unseeded hash tables exposed to untrusted input.** Always seed
  `tam_map` hashing from `tam_random_bytes` (or a caller seed for
  deterministic tests) to prevent hash-flooding DoS.
- **Unbounded recursive JSON parsers.** Always enforce a nesting depth
  cap (e.g., 64 levels) so malicious or malformed JSON cannot blow
  musl's 128 KiB thread stack.

## Where to look

- CCAN: `ccan/htable`, `ccan/tal`, `ccan/array_size`
- `jsmn` (~350-line JSON tokenizer design)
- `libowfat` `safemult.h`
- `libtam/src/tam_str.c` and `libtam/src/tam_sha256.c`
