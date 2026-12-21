# P07: API review and 1.0 freeze (0.20.x–1.0.0)

- **Status:** in progress at `0.32.1`. The `0.20.x` audit, `0.21.0`–`0.32.1`
  review ([R6](../reviews/R6-post-0.20-additions.md)), `man3` pages, and
  4-distro verification are complete; `1.0.0` freeze awaits Fred's decision
  once `tam-atom` and `fred.*` apps have proven the APIs in real use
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
- **Not frozen:** the optional `libtam-dbus.a` adapter (decided by Fred on
  2026-12-21, because `tam_dbus.h` exposes `libdbus-1` types that
  `tamlinux/plans/P35-dependency-shrink.md` Phase 3 plans to replace with a
  native transport), the shared Lua 5.5 library (`lua/tam/`), and the
  experimental archives (`libtam-display.a`, `libtam-display-session.a`,
  `libtam-kms.a`, `libtam-keymap.a`, `libtam-session.a`, `libtam-wire.a`).
  Each C header says "not frozen at 1.0" until it graduates in its own `1.x`
  release.
- Because programs link libtam statically and pin an exact version, the
  freeze is about source compatibility and semantics, not a shared
  library ABI.

## Versions

- **0.24.1: Hanging indents on reader rows** — **Development (W43)**
  - Wrapped list items, definitions and code lines carry their indent
    into continuation rows.

- **0.24.0: Retained reader text** — **Development (W43)**
  - The reader can use decoded text and annotated links with word-aware,
    grapheme-aware reflow. Existing renderer callers keep their APIs.

- **0.23.0: Structured pager row positions** — **Development (W42)**
  - The retained HTML row byte map lets a pager render with its own
    styles and link focus using the retained document's metadata.

- **0.20.0: Full API and cross-distro audit** — **Done (2026-11-29, W33)**
  - Audited all 24 public headers (`include/tam*.h`):
    - Added missing `extern "C"` guards and concise ownership/error comments to `include/tam_render.h`.
    - Added `"Experimental ... (not frozen at 1.0)"` notices and `extern "C"` guards to `include/tam_vt.h` and `include/tam_display_session.h`.
    - **Decided (Fred, 2026-11-29) — `bool`-returning outliers:** kept `bool` for `tam_fs_mkdir_p`, `tam_fs_sync_dir`, `tam_fs_sync_dirat`, `tam_locale_init` (and the 3 `libtam-render` push/add helpers) to respect "never flip semantics under the same signature" and avoid churn across 5–6 consumer repos; fixed the `errno` bugs in `src/tam_fs.c` (`EINVAL` on `NULL`/empty path, `ENOMEM` on overflow, `ENOTDIR` on non-directory, and preserving `errno` across `close(fd)`/`free(tmp)`).
    - **Decided (Fred, 2026-11-29) — clocks:** moved `tam_monotonic_ms` and `tam_monotonic_ns` from `tam_io.h` / `src/tam_io.c` to `tam_time.h` / `src/tam_time.c`.
  - Verified full build and test pass on all four target distributions: Arch Linux (glibc 2.44, GCC 16.2.1, ASan+UBSan), Alpine Linux 3.23.8 (musl 1.2.5, GCC 15.2.0, UBSan), Void Linux glibc (glibc 2.41, GCC 14.2.1), and Void Linux musl (musl 1.2.6, GCC 14.2.1); added rootless Podman harnesses (`tests/void-glibc/`, `tests/void-musl/`, `make test-void-glibc`, `make test-void-musl`, `make test-distros`) and updated `tests/deps.sh` for Void musl's `libc.so` SONAME.
  - Added `make coverage` (`tools/coverage-report.sh`) using `gcov -b` and added error-path tests across `tam_term`, `tam_fs`, `tam_fs_tree`, `tam_io`, `tam_sock`, and `render/source` (raising overall coverage from 83.5% → 85.0% lines and 70.1% → 71.3% branches taken).
  - **Decided (Fred, 2026-11-29) — C17 vs C23:** confirmed Void ships GCC 14.2.1; `libtam`'s own `.c` sources stay on `-std=c17` while all public headers continue to be checked under both strict `-std=c17` and `-std=c23`.
- **0.20.1: Review R3 fixes** — **Done (2026-11-29, W34)**
  - [R3](../reviews/R3-new-modules-0.20.md) of the 0.18-0.19 modules and
    the exec paths. Fixed B2 (programs lost their standard streams when
    the caller had closed fds 0-2) and B3 (a child reaped elsewhere lost
    its callback, and its possibly reused process group was killed).
  - Low fixes: checked capture growth in `tam_exec`, a failed
    `clock_gettime`, `tam_vec_reserve` growth, `tam_str` errno, the
    `tam_arena_rewind` mark contract.
  - One copy each of the exec plumbing (`src/tam_internal.h`), the
    monotonic clock, the JSON container close and the loop table growth.
- **0.20.2: Steady exec capture growth** — **Done (2026-11-29, W34)**
  - Exec output capture starts at 4 KiB in both paths, so the async
    path no longer reallocates more or less often with pipe timing and
    `tests/oom.c` reports the same count on every run and platform.
- **0.20.3: Review R4 renderer fixes** — **Done (2026-11-29, W34)**
  - B5: Markdown inline spans nest at most 32 deep (deeper ones are plain
    text) and the Mermaid depth-first search is iterative, so no document
    can overflow the stack.
  - B4: Markdown, HTML and Mermaid render in time linear in their input:
    bracket and parenthesis partners come from one pass per inline run,
    failed scans are remembered, HTML treats `<` before a non-letter as
    text, Mermaid looks nodes up in a `tam_map` and lays out by layer.
  - B6: nested HTML tables and omitted `</td>`, `</th>` and `</tr>` keep
    every cell without leaking.
  - `tests/fuzz.c` gains md, html and mmd targets that also lay out every
    row.
- **0.20.4: Logging on stderr** — **Done (2026-11-29, W34)**
  - Decided (Fred, 2026-11-29): every `tam_log_*` level goes to stderr,
    leaving stdout for program output (R4 finding 9).
  - Under the systemd journal (`JOURNAL_STREAM` matches stderr) each line
    carries its syslog priority as `<N>`; elsewhere a `[LEVEL]` tag,
    coloured only on a terminal without `NO_COLOR`. One write per line;
    `errno` preserved.
- **0.20.5: Review R4 portal fixes** — **Done (2026-11-29, W35)**
  - `tam_portal_file_choose` opens a private session-bus connection, so
    a program's own libdbus connection keeps its messages, and the match
    rules go with the connection (R4 finding 4).
  - A Response counts only from the bus name that answered OpenFile; a
    pick always carries every path, and a URI that is not a local
    `file://` URI is an error; on timeout the dialog is closed with
    `Request.Close` (R4 finding 5).
  - `tests/test_tam_portal.c --bus` runs against a fake portal on a
    private bus (`tests/portal-bus.sh`, `dbus-run-session`).
- **0.20.6: Review R4 `tam_key` fixes** — **Done (2026-11-29, W35)**
  - Bytes 0x1C-0x1F decode as Ctrl with `\ ] ^ _` (they gave `| } ~`
    and DEL); key names parse and format them as written (R4 finding 6).
    tam-clam 0.4.4 lands with it.
  - `tam_key_timeout` releases whatever is pending, one event per call:
    a cut-off `ESC [` or `ESC O` is Alt+`[` or Alt+`O` and what follows
    is text, so Alt+[ then A no longer reads as Up (R4 finding 7).
  - xterm's modified F1-F4 (`CSI 1;<mods> P`-`S`) decode (R4 finding 8).
- **0.20.7: Review R4 smaller gaps** — **Done (2026-11-29, W35)**
  - Decided (Fred, 2026-11-29): `tam_fs_walk` skips an entry removed
    between listing and stat, and `tam_b64_decode` refuses non-zero
    unused bits (RFC 4648 section 3.5).
  - `tam_ini` trims ASCII spaces only; `tam_fs_remove_tree` checks the
    opened top directory is the one it stat'ed; `tam_fs_lock` backs off
    from 5 ms to 250 ms; `tam_parse_f64` accepts subnormal results;
    pager footers replace C1 controls; renderer spools are close-on-exec
    from the start (`tam__tmpfile`); bad arguments set `EINVAL` in
    `tam_tty_*`, `tam_key_feed`/`_next`, `tam_xdg_path`/`_search`,
    `tam_rec_cat` and `tam_ini_parse_string`.
  - `tests/fuzz.c` gains a uri target (`tam_uri_resolve_local`) and a
    canonical-encoding check for b64.
- **0.20.8: Documentation and `man3` pages** — **Developed (2026-11-30, W37;
  Fred acceptance pending)**
  - Added concise `man3` reference pages and runnable examples for each
    core module and optional archive (`libtam-render.a`,
    `libtam-portal.a`, and the experimental display archives).
  - Added `make check-man`, `make examples`, `make run-examples` and
    `make install`; the man pages install under `$(PREFIX)/share/man/man3`.
  - Fixed B7 from W36: `tam_key_timeout` now keeps a split CSI, SS3,
    bracketed-paste prefix or cut UTF-8 sequence for
    `TAM_KEY_SEQ_TIMEOUT_MS` since the last feed, while a lone ESC is
    still released at the caller's short timeout. The public signature
    is unchanged.
- **0.21.0–0.32.1: Post-0.20 additions, R6 review, `man3` catch-up, and 4-distro verification** — **Development (W39–W64)**
  - Added optional `libtam-dbus.a` (`0.21.0`, extended in `844e678`),
    retained HTML layout and reflow (`0.22.0`–`0.24.1`), embedded-NUL
    rejection in `tam_read_line` (`0.24.2`), experimental `libtam-kms.a`
    (`0.25.0`–`0.26.0`, kernel `<drm/...>` headers in `0.30.1`),
    `libtam-keymap.a` and `tam_compose_*` (`0.26.x`, `0.31.0`–`0.31.2`),
    `libtam-session.a` (`0.26.x`), `libtam-wire.a` (`0.27.0`–`0.29.1`,
    reviewed in [R5](../reviews/R5-wire-review.md)), shared Lua 5.5 library
    `lua/tam/` (`0.30.0`–`0.30.3`), `libelogind` fallback (`0.31.6`),
    Mermaid renderer fixes (`0.31.3`–`0.32.0`, [P09](P09-mermaid-renderer.md)),
    and grapheme-aware layout for streamed sources and tables (`0.32.1`).
  - Audited in [R6](../reviews/R6-post-0.20-additions.md) (W64): added
    `man/man3/tam_keymap.3` and `man/man3/tam_session.3`, brought
    `libtam.3`, `tam_dbus.3`, `tam_render.3`, `tam_kms.3`, `tam_display.3`,
    `tam_display_session.3`, `README`, and `arch/dependencies.md` up to date,
    added `"not frozen at 1.0"` notices to optional/experimental headers, and
    re-verified all four target distributions (`make test-distros`).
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

- Settled (Fred, 2026-11-29): `libtam`'s own `.c` sources stay on `-std=c17`
  (Void Linux ships GCC 14.2.1); public headers remain verified under both
  strict `-std=c17` and `-std=c23`.
