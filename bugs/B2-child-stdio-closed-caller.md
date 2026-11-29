# B2: programs get no stdout when the caller has closed fds 0-2

- **Status:** Fix available
- **Severity:** medium
- **Affected versions:** up to 0.20.0 (libtam.a: tam_exec, tam_exec_opts,
  tam_exec_start, tam_spawn_detached, tam_run_foreground)
- **Fixed in:** 0.20.1
- **Reported:** 2026-11-29, Claude Opus 5.5
- **Found by:** R3

## What happens

A daemon or setsid'd helper that has closed descriptors 0, 1 and 2 runs
`tam_exec({"sh","-c","printf out"})`: the program's output is lost and
it exits with an error. pipe2() hands the closed numbers to the output
pipe, the child's `dup2(1, 1)` keeps the pipe's close-on-exec flag, and
the program starts with stdout closed. In tam_spawn_detached the dup2
onto the low numbers can overwrite the report pipe instead, so a program
that does not exist is reported as started.

## What should happen

The program gets the pipes (or /dev/null) as its stdin, stdout and
stderr whatever descriptors the caller has open, and an exec failure is
always reported.

## Steps to reproduce

Fork, close 0-2 in the child, then call tam_exec on a program that
writes to stdout, and tam_spawn_detached on a missing program. The test
`test_exec_closed_stdio` in tests/test_tam.c does this.

## Cause

`dup2(fd, fd)` is a no-op that leaves FD_CLOEXEC set, and dup2s done in
order can overwrite a source or the report pipe that sits on a low fd.

## Fix and verification

tam__child_stdio (src/tam_internal.h) moves every source and the report
pipe above fd 2 with F_DUPFD_CLOEXEC before the dup2s, and reports a
failure to open /dev/null. Regression test: test_exec_closed_stdio,
which fails at 0.20.0 and passes at 0.20.1 (make test, test-musl,
test-distros).
