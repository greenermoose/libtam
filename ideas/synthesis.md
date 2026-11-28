# Synthesis: What libtam Adopts, Considers, and Refuses

Start here. Each topic names the design choice, the library or standard
it came from, the verdict, and the `libtam` plan that delivers it. The
per-project files (`iso-c-and-posix.md`, `distro-toolchains.md`,
`glibc.md`, `musl.md`, `bsd-libc.md`, `skalibs.md`, `systemd-basic.md`,
`glib.md`, `eina-ecore.md`, `libuv-libev.md`, `ccan-and-small-c.md`,
`apr-and-gnulib.md`, and `tam-atom.md`) have the evidence.

## The short version

**musl's cleanliness, OpenBSD's safety primitives, `skalibs`'s
static-archive discipline, `Ecore`/`sd-event`/`tam-atom`'s Linux
`poll()` event loop, and small zero-dependency C17 data structures.**
One libc-only core archive (`libtam.a`) that compiles identically on
Arch Linux (glibc), Void Linux (glibc and musl), and Alpine Linux
(musl), serving CLI tools, TUI programs, daemons, and `tam-atom` GUI
apps alike.

## By topic

| Topic | Choice | From | Verdict | Plan |
|---|---|---|---|---|
| C & POSIX baseline | ISO C17 (`-std=c17`), POSIX.1-2008/2024 intersection of glibc and musl; zero feature macros in public headers | ISO C17/C23, POSIX.1-2024, musl | adopt | Done (0.15.0–0.15.1), P04 |
| Three-distro portability | Zero reliance on `argp`, `obstack`, `fts`, `execinfo`, `error.h`, `libbsd`, or `bsd-compat-headers`; small stack frames (<= 4–8 KiB for musl's 128 KiB thread stack); `_FORTIFY_SOURCE=2` clean | Arch, Void (glibc/musl), Alpine (musl) | adopt | P04 |
| Linux syscalls | Use `pidfd`, `signalfd`, `inotify`, `getrandom`, `renameat2`, `copy_file_range` with `syscall(SYS_...)` / `ENOSYS` fallbacks | glibc, musl, systemd | adopt | Core, P04, P05 |
| Checked arithmetic | Overflow-checked `add`/`sub`/`mul` helpers matching C23 `<stdckdint.h>` semantics | ISO C23, libowfat | adopt | P04 |
| Memory & secret hygiene | `tam_reallocarray`, `tam_memzero` (`explicit_bzero`/`memset_explicit`), `tam_timingsafe_eq`, `tam_random_bytes` (`getrandom`) | OpenBSD libc, POSIX.1-2024, C23 | adopt | P04 |
| Strict number parsing | Locale-independent `tam_parse_i64`/`u64`/`f64`/`bool` rejecting empty strings, trailing garbage, and overflow | OpenBSD `strtonum`, systemd `parse-util`, skalibs | adopt | P04 |
| Error convention | Keep `-1` + `errno` (and `NULL` + `errno` for pointers), plus stack-allocated error structs for parsers (`tam_rec`, `tam_json`) | POSIX, existing libtam (rejecting systemd `-errno` and APR custom codes) | adopt | Core, P06 |
| Event loop core | `tam_loop`: one `poll()` over fds, monotonic timers, cached loop clock, deferred/idle jobs, re-entrant safe removal | tam-atom `atom_loop`, Ecore, libev | adopt | P05 |
| Loop system sources | `signalfd` signal watcher, `pidfd` child-exit watcher, `inotify` file/dir watcher (`tam_watch`) | systemd `sd-event`, skalibs `selfpipe`, tam-atom PH07 | adopt | P05 |
| Region memory | `tam_arena`: small chained-block bump allocator with `mark`/`rewind` and O(1) bulk free | APR pools (simplified), CCAN/arena idioms | adopt | P06 |
| String views | `tam_slice` / `tam_sv`: non-owning `{ptr, len}` value type with split/trim/prefix/suffix helpers | Eina `Eina_Slice`, skalibs | adopt | P06 |
| Core containers | `tam_vec` (dynamic array) and `tam_map` (seeded open-addressing hash map) with explicit OOM returns | GLib concept, klib/CCAN internals, plain C17 API | adopt | P06 |
| JSON reading | `tam_json`: bounded, depth-capped streaming/tokenized JSON reader pairing with `tam_str_cat_json*` | jsmn, yyjson, tam-atom `fred.*` apps | adopt | P06 |
| Time & calendar | `tam_time`: ISO-8601 parse/format and civil calendar helpers for clocks, tides, and widgets | skalibs, tam-atom PH05/PH08 | adopt | P06 |
| Archive granularity | One cohesive `.c` per module inside `libtam.a`; `readelf -d` dependency check in tests | musl, skalibs, tam-atom `deps.sh` | adopt | P04 |
| Wayland wire & keymaps | Keep deferred until `tam-pane` P6; evaluate against `tam-atom` PH09 (`src/wl/`, `src/keys/`) | tam-atom, tam-last, tam-pane | consider | P03 |
| Internal `_cleanup_` RAII | Consider GCC/Clang `__attribute__((cleanup))` strictly inside `.c` files, never in public C17 headers | systemd, GLib | consider | P04 / P07 |
| String interning | Only if profiling `tam-atom` themes or `fred.*` apps shows real string duplication | Eina `Eina_Stringshare` | consider | after P06 |
| C23 migration | Move `-std=c17` -> `-std=c23` once Arch, Void, and Alpine default compilers support it cleanly | ISO C23 | consider | P07 |
| Small auditable crypto | Single-file constant-time primitives only if a Tamlinux program needs crypto beyond SHA-256 | Monocypher | consider | future |
| Landlock / privilege drop | Linux `PR_SET_NO_NEW_PRIVS` / Landlock helpers for daemons and `fred.*` apps | OpenBSD `pledge`/`unveil` spirit | consider | future |

## What we refuse, and why

- **Runtime object/type systems** (`GObject`, `Eo`) and **code
  generation** (`Eolian`, `gnulib-tool`, `autoconf`/`m4`): they hide
  lifetimes, complicate debugging, and bloat builds.
- **Abort-on-OOM** (`g_malloc`, `xmalloc`): a foundation library shared
  by long-running daemons and GUI apps must return `ENOMEM` cleanly and
  leave caller state intact.
- **External runtime dependencies in `libtam.a`** (`libbsd`, `pcre2`,
  `libffi`, `libxcrypt`, `libucontext`, `musl-fts`, `argp-standalone`):
  `libtam.a` depends on `libc` only; optional dependencies stay in
  separate archives (`libtam-portal.a`, `libtam-display.a`).
- **Hidden global singletons and background threads** (`GMainContext`
  default singleton, `Ecore` animator threads, `libuv` FS thread pool,
  `skalibs` global `STAMP`): pass explicit handles (`tam_loop_t *`,
  `tam_arena_t *`) and keep the core single-threaded and deterministic.
- **Opaque OS wrappers hiding Linux fds** (`APR` files/sockets, `libuv`
  Windows/IOCP proactor handles): Tamlinux is Linux-native and works
  directly with file descriptors.
- **Giant token-pasting macro containers** (`klib`, `uthash`,
  `sys/tree.h`) in public headers: unreadable diagnostics and poor
  debugger ergonomics.
- **Graphical code in `libtam`**: pixels, fonts, themes, and widgets
  belong in `tam-atom`.
