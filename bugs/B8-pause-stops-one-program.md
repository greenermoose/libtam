# B8: pausing a program that another one runs leaves the terminal stuck

- **Status:** Fix available
- **Severity:** medium
- **Affected versions:** 0.14.1 to 0.47.0
- **Fixed in:** 0.47.1 (W88)
- **Reported:** 2026-12-27, Claude Opus 5.6
- **Found by:** reading the code for `tam-file` opening files, then a test

## What happens

`Ctrl+P` in `tam-view`, when `tam-open` runs it, stops `tam-view` only.
`tam-open` keeps waiting for it, so the shell does not see its job stop and
never shows a prompt. Nothing typed has any effect. `kill -CONT` from
another terminal brings the program back.

Every program that pauses with `tam_tty_job_stop` does this under any
program that waits for it.

## What should happen

The whole job stops and the shell shows its prompt. `fg` brings it back.

## Steps to reproduce

1. On a console, or with `WAYLAND_DISPLAY` and `DISPLAY` unset, run
   `tam-open notes.txt` from an interactive shell.
2. Press `Ctrl+P` in `tam-view`.

`tam-view notes.txt` run directly pauses correctly.

## Cause

`tam_tty_job_stop` used `raise(SIGTSTP)`, which reaches only the caller. A
terminal's own suspend key signals the whole foreground process group.

## Fix and verification

It now sends `SIGTSTP` to the process group. The signal is blocked while it
is sent, so the caller stops once. A program with no shell to return to (an
orphaned process group) still stops only itself, as before.

The regression test is in `tests/test_terminal.c`
(`test_tty_job_stop_and_restore`): it hangs on 0.47.0 and passes on 0.47.1.
A program gets the fix when it is rebuilt.
