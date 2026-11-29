#include "tam.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <signal.h>
#include <poll.h>
#include <fcntl.h>
#include <time.h>
#include <sys/wait.h>
#include <sys/syscall.h>
#include <errno.h>
#include "tam_internal.h"

void tam_exec_result_free(tam_exec_result_t *res) {
    if (!res) return;
    free(res->stdout_buf);
    free(res->stderr_buf);
    res->stdout_buf = NULL;
    res->stderr_buf = NULL;
    res->stdout_len = 0;
    res->stderr_len = 0;
}

static void close_fd(int *fd) {
    if (*fd >= 0) {
        close(*fd);
        *fd = -1;
    }
}

tam_exec_result_t tam_exec(const char *const argv[], int timeout_ms) {
    tam_exec_opts_t opts = { .timeout_ms = timeout_ms };
    return tam_exec_opts(argv, &opts);
}

tam_exec_result_t tam_exec_opts(const char *const argv[], const tam_exec_opts_t *opts) {
    tam_exec_result_t res;
    memset(&res, 0, sizeof(res));
    res.exit_code = -1;
    if (!argv || !argv[0]) return res;

    int timeout = opts && opts->timeout_ms > 0 ? opts->timeout_ms : TAM__EXEC_DEFAULT_TIMEOUT_MS;
    size_t max = opts && opts->max_output > 0 ? opts->max_output : TAM__EXEC_DEFAULT_MAX_OUTPUT;
    const char *input = opts ? (const char *)opts->input : NULL;
    size_t input_len = input ? opts->input_len : 0;

    int out_pipe[2] = {-1, -1}, err_pipe[2] = {-1, -1}, in_pipe[2] = {-1, -1};
    int report[2] = {-1, -1};
    if (pipe2(out_pipe, O_CLOEXEC) < 0 || pipe2(err_pipe, O_CLOEXEC) < 0 ||
        pipe2(report, O_CLOEXEC) < 0 ||
        (input && pipe2(in_pipe, O_CLOEXEC) < 0)) {
        res.error = errno;
        close_fd(&out_pipe[0]); close_fd(&out_pipe[1]);
        close_fd(&err_pipe[0]); close_fd(&err_pipe[1]);
        close_fd(&report[0]); close_fd(&report[1]);
        return res;
    }

    pid_t pid = fork();
    if (pid == 0) {
        tam__exec_child(argv, in_pipe[0], out_pipe[1], err_pipe[1], report[1]);
    }
    int fork_errno = errno;
    close_fd(&in_pipe[0]);
    close_fd(&out_pipe[1]);
    close_fd(&err_pipe[1]);
    close_fd(&report[1]);
    if (pid < 0) {
        res.error = fork_errno;
        close_fd(&in_pipe[1]);
        close_fd(&out_pipe[0]);
        close_fd(&err_pipe[0]);
        close_fd(&report[0]);
        return res;
    }
    setpgid(pid, pid);

    /* The report pipe closes on a successful exec, or carries the errno of a
     * failed one; either comes at once. */
    int exec_errno = 0;
    ssize_t got;
    do {
        got = read(report[0], &exec_errno, sizeof(exec_errno));
    } while (got < 0 && errno == EINTR);
    close_fd(&report[0]);
    if (got == (ssize_t)sizeof(exec_errno)) res.error = exec_errno;

    fcntl(out_pipe[0], F_SETFL, O_NONBLOCK);
    fcntl(err_pipe[0], F_SETFL, O_NONBLOCK);
    if (in_pipe[1] >= 0) {
        fcntl(in_pipe[1], F_SETFL, O_NONBLOCK);
        if (input_len == 0) close_fd(&in_pipe[1]);
    }

    tam__capture_t out = {0}, err = {0};
    size_t written = 0;
    int64_t deadline = tam_monotonic_ms() + timeout;
    int status = 0;
    bool reaped = false;
    bool oom = false;
    bool lost = false;

    while (out_pipe[0] >= 0 || err_pipe[0] >= 0) {
        int64_t remaining = deadline - tam_monotonic_ms();
        if (remaining <= 0) {
            res.timed_out = true;
            break;
        }
        struct pollfd fds[3];
        int nfds = 0, out_i = -1, err_i = -1, in_i = -1;
        if (out_pipe[0] >= 0) { out_i = nfds; fds[nfds++] = (struct pollfd){ out_pipe[0], POLLIN, 0 }; }
        if (err_pipe[0] >= 0) { err_i = nfds; fds[nfds++] = (struct pollfd){ err_pipe[0], POLLIN, 0 }; }
        if (in_pipe[1] >= 0) { in_i = nfds; fds[nfds++] = (struct pollfd){ in_pipe[1], POLLOUT, 0 }; }
        int p = poll(fds, (nfds_t)nfds, (int)remaining);
        if (p < 0) {
            if (errno == EINTR) continue;
            break;
        }
        if (in_i >= 0 && fds[in_i].revents) {
            /* A child that exits before reading all its input must not
             * kill the caller with SIGPIPE. */
            ssize_t n = tam__write_nosigpipe(in_pipe[1], input + written,
                                             input_len - written);
            if (n > 0) written += (size_t)n;
            if ((n < 0 && errno != EAGAIN && errno != EINTR) || written == input_len)
                close_fd(&in_pipe[1]);
        }
        int capped = 0;
        if (out_i >= 0 && fds[out_i].revents) {
            int r = tam__capture_drain(out_pipe[0], &out, max);
            if (r == 0) close_fd(&out_pipe[0]);
            if (r < 0) capped = r;
        }
        if (err_i >= 0 && fds[err_i].revents) {
            int r = tam__capture_drain(err_pipe[0], &err, max);
            if (r == 0) close_fd(&err_pipe[0]);
            if (r < 0 && capped != -2) capped = r;
        }
        if (capped == -2) {
            res.error = ENOMEM;
            oom = true;
            break;
        }
        if (capped) {
            res.truncated = true;
            break;
        }
    }
    close_fd(&in_pipe[1]);
    close_fd(&out_pipe[0]);
    close_fd(&err_pipe[0]);

    /* The output is closed; the child still has until the deadline to exit.
     * Sleep on its pidfd until it exits or the deadline passes; only a
     * kernel without pidfds falls back to checking every 5 ms. */
    int pidfd = (res.timed_out || res.truncated || oom) ? -1 : tam__open_pidfd(pid);
    while (!res.timed_out && !res.truncated && !oom) {
        pid_t w = waitpid(pid, &status, WNOHANG);
        if (w == pid) {
            reaped = true;
            break;
        }
        if (w < 0 && errno == ECHILD) {
            /* Reaped elsewhere (SIGCHLD ignored, or another waitpid): the
             * status is lost, and the pid may already be reused, so it must
             * not be signalled. */
            reaped = true;
            lost = true;
            break;
        }
        if (w < 0 && errno != EINTR) break;
        int64_t remaining = deadline - tam_monotonic_ms();
        if (remaining <= 0) {
            res.timed_out = true;
            break;
        }
        if (pidfd >= 0) {
            struct pollfd pf = { pidfd, POLLIN, 0 };
            if (poll(&pf, 1, (int)remaining) < 0 && errno != EINTR)
                close_fd(&pidfd);
        } else {
            struct timespec pause = { 0, 5 * 1000000L };
            nanosleep(&pause, NULL);
        }
    }
    close_fd(&pidfd);
    if (!reaped) tam__exec_kill_and_reap(pid, &status);

    res.stdout_buf = out.buf ? out.buf : calloc(1, 1);
    res.stdout_len = out.len;
    res.stderr_buf = err.buf ? err.buf : calloc(1, 1);
    res.stderr_len = err.len;
    if (lost && res.error == 0) res.error = ECHILD;
    res.exit_code = (res.timed_out || res.truncated || oom || lost)
                        ? -1 : tam__exit_code(status);
    return res;
}
