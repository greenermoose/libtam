# C Toolchain Libraries: Arch Linux, Void Linux, and Alpine Linux

Arch Linux inspected locally (glibc 2.44, gcc 16.2.1, gcc-libs,
libxcrypt 4.5.2, linux-api-headers 7.3); Void Linux and Alpine Linux
verified in rootless Podman containers (2026-11-29):
- Alpine 3.23.8: GCC 15.2.0, musl 1.2.5, `fortify-headers`, SONAME `libc.musl-x86_64.so.1`.
- Void glibc: GCC 14.2.1 (`14.2.1+20250405_4`), glibc 2.41, `kernel-libc-headers` 6.14, SONAME `libc.so.6`.
- Void musl: GCC 14.2.1 (`14.2.1+20250405_4`), musl 1.2.6 (`1.2.6_2`), `kernel-libc-headers` 6.14, SONAME `libc.so`.

## What it is

- **Scope:** The C standard libraries and compiler runtime libraries
  shipped by default when compiling C programs on Tamlinux's three target
  Linux distributions:
  - **Arch Linux:** `glibc` only, `gcc` + `gcc-libs` (`libgcc`,
    `libatomic`, sanitizers), `libxcrypt`, `linux-api-headers`. Since
    glibc 2.34, `libpthread`, `libdl`, `librt`, and `libanl` are merged
    into `libc.so.6` (with stub `.a` archives for link compatibility);
    `libm` remains separate.
  - **Void Linux:** Two first-class editions: **glibc** and **musl**,
    both with `base-devel`, `gcc` (`libgcc`, `libatomic`), `libxcrypt`,
    and Linux kernel headers. Void's musl edition packages standalone
    compatibility libraries (`musl-fts`, `musl-obstack`,
    `argp-standalone`, `libexecinfo`, `libucontext`, `musl-legacy-compat`)
    specifically to patch GNU software that assumes glibc.
  - **Alpine Linux:** **musl** only (`build-base`, `musl-dev`,
    `fortify-headers`, `libgcc`, `libatomic`, `linux-headers`). Like
    Void musl, Alpine relies on optional compatibility packages
    (`libucontext`, `bsd-compat-headers`, `argp-standalone`, `musl-fts`;
    `libexecinfo` is retired/deprecated) only for upstream software that
    fails strict POSIX portability.

## Three-distro guaranteed baseline

| Capability | Arch (glibc) | Void (glibc) | Void (musl) | Alpine (musl) | Safe in `libtam` core? |
|---|---|---|---|---|---|
| ISO C17 + `<math.h>` (`-lm`) | Yes | Yes | Yes | Yes | Yes |
| POSIX.1-2008 / 2024 (`_POSIX_C_SOURCE=200809L`) | Yes | Yes | Yes | Yes | Yes |
| `poll`, `ppoll`, `epoll`, `signalfd`, `timerfd`, `inotify`, `eventfd` | Yes | Yes | Yes | Yes | Yes (Linux-native) |
| `pidfd_open` / `syscall(SYS_pidfd_open)` | Wrapper + syscall | Wrapper + syscall | Syscall | Syscall | Yes (via `SYS_` fallback) |
| `getrandom` / `getentropy` | Yes | Yes | Yes | Yes | Yes |
| `renameat2`, `copy_file_range`, `memfd_create` | Yes | Yes | Yes | Yes | Yes (with `ENOSYS` fallback) |
| `reallocarray`, `explicit_bzero`, `strlcpy` | Yes (`strlcpy` since 2.38) | Yes | Yes (`_GNU_SOURCE`/`_BSD_SOURCE`) | Yes (same) | Yes, in `.c` files only |
| `libgcc` / `libatomic` (compiler runtime) | Yes | Yes | Yes | Yes | Implicit via CC |
| `_FORTIFY_SOURCE` compile-time checks | Built into glibc; makepkg uses level 3 | Built into glibc | Optional | `fortify-headers` | Test with `-D_FORTIFY_SOURCE=3` |
| `argp.h`, `obstack.h`, `fts.h`, `error.h`, `execinfo.h` | Built into glibc | Built into glibc | Separate pkgs | Separate / retired | **No — never use** |
| `sys/queue.h`, `sys/tree.h`, `sys/cdefs.h` | Partial (`queue.h`) | Partial | Optional | `bsd-compat-headers` | **No — never require** |
| Static binaries (`-static`) | Broken with NSS | Broken with NSS | First-class | First-class | Keep `libtam.a` static-safe |
| Default C dialect (no `-std=`) | gnu23 (gcc 16) | gnu17 (gcc 14.2.1) | gnu17 (gcc 14.2.1) | gnu23 (GCC 15) | Stay `-std=c17`; headers clean under C17+C23 |
| `wcwidth` Unicode tables | 15+ (measured) | same as Arch | 12.1 | 12.1 | **No: own the table (P08)** |

## Ideas worth taking

- **Design for the intersection of glibc and musl** (adopt, P04).
  If `libtam` never touches `argp.h`, `obstack.h`, `fts.h`, `error.h`,
  `execinfo.h`, `sys/cdefs.h`, or `sys/queue.h`, then `libtam` and
  `tam-atom` compile cleanly on Arch, Void (glibc and musl), and Alpine
  with zero compatibility packages.
- **Test under `fortify-headers` / `-D_FORTIFY_SOURCE=3` and musl**
  (adopt, P04). Alpine enables `fortify-headers` by default and Arch's
  makepkg uses level 3; building `libtam` with fortification catches
  buffer-size mismatches at compile time on both glibc and musl.
- **A musl build in an Alpine container** (adopt, P04; Fred,
  2026-11-28). It tests Alpine's real musl, `linux-headers` and
  `fortify-headers`. Arch's `extra/musl` package (1.2.6, with a
  `musl-gcc` wrapper) was the lighter alternative (reject): it builds
  against Arch's glibc-oriented kernel headers, so it checks the libc
  but not the distribution. The container runs under rootless Podman
  (Fred, 2026-11-28).
- **Use Linux syscall wrappers with `ENOSYS` / `SYS_*` fallbacks**
  (adopt, already in `tam_exec` / `tam_fs_tree`, formalize in P04).
  Newer Linux syscalls (`pidfd_open`, `renameat2`, `copy_file_range`,
  `close_range`) appear in glibc headers before musl adds C wrappers;
  probing or calling `syscall(SYS_...)` with a graceful fallback works
  identically on all three distros.
- **Keep `libtam` free of `libxcrypt` and `libucontext`** (adopt,
  principle). Password hashing and user-space context switching belong
  outside the core foundation library; omitting them keeps link lines
  to `-lc` (and `-lm` when math is used).

## Things to avoid

- **Assuming `musl-fts`, `argp-standalone`, or `bsd-compat-headers` are
  installed.** Those exist as crutches for legacy GNU/BSD codebases.
  `libtam` already has `tam_fs_walk` instead of `fts(3)` and should never
  pull in compatibility shims.
- **Assuming `glibc`'s `strerror_r` GNU signature or `basename` side
  effects.** Under `_GNU_SOURCE`, glibc's `strerror_r` returns `char *`
  while musl always provides the POSIX `int` signature. Always write
  portable wrappers or avoid `strerror_r` pitfalls explicitly.
- **Assuming large default thread stacks.** glibc defaults to ~8 MiB;
  musl defaults to 128 KiB. Never put large buffers (e.g., 64 KiB arrays)
  on the stack in library functions.
- **Linking `libtam` to `libpthread` / `librt` / `libdl` explicitly
  without need.** Modern glibc and musl both include them in `libc`;
  avoiding unnecessary `-l` flags keeps `libtam.pc` minimal.

## Where to look

- Local Arch toolchain: `pacman -Qi glibc gcc gcc-libs libxcrypt linux-api-headers`
- Void Linux `void-packages` templates: `musl`, `base-devel`, `musl-fts`,
  `argp-standalone`
- Alpine Linux `aports`: `main/build-base`, `main/musl`,
  `main/fortify-headers`, `main/bsd-compat-headers`
- `libtam/Makefile` and `libtam/tests/check-headers.sh`
