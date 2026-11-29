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
