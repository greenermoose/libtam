# P07: API review and 1.0 freeze (0.20.x–1.0.0)

- **Status:** not started (planned; awaits Fred's word)
- **Versions:** 0.20.0 to 1.0.0
- **Roadmap phase:** PH07

## Goal

Audit every public header, error convention, and archive boundary across
glibc and musl, write `man3` reference pages, and freeze `libtam` 1.0.0
aligned with `tam-atom` 1.0 and Tamlinux 1.0.

## What 1.0 freezes

Decided by Fred on 2026-11-28 (ROADMAP.md).

- **Frozen:** the public API and documented behaviour of `libtam.a`,
  `libtam-render.a` and `libtam-portal.a`. After 1.0.0, `1.x` releases
  are additive only; a behaviour change needs a new function.
- **Not frozen:** the experimental archives (`libtam-display.a`,
  `libtam-display-session.a`, and any input, keymap or Wayland wire
  archive from P03). Each says "experimental" in its header and in
  `README` until it graduates in its own `1.x` release.
- Because programs link libtam statically and pin an exact version, the
  freeze is about source compatibility and semantics, not a shared
  library ABI.

## Versions

- **0.20.0: Full API and cross-distro audit**
  - Review every public header (`tam*.h`):
    - Naming consistency.
    - Ownership clarity: who frees what.
    - Standalone C17 and C23 cleanliness.
    - `-1`/`NULL` + `errno` error reporting, with a list of the outliers
      that return `bool` today (`tam_fs_mkdir_p`, `tam_fs_sync_dir`,
      `tam_fs_sync_dirat`, `tam_locale_init`) and a decision for each.
  - Decide where clocks live (`tam_monotonic_*` in `tam_io.h` or
    `tam_time.h`).
  - Verify full build and test pass on Arch Linux (glibc), Void Linux
    (glibc and musl), and Alpine Linux (musl), using P04's harness.
  - Run a `gcov` branch-coverage report and add tests for error paths
    no test reaches (`ideas/sqlite.md`).
  - Decide whether libtam's own sources move from `-std=c17` to
    `-std=c23`. The headers have been checked under C23 since P04; this is
    only about using C23 features (`<stdckdint.h>`, `nullptr`,
    `constexpr`) inside libtam, and needs Void's and Alpine's compilers
    confirmed at GCC 15 or later.
- **0.20.1: Documentation and `man3` pages**
  - Add concise `man3` reference pages and runnable examples for each
    core module and optional archive (`libtam-render.a`,
    `libtam-portal.a`).
- **1.0.0: API freeze**
  - Freeze the archives listed above.

## Acceptance

- Full test suite passes under ASan/UBSan and `_FORTIFY_SOURCE=3` on
  both glibc and musl.
- `tests/check-headers.sh` (C17 and C23) and `tests/deps.sh` pass.
- Every Tamlinux C consumer (CLI, TUI, daemons, `tam-atom`, `tam-last`,
  `tam-pane`) builds cleanly against `1.0.0`.

## Dependencies

Core `libtam.a` remains libc-only; optional archives (`libtam-render.a`,
`libtam-portal.a`, `libtam-display.a`) remain separate.

## Risks

- **Freezing too early before `tam-atom` PH08 (`fred.*` apps) exercises
  P05, P06 and P08.** Hold `1.0.0` until `tam-atom` and at least the first
  wave of `fred.*` apps have proven `tam_loop`, `tam_json`, `tam_map`,
  `tam_arena` and the Unicode width table in real use.
- **P03 work arriving during the freeze.** It lands in experimental
  archives, which the freeze does not cover.

## Open points

- Whether `libtam`'s own sources move from `-std=c17` to `-std=c23` at
  `1.0.0` or stay on `-std=c17`.
