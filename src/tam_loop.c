#include "tam_loop.h"
#include "tam_chk.h"
#include "tam_internal.h"

#include <errno.h>
#include <limits.h>
#include <poll.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/signalfd.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define TAM_LOOP_INIT_CAP   8u
#define TAM_LOOP_JOB_ROUNDS 8

typedef struct {
    int            fd;
    unsigned       want;
    tam_loop_fd_fn fn;
    void          *data;
    uint64_t       gen;
    bool           dead;
} tam_fd_watch_t;

typedef struct {
    int               id;
    uint64_t          due_ms;
    uint64_t          interval_ms;
    uint64_t          seq;
    tam_loop_timer_fn fn;
    void             *data;
    bool              dead;
} tam_timer_t;

typedef struct {
    int      id;
    uint64_t due_ms;
    uint64_t seq;
} tam_timer_due_t;

typedef struct {
    tam_loop_job_fn fn;
    void           *data;
    bool            dead;
} tam_job_t;

typedef struct {
    int                signo;
    tam_loop_signal_fn fn;
    void              *data;
    bool               dead;
} tam_sig_watch_t;

typedef struct {
    pid_t             pid;
    int               pidfd;
    tam_loop_child_fn fn;
    void             *data;
    bool              dead;
} tam_child_watch_t;

struct tam_loop {
    tam_fd_watch_t *fds;
    struct pollfd  *pfds;
    uint64_t       *pfd_gens;
    size_t          nfds;
    size_t          fds_cap;
    size_t          poll_n;
    uint64_t        next_gen;

    tam_timer_t     *timers;
    tam_timer_due_t *timer_order;
    size_t           ntimers;
    size_t           timers_cap;
    size_t           timer_order_n;
    int              next_timer_id;
    uint64_t         next_seq;

    tam_job_t *jobs;
    tam_job_t *jobs_run;
    size_t     njobs;
    size_t     njobs_run;
    size_t     jobs_cap;

    tam_sig_watch_t *sigs;
    size_t           nsigs;
    size_t           sigs_cap;
    int              sig_fd;

    tam_child_watch_t *children;
    size_t             nchildren;
    size_t             children_cap;

    uint64_t now_ms;
    bool     dispatching;
    bool     quit;
    int      exit_code;
};

static uint64_t monotonic_ms(void)
{
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0 || ts.tv_sec < 0)
        return 0;
    return (uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u;
}

static uint64_t sat_add_u64(uint64_t a, uint64_t b)
{
    uint64_t out;
    if (tam_add_overflow(a, b, &out))
        return UINT64_MAX;
    return out;
}

static int next_cap(size_t cur, size_t *out)
{
    if (cur == 0) {
        *out = TAM_LOOP_INIT_CAP;
        return 0;
    }
    size_t doubled;
    if (tam_mul_overflow(cur, (size_t)2, &doubled)) {
        errno = ENOMEM;
        return -1;
    }
    *out = doubled;
    return 0;
}

static int grow_fds(tam_loop_t *loop)
{
    size_t cap;
    if (next_cap(loop->fds_cap, &cap) < 0)
        return -1;

    tam_fd_watch_t *new_fds = NULL;
    struct pollfd  *new_pfds = NULL;
    uint64_t       *new_gens = NULL;

    new_fds = tam_reallocarray(NULL, cap, sizeof(*new_fds));
    if (new_fds == NULL)
        goto fail;
    new_pfds = tam_reallocarray(NULL, cap, sizeof(*new_pfds));
    if (new_pfds == NULL)
        goto fail;
    new_gens = tam_reallocarray(NULL, cap, sizeof(*new_gens));
    if (new_gens == NULL)
        goto fail;

    if (loop->nfds > 0)
        memcpy(new_fds, loop->fds, loop->nfds * sizeof(*new_fds));
    if (loop->poll_n > 0) {
        memcpy(new_pfds, loop->pfds, loop->poll_n * sizeof(*new_pfds));
        memcpy(new_gens, loop->pfd_gens, loop->poll_n * sizeof(*new_gens));
    }

    free(loop->fds);
    free(loop->pfds);
    free(loop->pfd_gens);
    loop->fds = new_fds;
    loop->pfds = new_pfds;
    loop->pfd_gens = new_gens;
    loop->fds_cap = cap;
    return 0;

fail:
    free(new_gens);
    free(new_pfds);
    free(new_fds);
    errno = ENOMEM;
    return -1;
}

static int grow_timers(tam_loop_t *loop)
{
    size_t cap;
    if (next_cap(loop->timers_cap, &cap) < 0)
        return -1;

    tam_timer_t     *new_timers = NULL;
    tam_timer_due_t *new_order = NULL;

    new_timers = tam_reallocarray(NULL, cap, sizeof(*new_timers));
    if (new_timers == NULL)
        goto fail;
    new_order = tam_reallocarray(NULL, cap, sizeof(*new_order));
    if (new_order == NULL)
        goto fail;

    if (loop->ntimers > 0)
        memcpy(new_timers, loop->timers, loop->ntimers * sizeof(*new_timers));
    if (loop->timer_order_n > 0) {
        memcpy(new_order, loop->timer_order,
               loop->timer_order_n * sizeof(*new_order));
    }

    free(loop->timers);
    free(loop->timer_order);
    loop->timers = new_timers;
    loop->timer_order = new_order;
    loop->timers_cap = cap;
    return 0;

fail:
    free(new_order);
    free(new_timers);
    errno = ENOMEM;
    return -1;
}

static int grow_jobs(tam_loop_t *loop)
{
    size_t cap;
    if (next_cap(loop->jobs_cap, &cap) < 0)
        return -1;

    tam_job_t *new_jobs = NULL;
    tam_job_t *new_run = NULL;

    new_jobs = tam_reallocarray(NULL, cap, sizeof(*new_jobs));
    if (new_jobs == NULL)
        goto fail;
    new_run = tam_reallocarray(NULL, cap, sizeof(*new_run));
    if (new_run == NULL)
        goto fail;

    if (loop->njobs > 0)
        memcpy(new_jobs, loop->jobs, loop->njobs * sizeof(*new_jobs));
    if (loop->njobs_run > 0)
        memcpy(new_run, loop->jobs_run, loop->njobs_run * sizeof(*new_run));

    free(loop->jobs);
    free(loop->jobs_run);
    loop->jobs = new_jobs;
    loop->jobs_run = new_run;
    loop->jobs_cap = cap;
    return 0;

fail:
    free(new_run);
    free(new_jobs);
    errno = ENOMEM;
    return -1;
}

static int grow_sigs(tam_loop_t *loop)
{
    size_t cap;
    if (next_cap(loop->sigs_cap, &cap) < 0)
        return -1;

    tam_sig_watch_t *new_sigs = tam_reallocarray(NULL, cap, sizeof(*new_sigs));
    if (new_sigs == NULL) {
        errno = ENOMEM;
        return -1;
    }
    if (loop->nsigs > 0)
        memcpy(new_sigs, loop->sigs, loop->nsigs * sizeof(*new_sigs));
    free(loop->sigs);
    loop->sigs = new_sigs;
    loop->sigs_cap = cap;
    return 0;
}

static int grow_children(tam_loop_t *loop)
{
    size_t cap;
    if (next_cap(loop->children_cap, &cap) < 0)
        return -1;

    tam_child_watch_t *new_ch = tam_reallocarray(NULL, cap, sizeof(*new_ch));
    if (new_ch == NULL) {
        errno = ENOMEM;
        return -1;
    }
    if (loop->nchildren > 0)
        memcpy(new_ch, loop->children, loop->nchildren * sizeof(*new_ch));
    free(loop->children);
    loop->children = new_ch;
    loop->children_cap = cap;
    return 0;
}

tam_loop_t *tam_loop_new(void)
{
    tam_loop_t *loop = calloc(1, sizeof(*loop));
    if (loop == NULL) {
        errno = ENOMEM;
        return NULL;
    }
    loop->sig_fd = -1;
    loop->next_timer_id = 1;
    loop->now_ms = monotonic_ms();
    return loop;
}

void tam_loop_free(tam_loop_t *loop)
{
    if (loop == NULL)
        return;
    if (loop->sig_fd >= 0) {
        close(loop->sig_fd);
        loop->sig_fd = -1;
    }
    for (size_t i = 0; i < loop->nchildren; i++) {
        if (loop->children[i].pidfd >= 0) {
            close(loop->children[i].pidfd);
            loop->children[i].pidfd = -1;
        }
    }
    free(loop->sigs);
    free(loop->children);
    free(loop->fds);
    free(loop->pfds);
    free(loop->pfd_gens);
    free(loop->timers);
    free(loop->timer_order);
    free(loop->jobs);
    free(loop->jobs_run);
    free(loop);
}

int tam_loop_watch(tam_loop_t *loop, int fd, unsigned events,
                   tam_loop_fd_fn fn, void *data)
{
    if (loop == NULL || fd < 0 || fn == NULL) {
        errno = EINVAL;
        return -1;
    }
    unsigned want = events & (TAM_FD_READ | TAM_FD_WRITE);

    size_t dead_slot = SIZE_MAX;
    for (size_t i = 0; i < loop->nfds; i++) {
        if (!loop->fds[i].dead && loop->fds[i].fd == fd) {
            loop->fds[i].want = want;
            loop->fds[i].fn = fn;
            loop->fds[i].data = data;
            return 0;
        }
        if (loop->fds[i].dead && dead_slot == SIZE_MAX)
            dead_slot = i;
    }

    size_t idx;
    if (dead_slot != SIZE_MAX) {
        idx = dead_slot;
    } else {
        if (loop->nfds == loop->fds_cap && grow_fds(loop) < 0)
            return -1;
        idx = loop->nfds++;
    }

    loop->fds[idx].fd = fd;
    loop->fds[idx].want = want;
    loop->fds[idx].fn = fn;
    loop->fds[idx].data = data;
    loop->fds[idx].gen = ++loop->next_gen;
    loop->fds[idx].dead = false;
    return 0;
}

void tam_loop_unwatch(tam_loop_t *loop, int fd)
{
    if (loop == NULL || fd < 0)
        return;
    for (size_t i = 0; i < loop->nfds; i++) {
        if (!loop->fds[i].dead && loop->fds[i].fd == fd) {
            loop->fds[i].dead = true;
            return;
        }
    }
}

static bool timer_id_in_use(const tam_loop_t *loop, int id)
{
    for (size_t i = 0; i < loop->ntimers; i++) {
        if (!loop->timers[i].dead && loop->timers[i].id == id)
            return true;
    }
    return false;
}

static int alloc_timer_id(tam_loop_t *loop)
{
    int start = loop->next_timer_id;
    if (start <= 0)
        start = 1;
    int id = start;
    do {
        if (!timer_id_in_use(loop, id)) {
            loop->next_timer_id = (id == INT_MAX) ? 1 : id + 1;
            return id;
        }
        id = (id == INT_MAX) ? 1 : id + 1;
    } while (id != start);

    errno = EOVERFLOW;
    return -1;
}

int tam_loop_timer(tam_loop_t *loop, uint64_t ms, tam_loop_timer_fn fn,
                   void *data)
{
    if (loop == NULL || fn == NULL) {
        errno = EINVAL;
        return -1;
    }

    size_t dead_slot = SIZE_MAX;
    for (size_t i = 0; i < loop->ntimers; i++) {
        if (loop->timers[i].dead) {
            dead_slot = i;
            break;
        }
    }

    int id = alloc_timer_id(loop);
    if (id < 0)
        return -1;

    size_t idx;
    if (dead_slot != SIZE_MAX) {
        idx = dead_slot;
    } else {
        if (loop->ntimers == loop->timers_cap && grow_timers(loop) < 0)
            return -1;
        idx = loop->ntimers++;
    }

    uint64_t base = loop->dispatching ? loop->now_ms : monotonic_ms();
    loop->timers[idx].id = id;
    loop->timers[idx].due_ms = sat_add_u64(base, ms);
    loop->timers[idx].interval_ms = ms;
    loop->timers[idx].seq = ++loop->next_seq;
    loop->timers[idx].fn = fn;
    loop->timers[idx].data = data;
    loop->timers[idx].dead = false;
    return id;
}

void tam_loop_timer_cancel(tam_loop_t *loop, int id)
{
    if (loop == NULL || id <= 0)
        return;
    for (size_t i = 0; i < loop->ntimers; i++) {
        if (!loop->timers[i].dead && loop->timers[i].id == id) {
            loop->timers[i].dead = true;
            return;
        }
    }
}

int tam_loop_defer(tam_loop_t *loop, tam_loop_job_fn fn, void *data)
{
    if (loop == NULL || fn == NULL) {
        errno = EINVAL;
        return -1;
    }
    for (size_t i = 0; i < loop->njobs; i++) {
        if (!loop->jobs[i].dead && loop->jobs[i].fn == fn &&
            loop->jobs[i].data == data)
            return 0;
    }
    if (loop->njobs == loop->jobs_cap && grow_jobs(loop) < 0)
        return -1;
    loop->jobs[loop->njobs].fn = fn;
    loop->jobs[loop->njobs].data = data;
    loop->jobs[loop->njobs].dead = false;
    loop->njobs++;
    return 0;
}

void tam_loop_defer_cancel(tam_loop_t *loop, tam_loop_job_fn fn, void *data)
{
    if (loop == NULL || fn == NULL)
        return;
    for (size_t i = 0; i < loop->njobs; i++) {
        if (!loop->jobs[i].dead && loop->jobs[i].fn == fn &&
            loop->jobs[i].data == data)
            loop->jobs[i].dead = true;
    }
    for (size_t i = 0; i < loop->njobs_run; i++) {
        if (!loop->jobs_run[i].dead && loop->jobs_run[i].fn == fn &&
            loop->jobs_run[i].data == data)
            loop->jobs_run[i].dead = true;
    }
}

static bool is_forbidden_signal(int signo)
{
    switch (signo) {
    case SIGKILL:
    case SIGSTOP:
    case SIGSEGV:
    case SIGBUS:
    case SIGFPE:
    case SIGILL:
    case SIGABRT:
    case SIGSYS:
    case SIGTRAP:
        return true;
    default:
        return false;
    }
}

static size_t build_sigmask(const tam_loop_t *loop, sigset_t *mask,
                            int extra_signo)
{
    sigemptyset(mask);
    size_t count = 0;
    for (size_t i = 0; i < loop->nsigs; i++) {
        if (!loop->sigs[i].dead) {
            sigaddset(mask, loop->sigs[i].signo);
            count++;
        }
    }
    if (extra_signo > 0) {
        sigaddset(mask, extra_signo);
        count++;
    }
    return count;
}

static void on_signal_fd(int fd, unsigned events, void *data)
{
    tam_loop_t *loop = data;
    (void)events;

    for (;;) {
        if (loop->sig_fd != fd)
            break;
        struct signalfd_siginfo info[8];
        ssize_t n = read(fd, info, sizeof(info));
        if (n < 0) {
            if (errno == EINTR)
                continue;
            break;
        }
        if (n == 0)
            break;
        size_t count = (size_t)n / sizeof(info[0]);
        for (size_t i = 0; i < count; i++) {
            int sig = (int)info[i].ssi_signo;
            for (size_t j = 0; j < loop->nsigs; j++) {
                if (!loop->sigs[j].dead && loop->sigs[j].signo == sig) {
                    tam_loop_signal_fn fn = loop->sigs[j].fn;
                    void *ud = loop->sigs[j].data;
                    fn(sig, ud);
                    break;
                }
            }
        }
    }
}

int tam_loop_add_signal(tam_loop_t *loop, int signo,
                        tam_loop_signal_fn fn, void *data)
{
    if (loop == NULL || fn == NULL || signo <= 0 || signo >= NSIG ||
        is_forbidden_signal(signo)) {
        errno = EINVAL;
        return -1;
    }

    if (signo == SIGWINCH) {
        struct sigaction sa;
        if (sigaction(SIGWINCH, NULL, &sa) == 0 &&
            ((sa.sa_flags & SA_SIGINFO) ||
             (sa.sa_handler != SIG_DFL && sa.sa_handler != SIG_IGN))) {
            errno = EBUSY;
            return -1;
        }
    }

    sigset_t cur;
    if (sigprocmask(SIG_SETMASK, NULL, &cur) < 0 ||
        sigismember(&cur, signo) != 1) {
        errno = EINVAL;
        return -1;
    }

    size_t dead_slot = SIZE_MAX;
    for (size_t i = 0; i < loop->nsigs; i++) {
        if (!loop->sigs[i].dead && loop->sigs[i].signo == signo) {
            loop->sigs[i].fn = fn;
            loop->sigs[i].data = data;
            return 0;
        }
        if (loop->sigs[i].dead && dead_slot == SIZE_MAX)
            dead_slot = i;
    }

    if (dead_slot == SIZE_MAX && loop->nsigs == loop->sigs_cap) {
        if (grow_sigs(loop) < 0)
            return -1;
    }

    sigset_t mask;
    build_sigmask(loop, &mask, signo);

    if (loop->sig_fd < 0) {
        int sfd = signalfd(-1, &mask, SFD_NONBLOCK | SFD_CLOEXEC);
        if (sfd < 0)
            return -1;
        if (tam_loop_watch(loop, sfd, TAM_FD_READ, on_signal_fd, loop) < 0) {
            int err = errno;
            close(sfd);
            errno = err;
            return -1;
        }
        loop->sig_fd = sfd;
    } else {
        if (tam_loop_watch(loop, loop->sig_fd, TAM_FD_READ,
                           on_signal_fd, loop) < 0)
            return -1;
        if (signalfd(loop->sig_fd, &mask, SFD_NONBLOCK | SFD_CLOEXEC) < 0)
            return -1;
    }

    size_t idx = (dead_slot != SIZE_MAX) ? dead_slot : loop->nsigs++;
    loop->sigs[idx].signo = signo;
    loop->sigs[idx].fn = fn;
    loop->sigs[idx].data = data;
    loop->sigs[idx].dead = false;
    return 0;
}

void tam_loop_remove_signal(tam_loop_t *loop, int signo)
{
    if (loop == NULL || signo <= 0)
        return;

    bool found = false;
    for (size_t i = 0; i < loop->nsigs; i++) {
        if (!loop->sigs[i].dead && loop->sigs[i].signo == signo) {
            loop->sigs[i].dead = true;
            found = true;
            break;
        }
    }
    if (!found || loop->sig_fd < 0)
        return;

    sigset_t mask;
    size_t live = build_sigmask(loop, &mask, 0);
    (void)signalfd(loop->sig_fd, &mask, SFD_NONBLOCK | SFD_CLOEXEC);
    if (live == 0) {
        tam_loop_unwatch(loop, loop->sig_fd);
        if (!loop->dispatching) {
            close(loop->sig_fd);
            loop->sig_fd = -1;
        }
    }
}

static void on_child_fd(int fd, unsigned events, void *data)
{
    tam_loop_t *loop = data;
    (void)events;

    size_t slot = SIZE_MAX;
    for (size_t i = 0; i < loop->nchildren; i++) {
        if (!loop->children[i].dead && loop->children[i].pidfd == fd) {
            slot = i;
            break;
        }
    }
    if (slot == SIZE_MAX)
        return;

    pid_t pid = loop->children[slot].pid;
    int status = 0;
    pid_t w;
    do {
        w = waitpid(pid, &status, WNOHANG);
    } while (w < 0 && errno == EINTR);
    if (w == 0)
        return;

    tam_loop_child_fn fn = loop->children[slot].fn;
    void *ud = loop->children[slot].data;
    loop->children[slot].dead = true;
    loop->children[slot].pidfd = -1;
    tam_loop_unwatch(loop, fd);
    close(fd);

    if (w == pid)
        fn(pid, status, ud);
}

int tam_loop_add_child(tam_loop_t *loop, pid_t pid,
                       tam_loop_child_fn fn, void *data)
{
    if (loop == NULL || pid <= 0 || fn == NULL) {
        errno = EINVAL;
        return -1;
    }

    size_t dead_slot = SIZE_MAX;
    for (size_t i = 0; i < loop->nchildren; i++) {
        if (!loop->children[i].dead && loop->children[i].pid == pid) {
            loop->children[i].fn = fn;
            loop->children[i].data = data;
            return 0;
        }
        if (loop->children[i].dead && dead_slot == SIZE_MAX)
            dead_slot = i;
    }

    if (dead_slot == SIZE_MAX && loop->nchildren == loop->children_cap) {
        if (grow_children(loop) < 0)
            return -1;
    }

    int pidfd = tam__open_pidfd(pid);
    if (pidfd < 0)
        return -1;

    if (tam_loop_watch(loop, pidfd, TAM_FD_READ, on_child_fd, loop) < 0) {
        int err = errno;
        close(pidfd);
        errno = err;
        return -1;
    }

    size_t idx = (dead_slot != SIZE_MAX) ? dead_slot : loop->nchildren++;
    loop->children[idx].pid = pid;
    loop->children[idx].pidfd = pidfd;
    loop->children[idx].fn = fn;
    loop->children[idx].data = data;
    loop->children[idx].dead = false;
    return 0;
}

void tam_loop_remove_child(tam_loop_t *loop, pid_t pid)
{
    if (loop == NULL || pid <= 0)
        return;

    for (size_t i = 0; i < loop->nchildren; i++) {
        if (!loop->children[i].dead && loop->children[i].pid == pid) {
            int pidfd = loop->children[i].pidfd;
            loop->children[i].dead = true;
            loop->children[i].pidfd = -1;
            if (pidfd >= 0) {
                tam_loop_unwatch(loop, pidfd);
                close(pidfd);
            }
            return;
        }
    }
}

static bool has_live_jobs(const tam_loop_t *loop)
{
    for (size_t i = 0; i < loop->njobs; i++) {
        if (!loop->jobs[i].dead)
            return true;
    }
    return false;
}

static int compute_timeout(const tam_loop_t *loop, int timeout_ms, uint64_t now)
{
    if (has_live_jobs(loop))
        return 0;

    int wait = timeout_ms;
    for (size_t i = 0; i < loop->ntimers; i++) {
        if (loop->timers[i].dead)
            continue;
        uint64_t due = loop->timers[i].due_ms;
        int rem;
        if (due <= now) {
            rem = 0;
        } else {
            uint64_t diff = due - now;
            rem = (diff > (uint64_t)INT_MAX) ? INT_MAX : (int)diff;
        }
        if (wait < 0 || rem < wait)
            wait = rem;
        if (wait == 0)
            break;
    }
    return wait;
}

static int cmp_timer_due(const void *a, const void *b)
{
    const tam_timer_due_t *ta = a;
    const tam_timer_due_t *tb = b;
    if (ta->due_ms < tb->due_ms)
        return -1;
    if (ta->due_ms > tb->due_ms)
        return 1;
    if (ta->seq < tb->seq)
        return -1;
    if (ta->seq > tb->seq)
        return 1;
    return 0;
}

static void dispatch_fds(tam_loop_t *loop)
{
    for (size_t i = 0; i < loop->poll_n; i++) {
        short rev = loop->pfds[i].revents;
        if (rev == 0)
            continue;

        unsigned ev = 0;
        if (rev & POLLIN)
            ev |= TAM_FD_READ;
        if (rev & POLLOUT)
            ev |= TAM_FD_WRITE;
        if (rev & (POLLERR | POLLHUP | POLLNVAL))
            ev |= TAM_FD_ERROR;
        if (ev == 0)
            continue;

        int fd = loop->pfds[i].fd;
        uint64_t gen = loop->pfd_gens[i];
        for (size_t j = 0; j < loop->nfds; j++) {
            if (!loop->fds[j].dead && loop->fds[j].fd == fd &&
                loop->fds[j].gen == gen) {
                tam_loop_fd_fn fn = loop->fds[j].fn;
                void *data = loop->fds[j].data;
                fn(fd, ev, data);
                break;
            }
        }
    }
}

static void dispatch_timers(tam_loop_t *loop)
{
    size_t ndue = 0;
    for (size_t i = 0; i < loop->ntimers; i++) {
        if (!loop->timers[i].dead && loop->timers[i].due_ms <= loop->now_ms) {
            loop->timer_order[ndue].id = loop->timers[i].id;
            loop->timer_order[ndue].due_ms = loop->timers[i].due_ms;
            loop->timer_order[ndue].seq = loop->timers[i].seq;
            ndue++;
        }
    }
    if (ndue == 0)
        return;

    if (ndue > 1)
        qsort(loop->timer_order, ndue, sizeof(*loop->timer_order), cmp_timer_due);

    loop->timer_order_n = ndue;
    for (size_t i = 0; i < loop->timer_order_n; i++) {
        int id = loop->timer_order[i].id;
        size_t slot = SIZE_MAX;
        for (size_t j = 0; j < loop->ntimers; j++) {
            if (!loop->timers[j].dead && loop->timers[j].id == id) {
                slot = j;
                break;
            }
        }
        if (slot == SIZE_MAX)
            continue;

        tam_loop_timer_fn fn = loop->timers[slot].fn;
        void *data = loop->timers[slot].data;
        bool again = fn(data);

        /* Re-locate the timer: the callback may have cancelled itself or
         * grown the timer table. */
        slot = SIZE_MAX;
        for (size_t j = 0; j < loop->ntimers; j++) {
            if (!loop->timers[j].dead && loop->timers[j].id == id) {
                slot = j;
                break;
            }
        }
        if (slot == SIZE_MAX)
            continue;

        if (again && loop->timers[slot].interval_ms > 0) {
            loop->timers[slot].due_ms =
                sat_add_u64(loop->now_ms, loop->timers[slot].interval_ms);
            loop->timers[slot].seq = ++loop->next_seq;
        } else {
            loop->timers[slot].dead = true;
        }
    }
    loop->timer_order_n = 0;
}

static void dispatch_jobs(tam_loop_t *loop)
{
    for (int round = 0; round < TAM_LOOP_JOB_ROUNDS; round++) {
        size_t n = 0;
        for (size_t i = 0; i < loop->njobs; i++) {
            if (!loop->jobs[i].dead)
                loop->jobs_run[n++] = loop->jobs[i];
        }
        loop->njobs = 0;
        if (n == 0)
            break;

        loop->njobs_run = n;
        for (size_t i = 0; i < loop->njobs_run; i++) {
            if (loop->jobs_run[i].dead)
                continue;
            tam_loop_job_fn fn = loop->jobs_run[i].fn;
            void *data = loop->jobs_run[i].data;
            loop->jobs_run[i].dead = true;
            fn(data);
        }
        loop->njobs_run = 0;
    }
}

static void sweep_dead(tam_loop_t *loop)
{
    size_t w = 0;
    for (size_t i = 0; i < loop->nfds; i++) {
        if (!loop->fds[i].dead) {
            if (w != i)
                loop->fds[w] = loop->fds[i];
            w++;
        }
    }
    loop->nfds = w;

    w = 0;
    for (size_t i = 0; i < loop->ntimers; i++) {
        if (!loop->timers[i].dead) {
            if (w != i)
                loop->timers[w] = loop->timers[i];
            w++;
        }
    }
    loop->ntimers = w;

    w = 0;
    for (size_t i = 0; i < loop->njobs; i++) {
        if (!loop->jobs[i].dead) {
            if (w != i)
                loop->jobs[w] = loop->jobs[i];
            w++;
        }
    }
    loop->njobs = w;

    w = 0;
    for (size_t i = 0; i < loop->nsigs; i++) {
        if (!loop->sigs[i].dead) {
            if (w != i)
                loop->sigs[w] = loop->sigs[i];
            w++;
        }
    }
    loop->nsigs = w;
    if (loop->nsigs == 0 && loop->sig_fd >= 0) {
        close(loop->sig_fd);
        loop->sig_fd = -1;
    }

    w = 0;
    for (size_t i = 0; i < loop->nchildren; i++) {
        if (!loop->children[i].dead) {
            if (w != i)
                loop->children[w] = loop->children[i];
            w++;
        }
    }
    loop->nchildren = w;
}

int tam_loop_iterate(tam_loop_t *loop, int timeout_ms)
{
    if (loop == NULL) {
        errno = EINVAL;
        return -1;
    }

    size_t n = 0;
    for (size_t i = 0; i < loop->nfds; i++) {
        if (loop->fds[i].dead)
            continue;
        loop->pfds[n].fd = loop->fds[i].fd;
        loop->pfds[n].events =
            (short)(((loop->fds[i].want & TAM_FD_READ) ? POLLIN : 0) |
                    ((loop->fds[i].want & TAM_FD_WRITE) ? POLLOUT : 0));
        loop->pfds[n].revents = 0;
        loop->pfd_gens[n] = loop->fds[i].gen;
        n++;
    }
    loop->poll_n = n;

    uint64_t before = monotonic_ms();
    int wait = compute_timeout(loop, timeout_ms, before);
    uint64_t deadline = (wait > 0) ? sat_add_u64(before, (uint64_t)wait) : 0;

    int r;
    for (;;) {
        r = poll(loop->pfds, (nfds_t)n, wait);
        if (r >= 0)
            break;
        if (errno != EINTR) {
            loop->poll_n = 0;
            return -1;
        }
        if (wait > 0) {
            uint64_t now = monotonic_ms();
            if (now >= deadline) {
                r = 0;
                break;
            }
            uint64_t rem = deadline - now;
            wait = (rem > (uint64_t)INT_MAX) ? INT_MAX : (int)rem;
        }
    }

    loop->now_ms = monotonic_ms();
    loop->dispatching = true;

    if (r > 0)
        dispatch_fds(loop);
    loop->poll_n = 0;

    dispatch_timers(loop);
    dispatch_jobs(loop);

    loop->dispatching = false;
    sweep_dead(loop);
    return 0;
}

int tam_loop_run(tam_loop_t *loop)
{
    if (loop == NULL) {
        errno = EINVAL;
        return -1;
    }
    loop->quit = false;
    loop->exit_code = 0;
    while (!loop->quit) {
        if (tam_loop_iterate(loop, -1) < 0)
            return -1;
    }
    return loop->exit_code;
}

void tam_loop_quit(tam_loop_t *loop, int code)
{
    if (loop == NULL)
        return;
    loop->quit = true;
    loop->exit_code = code;
}

bool tam_loop_quitting(const tam_loop_t *loop)
{
    return loop != NULL && loop->quit;
}

int tam_loop_exit_code(const tam_loop_t *loop)
{
    return loop != NULL ? loop->exit_code : 0;
}

void tam_loop_reset_quit(tam_loop_t *loop)
{
    if (loop == NULL)
        return;
    loop->quit = false;
    loop->exit_code = 0;
}

uint64_t tam_loop_now_ms(const tam_loop_t *loop)
{
    return loop != NULL ? loop->now_ms : monotonic_ms();
}
