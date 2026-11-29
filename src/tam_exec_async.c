#include "tam.h"
#include "tam_chk.h"
#include "tam_internal.h"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#define TAM_EXEC_DEFAULT_TIMEOUT_MS 30000
#define TAM_EXEC_DEFAULT_MAX_OUTPUT ((size_t)16 * 1024 * 1024)

typedef struct {
    char  *buf;
    size_t len;
    size_t cap;
} async_capture_t;

struct tam_exec_proc {
    tam_loop_t      *loop;
    pid_t            pid;
    int              in_fd;
    int              out_fd;
    int              err_fd;
    int              timer_id;
    size_t           max_output;
    char            *input_buf;
    size_t           input_len;
    size_t           input_written;
    async_capture_t  out;
    async_capture_t  err;
    int              exec_errno;
    int              wait_status;
    bool             child_exited;
    bool             child_watched;
    bool             completed;
    bool             in_callback;
    bool             freed_in_cb;
    tam_exec_done_fn on_done;
    void            *user_data;
};

static void close_watched_fd(tam_loop_t *loop, int *fd)
{
    if (*fd >= 0) {
        tam_loop_unwatch(loop, *fd);
        close(*fd);
        *fd = -1;
    }
}

static void close_raw_fd(int *fd)
{
    if (*fd >= 0) {
        close(*fd);
        *fd = -1;
    }
}

/* Read available bytes from fd into c until EAGAIN, EOF, cap, or OOM.
 * Returns 0 on EOF, 1 when EAGAIN (more may follow), -1 on max_output cap,
 * and -2 on OOM. */
static int capture_drain(int fd, async_capture_t *c, size_t max)
{
    for (;;) {
        char chunk[2048];
        ssize_t n = read(fd, chunk, sizeof(chunk));
        if (n == 0)
            return 0;
        if (n < 0) {
            if (errno == EINTR)
                continue;
            if (errno == EAGAIN)
                return 1;
            return 0;
        }

        size_t take = (size_t)n;
        bool capped = false;
        if (take > max - c->len) {
            take = max - c->len;
            capped = true;
        }

        size_t need = 0;
        if (tam_add_overflow(c->len, take, &need) ||
            tam_add_overflow(need, (size_t)1, &need))
            return -2;

        if (need > c->cap) {
            size_t cap = c->cap ? c->cap : 4096u;
            while (cap < need) {
                size_t next_cap;
                if (tam_mul_overflow(cap, (size_t)2, &next_cap)) {
                    cap = need;
                    break;
                }
                cap = next_cap;
            }
            char *next = realloc(c->buf, cap);
            if (next == NULL)
                return -2;
            c->buf = next;
            c->cap = cap;
        }

        if (take > 0) {
            memcpy(c->buf + c->len, chunk, take);
            c->len += take;
            c->buf[c->len] = '\0';
        }
        if (capped)
            return -1;
    }
}

static void detach_resources(tam_exec_proc_t *proc)
{
    close_watched_fd(proc->loop, &proc->in_fd);
    close_watched_fd(proc->loop, &proc->out_fd);
    close_watched_fd(proc->loop, &proc->err_fd);

    if (proc->timer_id > 0) {
        tam_loop_timer_cancel(proc->loop, proc->timer_id);
        proc->timer_id = 0;
    }
    if (proc->child_watched) {
        tam_loop_remove_child(proc->loop, proc->pid);
        proc->child_watched = false;
    }
    free(proc->input_buf);
    proc->input_buf = NULL;
    proc->input_len = 0;
    proc->input_written = 0;
}

static void deliver_result(tam_exec_proc_t *proc, bool timed_out,
                           bool truncated, int err_code)
{
    if (proc->completed)
        return;

    detach_resources(proc);

    if (!proc->child_exited && proc->pid > 0) {
        tam__exec_kill_and_reap(proc->pid, &proc->wait_status);
        proc->child_exited = true;
    }

    tam_exec_result_t res;
    memset(&res, 0, sizeof(res));
    res.stdout_buf = proc->out.buf;
    res.stdout_len = proc->out.len;
    res.stderr_buf = proc->err.buf;
    res.stderr_len = proc->err.len;
    proc->out.buf = NULL;
    proc->out.len = 0;
    proc->out.cap = 0;
    proc->err.buf = NULL;
    proc->err.len = 0;
    proc->err.cap = 0;

    res.timed_out = timed_out;
    res.truncated = truncated;
    res.error = err_code != 0 ? err_code : proc->exec_errno;

    if (timed_out || truncated || err_code != 0) {
        res.exit_code = -1;
    } else if (WIFEXITED(proc->wait_status)) {
        res.exit_code = WEXITSTATUS(proc->wait_status);
    } else if (WIFSIGNALED(proc->wait_status)) {
        res.exit_code = 128 + WTERMSIG(proc->wait_status);
    } else {
        res.exit_code = -1;
    }

    proc->completed = true;
    proc->in_callback = true;
    proc->on_done(&res, proc->user_data);
    proc->in_callback = false;
    tam_exec_result_free(&res);

    if (proc->freed_in_cb)
        free(proc);
}

static void maybe_complete(tam_exec_proc_t *proc)
{
    if (!proc->completed && proc->out_fd < 0 && proc->err_fd < 0 &&
        proc->child_exited) {
        deliver_result(proc, false, false, 0);
    }
}

static void on_out_fd(int fd, unsigned events, void *data)
{
    tam_exec_proc_t *proc = data;
    (void)events;
    if (proc->completed || fd != proc->out_fd)
        return;

    int r = capture_drain(fd, &proc->out, proc->max_output);
    if (r == 0) {
        close_watched_fd(proc->loop, &proc->out_fd);
        maybe_complete(proc);
    } else if (r == -1) {
        deliver_result(proc, false, true, 0);
    } else if (r == -2) {
        deliver_result(proc, false, false, ENOMEM);
    }
}

static void on_err_fd(int fd, unsigned events, void *data)
{
    tam_exec_proc_t *proc = data;
    (void)events;
    if (proc->completed || fd != proc->err_fd)
        return;

    int r = capture_drain(fd, &proc->err, proc->max_output);
    if (r == 0) {
        close_watched_fd(proc->loop, &proc->err_fd);
        maybe_complete(proc);
    } else if (r == -1) {
        deliver_result(proc, false, true, 0);
    } else if (r == -2) {
        deliver_result(proc, false, false, ENOMEM);
    }
}

static void on_in_fd(int fd, unsigned events, void *data)
{
    tam_exec_proc_t *proc = data;
    if (proc->completed || fd != proc->in_fd)
        return;

    if (events & TAM_FD_ERROR) {
        close_watched_fd(proc->loop, &proc->in_fd);
        free(proc->input_buf);
        proc->input_buf = NULL;
        proc->input_len = 0;
        return;
    }

    sigset_t pipe_set, old_mask;
    sigemptyset(&pipe_set);
    sigaddset(&pipe_set, SIGPIPE);
    (void)sigprocmask(SIG_BLOCK, &pipe_set, &old_mask);

    ssize_t n = write(fd, proc->input_buf + proc->input_written,
                      proc->input_len - proc->input_written);
    int write_errno = errno;

    if (!sigismember(&old_mask, SIGPIPE)) {
        struct timespec zero = { 0, 0 };
        while (sigtimedwait(&pipe_set, NULL, &zero) == SIGPIPE) {
        }
    }
    (void)sigprocmask(SIG_SETMASK, &old_mask, NULL);

    if (n > 0)
        proc->input_written += (size_t)n;
    if ((n < 0 && write_errno != EAGAIN && write_errno != EINTR) ||
        proc->input_written >= proc->input_len) {
        close_watched_fd(proc->loop, &proc->in_fd);
        free(proc->input_buf);
        proc->input_buf = NULL;
        proc->input_len = 0;
    }
}

static void on_child_exit(pid_t pid, int status, void *data)
{
    tam_exec_proc_t *proc = data;
    (void)pid;
    proc->child_watched = false;
    proc->child_exited = true;
    proc->wait_status = status;
    if (proc->in_fd >= 0) {
        close_watched_fd(proc->loop, &proc->in_fd);
        free(proc->input_buf);
        proc->input_buf = NULL;
        proc->input_len = 0;
    }
    maybe_complete(proc);
}

static bool on_timeout(void *data)
{
    tam_exec_proc_t *proc = data;
    proc->timer_id = 0;
    deliver_result(proc, true, false, 0);
    return false;
}

tam_exec_proc_t *tam_exec_start(tam_loop_t *loop, const char *const argv[],
                                const tam_exec_opts_t *opts,
                                tam_exec_done_fn on_done, void *data)
{
    if (loop == NULL || argv == NULL || argv[0] == NULL || on_done == NULL) {
        errno = EINVAL;
        return NULL;
    }
    if (opts != NULL && opts->input == NULL && opts->input_len > 0) {
        errno = EINVAL;
        return NULL;
    }

    int timeout = (opts != NULL && opts->timeout_ms > 0)
                      ? opts->timeout_ms
                      : TAM_EXEC_DEFAULT_TIMEOUT_MS;
    size_t max_out = (opts != NULL && opts->max_output > 0)
                         ? opts->max_output
                         : TAM_EXEC_DEFAULT_MAX_OUTPUT;
    const void *input = (opts != NULL) ? opts->input : NULL;
    size_t input_len = (input != NULL) ? opts->input_len : 0;

    int out_pipe[2] = { -1, -1 };
    int err_pipe[2] = { -1, -1 };
    int in_pipe[2]  = { -1, -1 };
    int report[2]   = { -1, -1 };
    int saved_errno = 0;

    tam_exec_proc_t *proc = calloc(1, sizeof(*proc));
    if (proc == NULL) {
        errno = ENOMEM;
        return NULL;
    }
    proc->loop = loop;
    proc->in_fd = -1;
    proc->out_fd = -1;
    proc->err_fd = -1;
    proc->max_output = max_out;
    proc->on_done = on_done;
    proc->user_data = data;

    proc->out.buf = calloc(1, 1);
    proc->err.buf = calloc(1, 1);
    if (proc->out.buf == NULL || proc->err.buf == NULL) {
        saved_errno = ENOMEM;
        goto fail;
    }
    proc->out.cap = 1;
    proc->err.cap = 1;

    if (input_len > 0) {
        proc->input_buf = malloc(input_len);
        if (proc->input_buf == NULL) {
            saved_errno = ENOMEM;
            goto fail;
        }
        memcpy(proc->input_buf, input, input_len);
        proc->input_len = input_len;
    }

    if (pipe2(out_pipe, O_CLOEXEC) < 0 || pipe2(err_pipe, O_CLOEXEC) < 0 ||
        pipe2(report, O_CLOEXEC) < 0 ||
        (input_len > 0 && pipe2(in_pipe, O_CLOEXEC) < 0)) {
        saved_errno = errno;
        goto fail;
    }

    pid_t pid = fork();
    if (pid == 0) {
        tam__exec_child(argv, in_pipe[0], out_pipe[1], err_pipe[1], report[1]);
    }
    saved_errno = errno;
    close_raw_fd(&in_pipe[0]);
    close_raw_fd(&out_pipe[1]);
    close_raw_fd(&err_pipe[1]);
    close_raw_fd(&report[1]);
    if (pid < 0)
        goto fail;

    proc->pid = pid;
    (void)setpgid(pid, pid);

    int exec_errno = 0;
    ssize_t got;
    do {
        got = read(report[0], &exec_errno, sizeof(exec_errno));
    } while (got < 0 && errno == EINTR);
    close_raw_fd(&report[0]);
    if (got == (ssize_t)sizeof(exec_errno))
        proc->exec_errno = exec_errno;

    (void)fcntl(out_pipe[0], F_SETFL, O_NONBLOCK);
    (void)fcntl(err_pipe[0], F_SETFL, O_NONBLOCK);
    if (in_pipe[1] >= 0)
        (void)fcntl(in_pipe[1], F_SETFL, O_NONBLOCK);

    proc->out_fd = out_pipe[0];
    out_pipe[0] = -1;
    proc->err_fd = err_pipe[0];
    err_pipe[0] = -1;
    proc->in_fd = in_pipe[1];
    in_pipe[1] = -1;

    if (tam_loop_watch(loop, proc->out_fd, TAM_FD_READ, on_out_fd, proc) < 0 ||
        tam_loop_watch(loop, proc->err_fd, TAM_FD_READ, on_err_fd, proc) < 0 ||
        (proc->in_fd >= 0 &&
         tam_loop_watch(loop, proc->in_fd, TAM_FD_WRITE, on_in_fd, proc) < 0)) {
        saved_errno = errno;
        goto fail;
    }

    if (tam_loop_add_child(loop, proc->pid, on_child_exit, proc) < 0) {
        saved_errno = errno;
        goto fail;
    }
    proc->child_watched = true;

    proc->timer_id = tam_loop_timer(loop, (uint64_t)timeout, on_timeout, proc);
    if (proc->timer_id < 0) {
        proc->timer_id = 0;
        saved_errno = errno;
        goto fail;
    }

    return proc;

fail:
    close_raw_fd(&out_pipe[0]);
    close_raw_fd(&out_pipe[1]);
    close_raw_fd(&err_pipe[0]);
    close_raw_fd(&err_pipe[1]);
    close_raw_fd(&in_pipe[0]);
    close_raw_fd(&in_pipe[1]);
    close_raw_fd(&report[0]);
    close_raw_fd(&report[1]);
    detach_resources(proc);
    if (proc->pid > 0 && !proc->child_exited) {
        int st = 0;
        tam__exec_kill_and_reap(proc->pid, &st);
    }
    free(proc->out.buf);
    free(proc->err.buf);
    free(proc);
    errno = saved_errno ? saved_errno : ENOMEM;
    return NULL;
}

void tam_exec_finish(tam_exec_proc_t *proc)
{
    if (proc == NULL)
        return;
    if (proc->in_callback) {
        proc->freed_in_cb = true;
        return;
    }
    if (!proc->completed) {
        detach_resources(proc);
        if (proc->pid > 0 && !proc->child_exited) {
            int st = 0;
            tam__exec_kill_and_reap(proc->pid, &st);
            proc->child_exited = true;
        }
        free(proc->out.buf);
        free(proc->err.buf);
    }
    free(proc);
}
