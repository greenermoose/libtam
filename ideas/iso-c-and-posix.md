# ISO C (C17 / C23) and POSIX.1-2024

Notes from ISO/IEC 9899:2018 (C17), ISO/IEC 9899:2024 (C23), and IEEE Std
1003.1-2024 (POSIX.1-2024) specifications and header contracts (2026-11-28).
Starter/specification notes; check exact libc version support before acting.
Corrected by the 2026-11-28 review: POSIX.1-2024 contents checked page by
page at pubs.opengroup.org (`qsort_r`, `getentropy`, `ppoll` are in Issue 8;
`explicit_bzero` and `timegm` are not), and GCC's default dialect checked
against the GCC 15 porting notes.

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
- **Explicit zeroing of sensitive memory (`memset_explicit` in C23)**
  (adopt, P04). Prevents dead-store elimination when wiping keys, tokens,
  or socket secrets. `explicit_bzero` is not in POSIX.1-2024 (no Issue 8
  page); it is a BSD/glibc/musl extension (musl declares it under
  `_GNU_SOURCE` or `_BSD_SOURCE`). `libtam` should expose `tam_memzero`
  backed by `explicit_bzero` (present in both libcs) with a volatile
  barrier fallback, and move to `memset_explicit` when both libcs ship it
  (musl 1.2.6 does not).
- **POSIX.1-2024 safe allocation and descriptors** (adopt, P04 / already
  in core). `reallocarray`, `pipe2`, `accept4`, `mkostemp`, `O_CLOEXEC`,
  `ppoll`, `getentropy` (at most `GETENTROPY_MAX` bytes per call), `qsort_r`
  (glibc's argument order: the context is the comparator's last argument),
  and `strlcpy`/`strlcat` are standardized in POSIX.1-2024. musl still
  declares several of them only under `_GNU_SOURCE`/`_BSD_SOURCE`, so they
  belong in libtam's `.c` files (built with `-D_GNU_SOURCE`), never in
  inline code in public headers.
- **`timegm` is C23, not POSIX** (note, P06). Both libcs have it, but
  POSIX.1-2024 does not; `tam_time` computes UTC itself from civil dates
  (`ideas/tzcode-and-civil-time.md`).
- **Zero-feature-macro public headers** (adopt, already in 0.15.0).
  Public headers rely only on ISO C17 plus minimal POSIX types where
  documented (`tam_tty.h`), letting every consumer pick its own
  `_POSIX_C_SOURCE` or `_XOPEN_SOURCE` on the compiler command line.
- **Headers that are clean under C23 as well as C17** (adopt, P04).
  GCC 15 changed its default dialect from gnu17 to gnu23 (GCC 15 porting
  notes). Arch has gcc 16 and Alpine 3.23 has GCC 15, so any consumer
  without `-std=` already compiles libtam's public headers as C23 (`bool`,
  `true`, `false` become keywords; `()` means no parameters).
  `tests/check-headers.sh` should compile every header under both.
- **C23 ergonomics in libtam's own sources (`nullptr`, `constexpr`,
  `typeof`, `<stdckdint.h>`, `#embed`)** (consider, P07). Only the
  question of libtam's own `-std=` remains; keep `-std=c17` until Void's
  and Alpine's compilers are confirmed at 15 or later.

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
  `<string.h>` (`memset_explicit`), `<time.h>` (`timegm`)
- GCC 15 porting notes (gcc.gnu.org/gcc-15/porting_to.html): default `-std=gnu23`
- IEEE Std 1003.1-2024 (POSIX.1-2024) Issue 8: `reallocarray`,
  `getentropy`, `qsort_r`, `strlcpy`, `pipe2`, `accept4`, `ppoll`
  (pubs.opengroup.org/onlinepubs/9799919799/functions/)
- `libtam/tests/check-headers.sh` (strict standalone header check)
