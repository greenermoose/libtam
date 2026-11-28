# P05: Event loop and async system primitives (0.17.x)

- **Status:** not started (planned; awaits Fred's word)
- **Versions:** 0.17.0 to 0.17.2

## Goal

Provide one zero-idle-CPU, libc-only `poll()` event loop (`tam_loop`) and
Linux fd-first system watchers (`signalfd`, `pidfd`, `inotify`) shared by
CLI daemons, TUI programs, and `tam-atom` GUI apps (`ideas/tam-atom.md`,
`ideas/eina-ecore.md`, `ideas/systemd-basic.md`, `ideas/libuv-libev.md`,
`ideas/skalibs.md`).

## Versions

- **0.17.0: Core event loop (`tam_loop.h`)**
  - Promote the `tam-atom` `atom_loop` design into `libtam`: explicit
    `tam_loop_t *` handle (no global singleton), `poll()` fd watches,
    monotonic timers (one-shot and repeating) with cached loop-tick
    time, deferred/idle jobs (Ecore idle-enterer pattern: run once
    before sleeping), and re-entrant safe watcher removal during
    dispatch.
- **0.17.1: Signal and child-process watchers**
  - Add `tam_loop_add_signal` backed by `signalfd` (routing POSIX
    signals cleanly into the loop with zero async-signal-unsafe work).
  - Add `tam_loop_add_child` backed by `pidfd_open` (with `syscall`
    fallback) so daemons and GUI apps watch child exits without 5 ms
    polling or `SIGCHLD` races.
- **0.17.2: Filesystem change watcher (`tam_watch.h` / loop integration)**
  - Add bounded `inotify` directory/file watching integrated with
    `tam_loop` (coalescing events and surviving atomic rename-over-file
    updates), enabling live theme and config reload for `tam-atom` PH07
    and Tamlinux daemons.

## Acceptance

- `make test` passes under ASan and UBSan with unit tests covering fd
  watches, timer ordering, deferred jobs, re-entrant removal, signal
  delivery, child-exit detection, and `inotify` atomic-write updates.
- `tests/check-headers.sh` and `tests/deps.sh` pass; idle CPU is zero
  while sleeping in `poll()`.

## Dependencies

Core `libtam.a` remains libc-only (Linux `poll`, `signalfd`, `pidfd`,
`inotify`).

## Risks

- **Drift between `tam_loop` and `tam-atom`'s `atom_loop`.** Design
  `tam_loop.h` directly alongside `tam-atom/include/atom/loop.h` so
  `tam-atom` can switch onto `tam_loop` in a clean follow-up slice
  without API friction.
- **Signal mask interactions.** Document clearly that callers using
  `tam_loop_add_signal` block those signals with `sigprocmask` (and
  `tam_exec` / `tam_spawn_detached` already reset signal masks for
  children).

## Open points

- Timing of migrating `tam-atom/src/loop/` onto `tam_loop` once 0.17.0
  lands.
