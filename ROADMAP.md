# libtam roadmap

`libtam` is Tamlinux's static C17 foundation library (`libtam.a` core on
libc only, plus `libtam-render.a`, `libtam-portal.a`, and optional
experimental display archives) serving CLI tools, TUI programs, daemons,
and `tam-atom` GUI applications across Arch Linux, Void Linux, and Alpine
Linux.

- **Current version:** `0.15.2` (branch `dev`)
- **Progress:** 2 of 7 phases done (PH01 and PH02 done; PH03–PH05 and PH07 planned, PH06 deferred, awaiting Fred's word)
- **Versioning:** Every code change bumps `VERSION` in the same commit:
  minor for a new module or function, patch for a fix. Consumers pin an
  exact `libtam` version. `1.0.0` freezes the API.

## Phase summary

| Phase | Versions | Goal | Plan | Status |
| --- | --- | --- | --- | --- |
| **PH01** | 0.1.0–0.8.0 | Core foundation, static archives, tree/hash/record primitives, terminal stack, cultivar helpers | [P02-core-foundation.md](plans/P02-core-foundation.md) | Done |
| **PH02** | 0.9.2–0.15.2 | Tamlinux 0.7 refactor: core fixes, shared primitives, `libtam-render.a`, C17, consumer migrations, table wrap | [P01-0.7-refactor.md](plans/P01-0.7-refactor.md) | Done (2026-11-28) |
| **PH03** | 0.16.x | Arch/Void/Alpine musl+glibc portability, checked math, memory hygiene, strict parsing | [P04-portability-and-safety.md](plans/P04-portability-and-safety.md) | Planned |
| **PH04** | 0.17.x | Shared `poll()` event loop (`tam_loop`) aligned with `tam-atom`, `signalfd`, `pidfd`, `inotify` | [P05-event-loop.md](plans/P05-event-loop.md) | Planned |
| **PH05** | 0.18.x | Arenas, string views, compact `vec`/`map`, bounded JSON reader, time/calendar helpers | [P06-containers-and-data.md](plans/P06-containers-and-data.md) | Planned |
| **PH06** | 0.19.x+ | Queued requests: kitty keyboard decoding, shared Wayland/evdev boundary, display hardware gates | [P03-queued-requests.md](plans/P03-queued-requests.md) | Deferred |
| **PH07** | 0.20.x–1.0.0 | Cross-distro API audit, `man3` pages, and `1.0.0` API freeze aligned with `tam-atom` 1.0 | [P07-api-freeze.md](plans/P07-api-freeze.md) | Planned |

## Decided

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

### Phase PH03: Portability and safety (0.16.x) — [P04-portability-and-safety.md](plans/P04-portability-and-safety.md)

| Version | Milestone | Status |
| --- | --- | --- |
| **0.16.0** | Arch/Void/Alpine musl+glibc portability audit, `arch/dependencies.md`, `tests/deps.sh`, `_FORTIFY_SOURCE=2` check | Planned |
| **0.16.1** | Checked integer arithmetic (`tam_chk.h`), `tam_reallocarray`, `tam_memzero`, `tam_timingsafe_eq`, `tam_random_bytes` | Planned |
| **0.16.2** | Strict, locale-independent parsing (`tam_parse_i64`, `tam_parse_u64`, `tam_parse_f64`, `tam_parse_bool`) | Planned |

### Phase PH04: Event loop and async primitives (0.17.x) — [P05-event-loop.md](plans/P05-event-loop.md)

| Version | Milestone | Status |
| --- | --- | --- |
| **0.17.0** | Core `tam_loop` (`poll()` fd watches, monotonic timers, deferred/idle jobs aligned with `tam-atom`) | Planned |
| **0.17.1** | Signal watchers (`signalfd`) and child-process watchers (`pidfd`) in `tam_loop` | Planned |
| **0.17.2** | Bounded `inotify` file/directory watcher (`tam_watch`) for live theme and config reload | Planned |

### Phase PH05: Containers, arenas, and structured data (0.18.x) — [P06-containers-and-data.md](plans/P06-containers-and-data.md)

| Version | Milestone | Status |
| --- | --- | --- |
| **0.18.0** | Region bump allocator (`tam_arena`) and zero-copy string slices (`tam_sv`) | Planned |
| **0.18.1** | Compact containers: typed dynamic array (`tam_vec`) and seeded open-addressing hash map (`tam_map`) | Planned |
| **0.18.2** | Bounded, depth-capped streaming JSON reader (`tam_json`) pairing with `tam_str_cat_json*` | Planned |
| **0.18.3** | Time and calendar helpers (`tam_time`: ISO-8601 parse/format, civil calendar math) | Planned |

### Phase PH06: Queued requests (0.19.x+) — [P03-queued-requests.md](plans/P03-queued-requests.md)

| Version | Milestone | Status |
| --- | --- | --- |
| **TBD** | Kitty keyboard protocol decoding in `tam_key` (CSI u, release events, flags query) | Deferred |
| **TBD** | Shared Wayland wire and evdev keymaps boundary (`tam-pane` P6, `tam-atom` PH09, `tam-last`) | Deferred |
| **TBD** | Console display hardware gates (`docs/display.md`) requiring Fred at the hardware | Deferred |

### Phase PH07: API review and 1.0 freeze (0.20.x–1.0.0) — [P07-api-freeze.md](plans/P07-api-freeze.md)

| Version | Milestone | Status |
| --- | --- | --- |
| **0.20.0** | Full API audit across Arch (glibc), Void (glibc/musl), and Alpine (musl); evaluate C23 | Planned |
| **0.20.1** | `man3` reference pages and examples for all public modules and archives | Planned |
| **1.0.0** | API frozen; aligned with `tam-atom` 1.0 and Tamlinux 1.0 | Planned |

## How a milestone is done

A milestone is done when its acceptance checks in the phase plan pass
(`make test` under ASan/UBSan and `tests/check-headers.sh`) and Fred has
accepted it. Bump `VERSION`, update the phase plan, and update this
roadmap in the same change.
