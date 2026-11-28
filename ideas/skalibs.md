# skalibs (skarnet.org)

Evaluated from skarnet.org documentation and known design (2026-11-28).
Starter/documentation notes. Closest philosophical peer to `libtam` in
the Alpine/Void/musl ecosystem.

## What it is

- **Language:** C (C99/C11), zero dependencies beyond libc.
- **License:** ISC.
- **Size:** ~35k lines of C across tiny, single-function `.c` files;
  powers `s6`, `s6-rc`, `execline`, and `mdevd` (widely used on Alpine
  and Void).
- **Scope:** General-purpose Unix systems foundation library: dynamic
  strings (`stralloc`), buffered I/O (`buffer`), monotonic/TAI time
  (`tain`), `poll`-based event loop (`iopause`), `selfpipe` signal
  handling, timed Unix sockets (`unix-timed`), safe spawning (`cspawn`),
  and constant databases (`cdb`).

## Ideas worth taking

- **One-function / small-module archive granularity** (adopt, principle).
  `skalibs` keeps every object file tiny so static linking pulls in only
  what a daemon actually calls. `libtam.a` already follows this rule and
  should preserve it as new modules (`tam_loop`, `tam_json`, `tam_map`)
  are added.
- **Deadline-first I/O and Unix socket operations (`unix-timed`)**
  (adopt, already in `tam_exec` / `tam_sock_read_line`, extend in P05).
  Passing one monotonic deadline for an entire operation (instead of
  per-`read()` timeouts) prevents slow-loris stalls.
- **Self-pipe / `signalfd` signal delivery into the event loop**
  (adopt, P05). `skalibs`'s `selfpipe` turns asynchronous POSIX signals
  into a readable file descriptor for `poll()`. `tam_loop` (P05) should
  provide a signal watcher using `signalfd` (Linux-native, zero extra
  pipes) with the same clean event-loop semantics.
- **Zero-copy, explicit-length buffers and strict integer scanners**
  (adopt, P04 / P06). `skalibs`'s `uint64_scan` / `fmt` and explicit
  length-tracked buffers avoid NUL-termination bugs and `stdio` overhead.
- **First-class musl + static linking discipline** (adopt, P04).
  `skalibs` treats musl and static linking as primary targets, never
  afterthoughts.

## Things to avoid

- **Cryptic, heavily abbreviated naming.** Names like `stralloc_catb`,
  `tain_add_g`, `fd_coe`, `ndelay_on`, and `iopause_g` make code hard
  for newcomers to read without constant doc lookups. Keep `libtam`
  names plain, descriptive, and consistent (`tam_loop_add_fd`,
  `tam_parse_u64`).
- **Custom build-time `sysdeps` probing framework.** `skalibs` uses a
  bespoke configure/sysdeps generator to support every historical Unix.
  `libtam` targets modern Linux (Arch, Void, Alpine) and keeps a plain,
  readable `Makefile` with no configure script.
- **Global monotonic clock variable (`STAMP`).** `skalibs` caches the
  current time in a global `STAMP` struct. `libtam` passes loop/clock
  state explicitly to avoid hidden global state and keep tests isolated.

## Where to look

- skarnet.org `skalibs` docs: `libstddjb` (`stralloc`, `selfpipe`,
  `iopause`, `cspawn`, `unix-timed`)
- `libtam/include/tam_sock.h` and `libtam/include/tam_io.h`
