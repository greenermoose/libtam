# Synthesis: What libtam Adopts, Considers, and Refuses

Start here. Each topic names the design choice, the library or standard
it came from, the verdict, and the plan (with its roadmap phase) that
delivers it. The per-project files have the evidence:

- Standards and toolchains: `iso-c-and-posix.md`,
  `distro-toolchains.md`, `glibc.md`, `musl.md`, `bsd-libc.md`
- System libraries: `skalibs.md`, `systemd-basic.md`,
  `linux-kernel-lib.md`, `busybox-and-toybox.md`
- General-purpose libraries: `glib.md`, `eina-ecore.md`,
  `libuv-libev.md`, `ccan-and-small-c.md`, `apr-and-gnulib.md`
- Text, data and time: `unicode-text.md`, `json-readers.md`,
  `tzcode-and-civil-time.md`
- Testing: `sqlite.md`
- Platform: `input-and-wire.md`
- Tamlinux itself: `tam-atom.md`

W19 (agy, 2026-11-28) wrote the first survey. A review the same day
(Claude, W20) checked it against libtam's source, the consumers, the
reference clones in `ideas/sources` and the POSIX.1-2024 pages, and
added the text, data, time, testing, command-line and platform files.

## The short version

**musl's cleanliness, OpenBSD's safety primitives, `skalibs`'s
static-archive discipline, SQLite's fault-injection testing, Unicode
tables libtam owns, `Ecore`/`sd-event`/`tam-atom`'s Linux `poll()`
event loop, and small zero-dependency C17 data structures.**
One libc-only core archive (`libtam.a`) that compiles and behaves
identically on Arch Linux (glibc), Void Linux (glibc and musl), and
Alpine Linux (musl), serving CLI tools, TUI programs, daemons, and
`tam-atom` GUI apps alike.

## Evidence from the consumers

Counted on 2026-11-28 across the 12 Tamlinux C repositories that link
libtam (`tam`, `tam-atom`, `tam-clam`, `tam-data`, `tam-edit`,
`tam-hide`, `tam-keys`, `tam-knox`, `tam-last`, `tam-pane`, `tam-view`,
`tam-with`). These counts set the order of the work:

| What each program writes for itself | Count | Plan (phase) |
|---|---|---|
| `strto*` / `ato*` number parsing | about 116 calls | P04 (PH03) |
| `strcmp(argv[i], ...)` option handling; `getopt` in only one repo | about 126 comparisons | P03 (PH08) |
| Own `poll()` / `epoll` loops | 16 files | P05 (PH05) |
| Own JSON readers (tam-keys `src/json.c`, tam-edit's JSON5 pairs) | 2 | P06 (PH06) |
| Display width through `tam_uni_width` -> libc `wcwidth` | tam-last, tam-edit, tam-clam (+ tam `wcwidth` directly) | P08 (PH04) |

And in libtam itself: two 64 KiB stack buffers (`tam_sha256_fd`,
`copy_read_write`), four bare `strtol`/`strtoul` calls, and a width
function whose answer changes with libc and locale (measured:
`unicode-text.md`).

## By topic

| Topic | Choice | From | Verdict | Plan (phase) |
|---|---|---|---|---|
| C & POSIX baseline | ISO C17 (`-std=c17`), POSIX.1-2008/2024 intersection of glibc and musl; zero feature macros in public headers | ISO C17/C23, POSIX.1-2024, musl | adopt | Done (0.15.0–0.15.1), P04 (PH03) |
| Headers clean under C23 | `check-headers.sh` compiles every header as C17 and C23, because GCC 15+ consumers default to gnu23 | GCC 15 porting notes | adopt | P04 (PH03) |
| Three-distro portability | Zero reliance on `argp`, `obstack`, `fts`, `execinfo`, `error.h`, `libbsd`, or `bsd-compat-headers`; stack frames <= 4 KiB; `_FORTIFY_SOURCE=3` clean; musl build and tests in an Alpine container | Arch, Void (glibc/musl), Alpine (musl) | adopt | P04 (PH03) |
| Linux syscalls | Use `pidfd`, `signalfd`, `inotify`, `getrandom`, `renameat2`, `copy_file_range` through `syscall(SYS_...)` with `ENOSYS` fallbacks (musl 1.2.6 has no `pidfd_open` wrapper) | glibc, musl, systemd | adopt | Core, P04 (PH03), P05 (PH05) |
| Fault-injection tests | Countdown `malloc`/`realloc`/`calloc` failures (and I/O failures) through `-Wl,--wrap`, proving "ENOMEM leaves caller state intact"; seeded fuzz driver for every parser | SQLite | adopt | P04 (PH03) |
| Checked arithmetic | Overflow-flag `tam_add/sub/mul_overflow` (C23 `ckd_*` semantics) and saturating `tam_size_mul`/`tam_struct_size` for allocation sizes | ISO C23, libowfat, Linux `overflow.h` | adopt | P04 (PH03) |
| Memory & secret hygiene | `tam_reallocarray`, `tam_memzero` (over `explicit_bzero`, which is not POSIX), `tam_timingsafe_eq`, `tam_random_bytes` (`getrandom`) | OpenBSD libc, C23 | adopt | P04 (PH03) |
| Strict number parsing | Locale-independent `tam_parse_i64`/`u64`/`f64`/`bool` rejecting empty strings, trailing garbage, and overflow, with an opt-in single trailing newline for sysfs; floats through `newlocale`/`uselocale`, not `strtod_l` | OpenBSD `strtonum`, systemd `parse-util`, Linux `kstrtox`, BusyBox `bb_strtou` | adopt | P04 (PH03) |
| Error convention | Keep `-1` + `errno` (and `NULL` + `errno` for pointers), plus stack-allocated error structs for parsers (`tam_rec`, `tam_json`) | POSIX, existing libtam (rejecting systemd `-errno` and APR custom codes) | adopt | Core, P06 (PH06), audit in P07 (PH07) |
| Display width | libtam's own width table generated from a pinned UCD version; no `wcwidth`, no locale | libgrapheme, utf8proc | adopt | P08 (PH04) |
| Grapheme clusters | UAX #29 cluster breaks with caller-held state; cluster width; tested with `GraphemeBreakTest.txt`; tam-last and the programs inside it agree | libgrapheme | adopt | P08 (PH04) |
| Event loop core | `tam_loop`: one `poll()` over fds, monotonic timers, cached loop clock, deferred/idle jobs, re-entrant safe removal, growable tables, opaque struct | tam-atom `atom_loop`, Ecore, libev | adopt | P05 (PH05) |
| Loop system sources | `signalfd` signal watcher, `pidfd` child-exit watcher, non-blocking process runs, `inotify` file/dir watcher (`tam_watch`) with overflow rescan | systemd `sd-event`, skalibs `selfpipe`, tam-atom PH07 | adopt | P05 (PH05) |
| Region memory | `tam_arena`: chained-block bump allocator with `mark`/`rewind`, O(1) bulk free, `max_align_t` alignment and ASan poisoning | APR pools (simplified), CCAN/arena idioms | adopt | P06 (PH06) |
| String views | `tam_sv`: non-owning `{ptr, len}` value type with split/trim/prefix/suffix helpers | Eina `Eina_Slice`, skalibs | adopt | P06 (PH06) |
| Core containers | `tam_vec` and `tam_map` (open addressing, SipHash-1-3 seeded, backward-shift deletion) with explicit OOM returns | GLib concept, klib/CCAN internals | adopt | P06 (PH06) |
| JSON reading | `tam_json`: pull reader (events, `skip`, depth), numbers returned as text, mandatory depth cap, opt-in JSONC; JSONTestSuite as acceptance | pdjson, jsmn, sheredom json.h, JSONTestSuite | adopt | P06 (PH06) |
| Time & calendar | `tam_time`: integer civil-date math and strict RFC 3339; local time only through `localtime_r`/`mktime`; no `strptime`, no `timegm` | Hinnant's algorithms, IANA tzcode | adopt | P06 (PH06) |
| Archive granularity | One cohesive `.c` per module inside `libtam.a`; `readelf -d` dependency check in tests | musl, skalibs, tam-atom `deps.sh` | adopt | P04 (PH03) |
| 1.0 freeze scope | Freeze `libtam.a`, `libtam-render.a`, `libtam-portal.a`; experimental archives stay outside | tam-atom, display precedent | adopt | P07 (PH07) |
| Command-line options | One option table per command (`tam_args`), shared errors and `--help`; needs a tam-idol CLI convention first | BusyBox `getopt32`, toybox | consider | P03 (PH08) |
| Daemon readiness | `tam_notify_ready()` covering `sd_notify` and s6's notification fd, libc only | systemd, s6/skalibs | consider | P03 (PH08) |
| Input, keymaps, Wayland wire, compositor display | Separate experimental archives for tam-pane P6, quirks as data, compiled keymaps, fd-transparent wire | libinput, libxkbcommon, libwayland, tam-atom, tam-pane | consider | P03 (PH08) |
| Internal `_cleanup_` RAII | GCC/Clang `__attribute__((cleanup))` strictly inside `.c` files, never in public headers | systemd, GLib | consider | P04 (PH03) / P07 (PH07) |
| Unicode line breaking | UAX #14 break opportunities for libtam-render wrapping | libgrapheme | consider | after P08 |
| String interning | Only if profiling `tam-atom` themes or `fred.*` apps shows real string duplication | Eina `Eina_Stringshare` | consider | after P06 |
| Explicit time zones | TZif reading with `localtime_rz`-style zone objects, only if an app needs several zones at once | IANA tzcode | consider | after P06 |
| C23 in libtam's sources | Move `-std=c17` -> `-std=c23` once Void's and Alpine's compilers are confirmed at GCC 15+ | ISO C23 | consider | P07 (PH07) |
| Branch coverage | `gcov` report before the freeze to find unreached error paths | SQLite | consider | P07 (PH07) |
| Small auditable crypto | Single-file constant-time primitives only if a Tamlinux program needs crypto beyond SHA-256 | Monocypher | consider | future |
| Landlock / privilege drop | Linux `PR_SET_NO_NEW_PRIVS` / Landlock helpers for daemons and `fred.*` apps | OpenBSD `pledge`/`unveil` spirit | consider | future |

## What we refuse, and why

- **Runtime object/type systems** (`GObject`, `Eo`) and **code
  generation in the build** (`Eolian`, `gnulib-tool`, `autoconf`/`m4`):
  they hide lifetimes, complicate debugging, and bloat builds. (Checked-in
  generated tables, such as Unicode data or protocol stubs, are fine:
  their generators are committed and the build needs no network.)
- **Abort-on-OOM** (`g_malloc`, `xmalloc`, BusyBox `xfuncs`): a
  foundation library shared by long-running daemons and GUI apps must
  return `ENOMEM` cleanly and leave caller state intact.
- **External runtime dependencies in `libtam.a`** (`libbsd`, `pcre2`,
  `libffi`, `libxcrypt`, `libucontext`, `musl-fts`, `argp-standalone`,
  `libgrapheme`, `utf8proc`): `libtam.a` depends on `libc` only; optional
  dependencies stay in separate archives (`libtam-portal.a`,
  `libtam-display.a`).
- **Letting the locale or the libc decide machine behaviour**: number
  parsing through `strtod` under `LC_NUMERIC`, display width through
  `wcwidth` under `LC_CTYPE`, dates through `strptime`. Each gives
  different answers on glibc and musl or under different locales.
- **Hidden global singletons and background threads** (`GMainContext`
  default singleton, `Ecore` animator threads, `libuv` FS thread pool,
  `skalibs` global `STAMP` and self-pipe, `getopt`'s `optind`): pass
  explicit handles (`tam_loop_t *`, `tam_arena_t *`) and keep the core
  single-threaded and deterministic.
- **Opaque OS wrappers hiding Linux fds** (`APR` files/sockets, `libuv`
  Windows/IOCP proactor handles): Tamlinux is Linux-native and works
  directly with file descriptors.
- **Giant token-pasting macro containers** (`klib`, `uthash`,
  `sys/tree.h`) in public headers: unreadable diagnostics and poor
  debugger ergonomics.
- **Recursive, allocate-per-value JSON parsers** (`cJSON`): recursion
  depth follows hostile input, and every value is a separate allocation.
- **Graphical code in `libtam`**: pixels, fonts, themes, and widgets
  belong in `tam-atom`.
