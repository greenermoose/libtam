# libuv and libev

Evaluated from `libuv` and `libev` upstream documentation and known
design (2026-11-28). Starter/documentation notes.

## What it is

- **Language:** C.
- **License:** MIT (`libuv`), BSD-2-Clause / GPLv2+ (`libev`).
- **Size:** `libuv` ~45k lines (cross-platform Unix + Windows); `libev`
  ~10k lines (single-header/few-file Unix event loop).
- **Scope:** Event loops for non-blocking I/O, timers, signals, child
  process exits, idle/prepare/check hooks, and (in `libuv`) async
  filesystem/DNS thread pools and stream abstractions.

## Ideas worth taking

- **Monotonic loop-time caching (`uv_now` / `ev_now`)** (adopt, P05).
  Sampling `CLOCK_MONOTONIC` once per `poll()` wakeup and passing or
  exposing that timestamp to timer/fd callbacks avoids redundant clock
  calls and keeps timer firing consistent within a tick.
- **Clean, orthogonal watcher types** (adopt, P05). `libev`'s small set
  of composable watchers (`io`, `timer`, `signal`, `child`, `idle`)
  maps directly onto what `tam-atom`, TUI programs, and Tamlinux daemons
  need.
- **Explicit, re-entrant safe watcher removal during callbacks** (adopt,
  P05). Callbacks routinely remove themselves or other watchers while
  the loop is dispatching. Marking removed watchers tombstoned and
  sweeping after dispatch (just as `tam-atom` defers widget deletion)
  prevents use-after-free bugs cleanly.
- **Zero-allocation fixed/compact loop internals where practical**
  (adopt, P05). Keep watcher tables small and cache-friendly; avoid
  complex heap-allocated callback closures.

## Things to avoid

- **Cross-platform Windows/IOCP abstraction tax (`libuv`).** Most of
  `libuv`'s size and API ceremony (proactor-over-reactor buffers,
  `uv_close` two-phase async teardown for every handle) exists to paper
  over Windows IOCP. `libtam` targets Linux only and does not pay this
  tax.
- **Hidden thread pools behind filesystem calls (`libuv`).** `libuv`
  spawns a background `pthread` pool for `uv_fs_*` and `uv_getaddrinfo`.
  `libtam` stays single-threaded and never spawns hidden threads.
- **Macro-heavy `EV_P_` / `EV_A_` multi-loop signatures (`libev`).**
  `libev`'s optional default-loop macros make code harder to read and
  break IDE/static-analysis clarity. Always pass `tam_loop_t *loop`
  explicitly as the first argument.
- **`io_uring` complexity for small desktop/CLI loops.** `io_uring`
  shines at millions of IOPS in storage/network servers, not desktop
  apps or CLI daemons watching 5–50 fds, and introduces kernel attack
  surface and older-kernel fallbacks. `poll()` is simpler, universal
  across Arch/Void/Alpine, and fast for Tamlinux's fd counts.

## Where to look

- `libev` documentation: watcher types (`ev_io`, `ev_timer`,
  `ev_signal`, `ev_child`, `ev_idle`)
- `libuv` design overview: `uv_now`, loop iteration order
- `tam-atom/include/atom/loop.h` and `tam-atom/src/loop/`
