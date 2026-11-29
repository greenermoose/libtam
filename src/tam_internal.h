#ifndef TAM_INTERNAL_H
#define TAM_INTERNAL_H

/* Helpers shared by libtam's own sources. Not installed. */

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <string.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

/* Milliseconds on the monotonic clock. */
static inline long long tam__now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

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

/* In a forked child for tam_exec / tam_exec_start: clean signal state, own
 * process group, stdio redirection, execvp, and errno report on failure. */
#if defined(__GNUC__) || defined(__clang__)
__attribute__((noreturn))
#endif
static inline void tam__exec_child(const char *const argv[], int in_fd,
                                   int out_fd, int err_fd, int report) {
    tam__child_default_signals();

    (void)setpgid(0, 0);
    if (in_fd < 0) in_fd = open("/dev/null", O_RDONLY | O_CLOEXEC);
    if (in_fd >= 0) (void)dup2(in_fd, STDIN_FILENO);
    (void)dup2(out_fd, STDOUT_FILENO);
    (void)dup2(err_fd, STDERR_FILENO);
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

#endif
