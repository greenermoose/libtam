# glibc (GNU C Library)

Evaluated from local Arch Linux installation (`glibc 2.44`) and upstream
glibc documentation (2026-11-28). Starter/documentation notes; the `wcwidth` and fortify
facts were checked on this machine in the 2026-11-28 review.

## What it is

- **Language:** C and assembly.
- **License:** LGPLv2.1+.
- **Size:** ~1.3M+ lines of code; the default C library on Arch Linux
  and Void Linux (glibc edition).
- **Scope:** Full ISO C, POSIX, BSD, SysV, and GNU extensions, plus NSS
  (Name Service Switch), iconv, full locale tables, and dynamic linker
  (`ld.so`).

## Ideas worth taking

- **First-class Linux syscall exposure** (adopt, P04 / P05). Modern glibc
  exposes `pidfd_open`, `memfd_create`, `renameat2`, `copy_file_range`,
  `getrandom`, `close_range`, `epoll`, `signalfd`, `timerfd`, and
  `inotify`. `libtam` benefits from using these Linux primitives directly
  (with `syscall(SYS_...)` fallbacks where musl lags).
- **Modern BSD/POSIX safety additions** (adopt, P04). glibc 2.38+
  includes `strlcpy`/`strlcat`, alongside `reallocarray` and
  `explicit_bzero`, proving these idioms are now universal across Linux
  libcs.
- **Compiled-in sanitizer ecosystem via GCC/glibc** (adopt, already in
  `make test`). Arch's glibc + GCC ASan/UBSan gives fast, zero-setup
  memory and UB verification on every test run.
- **Clean `_FORTIFY_SOURCE=3` compile-time bounds checks** (adopt,
  P04). Arch's `/etc/makepkg.conf` builds every package with
  `-Wp,-D_FORTIFY_SOURCE=3`, so level 3 (not 2) is what packaged
  Tamlinux programs actually get; test at that level.

## Things to avoid

- **Relying on GNU-only extensions in public or internal APIs.**
  `argp.h`, `obstack.h`, `error.h`, `execinfo.h` (`backtrace`),
  `malloc_usable_size`, and `mallinfo2` break or behave differently on
  musl. (`qsort_r` is no longer on this list: POSIX.1-2024 standardized
  it with glibc's argument order, and musl has it, though only under
  `_GNU_SOURCE`/`_BSD_SOURCE`. The BSDs' older order still differs.)
- **The GNU `strerror_r` / `basename` trap under `_GNU_SOURCE`.**
  `libtam` compiles its `.c` files with `-D_GNU_SOURCE`, which silently
  switches glibc's `strerror_r` to return `char *` instead of `int`
  (unlike musl's POSIX `int` return). Never call `strerror_r` without
  explicit `#if` guarding, or prefer `strerror` in single-threaded paths
  / a small portable helper.
- **NSS `dlopen` static-linking failures.** Functions like `getpwnam` or
  `getaddrinfo` dynamically load `libnss_*.so` at runtime in glibc, so
  fully static glibc binaries warn or fail across glibc versions. Keep
  core `libtam` routines free of unnecessary NSS calls (for example,
  `tam_xdg_base` uses `$HOME` / `$XDG_*` rather than `getpwuid` where
  appropriate).
- **Heavy locale machinery.** glibc's `setlocale` + `iconv` subsystem is
  large and stateful; `libtam` should stay UTF-8-native (`tam_uni`) and
  keep machine parsers strictly locale-independent.
- **Letting the locale decide display width.** In glibc's `C` locale,
  `wcwidth(U+4E00)` returns -1 (measured on glibc 2.44); under `C.UTF-8`
  it returns 2. `tam_uni_width` inherits this today. See
  `ideas/unicode-text.md` and P08.

## Where to look

- Local headers in `/usr/include/` (`features.h`, `string.h`,
  `stdlib.h`, `sys/pidfd.h`, `sys/random.h`)
- GNU C Library Manual: Feature Test Macros, Low-Level I/O, Memory
  Allocation
