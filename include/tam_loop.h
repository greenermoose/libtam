#ifndef TAM_LOOP_H
#define TAM_LOOP_H

/* Poll-based event loop (tam_loop). Part of libtam.a; included by tam.h.
 *
 * One zero-idle-CPU poll() loop over file descriptors, monotonic timers, and
 * deferred jobs. The loop struct is opaque and its tables grow on demand with
 * explicit ENOMEM returns. Removal of watches, timers, or jobs during dispatch
 * is safe: removed entries are marked dead and swept after dispatch. */

#include <stdbool.h>
#include <stdint.h>
#include <sys/types.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct tam_loop tam_loop_t;

enum tam_fd_events {
    TAM_FD_READ  = 1,
    TAM_FD_WRITE = 2,
    TAM_FD_ERROR = 4
};

/* An fd callback receives the TAM_FD_* events that occurred; POLLERR, POLLHUP,
 * and POLLNVAL are always delivered as TAM_FD_ERROR. */
typedef void (*tam_loop_fd_fn)(int fd, unsigned events, void *data);

/* A timer callback returns true to repeat after the same interval (when
 * interval > 0), or false to stop. */
typedef bool (*tam_loop_timer_fn)(void *data);

/* A deferred job callback runs once after ready fds and due timers, before
 * the loop sleeps again. */
typedef void (*tam_loop_job_fn)(void *data);

/* A signal callback receives the signal number delivered through signalfd. */
typedef void (*tam_loop_signal_fn)(int signo, void *data);

/* A child callback runs once after the watched child exits and has been reaped
 * by waitpid(WNOHANG). `status` is the raw waitpid(2) status word (inspect
 * with WIFEXITED / WEXITSTATUS / WIFSIGNALED / WTERMSIG), or -1 when the
 * status is unavailable because something else reaped the child first (for
 * example SIGCHLD set to SIG_IGN, or another waitpid()). */
typedef void (*tam_loop_child_fn)(pid_t pid, int status, void *data);

/* Allocate and free an event loop. tam_loop_new returns NULL with errno=ENOMEM
 * on allocation failure. tam_loop_free(NULL) is a no-op; watched descriptors
 * are owned by the caller and are not closed. */
tam_loop_t *tam_loop_new(void);
void        tam_loop_free(tam_loop_t *loop);

/* Watch fd for TAM_FD_READ and/or TAM_FD_WRITE. Watching an already-watched fd
 * updates its events, callback, and data in place. Returns 0, or -1 with errno
 * (EINVAL for invalid arguments, ENOMEM on growth failure; existing watches
 * stay intact on failure). */
int  tam_loop_watch(tam_loop_t *loop, int fd, unsigned events,
                    tam_loop_fd_fn fn, void *data);

/* Stop watching fd. Safe to call for an unwatched fd or from inside any
 * callback, including the fd's own callback. */
void tam_loop_unwatch(tam_loop_t *loop, int fd);

/* Arm a timer to fire after ms milliseconds on CLOCK_MONOTONIC (and every ms
 * thereafter while fn returns true and ms > 0). Returns a timer id (> 0), or
 * -1 with errno (EINVAL, ENOMEM, or EOVERFLOW). */
int  tam_loop_timer(tam_loop_t *loop, uint64_t ms, tam_loop_timer_fn fn,
                    void *data);

/* Cancel a timer by id. Safe to call with id <= 0, an unknown id, or from
 * inside any callback. */
void tam_loop_timer_cancel(tam_loop_t *loop, int id);

/* Queue fn(data) to run once before the loop sleeps again. Queueing the same
 * (fn, data) pair twice runs it once. Returns 0, or -1 with errno (EINVAL or
 * ENOMEM). */
int  tam_loop_defer(tam_loop_t *loop, tam_loop_job_fn fn, void *data);

/* Cancel a pending deferred job matching (fn, data), including one in the
 * current dispatch batch that has not yet run. */
void tam_loop_defer_cancel(tam_loop_t *loop, tam_loop_job_fn fn, void *data);

/* Watch `signo` through a loop-owned signalfd(2). Watching an already-watched
 * signal updates its callback and data in place.
 *
 * Signal rules:
 *  - Block `signo` with sigprocmask(2) or pthread_sigmask(3) BEFORE starting
 *    any thread and before calling tam_loop_add_signal(); if a thread was
 *    started first, that thread may intercept the signal instead of signalfd.
 *    If `signo` is not blocked in the calling thread, this returns -1 with
 *    errno=EINVAL.
 *  - Child processes started through tam_exec(), tam_exec_start(), or
 *    tam_proc() receive a clean signal mask automatically.
 *  - Standard signals coalesce in the kernel before delivery.
 *  - Fatal crash signals (SIGSEGV, SIGBUS, SIGFPE, SIGILL, SIGABRT, SIGSYS,
 *    SIGTRAP) and uncatchable signals (SIGKILL, SIGSTOP) are refused (EINVAL)
 *    so sigaction handlers such as tam_tty_install_restore() keep working.
 *  - Do not combine SIGWINCH here with tam_tty_watch_resize(): watch
 *    tam_tty_watch_resize()'s returned pipe fd with tam_loop_watch() instead.
 *    Adding SIGWINCH while a SIGWINCH handler is installed fails with EBUSY.
 *
 * Returns 0, or -1 with errno (EINVAL, EBUSY, ENOMEM, or signalfd error). */
int  tam_loop_add_signal(tam_loop_t *loop, int signo,
                         tam_loop_signal_fn fn, void *data);

/* Stop watching `signo` (does not alter the process signal mask). Safe to call
 * for an unwatched signal or from inside any callback. */
void tam_loop_remove_signal(tam_loop_t *loop, int signo);

/* Watch a child process started by the caller until it exits, backed by
 * pidfd_open(2) via syscall(SYS_pidfd_open). Watching an already-watched pid
 * updates its callback and data in place. When the child exits, the loop reaps
 * it with waitpid(WNOHANG), removes the watch, and invokes `fn` once.
 * Returns 0, or -1 with errno (EINVAL, ECHILD when `pid` is not an unreaped
 * child of this process, ESRCH, ENOMEM, ENOSYS, etc.). */
int  tam_loop_add_child(tam_loop_t *loop, pid_t pid,
                        tam_loop_child_fn fn, void *data);

/* Stop watching `pid` without killing or reaping it. Safe to call for an
 * unwatched pid or from inside any callback. */
void tam_loop_remove_child(tam_loop_t *loop, pid_t pid);

/* Run one iteration: wait up to timeout_ms (-1 for no limit, shortened by the
 * earliest timer or 0 when jobs are queued), sample CLOCK_MONOTONIC once,
 * dispatch ready fds, due timers in due order, and deferred jobs, then sweep
 * removed entries. EINTR from poll() is retried. Returns 0, or -1 with errno
 * on invalid arguments or a non-EINTR poll() error. */
int  tam_loop_iterate(tam_loop_t *loop, int timeout_ms);

/* Reset quit state and iterate until tam_loop_quit() is called. Returns the
 * code passed to tam_loop_quit(), or -1 with errno on fatal error. */
int  tam_loop_run(tam_loop_t *loop);

/* Request the loop to stop after the current iteration with `code`. */
void tam_loop_quit(tam_loop_t *loop, int code);

/* Accessors for callers driving a custom outer loop around tam_loop_iterate()
 * (for example, flushing a Wayland connection before sleeping). */
bool tam_loop_quitting(const tam_loop_t *loop);
int  tam_loop_exit_code(const tam_loop_t *loop);
void tam_loop_reset_quit(tam_loop_t *loop);

/* Cached CLOCK_MONOTONIC timestamp in milliseconds for the current iteration
 * (or live CLOCK_MONOTONIC milliseconds if loop is NULL). */
uint64_t tam_loop_now_ms(const tam_loop_t *loop);

#ifdef __cplusplus
}
#endif

#endif /* TAM_LOOP_H */
