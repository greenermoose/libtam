# B3: a child reaped elsewhere loses its callback and gets a stray SIGKILL

- **Status:** Fix available
- **Severity:** medium
- **Affected versions:** up to 0.20.0 (tam_exec, tam_spawn_detached,
  and since 0.18.1 tam_loop_add_child and tam_exec_start)
- **Fixed in:** 0.20.1
- **Reported:** 2026-11-29, Claude Opus 5.5
- **Found by:** R3

## What happens

When something other than libtam reaps a watched child (SIGCHLD set to
SIG_IGN, or a SIGCHLD handler calling waitpid(-1)), waitpid() in
on_child_fd fails with ECHILD and the watch is dropped without calling
the callback, contrary to tam_loop.h. tam_exec_start then waits until its
deadline (30 s by default) and calls tam__exec_kill_and_reap, which
sends SIGKILL to `-pid`, a process group the kernel may have reused.
tam_exec does the same as soon as waitpid fails. tam_spawn_detached
returns -1 although the program started. tam_loop_add_child accepts a
pid that is not a child, whose exit can never be collected.

## What should happen

The callback runs once, with a status that says it is unavailable; exec
results say why the status is missing; no pid that libtam has not reaped
itself is signalled.

## Steps to reproduce

Set SIGCHLD to SIG_IGN and run tam_exec_start on `sh -c 'printf hi'`:
the result arrives only at the deadline, as a timeout. The test
`test_child_reaped_elsewhere` in tests/test_loop.c covers the loop,
tam_exec_start, tam_exec and tam_spawn_detached.

## Cause

on_child_fd called the callback only when waitpid() returned the pid;
the exec paths treated a lost child as still running.

## Fix and verification

The child callback receives status -1 when the status is unavailable
(documented in tam_loop.h); tam_loop_add_child refuses a non-child with
ECHILD (waitid with WNOWAIT); tam_exec and tam_exec_start report
`error == ECHILD`, `exit_code == -1` and do not signal the pid;
tam_spawn_detached treats ECHILD from the intermediate child as success,
since the report pipe already proved the exec. Regression test:
test_child_reaped_elsewhere, which fails at 0.20.0 and passes at 0.20.1.
