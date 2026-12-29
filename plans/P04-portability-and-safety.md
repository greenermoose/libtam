# P04: Portability, safety, and test harness (0.16.x)

- **Status:** done (`0.16.0`, `0.16.1`, and `0.16.2` done on 2026-11-28)
- **Versions:** 0.16.0 to 0.16.2
- **Roadmap phase:** PH03

## Goal

Guarantee that `libtam` (and `tam-atom` on top of it) compiles and behaves
identically across Arch Linux (glibc), Void Linux (glibc and musl), and
Alpine Linux (musl) with zero compatibility shims; prove its error-path
promises with fault-injection tests; and add the checked arithmetic,
memory hygiene, and strict parsing primitives that standard C lacks
(`ideas/distro-toolchains.md`, `ideas/musl.md`, `ideas/bsd-libc.md`,
`ideas/iso-c-and-posix.md`, `ideas/sqlite.md`,
`ideas/linux-kernel-lib.md`).

Gentoo (glibc, OpenRC) became the fourth rootstock later (D317,
2026-12-19), so this plan's test matrix does not include it.

## Versions

- **0.16.0: Cross-libc build matrix, test harness, and audit**
  - **musl build in an Alpine container under rootless Podman** (Fred,
    2026-11-28). Add `make test-musl`:
    - It runs `make test` inside a pinned Alpine image (3.23 or the
      current stable at the time, recorded by digest in
      `tests/musl/README`) with `build-base`, `linux-headers` and
      `fortify-headers`.
    - The source tree is mounted read-only and the build goes into a
      scratch directory, so the container never writes to the checkout.
    - It tests the real musl, kernel headers and fortify-headers that
      Alpine users get, which `musl-gcc` on Arch would not.
    - It runs as Fred's user with rootless Podman, never Docker or root.
      If `podman` is missing, `make test-musl` says so and stops; it is
      not part of plain `make test`.
    - Before the first run, install `extra/podman` (6.1.4 on
      2026-11-28) with Fred's approval, through `pkexec pacman -S
      podman` or a short script he runs. Fred's account already has
      `/etc/subuid` and `/etc/subgid` ranges, which rootless Podman
      needs (checked 2026-11-28).
  - **Hardened builds.** Build and test with `-D_FORTIFY_SOURCE=3` (Arch
    makepkg's level) and `-O2`, since fortification needs optimization.
  - **C23 header check.** `tests/check-headers.sh` compiles every public
    header standalone under `-std=c17` and `-std=c23` with `-Wall -Wextra
    -Wpedantic -Werror`. GCC 15+ consumers default to gnu23.
  - **Stack frames.** Add `-Wframe-larger-than=4096` to libtam's own
    build. Move the two known 64 KiB stack buffers to the heap:
    `tam_sha256_fd` (`src/tam_sha256.c:110`) and `copy_read_write`
    (`src/tam_fs_tree.c:32`). Review the `PATH_MAX` frame in
    `src/tam_walk.c:18`.
  - **Out-of-memory fault injection.** `tests/oom.c` wraps `malloc`,
    `calloc` and `realloc` with `-Wl,--wrap` (the pattern the display
    tests already use, `Makefile` `--wrap=`). It fails the Nth call and
    reruns each covered operation for N = 1, 2, ... until it succeeds,
    checking each time for a clean error, no leak (ASan), and unchanged
    caller state. Cover `tam_str`, `tam_fs_read`, `tam_fd_read_all`,
    `tam_exec`, `tam_ini`, `tam_rec`, `tam_path_*` and `tam_xdg_*`.
  - **Seeded fuzz driver.** `tests/fuzz.c` mutates a small checked-in
    corpus with a fixed seed and feeds `tam_ini_parse_string`,
    `tam_rec_parse`, `tam_key_feed` and `tam_b64_decode` under
    ASan/UBSan for a bounded number of rounds in `make test`. The same
    entry points can be driven by AFL++ (`extra/afl++`) by hand.
  - **Portability audit** of every `src/` file:
    - `strerror_r` and `basename`.
    - `syscall(SYS_...)` fallbacks. musl 1.2.6 has no `pidfd_open` or
      `close_range` wrapper.
    - POSIX.1-2024 names that musl hides without `_GNU_SOURCE`.
  - **Records.**
    - `tests/deps.sh` (modelled on `tam-atom/tests/deps.sh`) checks with
      `readelf -d` that core test binaries need only `libc`.
    - `arch/dependencies.md`: build, test-only and runtime dependencies
      for each archive.
    - `arch/principles.md`: the rules from `ideas/synthesis.md` "What we
      refuse".
- **0.16.1: Checked arithmetic, memory hygiene, and randomness**
  - Add `tam_chk.h`:
    - Overflow-flag helpers matching C23 `<stdckdint.h>` semantics
      (`tam_add_overflow`, `tam_sub_overflow`, `tam_mul_overflow`, inline
      functions per type over `__builtin_*_overflow` with a portable
      fallback).
    - Saturating allocation-size helpers (`tam_size_add`, `tam_size_mul`,
      `tam_struct_size`, returning `SIZE_MAX` on overflow, as the Linux
      kernel's `overflow.h` does).
    - A `TAM_ARRAY_LEN` that refuses a pointer at compile time.
  - Add `tam_reallocarray`, `tam_memzero`, `tam_timingsafe_eq` and
    `tam_random_bytes`:
    - `tam_memzero` uses `explicit_bzero`, which both libcs provide but
      POSIX does not, with a volatile barrier fallback.
    - `tam_random_bytes` uses Linux `getrandom(2)`, retries on `EINTR`
      and short reads, and fails cleanly instead of falling back to
      `/dev/urandom` silently.
  - Use the size helpers inside libtam wherever it computes an allocation
    size (`tam_str`, `tam_fs_read`, `tam_fd_read_all`, `tam_rec`).
- **0.16.2: Strict, locale-independent parsing (`tam_parse.h`)**
  - Add `tam_parse_i64`, `tam_parse_u64`, `tam_parse_f64` and
    `tam_parse_bool`, inspired by OpenBSD `strtonum`, systemd
    `parse-util`, Linux `kstrtox` and BusyBox `bb_strtou`:
    - Take an explicit `(ptr, len)` and an explicit base.
    - Reject empty input, leading whitespace and signs where they do not
      belong, trailing garbage, and overflow (`EINVAL` vs `ERANGE`).
    - A `TAM_PARSE_NEWLINE` flag accepts exactly one trailing `\n`, as
      sysfs and `/proc` values end with one.
    - Floats parse under a cached `newlocale(LC_NUMERIC_MASK, "C", 0)`
      selected with `uselocale` (both POSIX.1-2008), not `strtod_l`, which
      is not POSIX.
  - Migrate libtam's own four call sites: `src/tam_key.c:468,478`,
    `src/tam_vt.c:145` and `src/tam_display_fbcon.c:42`.
  - Record consumer migration slices, one per repository, from the
    2026-11-28 count of about 116 `strto*`/`ato*` calls: tam (32),
    tam-hide (14), tam-edit (13), tam-clam, tam-data, tam-keys and
    tam-pane (11 each), tam-knox (9), and the rest.

## Consumer migration slices (0.16.2 follow-ups)

Recorded from the 2026-11-28 scan of `strto*`/`ato*` call sites outside
`tests/` (one follow-up slice per repository, executed in each owning repo):

| Repository | `strto*`/`ato*` sites | Notes |
| --- | ---: | --- |
| `tamlinux` | 42 | Core `tam-*` commands |
| `tam` | 32 | CLI and knowledge query tools |
| `tam-pane` | 20 | Compositor config, IPC, and CLI |
| `tam-hide` | 14 | Lock screen and session timeouts |
| `tam-edit` | 13 | Editor options and line/column parsing |
| `tam-data` | 12 | Data CLI and table formatting |
| `tam-keys` | 11 | Keybinding / Ta GUI app |
| `tam-clam` | 11 | Shell arithmetic, jobs, and builtins |
| `tam-knox` | 9 | Secret store and key/timeout parsing |
| `tam-last` | 5 | Terminal emulator options and CSI params |
| `tam-atom` | 4 | Toolkit config and geometry parsing |
| `tam-view` | 1 | Viewer CLI option |

## Acceptance

- `make test` passes under ASan and UBSan and at `-O2
  -D_FORTIFY_SOURCE=3` on Arch, and `make test-musl` passes in the
  pinned Alpine container.
- `tests/check-headers.sh` passes for every public header under strict
  C17 and C23.
- The OOM harness reaches every allocation in the covered functions, and
  no run leaks or changes caller state.
- `tests/deps.sh` confirms core test binaries depend only on `libc`.
- No frame over 4 KiB in libtam's own objects (the compiler warning is
  clean).
- No references to `argp.h`, `obstack.h`, `fts.h`, `error.h`,
  `execinfo.h`, or `libbsd` anywhere in `libtam`.

## Dependencies

Core `libtam.a` remains libc-only. Test-only:
- Rootless Podman (`extra/podman`) and the pinned Alpine image, for
  the musl build.
- Optionally `afl++`, for manual fuzzing.

Both go in `arch/dependencies.md` as test-only, and each install or
privilege change needs Fred's approval.

## Risks

- **The container checks Alpine, not Void musl.** Alpine and Void
  share musl but not their kernel headers or compiler versions. Record
  Void musl as a P07 audit item.
- **ASan inside the container.** Alpine's GCC sanitizer support on musl
  is narrower than glibc's (UBSan works; ASan may not). Run UBSan in the
  container and ASan on Arch; record what the container skips.
- **The OOM harness finds real bugs in existing functions.** Expected;
  fix each as a patch-level change with a `bugs/` record, in this phase.
- **`-Wframe-larger-than` flags code in the experimental display
  archives.** Apply the limit to `libtam.a` first; record display
  findings in `bugs/`.

## Open points

- Decided (Fred, 2026-11-28): do not use `__attribute__((cleanup))` RAII
  macros in `libtam` (Option B). Keep explicit `goto` / cleanup blocks so
  lifetimes and `errno` preservation stay visible and `.c` files stay pure
  ISO C17 (recorded in `arch/principles.md`).
- Decided (Fred, 2026-11-28): the container runtime is rootless
  Podman. Docker stays installed but unused here: its group is
  root-equivalent, and Fred's account is not in it.
