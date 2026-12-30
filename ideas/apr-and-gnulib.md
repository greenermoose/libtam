# Apache Portable Runtime (APR) and GNU gnulib

Evaluated from upstream documentation and known design (2026-11-28).
Starter/documentation notes. Both are mature C portability/foundation
libraries that illustrate clear lessons on what to take and what to
avoid.

## What it is

- **Language:** C.
- **License:** Apache-2.0 (`APR`), LGPL/GPL (`gnulib`).
- **Size:** `APR` ~100k lines (runtime shared/static library); `gnulib`
  ~1M+ lines across hundreds of source-copied portability modules.
- **Scope:** `APR` wraps OS primitives (files, sockets, threads, DSOs,
  memory pools) for cross-OS portability (Linux, Windows, macOS,
  NetWare); `gnulib` supplies source-level replacement modules and m4
  autoconf probes so GNU tools compile on legacy Unixes.
- **Address:** `https://apr.apache.org/`; `gnulib`
  `https://www.gnu.org/software/gnulib/`.
- **Latest release:** APR 1.7.6 (2025-05-16) and APR-util 1.6.6
  (2026-11-02), so APR is still maintained. `gnulib` makes no releases
  and has no distribution tarball; it is taken from Git
  (`https://git.savannah.gnu.org/git/gnulib.git`).
- **Rechecked:** 2026-12-29, APR 1.7.6 / APR-util 1.6.6; gnulib (no
  releases)

## Ideas worth taking

- **Memory pools / arenas tied to request or phase lifetimes (`APR`
  `apr_pool_t`)** (adopt concept, simplified in P06). APR proved that
  tying allocations to a region/lifetime rather than individual
  `malloc`/`free` calls dramatically reduces leaks and simplifies
  cleanup. `tam_arena` (P06) takes the simple bump-allocator core
  without APR's complex subpool/cleanup-callback hierarchy.
- **Explicit portability test discipline (`gnulib`)** (adopt, P04).
  `gnulib` documents exact libc quirks across platforms (glibc, musl,
  BSD) and tests each module in isolation. `libtam` should maintain a
  compact Arch/Void/Alpine portability test checklist and standalone
  header checks (`tests/check-headers.sh`).

## Things to avoid

- **Hiding POSIX behind opaque OS-agnostic wrappers (`APR`).** Wrapping
  Linux file descriptors in `apr_file_t` and `apr_socket_t` prevents
  callers from using `poll()`, `pidfd`, `dirfd`, `O_CLOEXEC`, or
  Wayland fd passing (`SCM_RIGHTS`) cleanly. `libtam` works *with*
  Linux file descriptors, never hides them.
- **Custom error-code universes (`apr_status_t`).** Inventing a second
  error-code namespace forces constant translation at every syscall
  boundary. Keep `libtam`'s `-1` + `errno` convention.
- **Autotools / `m4` / source-copy code generation (`gnulib`).**
  `gnulib-tool` pulls in hundreds of m4 probes and generated header
  shims to support 1990s Unixes. `libtam` targets modern Linux (Arch,
  Void, Alpine) with plain `make`, C17, and zero configure scripts.
- **Abort-on-OOM wrappers (`gnulib` `xmalloc` / `xalloc_die`).**
  Acceptable in one-shot GNU CLI tools, wrong in a foundation library
  shared by long-running daemons and `tam-atom` GUI apps.

## Where to look

- APR documentation: `apr_pools.h`
- `gnulib` manual: "Portability notes" for glibc vs. musl functions
