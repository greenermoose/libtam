# R3: the 0.18-0.19 modules and the exec paths at 0.20.0

- **Date:** 2026-11-29
- **Reviewer:** Claude Code 2.1.332, Claude Opus 5.5 (claude-opus-5-5)
- **Revision:** libtam `b7830bc` (VERSION 0.20.0)
- **Scope:** tam_arena, tam_vec, tam_map, tam_json, tam_time, tam_str,
  tam_fs, tam_io, tam_exec, tam_exec_async, tam_proc, tam_sock, tam_loop,
  src/tam_internal.h and the tam_watch event path, read in full. A
  `gcc -fanalyzer -Wshadow -Wconversion` pass over every core source.

## Summary

The modules added on 2026-11-28 and 2026-11-29 are careful work: checked
arithmetic, no memory-safety defects found, and reentrant loop dispatch
with generation numbers. Two medium bugs sit in the shared child-process
code: a caller with closed standard descriptors gives its programs none
(B2), and a child reaped elsewhere loses its callback and later has its
possibly reused process group killed (B3). The rest are low-severity
contract gaps and duplication between tam_exec and tam_exec_async, the
JSON reader and the loop's growth code.

## Findings

### 1. Child stdio lost when the caller has closed fds 0-2 (medium)

- **Where:** `src/tam_internal.h` tam__exec_child; `src/tam_proc.c`
  tam_spawn_detached_opts and tam_run_foreground_opts
- **What:** `dup2(fd, fd)` keeps `O_CLOEXEC`, so a pipe end that already
  sits on its target closes at exec; a dup2 can also overwrite the report
  pipe, hiding exec failures.
- **Evidence:** `test_exec_closed_stdio` in tests/test_tam.c fails at
  0.20.0.
- **Fix:** tam__child_stdio moves every source and the report pipe above
  fd 2 before the dup2s; /dev/null failures are reported.
- **Status:** became B2; fixed in 0.20.1

### 2. Child watch drops its callback on ECHILD (medium)

- **Where:** `src/tam_loop.c` on_child_fd; `src/tam_exec.c`;
  `src/tam_exec_async.c`; `src/tam_proc.c` tam_spawn_detached_opts
- **What:** contrary to tam_loop.h ("invokes fn once"), a child reaped
  elsewhere (SIGCHLD set to SIG_IGN, another waitpid) never gets its
  callback. tam_exec_start then waits for the full deadline and sends
  SIGKILL to `-pid`, which may be reused; tam_exec does the same at once;
  tam_spawn_detached reports failure for a program that started.
- **Evidence:** `test_child_reaped_elsewhere` in tests/test_loop.c fails
  at 0.20.0.
- **Fix:** the callback gets status -1; tam_loop_add_child refuses a
  non-child with ECHILD; exec results report `error == ECHILD`,
  `exit_code == -1` and never signal an unreaped pid.
- **Status:** became B3; fixed in 0.20.1

### 3. tam_exec capture growth can loop forever (low)

- **Where:** `src/tam_exec.c` capture_read
- **What:** `cap *= 2` wraps to 0 when max_output is near SIZE_MAX.
- **Fix:** both exec paths share the checked tam__capture_drain.
- **Status:** fixed in 0.20.1

### 4. Clock read after a failed clock_gettime (low)

- **Where:** `src/tam_time.c` tam_monotonic_ns, `tam__now_ms`
- **Fix:** return 0 on failure; tam__now_ms removed, every caller uses
  tam_monotonic_ms.
- **Status:** fixed in 0.20.1

### 5. tam_vec_reserve refuses a reserve that fits (low)

- **Where:** `src/tam_vec.c`
- **What:** doubling ignored elem_size, so the grown byte count could
  overflow although `min_cap * elem_size` fits.
- **Fix:** growth is clamped to `SIZE_MAX / elem_size`. No test: showing
  it needs an allocation of terabytes, which ASan aborts on.
- **Status:** fixed in 0.20.1

### 6. Error contracts (low)

- **Where:** `src/tam_str.c`, `include/tam_arena.h`
- **What:** tam_str_cat_printf(NULL, ...) returned NULL without errno;
  the arena header called any stale mark a no-op, but a freed block's
  address can be reused.
- **Fix:** EINVAL; the header now states how long a mark stays valid.
- **Status:** fixed in 0.20.1

### 7. Duplication (maintainability)

- **What:** tam_exec and tam_exec_async each had their own defaults,
  capture buffer, status mapping and SIGPIPE-safe write; tam_json had six
  copies of its container-close code and its own hex and UTF-8 encoders;
  tam_loop had five near-identical growth functions; three private
  monotonic clocks.
- **Fix:** one copy each (tam_internal.h, close_container, tam__hex_val,
  tam_utf8_encode, grow_table, tam_monotonic_ms).
- **Status:** fixed in 0.20.1

## Limits

Not read: render/, the display archives, tam_portal, tam_tty, tam_key,
tam_pager, tam_uni, tam_parse, tam_path, tam_walk, tam_fs_tree, tam_ini,
tam_b64, tam_sha256 and tam_rec, apart from the analyzer pass. The
remaining analyzer warnings (tam_exec fd leaks, tam_rec, tam_str and the
child dup2) were each checked and are false positives.
