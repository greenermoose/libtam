#ifndef TAM_INTERNAL_H
#define TAM_INTERNAL_H

/* Helpers shared by libtam's own sources. Not installed. */

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "tam_chk.h"

/* The value of one hexadecimal digit, or -1. */
static inline int tam__hex_val(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

/* In a forked child: give the program to be exec'd no blocked signals and
 * the default action for the signals a parent commonly ignores or catches
 * (ignored signals otherwise stay ignored across exec). */
static inline void tam__child_default_signals(void) {
    static const int sigs[] = {SIGPIPE, SIGINT, SIGQUIT, SIGTERM, SIGHUP,
                               SIGCHLD, SIGTSTP, SIGTTIN, SIGTTOU, SIGALRM,
                               SIGUSR1, SIGUSR2, SIGWINCH};
    struct sigaction dfl;
    memset(&dfl, 0, sizeof(dfl));
    dfl.sa_handler = SIG_DFL;
    sigemptyset(&dfl.sa_mask);
    for (size_t i = 0; i < sizeof(sigs) / sizeof(sigs[0]); i++)
        (void)sigaction(sigs[i], &dfl, NULL);
    sigset_t none;
    sigemptyset(&none);
    (void)sigprocmask(SIG_SETMASK, &none, NULL);
}

/* In a forked child: close every descriptor from `first` up except `keep`
 * and `keep2` (-1 for none), so the program holds none of the parent's
 * files. */
static inline void tam__child_close_from(int first, int keep, int keep2) {
    int a = keep < first ? -1 : keep, b = keep2 < first ? -1 : keep2;
    if (a > b) { int t = a; a = b; b = t; }
    if (a == b) a = -1;
#ifdef SYS_close_range
    int ok = 1, from = first;
    int stops[2] = { a, b };
    for (int i = 0; i < 2 && ok; i++) {
        if (stops[i] < 0) continue;
        if (stops[i] > from && syscall(SYS_close_range, from, stops[i] - 1, 0) != 0) ok = 0;
        from = stops[i] + 1;
    }
    if (ok && syscall(SYS_close_range, from, ~0U, 0) != 0) ok = 0;
    if (ok) return;
#endif
    long max = sysconf(_SC_OPEN_MAX);
    if (max < 0 || max > 65536) max = 65536;
    for (int fd = first; fd < max; fd++)
        if (fd != a && fd != b) (void)close(fd);
}

/* In a forked child: send errno through the close-on-exec report pipe and
 * exit 127, as a failed exec does. */
#if defined(__GNUC__) || defined(__clang__)
__attribute__((noreturn))
#endif
static inline void tam__child_fail(int report, int err) {
    ssize_t n;
    do {
        n = write(report, &err, sizeof(err));
    } while (n < 0 && errno == EINTR);
    _exit(127);
}

/* Open a pidfd that becomes readable when `pid` exits (Linux 5.3+), using
 * syscall(SYS_pidfd_open) because musl has no libc wrapper. Returns the
 * close-on-exec descriptor, or -1 with errno (ENOSYS on older kernels). */
static inline int tam__open_pidfd(pid_t pid) {
#ifdef SYS_pidfd_open
    return (int)syscall(SYS_pidfd_open, pid, 0u);
#else
    (void)pid;
    errno = ENOSYS;
    return -1;
#endif
}

/* In a forked child: make `in`, `out` and `err` descriptors 0, 1 and 2
 * (-1 leaves that one as it is). Every source, and the report pipe, is
 * first moved above 2, so no dup2() overwrites another source and none
 * lands on itself, which would keep its close-on-exec flag. A caller that
 * had closed its standard descriptors gets them from pipe2() and open().
 * Updates *report and exits through it on failure. */
static inline void tam__child_stdio(int in, int out, int err, int *report) {
    int src[3] = { in, out, err };
    if (*report <= STDERR_FILENO) {
        int moved = fcntl(*report, F_DUPFD_CLOEXEC, STDERR_FILENO + 1);
        if (moved < 0) _exit(127);
        *report = moved;
    }
    for (int i = 0; i < 3; i++) {
        if (src[i] >= 0 && src[i] <= STDERR_FILENO) {
            src[i] = fcntl(src[i], F_DUPFD_CLOEXEC, STDERR_FILENO + 1);
            if (src[i] < 0) tam__child_fail(*report, errno);
        }
    }
    for (int i = 0; i < 3; i++) {
        if (src[i] >= 0 && dup2(src[i], i) < 0) tam__child_fail(*report, errno);
    }
}

/* In a forked child for tam_exec / tam_exec_start: clean signal state, own
 * process group, stdio redirection (stdin from /dev/null when in_fd < 0),
 * execvp, and errno report on failure. */
#if defined(__GNUC__) || defined(__clang__)
__attribute__((noreturn))
#endif
static inline void tam__exec_child(const char *const argv[], int in_fd,
                                   int out_fd, int err_fd, int report) {
    tam__child_default_signals();

    (void)setpgid(0, 0);
    if (in_fd < 0) in_fd = open("/dev/null", O_RDONLY | O_CLOEXEC);
    if (in_fd < 0) tam__child_fail(report, errno);
    tam__child_stdio(in_fd, out_fd, err_fd, &report);
    execvp(argv[0], (char *const *)argv);
    tam__child_fail(report, errno);
}

/* Kill the child's process group, so helpers it started go too, and reap it. */
static inline void tam__exec_kill_and_reap(pid_t pid, int *status) {
    (void)kill(-pid, SIGKILL);
    (void)kill(pid, SIGKILL);
    while (waitpid(pid, status, 0) < 0 && errno == EINTR) {
    }
}

/* Parent ends of the pipes after a successful launch. The caller owns them. */
typedef struct {
    pid_t pid;
    int in_fd;
    int out_fd;
    int err_fd;
    int exec_errno;
} tam__exec_launch_t;

int tam__exec_launch(const char *const argv[], bool pipe_stdin,
                     tam__exec_launch_t *launch);

/* Default deadline and output cap shared by tam_exec and tam_exec_start. */
#define TAM__EXEC_DEFAULT_TIMEOUT_MS 30000
#define TAM__EXEC_DEFAULT_MAX_OUTPUT ((size_t)16 * 1024 * 1024)

/* A wait status as an exit code: the program's own code, 128 + the signal
 * that ended it, or -1 when neither applies. */
static inline int tam__exit_code(int status) {
    if (WIFEXITED(status)) return WEXITSTATUS(status);
    if (WIFSIGNALED(status)) return 128 + WTERMSIG(status);
    return -1;
}

/* Captured output of one pipe, always NUL-terminated once allocated. With
 * `wipe`, no copy of the output is left in freed memory. */
typedef struct {
    char  *buf;
    size_t len;
    size_t cap;
    bool   wipe;
} tam__capture_t;

/* Free `len` bytes that may be secret, clearing them first when `wipe`. */
static inline void tam__free_wiped(void *buf, size_t len, bool wipe) {
    if (wipe) tam_memzero(buf, len);
    free(buf);
}

/* realloc() can leave the old bytes behind, so a secret is moved by hand. */
static inline char *tam__capture_grow(const tam__capture_t *c, size_t cap) {
    if (!c->wipe) return realloc(c->buf, cap);
    char *next = malloc(cap);
    if (!next) return NULL;
    if (c->len > 0) memcpy(next, c->buf, c->len);
    tam__free_wiped(c->buf, c->len, true);
    return next;
}

/* Read the non-blocking `fd` into `c` until EAGAIN, end of file, `max`
 * bytes or out of memory. Returns 1 when more may follow, 0 at end of file
 * (or a read error), -1 when the cap is reached (what fits is kept) and -2
 * when memory runs out. */
static inline int tam__capture_drain(int fd, tam__capture_t *c, size_t max) {
    for (;;) {
        char chunk[2048];
        ssize_t n = read(fd, chunk, sizeof(chunk));
        if (n == 0) return 0;
        if (n < 0) {
            if (errno == EINTR) continue;
            return (errno == EAGAIN || errno == EWOULDBLOCK) ? 1 : 0;
        }
        size_t take = (size_t)n;
        bool capped = take > max - c->len;
        if (capped) take = max - c->len;

        size_t need;
        bool full = tam_add_overflow(c->len, take, &need) ||
                    tam_add_overflow(need, (size_t)1, &need);
        if (!full && need > c->cap) {
            /* Start at 4 KiB even when a placeholder buffer exists, so the
             * number of reallocations does not depend on how the child's
             * writes happen to be split across reads. */
            size_t cap = c->cap < 4096u ? 4096u : c->cap;
            while (cap < need) {
                if (tam_mul_overflow(cap, (size_t)2, &cap)) {
                    cap = need;
                    break;
                }
            }
            char *next = tam__capture_grow(c, cap);
            if (next) {
                c->buf = next;
                c->cap = cap;
            } else {
                full = true;
            }
        }
        if (!full) {
            memcpy(c->buf + c->len, chunk, take);
            c->len += take;
            c->buf[c->len] = '\0';
        }
        if (c->wipe) tam_memzero(chunk, (size_t)n);
        if (full) return -2;
        if (capped) return -1;
    }
}

/* write() with SIGPIPE blocked, so a reader that has gone away yields
 * EPIPE rather than killing the caller. A SIGPIPE the write raises is
 * discarded unless SIGPIPE was already blocked by the caller. Keeps the
 * errno of the write. */
static inline ssize_t tam__write_nosigpipe(int fd, const void *buf, size_t len) {
    sigset_t pipe_set, old_mask;
    sigemptyset(&pipe_set);
    sigaddset(&pipe_set, SIGPIPE);
    (void)pthread_sigmask(SIG_BLOCK, &pipe_set, &old_mask);
    ssize_t n = write(fd, buf, len);
    int saved = errno;
    if (!sigismember(&old_mask, SIGPIPE)) {
        struct timespec zero = { 0, 0 };
        while (sigtimedwait(&pipe_set, NULL, &zero) == SIGPIPE) {
        }
    }
    (void)pthread_sigmask(SIG_SETMASK, &old_mask, NULL);
    errno = saved;
    return n;
}

/* A temporary file, already unlinked and close-on-exec from its first
 * moment: tmpfile() leaves FD_CLOEXEC to the caller, so a fork in another
 * thread could inherit it. In /tmp, where tmpfile() puts its files. */
static inline FILE *tam__tmpfile(void) {
    int fd = -1;
#ifdef O_TMPFILE
    fd = open("/tmp", O_TMPFILE | O_RDWR | O_CLOEXEC, 0600);
#endif
    if (fd < 0) {
        char path[] = "/tmp/libtam-XXXXXX";
        fd = mkostemp(path, O_CLOEXEC);
        if (fd < 0) return NULL;
        (void)unlink(path);
    }
    FILE *fp = fdopen(fd, "w+");
    if (!fp) {
        int err = errno;
        close(fd);
        errno = err;
    }
    return fp;
}

#endif
