# musl libc

Evaluated from musl 1.2.x upstream documentation, design FAQ, and
Void/Alpine packaging conventions (2026-11-28). Starter/documentation
notes.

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
  SIGSEGV on musl threads. `libtam` functions must keep stack frames
  small (<= 4–8 KiB) and heap- or arena-allocate larger buffers.
- **Assuming `syscall` wrappers exist for every recent Linux syscall.**
  musl is conservative about adding Linux-specific wrappers (`pidfd_open`,
  `close_range`, `openat2`). `libtam` must guard wrapper usage or call
  `syscall(SYS_...)` directly with `ENOSYS` handling.
- **Assuming `musl` defines `__MUSL__`.** By design, musl does not
  define an identification macro. Portability checks must test standards
  and feature macros (or `#ifdef __GLIBC__` only for documented glibc
  quirks), never `#ifdef __MUSL__`.
- **Relying on `mallocng` vs. glibc `ptmalloc` allocation quirks.**
  `mallocng` is stricter about out-of-bounds writes, double frees, and
  over-aligned assumptions, and has different multi-threaded contention
  characteristics. Using `tam_arena` (P06) for bulk temporary allocations
  eliminates allocator-dependent performance surprises across both libcs.

## Where to look

- musl documentation: "Functional differences from glibc" and
  "Design & Implementation"
- `libtam/src/tam_exec.c` (example of `pidfd` syscall handling)
- Alpine `musl-dev` and Void `musl-devel` package specs
