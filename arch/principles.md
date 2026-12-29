# libtam Design Principles

These rules govern every change to `libtam`. They come from the library's
cross-distro survey (`ideas/synthesis.md`), consumer needs across Tamlinux's
C programs, and Fred's recorded decisions.

## Core commitments

- **One libc-only core archive (`libtam.a`).** `libtam.a` and `libtam-render.a`
  link statically and depend only on the C library at run time (enforced by
  `tests/check-source.lua deps` using `readelf -d`). Anything needing an external library
  lives in its own archive (`libtam-portal.a` for D-Bus, experimental
  `libtam-display.a` for DRM, `libtam-display-session.a` for logind).
- **Identical across Alpine (musl), Arch (glibc), Gentoo (glibc), and Void
  (glibc and musl).** The container tests cover Alpine and Void; Gentoo has
  none, and is covered by builds on Gentoo itself.
  Never rely on `argp.h`, `obstack.h`, `fts.h`, `error.h`, `execinfo.h`,
  `libbsd`, or `bsd-compat-headers`. Use `syscall(SYS_...)` with `ENOSYS`
  fallbacks where musl lacks a libc wrapper (e.g. `renameat2`, `close_range`,
  `pidfd_open`).
- **Small stack frames (`<= 4 KiB`).** musl's default thread stack is 128 KiB.
  All objects in `libtam.a`, `libtam-portal.a`, and `libtam-render.a` compile
  cleanly under `-Wframe-larger-than=4096`.
- **C17 source, C17+C23 clean public headers.** `libtam` builds as `-std=c17
  -D_GNU_SOURCE` with `-O2 -D_FORTIFY_SOURCE=3`. Public headers set no feature
  macros (since `0.15.0`) and compile standalone under strict `-std=c17` and
  `-std=c23` with `-Wall -Wextra -Wpedantic -Werror` (`tests/check-source.lua headers`).
- **Explicit cleanup, no `__attribute__((cleanup))`** (Fred, 2026-11-28).
  Use explicit `goto` / cleanup blocks (and `tam_arena` once P06 lands) so
  lifetimes, cleanup order, and `errno` preservation stay visible and the
  sources remain pure ISO C17 without compiler-extension destructors.
- **POSIX error convention.** Functions return `-1` with `errno` set (or
  `NULL` with `errno` set for pointers), plus stack-allocated error structs
  for parsers (`tam_rec_error_t`). Error paths leave caller state intact
  (proven by `tests/oom.c` under ASan).
- **Never flip semantics under the same signature.** A breaking semantic
  change must break compilation for unmigrated callers (rename or change
  arguments).

## What we refuse, and why

- **Runtime object/type systems** (`GObject`, `Eo`) and **build-time code
  generation** (`Eolian`, `gnulib-tool`, `autoconf`/`m4`): they hide lifetimes,
  complicate debugging, and bloat builds. Checked-in generated tables whose
  generators are committed and need no network during `make` are acceptable.
- **Abort-on-OOM** (`g_malloc`, `xmalloc`, BusyBox `xfuncs`): a foundation
  library shared by long-running daemons and GUI apps must return `ENOMEM`
  cleanly and leave caller state intact.
- **External runtime dependencies in `libtam.a`** (`libbsd`, `pcre2`, `libffi`,
  `libxcrypt`, `libucontext`, `musl-fts`, `argp-standalone`, `libgrapheme`,
  `utf8proc`): core stays libc-only.
- **Letting the locale or libc decide machine behaviour:** no `strtod` under
  `LC_NUMERIC` for machine numbers, no `wcwidth` for display width once P08
  lands, no `strptime`.
- **Hidden global singletons and background threads:** pass explicit handles
  and keep the core single-threaded and deterministic.
- **Opaque OS wrappers hiding Linux fds:** Tamlinux is Linux-native and works
  directly with file descriptors.
- **Giant token-pasting macro containers** (`klib`, `uthash`, `sys/tree.h`) in
  public headers: unreadable diagnostics and poor debugger ergonomics.
- **Recursive, allocate-per-value parsers** (`cJSON`): recursion depth must
  never follow hostile input.
- **Windows and widgets in `libtam`:** windows, text layout, themes and widgets
  belong in `tam-atom`. The low-level code that both `tam-atom` and the terminals
  need lives here, in optional archives: the Wayland wire, TrueType and
  antialiased filling, and keymaps (Fred, 2026-12-25; plan P11). The core
  `libtam.a` stays free of all of it.
