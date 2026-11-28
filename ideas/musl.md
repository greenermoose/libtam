# musl libc

Evaluated from musl 1.2.x upstream documentation, design FAQ, and
Void/Alpine packaging conventions (2026-11-28). The 2026-11-28 review
checked the claims against the source (`~/Code/musl`, `7813e91`, version
1.2.6, released 2026-03-20; Alpine 3.23 ships 1.2.5).

## What it is

- **Language:** C (C99/C11) and minimal per-arch assembly.
- **License:** MIT.
- **Size:** ~100k lines of clean, readable C; the sole libc on Alpine
  Linux and the musl edition of Void Linux.
- **Scope:** Standards-first ISO C and POSIX C library designed for
  correctness, small footprint, and first-class static linking.

## Ideas worth taking

- **Single unified library architecture** (adopt, principle). musl puts
  `libc`, `libm`, `libpthread`, `librt`, and `libdl` in one place with
  zero circular dependencies and clean static linking. `libtam` mirrors
  this: one core static archive `libtam.a` with small, orthogonal `.c`
  units so linkers pull only what a binary uses.
- **UTF-8 as the only multibyte encoding** (adopt, already in `tam_uni`).
  musl treats UTF-8 as native and avoids giant locale tables. `libtam`
  and `tam-atom` share this exact design: UTF-8 everywhere, no legacy
  codepage abstraction.
- **Strict feature-test macro discipline** (adopt, already in 0.15.0,
  verify in P04). musl strictly hides non-standard symbols unless the
  right `_POSIX_C_SOURCE` / `_XOPEN_SOURCE` / `_GNU_SOURCE` macro is
  active. Testing `libtam` and its headers against musl immediately
  catches accidental namespace pollution.
- **No-bloat, readable C style** (adopt, principle). Every function in
  musl is short, self-contained, and avoids macro magic or hidden global
  constructors.

## Things to avoid

- **Ignoring musl's 128 KiB default thread stack size.** Code written on
  glibc often allocates 64 KiB+ buffers on the stack and crashes with
  SIGSEGV on musl threads. (The main thread's stack follows
  `RLIMIT_STACK`, usually 8 MiB, on both libcs; the limit bites in
  threads, which tam-atom apps and daemons may start.) `libtam` functions
  must keep stack frames small (<= 4 KiB) and heap- or arena-allocate
  larger buffers. libtam breaks this today in two places:
  `tam_sha256_fd` (`src/tam_sha256.c:110`, 64 KiB) and `copy_read_write`
  (`src/tam_fs_tree.c:32`, 64 KiB); P04 fixes both and adds
  `-Wframe-larger-than=4096`.
- **Assuming `syscall` wrappers exist for every recent Linux syscall.**
  musl is conservative about adding Linux-specific wrappers: 1.2.6 has no
  `pidfd_open`, `close_range` or `openat2` wrapper, and added `renameat2`
  only in 1.2.6 (WHATSNEW). `libtam` already calls
  `syscall(SYS_...)` directly (`tam_exec.c`, `tam_fs_tree.c`,
  `tam_internal.h`); keep that rule, with `ENOSYS` handling.
- **Trusting musl's `wcwidth` to match glibc's.** musl's width tables
  were last regenerated for Unicode 12.1 (2019, commit `e95538f`), so
  emoji from Unicode 13 to 15 measure 1 cell on musl and 2 on glibc
  (`ideas/unicode-text.md`). libtam should own its width table (P08).
- **Assuming `musl` defines `__MUSL__`.** By design, musl does not
  define an identification macro. Portability checks must test standards
  and feature macros (or `#ifdef __GLIBC__` only for documented glibc
  quirks), never `#ifdef __MUSL__`.
- **Assuming POSIX.1-2024 names are visible by default.** musl declares
  `strlcpy`, `explicit_bzero`, `reallocarray` and `qsort_r` only under
  `_GNU_SOURCE` or `_BSD_SOURCE` (`include/string.h`,
  `include/stdlib.h`). libtam's `.c` files set `_GNU_SOURCE`; public
  headers must not call them inline.
- **Relying on `mallocng` vs. glibc `ptmalloc` allocation quirks.**
  `mallocng` is stricter about out-of-bounds writes, double frees, and
  over-aligned assumptions, and has different multi-threaded contention
  characteristics. Using `tam_arena` (P06) for bulk temporary allocations
  eliminates allocator-dependent performance surprises across both libcs.

## Where to look

- musl documentation: "Functional differences from glibc" and
  "Design & Implementation"
- `~/Code/musl`: `WHATSNEW`, `src/ctype/wcwidth.c`, `include/string.h`,
  `include/stdlib.h`
- `libtam/src/tam_exec.c` (example of `pidfd` syscall handling)
- Alpine `musl-dev` and Void `musl-devel` package specs
