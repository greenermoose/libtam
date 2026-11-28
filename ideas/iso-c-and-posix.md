# ISO C (C17 / C23) and POSIX.1-2024

Notes from ISO/IEC 9899:2018 (C17), ISO/IEC 9899:2024 (C23), and IEEE Std
1003.1-2024 (POSIX.1-2024) specifications and header contracts (2026-11-28).
Starter/specification notes; check exact libc version support before acting.

## What it is

- **Language:** C (ISO C17 is libtam's current baseline; C23 is the
  ratified successor; POSIX.1-2024 is the current Unix system interface
  standard).
- **License:** Open standards implemented by glibc, musl, and BSD libcs.
- **Size:** 29 headers in C17 (31 in C23); ~80+ headers in POSIX.1-2024.
- **Scope:** Fundamental types, memory allocation, strings, stdio, math,
  atomics, threads, and POSIX files, processes, sockets, signals, and
  clocks.

## Ideas worth taking

- **Checked integer arithmetic (`<stdckdint.h>` in C23)** (adopt, P04).
  `ckd_add`, `ckd_sub`, and `ckd_mul` return a boolean overflow flag
  without invoking signed-overflow UB. In C17, `libtam` can wrap
  `__builtin_add_overflow` / `__builtin_mul_overflow` (supported by both
  GCC and Clang) with a portable fallback, and match C23 semantics cleanly.
- **Explicit zeroing of sensitive memory (`memset_explicit` in C23,
  `explicit_bzero` in POSIX.1-2024)** (adopt, P04). Prevents dead-store
  elimination when wiping keys, tokens, or socket secrets. `libtam`
  should expose `tam_memzero` backed by `explicit_bzero` /
  `memset_explicit` where available with a volatile barrier fallback.
- **POSIX.1-2024 safe allocation and descriptors** (adopt, P04 / already
  in core). `reallocarray`, `pipe2`, `accept4`, `mkostemp`, `O_CLOEXEC`,
  `ppoll`, `getentropy`, and `strlcpy`/`strlcat` are now standardized in
  POSIX.1-2024. Adopting these idioms keeps `libtam` aligned with modern
  glibc and musl without custom hacks.
- **Zero-feature-macro public headers** (adopt, already in 0.15.0).
  Public headers rely only on ISO C17 plus minimal POSIX types where
  documented (`tam_tty.h`), letting every consumer pick its own
  `_POSIX_C_SOURCE` or `_XOPEN_SOURCE` on the compiler command line.
- **C23 ergonomics (`nullptr`, `constexpr`, `typeof`, `#embed`)**
  (consider, P07). Useful once Arch, Void, and Alpine default toolchains
  all ship full C23 support without friction; keep `-std=c17` until then.

## Things to avoid

- **Standard C string and parsing footguns.** `strcpy`, `strcat`,
  `strncpy` (silent missing NUL), `sprintf`, `strtok` (global state),
  `atoi`/`atol`/`atof` (UB on overflow, no error reporting), and
  `strtol` (easy to misuse `errno`, trailing garbage, and whitespace).
  `libtam` replaces these with `tam_str`, `tam_slice`, and strict
  `tam_parse_*` functions.
- **Annex K bounds-checking interfaces (`strcpy_s`, `memcpy_s`).**
  Neither glibc nor musl implements Annex K; relying on it breaks
  portability immediately.
- **`<threads.h>` (`thrd_create`, `mtx_t`).** Thin wrapper over pthreads
  with inconsistent availability and poorer tooling than POSIX
  `<pthread.h>`. Keep `libtam` core single-threaded where possible and
  use POSIX pthreads only when threading is explicitly required.
- **Locale-dependent formatting and parsing (`strtod`, `isalpha`,
  `snprintf` floats).** A user's `LC_NUMERIC` can turn `.` into `,` and
  break JSON, INI, or telemetry numbers. `libtam` parsers and formatters
  for machine formats must be strictly C-locale / ASCII.
- **Async-signal-unsafe work in signal handlers.** POSIX restricts signal
  handlers to a tiny list of async-signal-safe calls; event-driven
  programs should route signals through `signalfd` or a self-pipe into
  `tam_loop` (P05).

## Where to look

- ISO/IEC 9899:2018 (C17) and ISO/IEC 9899:2024 (C23) `<stdckdint.h>`,
  `<string.h>` (`memset_explicit`)
- IEEE Std 1003.1-2024 (POSIX.1-2024) Issue 8: `reallocarray`,
  `getentropy`, `strlcpy`, `pipe2`, `accept4`, `ppoll`
- `libtam/tests/check-headers.sh` (strict standalone header check)
