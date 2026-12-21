# R6: Post-0.20 additions (`0.21.0`–`0.32.1`)

- **Date:** 2026-12-21
- **Reviewer:** agy 1.6.1, gemini-neon-medium
- **Revision:** `ab0b1a4` (`0.32.1` on `dev`)
- **Scope:** Public headers, C/Lua implementations, `man3` reference pages, and
  archive/dependency docs added or changed since `0.20.8`:
  - Frozen archives: `include/tam_io.h`, `src/tam_io.c` (`0.24.2`);
    `include/tam_render.h`, `src/render/html_document.c` (`0.22.0`–`0.24.1`),
    `src/render/render_mermaid.c` (`0.31.3`–`0.32.0`),
    `src/render/layout.c`, `src/render/render.c` (`0.32.1`).
  - Optional / experimental archives: `include/tam_dbus.h`, `src/tam_dbus.c`
    (`0.21.0` + `844e678`); `include/tam_kms.h`, `src/tam_kms_*.c`
    (`0.25.0`–`0.26.0`, `0.30.1`); `include/tam_keymap.h`,
    `src/tam_keymap_*.c` (`0.26.x`, `0.31.0`–`0.31.2`);
    `include/tam_session.h`, `src/tam_session_*.c` (`0.26.x`);
    `lua/tam/*.lua` (`0.30.0`–`0.30.3`).
  - Not re-audited in detail: `libtam-wire.a` (covered by `R5-wire-review.md`
    and fixed in `0.29.1`).

## Summary

No functional defects or stack-frame regressions were found in the frozen
`libtam.a` and `libtam-render.a` additions: all 21 C translation units added
or modified since `0.20.8` compile cleanly under `-O2 -std=c17 -Wall -Wextra
-Wpedantic -Wframe-larger-than=4096`. The main gaps are documentation and
freeze-boundary drift: two missing `man3` pages (`tam_keymap.3`,
`tam_session.3`), missing `SYNOPSIS` entries in `tam_dbus.3` and
`tam_render.3`, missing `"not frozen at 1.0"` notices in experimental headers,
and stale `libdrm` / `wcwidth` / `0.20.8` references in `libtam.3`, `README`,
and `arch/dependencies.md`.

## Findings

### 1. Missing `man3` pages and incomplete `SYNOPSIS` sections (medium)

- **Where:** `man/man3/` (`tam_keymap.3`, `tam_session.3`, `tam_dbus.3`,
  `tam_render.3`, `libtam.3`)
- **What:** `libtam-keymap.a` (outside `tam_compose.3`) and `libtam-session.a`
  had no `man3` reference pages. `tam_dbus.3` omitted `tam_dbus_export_async`,
  `tam_dbus_send`, and `tam_dbus_unique_name` (added in `844e678`) and had no
  function declarations in `SYNOPSIS`. `tam_render.3` described the
  `0.22.0`–`0.24.1` `tam_html_document_*` / `tam_render_html_reader` /
  `tam_html_decode_entities` functions in prose without declaring them in
  `SYNOPSIS`.
- **Evidence:** Diff of `include/` since `0.20.8` against `man/man3/*.3`.
- **Fix:** Add `man/man3/tam_keymap.3` and `man/man3/tam_session.3`; update
  `tam_dbus.3`, `tam_render.3`, and `libtam.3` to match the headers.
- **Status:** fixed in this slice (W64).

### 2. Missing stability notices on experimental / optional headers (low)

- **Where:** `include/tam_keymap.h`, `include/tam_kms.h`,
  `include/tam_session.h`, `include/tam_wire.h`, `include/tam_dbus.h`
- **What:** `plans/P07-api-freeze.md` requires every archive outside the `1.0`
  freeze to state `"Experimental ... (not frozen at 1.0)"` in its public
  header (as `tam_vt.h` and `tam_display_session.h` do). The newer headers
  omitted that notice. On 2026-12-21 Fred also decided to keep `libtam-dbus.a`
  optional and not frozen at `1.0.0` (because `tam_dbus.h` exposes `libdbus-1`
  types that `P35` Phase 3 plans to replace).
- **Evidence:** Header top comments in `include/tam_{keymap,kms,session,wire,dbus}.h`.
- **Fix:** Add concise `"Experimental / optional ... (not frozen at 1.0)"`
  notices to each header and record the `libtam-dbus.a` decision in
  `P07-api-freeze.md` and `ROADMAP.md`.
- **Status:** fixed in this slice (W64).

### 3. Stale dependency and version references in repository docs (low)

- **Where:** `README`, `arch/dependencies.md`, `man/man3/libtam.3`,
  `man/man3/tam_display.3`, `man/man3/tam_display_session.3`,
  `plans/P07-api-freeze.md`
- **What:** Docs still mentioned `libdrm` headers (dropped in `0.30.1` in
  favour of kernel `<drm/...>` headers), omitted the `libelogind` fallback
  (`0.31.6`), described `tam_uni` as using `wcwidth` (replaced in `0.17.0`),
  showed `0.20.8` in `libtam.3`, left `P07-api-freeze.md` at `0.30.2`, and
  omitted `libtam-dbus.a`, `libtam-kms.a`, `libtam-keymap.a`,
  `libtam-session.a`, and `lua/tam/` from `arch/dependencies.md`.
- **Evidence:** `grep -rnE 'libdrm|wcwidth|0\.20\.8|libsystemd' README arch/dependencies.md man/man3/`.
- **Fix:** Bring all five documents into agreement with `0.32.1`.
- **Status:** fixed in this slice (W64).

### 4. Minor `errno` inconsistency on `NULL` bus in `tam_dbus_call` (low)

- **Where:** `src/tam_dbus.c:456` (`tam_dbus_call`) vs `src/tam_dbus.c:569`
  (`tam_dbus_send`)
- **What:** `tam_dbus_call(NULL, msg, ...)` delegates `bus == NULL` to
  `new_operation(bus)`, returning `0` with `errno = ENOTCONN`, while
  `tam_dbus_send(NULL, msg)` sets `errno = EINVAL`.
- **Evidence:** `src/tam_dbus.c:390` (`if (!bus || bus->closing || bus->lost) { errno = ENOTCONN; return NULL; }`).
- **Fix:** Non-crashing and inside the unfrozen `libtam-dbus.a` archive; align
  when `tam_dbus` is replaced with the native D-Bus transport (`P35` Phase 3).
- **Status:** open (deferred; unfrozen optional archive).

### 5. Parallel-Make race on `build/.*flags.tmp` (medium)

- **Where:** `Makefile` lines 249, 263, 267, 445 (`build/.flags`,
  `build/.display-flags`, `build/san/.flags`, `build/display/.session-flags`)
- **What:** All four flag-tracking rules wrote to a fixed `$@.tmp` filename
  across two shell lines. Running `make -j16 all test-c` inside
  `tests/distro.lua` raced between the `all` and `test-c` sub-makes, causing
  `mv: can't rename 'build/.flags.tmp': No such file or directory`.
- **Evidence:** `make test-musl` failed on the first run with `Makefile:264: build/.flags` Error 1.
- **Fix:** Use a single shell line with a PID-scoped temporary file
  (`tmp="$@.tmp.$$$$"`) in all four rules.
- **Status:** fixed in this slice (W64); verified with `make test-distros`
  (`alpine-3.23` musl, `void-glibc`, `void-musl`) at `-j16`.

## Limits

This review did not run physical DRM/KMS hardware tests, live logind VT
switches, or the pending `tam-dock` desktop trial for `libtam-dbus.a`.
Cross-distro automated tests (`make test-distros`) cover Arch glibc, Alpine
3.23 musl, Void glibc, and Void musl via rootless Podman.
