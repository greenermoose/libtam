# P07: API review and 1.0 freeze (0.20.x–1.0.0)

- **Status:** not started (planned; awaits Fred's word)
- **Versions:** 0.20.0 to 1.0.0

## Goal

Audit every public header, error convention, and archive boundary across
glibc and musl, write `man3` reference pages, and freeze `libtam` 1.0.0
aligned with `tam-atom` 1.0 and Tamlinux 1.0.

## Versions

- **0.20.0: Full API and cross-distro audit**
  - Review every public header (`tam*.h`) for naming consistency,
    ownership clarity, `-1`/`NULL` + `errno` error reporting, and
    standalone C17 cleanliness.
  - Verify full build and test pass on Arch Linux (glibc), Void Linux
    (glibc and musl), and Alpine Linux (musl).
  - Evaluate whether to move `-std=c17` to `-std=c23` once all three
    distros ship full C23 support cleanly.
- **0.20.1: Documentation and `man3` pages**
  - Add concise `man3` reference pages and runnable examples for each
    core module and optional archive (`libtam-render.a`,
    `libtam-portal.a`).
- **1.0.0: API freeze**
  - Freeze public signatures; subsequent `1.x` releases are additive
    only.

## Acceptance

- Full test suite passes under ASan/UBSan and `_FORTIFY_SOURCE=2` on
  both glibc and musl.
- `tests/check-headers.sh` and `tests/deps.sh` pass.
- Every Tamlinux C consumer (CLI, TUI, daemons, `tam-atom`, `tam-last`,
  `tam-pane`) builds cleanly against `1.0.0`.

## Dependencies

Core `libtam.a` remains libc-only; optional archives (`libtam-render.a`,
`libtam-portal.a`, `libtam-display.a`) remain separate.

## Risks

- **Freezing too early before `tam-atom` PH08 (`fred.*` apps) exercises
  P04–P06.** Hold `1.0.0` until `tam-atom` and at least the first wave
  of `fred.*` apps have proven `tam_loop`, `tam_json`, `tam_map`, and
  `tam_arena` in real use.

## Open points

- Whether `libtam` moves from `-std=c17` to `-std=c23` at `1.0.0` or
  stays on `-std=c17`.
