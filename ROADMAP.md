# libtam roadmap

`libtam` is Tamlinux's static C17 foundation library (`libtam.a` core on
libc only, plus `libtam-render.a`, `libtam-portal.a`, and optional
experimental display archives) serving CLI tools, TUI programs, daemons,
and `tam-atom` GUI applications on all four Tamlinux rootstocks: Alpine
Linux (preferred), Arch, Gentoo, and Void.

- **Current version:** `0.67.0` (branch `dev`)
- **Progress:** 6 of 8 phases done; PH07 in progress
- **Versioning:** Every code change bumps `VERSION` in the same commit:
  minor for a new module or function, patch for a fix. Consumers pin an
  exact `libtam` version. `1.0.0` freezes the API.

## Phase summary

| Phase | Versions | Goal | Plan | Status |
| --- | --- | --- | --- | --- |
| **PH01** | 0.1.0–0.8.0 | Core foundation, static archives, tree/hash/record primitives, terminal stack, cultivar helpers | [P02-core-foundation.md](plans/P02-core-foundation.md) | Done |
| **PH02** | 0.9.2–0.15.2 | Tamlinux 0.7 refactor: core fixes, shared primitives, `libtam-render.a`, C17, consumer migrations, table wrap | [P01-0.7-refactor.md](plans/P01-0.7-refactor.md) | Done (2026-11-28) |
| **PH03** | 0.16.x | Arch/Void/Alpine glibc+musl build matrix, fault-injection and fuzz harness, checked math, memory hygiene, strict parsing | [P04-portability-and-safety.md](plans/P04-portability-and-safety.md) | Done (2026-11-28) |
| **PH04** | 0.17.x | Unicode text: libtam's own width table and grapheme clusters, the same on every libc and locale | [P08-unicode-text.md](plans/P08-unicode-text.md) | Done (2026-11-28) |
| **PH05** | 0.18.x | Shared `poll()` event loop (`tam_loop`) promoted from `tam-atom`, `signalfd`, `pidfd`, non-blocking process runs, `inotify` | [P05-event-loop.md](plans/P05-event-loop.md) | Done (2026-11-29) |
| **PH06** | 0.19.x | Arenas, string views, `vec`/`map`, bounded JSON pull reader, time/calendar helpers | [P06-containers-and-data.md](plans/P06-containers-and-data.md) | Done (2026-11-29) |
| **PH07** | 0.20.x–1.0.0 | Cross-distro API audit, `man3` pages, and the `1.0.0` freeze of `libtam.a`, `libtam-render.a` and `libtam-portal.a` | [P07-api-freeze.md](plans/P07-api-freeze.md) | In progress (`0.32.1`; R6 review, `man3` pages, and 4-distro checks done; 1.0 freeze awaits Fred) |
| **PH08** | TBD (1.x or experimental archives) | Queued requests: kitty keyboard, tam-pane P6 input/wire/compositor layers, `tam_args`, daemon readiness, display hardware gates | [P03-queued-requests.md](plans/P03-queued-requests.md) | Deferred |

## Decided

- 2027-01-02: `tam_pointer_warp_v1` privileged Wayland extension for moving
  the seat pointer onto a keyboard-focused surface (0.67.0).
- 2027-01-02: `tam_render_block` carries `enum tam_render_align` (`align`)
  parsed from HTML `align` attributes for GUI readers (0.66.0).
- 2027-01-01, Fred: windows may show two-column tables as term lists
  (0.65.0, `tam_render_html_reader_lists`).
- 2026-11-25, Fred: fix unsafe core semantics in place without a
  pre-1.0 deprecation layer, move `tam-view`'s renderer into
  `libtam-render.a`, and defer shared Wayland wire/evdev keymaps until
  after Tamlinux 0.7.0.
- 2026-11-28, Fred: migrate `libtam` plans and roadmap to `tam-idol`
  1.5.0 (`PHxx` / `Pxx`) and organize post-0.15.2 work around cross-libc
  portability/safety (PH03), a shared event loop (PH04), containers and
  structured data (PH05), queued platform/terminal requests (PH06), and
  the 1.0 API freeze (PH07), grounded in the `ideas/` survey and
  `tam-atom`'s boundary.
- 2026-11-28, Fred: accept the W20 review's roadmap. PH04 Unicode text
  (P08, 0.17.x) comes before the event loop (now PH05, 0.18.x), and
  containers and data move to PH06 (0.19.x). The queued requests (P03)
  move after the 1.0 freeze as PH08, so they never block it. The 1.0
  freeze covers `libtam.a`, `libtam-render.a` and `libtam-portal.a`
  only; experimental archives stay outside it. The musl build and tests
  run in an Alpine container, not with `musl-gcc` on Arch. This
  supersedes the phase numbering in the entry above.
- 2026-11-28, Fred: the Alpine container runs under rootless Podman,
  not Docker (whose group is root-equivalent). Installing
  `extra/podman` is a separate step with its own approval when PH03
  0.16.0 starts.
- 2026-11-28, Fred: do not use `__attribute__((cleanup))` RAII macros in
  `libtam`; keep explicit `goto` / cleanup blocks so lifetimes and `errno`
  preservation stay visible (`arch/principles.md`).
- 2026-11-29, Fred: keep `bool` for `tam_fs_mkdir_p`, `tam_fs_sync_dir`,
  `tam_fs_sync_dirat`, and `tam_locale_init` (fixing `errno` bugs in
  `src/tam_fs.c`), move `tam_monotonic_ms`/`tam_monotonic_ns` to
  `tam_time.h`, and keep `libtam`'s own `.c` sources on `-std=c17` (Void
  Linux ships GCC 14.2.1) while public headers stay verified under strict
  C17 and C23.
- 2026-12-21, Fred: keep `libtam-dbus.a` optional and not frozen at `1.0.0`
  (because `tam_dbus.h` exposes `libdbus-1` types that `tamlinux` P35 Phase 3
  plans to replace with a native D-Bus wire transport).

## Phases and milestones

### Phase PH01: Core foundation (0.1.0–0.8.0) — [P02-core-foundation.md](plans/P02-core-foundation.md)

| Version | Milestone | Status |
| --- | --- | --- |
| **0.1.0–0.3.0** | Core foundation (`tam_str`, `tam_exec`, `tam_fs`, `tam_path`, `tam_ini`, `tam_term`) and static `libtam-portal.a` | Done |
| **0.4.0** | Experimental `libtam-display.a` (DRM/KMS, fbcon, `tam_vt`) and `libtam-display-session.a` | Done |
| **0.5.0–0.5.1** | `tam_sha256`, `tam_walk`, `tam_rec`, `tam_fs_tree`, and reproducible debug paths | Done |
| **0.6.0** | Shared startup guard and repository-local defect tracking | Done |
| **0.7.0–0.7.1** | Terminal foundation (`tam_uni`, `tam_key`, `tam_tty`), `VERSION` file, plain-text READMEs | Done |
| **0.8.0** | Retire `tam_bundle_guard`; add `tam_cultivar` helpers | Done |

### Phase PH02: The 0.7 refactor (0.9.2–0.15.2) — [P01-0.7-refactor.md](plans/P01-0.7-refactor.md)

| Version | Milestone | Status |
| --- | --- | --- |
| **0.9.2** | `tam_pager` hardening and header comment fixes | Done (2026-11-26) |
| **0.10.0** | Breaking core semantics fixed in place (`tam_str`, `tam_fs`, `tam_key_feed`, `tam_exec`, error convention) with callers migrated | Done (2026-11-26) |
| **0.11.0** | Shared process, I/O, socket, time, base64, and locale primitives | Done (2026-11-26) |
| **0.12.0** | Terminal suspend/resume, crash restore, paste/mouse events, key names | Done (2026-11-26) |
| **0.13.0** | `libtam-render.a` sharing `tam-view`'s Markdown/HTML/Mermaid renderer | Done (2026-11-26) |
| **0.14.0** | Process options (stdin, output, kept fd, env) and secret-safe socket line reader | Done (2026-11-26) |
| **0.14.1** | `tam_tty_job_stop` pauses a session leader (`SIGSTOP` on orphaned process group) | Done (2026-11-26) |
| **0.14.2** | `tam_exec` waits on a `pidfd` instead of 5 ms polling | Done (2026-11-26) |
| **0.15.0** | `tam.h` sets no feature macros; `tests/check-headers.sh` compiles each public header standalone | Done (2026-11-26) |
| **0.15.1** | Build `libtam` explicitly as C17 (`-std=c17`); all consumer migrations complete | Done (2026-11-26) |
| **0.15.2** | Wrap long table cell lines in `libtam-render` instead of truncating with ellipses | Done (2026-11-28) |

### Phase PH03: Portability, safety, and test harness (0.16.x) — [P04-portability-and-safety.md](plans/P04-portability-and-safety.md)

| Version | Milestone | Status |
| --- | --- | --- |
| **0.16.0** | musl build and tests in an Alpine container, `_FORTIFY_SOURCE=3`, C17+C23 header check, 4 KiB frame limit (five default-archive buffers fixed, `bugs/B1` filed for display), OOM fault injection, seeded fuzz driver, `tests/deps.sh`, `arch/dependencies.md`, `arch/principles.md` | Done (2026-11-28) |
| **0.16.1** | Checked and saturating arithmetic (`tam_chk.h`), `tam_reallocarray`, `tam_memzero`, `tam_timingsafe_eq`, `tam_random_bytes` | Done (2026-11-28) |
| **0.16.2** | Strict, locale-independent parsing (`tam_parse_i64`, `tam_parse_u64`, `tam_parse_f64`, `tam_parse_bool`) and libtam's own call sites migrated | Done (2026-11-28) |

### Phase PH04: Unicode text (0.17.x) — [P08-unicode-text.md](plans/P08-unicode-text.md)

| Version | Milestone | Status |
| --- | --- | --- |
| **0.17.0** | Width table generated from pinned Unicode 17.0.0 (`tools/gen-unicode`, `src/tam_uni_tables.h`); `tam_uni_width` independent of libc and locale; landed with `tam-last` 0.3.3 | Done (2026-11-28) |
| **0.17.1** | Grapheme clusters (UAX #29), cluster width, cluster-aware `tam_uni_str_width` and `tam_uni_fit`, verified against 766 `GraphemeBreakTest.txt` cases | Done (2026-11-28) |

### Phase PH05: Event loop and async primitives (0.18.x) — [P05-event-loop.md](plans/P05-event-loop.md)

| Version | Milestone | Status |
| --- | --- | --- |
| **0.18.0** | Core `tam_loop` (`poll()` fd watches, monotonic timers, deferred jobs; `atom_loop`'s API with growable tables and an opaque struct) | Done (2026-11-28) |
| **0.18.1** | Signal watchers (`signalfd`), child watchers (`pidfd`), `tam_tty` coexistence, non-blocking `tam_exec_start` / `tam_exec_finish` | Done (2026-11-29) |
| **0.18.2** | Bounded `inotify` watcher (`tam_watch`): rename-over updates, coalescing, overflow rescan | Done (2026-11-29) |

### Phase PH06: Containers, arenas, and structured data (0.19.x) — [P06-containers-and-data.md](plans/P06-containers-and-data.md)

| Version | Milestone | Status |
| --- | --- | --- |
| **0.19.0** | Region bump allocator (`tam_arena`) and zero-copy string slices (`tam_sv`, `tam_parse_sv_*`) | Done (2026-11-29) |
| **0.19.1** | Typed dynamic array (`tam_vec`) and SipHash-seeded open-addressing hash map (`tam_map`) | Done (2026-11-29) |
| **0.19.2** | Bounded JSON pull reader (`tam_json`) with depth cap, opt-in JSONC, and JSONTestSuite acceptance | Done (2026-11-29) |
| **0.19.3** | Time and calendar helpers (`tam_time`: civil-date math, strict RFC 3339, process-zone local time) | Done (2026-11-29) |

### Phase PH07: API review and 1.0 freeze (0.20.x–1.0.0) — [P07-api-freeze.md](plans/P07-api-freeze.md)

| Version | Milestone | Status |
| --- | --- | --- |
| **0.20.0** | API audit (error-convention outliers, `tam_fs` errno fixes, `tam_monotonic_*` moved to `tam_time.h`), 4-distro verification (Arch, Void glibc/musl, Alpine), `gcov` coverage target and error-path tests, `-std=c17` decision | Done, accepted by Fred (2026-11-29) |
| **0.20.1** | Review R3 fixes: child stdio with closed fds 0-2 (B2), children reaped elsewhere (B3), shared exec plumbing, one monotonic clock, `tam_json` and `tam_loop` deduplication | Done, accepted by Fred (2026-11-29) |
| **0.20.2** | Exec output capture starts at 4 KiB, making the OOM harness count deterministic | Done, accepted by Fred (2026-11-29) |
| **0.20.3** | Review R4 renderer fixes: bounded nesting (B5), linear-time HTML, Markdown and Mermaid (B4), HTML tables (B6), renderer fuzz targets | Done, accepted by Fred (2026-11-29) |
| **0.20.4** | Logging on stderr with journal priorities, single-write lines, `NO_COLOR` and preserved `errno` | Done, accepted by Fred (2026-11-29) |
| **0.20.5** | Review R4 portal fixes: private D-Bus connection, answers only from the portal, no pick without paths, `Request.Close` on timeout | Done, accepted by Fred (2026-11-29) |
| **0.20.6** | Review R4 `tam_key` fixes: Ctrl with `\ ] ^ _`, partial escape sequences on timeout, modified F1-F4 (with tam-clam 0.4.4) | Done, accepted by Fred (2026-11-29) |
| **0.20.7** | Review R4 smaller gaps: ASCII `tam_ini` spaces, tree removal and lock waits, walk races, subnormal doubles, C1 in pager footers, canonical base64, close-on-exec spools, `errno` on bad arguments, fuzz targets | Done, accepted by Fred (2026-11-29) |
| **0.20.8** | `man3` reference pages and examples for all public modules and archives; B7 split-sequence key timeout fix | Developed (2026-11-30, W37; Fred acceptance pending) |
| **0.21.0** | Optional libdbus adapter on tam_loop with asynchronous calls, owner watches and object export | Development |
| **0.22.0** | Opt-in retained HTML layout with stable link occurrences, explicit anchors and position mapping across resize | Development |
| **0.23.0** | Map the output bytes of a retained HTML row to positions for structured pager drawing | Development |
| **0.24.0** | Retain Unicode HTML text and reflow it at words and grapheme boundaries | Development |
| **0.24.1** | Preserve hanging indents when list items and code lines wrap | Development |
| **0.24.2** | Reject embedded NUL bytes in text line reads | Development |
| **0.25.0–0.26.0** | `tam_kms` compositor mode: snapshot, routing, atomic apply, blobs and flip events | Done (2026-12-07); used by `tam-pane` |
| **0.27.0–0.29.1** | Experimental `libtam-wire.a`: Wayland wire core, XML scanner, shell tables, reused-ID fix | Done (2026-12-12); used by `tam-pane` |
| **0.30.0** | Shared LuaJIT library `tam.*` | Done (2026-12-14) |
| **0.30.1** | Use the kernel's `<drm/...>` headers and drop libdrm | Done (2026-12-14) |
| **0.30.2** | Report failed writes from `tam.posix.write_file` | Done (2026-12-15) |
| **0.30.3** | Port the Lua library, test runner and Makefile to Lua 5.5 (Plan 73) | Done (2026-12-18) |
| **0.31.0** | Compose and dead-key matcher `tam_compose_*` in `libtam-keymap.a` | Development (2026-12-19) |
| **0.31.1** | `make install` includes `libtam-keymap`, which tam-atom now links | Development (2026-12-19) |
| **0.31.2** | Compose rules for the Latin alphabets, with the mark first | Development (2026-12-20) |
| **0.31.3** | Mermaid labels break at `<br/>` ([P09](plans/P09-mermaid-renderer.md)) | Development (2026-12-21) |
| **0.31.4** | Mermaid parser fixes (`end`, quoted `]`, `&`) and edge lists naming both ends ([P09](plans/P09-mermaid-renderer.md)) | Development (2026-12-21) |
| **0.31.5** | Mermaid entity codes, `[mermaid: ...]` errors, `--o` `--x` `<-->` edge ends ([P09](plans/P09-mermaid-renderer.md)) | Development (2026-12-21) |
| **0.31.6** | Fall back to `libelogind` pkg-config when `libsystemd` is absent | Development (2026-12-21) |
| **0.31.7** | Mermaid dotted and thick edges drawn ([P09](plans/P09-mermaid-renderer.md), slice 2) | Development (2026-12-21) |
| **0.32.0** | Mermaid subgraph titles and member lists; tam-knox 1.1.13 rebuilt on it ([P09](plans/P09-mermaid-renderer.md), slice 3) | Development (2026-12-21) |
| **0.32.1** | Grapheme-aware layout for streamed terminal sources, horizontal scroll/chop, `tam_render_label`, `tam_html_document_open`, and Markdown/HTML table cell wrapping ([P08](plans/P08-unicode-text.md) follow-up) | Development (2026-12-21) |
| **0.32.2** | Module header comments name tam-moon, not LuaJIT; no code change | Development (2026-12-22) |
| **0.32.3** | `tam_keymap_compile` accepts `shift:both_capslock_cancel`: both Shifts turn Caps Lock on, one Shift turns it off | Development (2026-12-22) |
| **0.32.4** | A parallel `make -j` that names `install` with other install goals builds each library once | Development (2026-12-23) |
| **0.40.0** | `tam_tty_mouse` also asks for motion while a button is held, for drag selection in tam-edit 1.4.0 | Done (2026-12-25) |
| **1.0.0** | API of `libtam.a`, `libtam-render.a` and `libtam-portal.a` frozen; aligned with `tam-atom` 1.0 and Tamlinux 1.0 | Planned |

### Phase PH08: Queued requests (TBD) — [P03-queued-requests.md](plans/P03-queued-requests.md)

| Version | Milestone | Status |
| --- | --- | --- |
| **TBD** | Kitty keyboard protocol decoding in `tam_key` (CSI u, release events, flags query) | Deferred |
| **TBD** | tam-pane P6 input and compiled keymaps (experimental archive) | Deferred |
| **0.27.0** | Experimental libc-only `libtam-wire.a` core (Wayland socket, framing, client/server object maps, signature-validated demarshal, `SCM_RIGHTS` fds, `tam_loop`-visible fd) | Done (2026-12-08) |
| **0.28.0** | XML protocol scanner (`tools/gen-wire-protocol`) generating checked-in `tam_wire_interface` tables from `protocols/wayland.xml` (23 core interfaces); `test_wire_protocol` + `--check` | Done (2026-12-08) |
| **TBD** | tam-pane P6 compositor display mode beside `tam_display` (experimental archive) | Deferred |
| **TBD** | Declarative command-line options (`tam_args`), after a tam-idol option convention | Deferred |
| **TBD** | Daemon readiness notification (`sd_notify` and s6 notification fd) | Deferred |
| **TBD** | Console display hardware gates (`docs/display.md`) requiring Fred at the hardware | Deferred |

## Keyboard slices · [P10](plans/P10-keyboard-actions.md)

Parse and check action files, read our own keymaps back, return whole
Compose strings and expand typed text. These archives stay outside the 1.0
freeze. Say "Do the next work slice for libtam" to continue.

| Version | Milestone | Status |
| --- | --- | --- |
| **0.34.0** | Read back the keymaps we write (KB16) | Done (2026-12-24) |
| **0.35.0** | Parse, check and write action files (KB08) | Done (2026-12-24) |
| **0.35.1** | Correct `struct stat` and open flags on ARM64 in `tam.posix` (tam-zest BD03) | Done (2026-12-24) |
| **0.38.0** | Let Compose produce whole strings (KB17) | Done (2026-12-24) |
| **0.39.0** | Match typed tokens and expand templates (KB21) | Done (2026-12-24) |
| **0.39.1** | Keep comments inside an edited action (tam-keys KB25) | Done (2026-12-24) |

## Terminal core

`libtam-vte.a` is the terminal that `tam-last` and `tam-balm` share. It stays
outside the 1.0 freeze.

| Version | Milestone | Status |
| --- | --- | --- |
| **0.36.0** | Move the parser, grid, fonts, keys, pty and drawing here from tam-last | Done (2026-12-24) |
| **0.37.0** | CPU-drawn framebuffers (`tam_kms_dumb_*`) and single-row drawing (`tam_vte_render_row`) for tam-balm | Done (2026-12-24) |

## Low-level graphics

The Wayland wire, TrueType, filling and keymaps have one copy, here, for
`tam-atom` and the terminals. Outside the 1.0 freeze. Slices are in
[P11](plans/P11-low-level-graphics.md).

| Version | Milestone | Status |
| --- | --- | --- |
| **0.41.0** | `libtam-font.a`: TrueType, kerning and filling from `tam-atom` and `libtam-vte.a` (LG01) | Done (2026-12-25) |
| **0.42.0** | `tam_kbd`: one key map for `libtam-vte.a` and `tam-atom` (LG03) | Done (2026-12-25) |
| **0.43.0** | Wire tables for the protocols `tam-atom` speaks, and client tests (LG04) | Done (2026-12-25) |
| **0.43.1** | `make install` includes `libtam-wire.a`; a client can read why the compositor hung up (LG05) | Done (2026-12-25) |
| **0.43.2** | `make uninstall` removes every header | Done (2026-12-25) |
| **0.43.3** | `make uninstall` removes the Lua modules | Done (2026-12-25) |
| **0.43.5** | `tam.proc.run_pool` starts programs without copying the caller's memory; the suite runs side by side | Done (2026-12-25) |
| **0.43.4** | The suite passes on Alpine and Void; goals named together no longer build the same archive twice | Done (2026-12-25) |

## Terminal interface

`libtam-tui.a` gives the terminal programs one set of lists, menus,
prompts, status line, colors and mouse handling. Outside the 1.0 freeze.
The design is [P12](plans/P12-terminal-interface.md).

| Version | Milestone | Status |
| --- | --- | --- |
| **0.44.0** | Screen, lists and status line | Done (2026-12-26) |
| **0.45.0** | Menus, prompts and mouse | Done (2026-12-26) |
| **0.46.0** | Following the pointer (hover events) and rows that stay at the top of a list, for `tam-file` | Done (2026-12-26) |
| **0.47.0** | Plain `g` opens the help and `q` quits; `Ctrl+G` opens the help over a prompt, question or menu | Done (2026-12-27) |

## Fixes

| Version | Milestone | Status |
| --- | --- | --- |
| **0.47.1** | `tam_tty_job_stop` pauses the whole job, so a program run by another gives the shell back ([B8](bugs/B8-pause-stops-one-program.md)) | Done in source (2026-12-27) |

## Shared by the dock and its applets

The code that `tam-dock` and `tam-lets` both need lives here, so neither keeps
a copy.

| Version | Milestone | Status |
| --- | --- | --- |
| **0.51.0** | `tam_link`, messages between two programs; `tam_jtree`, the JSON tree that was in the dock | Done in source (2026-12-27) |

## Text and windows

What programs that work both ways need from here (Tamlinux D368). The window
itself is `tam-atom`'s.

| Version | Milestone | Status |
| --- | --- | --- |
| **0.59.0** | `tam_ui`, which chooses text or a window; key presses in a window as terminal events, looked up in the same action table (NB80) | Done in source (2026-12-30) |
| **0.60.0** | `tam_render_markdown_reader`, which leaves prose unwrapped, and a table of blocks for both reader forms (NB81) | Done in source (2026-12-30) |
| **0.61.0** | `tam_render_source_reader`, the reader form of a file (NB84) | Done in source (2026-12-30) |
| **0.61.1** | Programs started from a text program use text too (NB85) | Done in source (2026-12-30) |
| **0.62.0** | `tam_vte_render_header` leaves room for the caller's close X, which `tam-atom` draws (D370) | Done in source (2026-12-30) |

## How a milestone is done

A milestone is done when its acceptance checks in the phase plan pass
(`make test` under ASan/UBSan, `tests/check-headers.sh`, and from PH03 on
the musl build and `tests/deps.sh`), Fred has tried the build, and he has
accepted it. Bump `VERSION`, update the phase plan, and update this
roadmap in the same change.
