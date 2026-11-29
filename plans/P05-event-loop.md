# P05: Event loop and async system primitives (0.18.x)

- **Status:** in progress (0.18.0 done 2026-11-28, 0.18.1 next)
- **Versions:** 0.18.0 to 0.18.2
- **Roadmap phase:** PH05 (was PH04 / 0.17.x until Fred accepted the
  W20 order on 2026-11-28, which put Unicode text ahead of it)

## Goal

Provide one zero-idle-CPU, libc-only `poll()` event loop (`tam_loop`) and
Linux fd-first system watchers (`signalfd`, `pidfd`, `inotify`) shared by
CLI daemons, TUI programs, and `tam-atom` GUI apps (`ideas/tam-atom.md`,
`ideas/eina-ecore.md`, `ideas/systemd-basic.md`, `ideas/libuv-libev.md`,
`ideas/skalibs.md`). Sixteen files across the consumers run their own
`poll()` loops today (`ideas/synthesis.md`).

## Design decisions this plan makes

These settle what the first draft left open (2026-11-28 review):

- **API shape from `atom_loop`, storage changed.** Keep `atom_loop`'s
  calls (watch an fd, timers that return true to repeat, deferred jobs
  that run once before sleeping, `run`/`quit`). Change two things:
  - Tables grow on demand, with explicit `ENOMEM` returns, instead of
    `atom_loop`'s fixed 32-entry arrays.
  - `tam_loop_t` is opaque: `tam_loop_new()` and `tam_loop_free()`.
  tam-atom then moves over by renaming calls, and no caller can depend on
  the struct's layout.
- **Dispatch order per iteration.**
  1. Sample `CLOCK_MONOTONIC` once (the loop's "now").
  2. Call fd callbacks for ready fds.
  3. Call due timers in due order.
  4. Run deferred jobs.
  5. Compute the next timeout and `poll()`.
- **Removal during dispatch.** Removing a watch, timer or job marks it
  dead; the loop sweeps dead entries after dispatch, so a callback can
  remove itself or any other entry safely (libev, `atom_loop`'s widget
  rule).
- **Errors.** `poll()` `EINTR` is retried; `POLLERR`, `POLLHUP` and
  `POLLNVAL` are reported to the fd callback as an error event, never
  silently dropped.

## Versions

- **0.18.0: Core event loop (`tam_loop.h`)** — **Done (2026-11-28, W26)**
  - Added opaque `tam_loop_t` (`tam_loop_new`/`tam_loop_free`), growable fd
    watches, one-shot and repeating monotonic timers dispatched in `(due_ms,
    seq)` order on the cached loop time, deduplicated and cancellable deferred
    jobs (`tam_loop_defer`/`tam_loop_defer_cancel`), `run`/`iterate`/`quit`,
    and outer-loop accessors (`tam_loop_quitting`, `tam_loop_exit_code`,
    `tam_loop_reset_quit`, `tam_loop_now_ms`).
  - Watching an fd that is already watched changes its events in place;
    `POLLERR`/`POLLHUP`/`POLLNVAL` deliver `TAM_FD_ERROR`; `EINTR` retries
    with remaining-deadline accounting; removal and table growth during
    dispatch are safe (dead flags + fd generation numbers + post-dispatch
    sweep).
  - Verified with `tests/test_loop.c`, `tests/oom.c` (`case_loop_growth`),
    Alpine 3.23 musl (`make test-musl`), and a `tam-atom` proof branch
    (`tam-loop-proof`, commit `a0ca217`) with `src/loop/` removed passing both
    `make test` and `make sanitize`.
- **0.18.1: Signals, children, and non-blocking process runs**
  - `tam_loop_add_signal` backed by `signalfd`. Document the rules:
    - Block the signal with `sigprocmask` (or `pthread_sigmask`) before
      starting any thread.
    - Children get a clean mask (`tam_exec` and `tam_proc` already reset
      it; keep a test for each).
    - Standard signals coalesce.
  - Coexistence with `tam_tty`, which owns two signal paths:
    - `tam_tty_install_restore` keeps `sigaction` handlers for fatal
      signals, which `signalfd` must never take.
    - `tam_tty_watch_resize` turns SIGWINCH into a pipe; the loop watches
      that pipe's fd (`winch_fd`) like any other.
    A program must not also take SIGWINCH through `tam_loop_add_signal`;
    the header says so and a debug check refuses it.
  - `tam_loop_add_child` backed by `pidfd_open` through
    `syscall(SYS_pidfd_open)` (musl has no wrapper), for children the
    caller started.
  - `tam_exec_start` / `tam_exec_finish`: the non-blocking form of
    `tam_exec_opts`. It starts the child, and the loop collects stdout and
    stderr with the same output cap and deadline and calls back once with
    a `tam_exec_result_t`. GUI apps (fred.weather fetching data, tam-atom
    running helpers) need this so a slow child never freezes the window.
- **0.18.2: Filesystem change watcher (`tam_watch.h`)**
  - Bounded `inotify` file and directory watches integrated with
    `tam_loop`:
    - **Rename-over updates.** Watch the parent directory and match the
      name, so updates by `rename` over the file (what
      `tam_fs_write_atomic` and editors do) are seen.
    - **Coalescing.** Collect events into one deferred callback per
      watch per iteration.
    - **Overflow.** On `IN_Q_OVERFLOW`, call the callback once with a
      "rescan" flag.
    - **Watch limit.** Report `ENOSPC` clearly when
      `fs.inotify.max_user_watches` is reached.
  - Enables live theme and config reload for `tam-atom` PH07 and
    Tamlinux daemons.

## Acceptance

- `make test` passes under ASan and UBSan, and in P04's Alpine container, with
  unit tests covering:
  - fd watches, timer ordering on the cached clock, and deferred-job
    deduplication;
  - removal of self and others during dispatch;
  - signal delivery through `signalfd`, child exit through `pidfd`, and
    `tam_exec_start` output and deadline;
  - `inotify` rename-over updates and the overflow rescan.
- The P04 OOM harness covers `tam_loop` growth.
- `tests/check-headers.sh` and `tests/deps.sh` pass; idle CPU is zero
  while sleeping in `poll()` (no timer due, no ready fd).
- A tam-atom branch builds and passes its tests with `src/loop/`
  replaced by `tam_loop`; Fred decides when that lands.

## Dependencies

Core `libtam.a` remains libc-only (Linux `poll`, `signalfd`, `pidfd`,
`inotify`).

## Risks

- **Drift between `tam_loop` and `tam-atom`'s `atom_loop`.** Design
  `tam_loop.h` beside `tam-atom/include/atom/loop.h`, and prove it with
  the tam-atom branch above before 0.18.0 is accepted.
- **Signal mask interactions.** Covered by the rules in 0.18.1; the
  risk that remains is a program that starts a thread before blocking.
  The header explains it and the tests show the failure.
- **Scope creep toward `sd-event`.** No priorities, no `epoll`, no
  `timerfd`, no exit/post hooks unless a consumer needs one; Tamlinux
  programs watch a handful of fds.

## Open points

- Timing of migrating `tam-atom/src/loop/` onto `tam_loop` once 0.18.0
  lands.
