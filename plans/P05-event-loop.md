# P05: Event loop and async system primitives (0.18.x)

- **Status:** in progress (0.18.0–0.18.1 done 2026-11-28/29, 0.18.2 next)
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
- **0.18.1: Signals, children, and non-blocking process runs** — **Done (2026-11-29, W27)**
  - Added `tam_loop_add_signal` / `tam_loop_remove_signal` backed by a lazy
    loop-owned `signalfd(SFD_NONBLOCK | SFD_CLOEXEC)`, requiring the caller to
    block `signo` beforehand (`EINVAL` if unblocked), refusing fatal/uncatchable
    signals (`SIGKILL`, `SIGSTOP`, `SIGSEGV`, `SIGBUS`, `SIGFPE`, `SIGILL`,
    `SIGABRT`, `SIGSYS`, `SIGTRAP`) with `EINVAL`, and refusing `SIGWINCH` with
    `EBUSY` when a custom handler such as `tam_tty_watch_resize` is installed.
  - Added bidirectional `tam_tty` coexistence: `tam_tty_watch_resize` also
    refuses with `EBUSY` when `SIGWINCH` is blocked in the thread signal mask;
    its `winch_fd` pipe works directly with `tam_loop_watch`.
  - Added `tam_loop_add_child` / `tam_loop_remove_child` backed by
    `syscall(SYS_pidfd_open)` (shared `tam__open_pidfd` in `tam_internal.h`),
    reaping on readability with `waitpid(WNOHANG)` and delivering the raw
    status word once.
  - Added non-blocking `tam_exec_start` / `tam_exec_finish` in
    `src/tam_exec_async.c` (separate `.o` in `libtam.a`): copies `opts->input`,
    guards async stdin writes against `SIGPIPE`, captures stdout/stderr with
    overflow-checked growth under `max_output` and deadline timer, delivers
    `tam_exec_result_t` once with automatic post-callback cleanup, and supports
    early cancellation or in-callback `tam_exec_finish`.
  - Verified under Arch glibc (ASan/UBSan, C17+C23 headers, libc-only
    `deps.sh`), display/session suites, `tests/oom.c` (74–75 OOM injection
    points), and Alpine 3.23.8 musl (`make test-musl`, UBSan).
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
