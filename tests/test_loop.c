#include "tam.h"
#include "tam_tty.h"

#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static uint64_t real_mono_ms(void)
{
    struct timespec ts;
    assert(clock_gettime(CLOCK_MONOTONIC, &ts) == 0);
    return (uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u;
}

static uint64_t proc_cpu_ms(void)
{
    struct timespec ts;
    assert(clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &ts) == 0);
    return (uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u;
}

static void sleep_ms(unsigned ms)
{
    struct timespec req = {
        .tv_sec = (time_t)(ms / 1000u),
        .tv_nsec = (long)((ms % 1000u) * 1000000u)
    };
    while (nanosleep(&req, &req) < 0 && errno == EINTR)
        ;
}

/* --- Basic lifecycle & argument validation ------------------------------ */

static void dummy_fd(int fd, unsigned ev, void *data)
{
    (void)fd;
    (void)ev;
    (void)data;
}

static bool dummy_timer(void *data)
{
    (void)data;
    return false;
}

static void dummy_job(void *data)
{
    (void)data;
}

static void test_invalid_args(void)
{
    tam_loop_free(NULL);
    tam_loop_unwatch(NULL, 0);
    tam_loop_timer_cancel(NULL, 1);
    tam_loop_defer_cancel(NULL, dummy_job, NULL);
    tam_loop_quit(NULL, 1);
    tam_loop_reset_quit(NULL);
    assert(!tam_loop_quitting(NULL));
    assert(tam_loop_exit_code(NULL) == 0);
    assert(tam_loop_now_ms(NULL) > 0);

    errno = 0;
    assert(tam_loop_watch(NULL, 0, TAM_FD_READ, dummy_fd, NULL) == -1 && errno == EINVAL);
    errno = 0;
    assert(tam_loop_timer(NULL, 10, dummy_timer, NULL) == -1 && errno == EINVAL);
    errno = 0;
    assert(tam_loop_defer(NULL, dummy_job, NULL) == -1 && errno == EINVAL);
    errno = 0;
    assert(tam_loop_iterate(NULL, 0) == -1 && errno == EINVAL);
    errno = 0;
    assert(tam_loop_run(NULL) == -1 && errno == EINVAL);

    tam_loop_t *l = tam_loop_new();
    assert(l != NULL);
    errno = 0;
    assert(tam_loop_watch(l, -1, TAM_FD_READ, dummy_fd, NULL) == -1 && errno == EINVAL);
    errno = 0;
    assert(tam_loop_watch(l, 0, TAM_FD_READ, NULL, NULL) == -1 && errno == EINVAL);
    errno = 0;
    assert(tam_loop_timer(l, 10, NULL, NULL) == -1 && errno == EINVAL);
    errno = 0;
    assert(tam_loop_defer(l, NULL, NULL) == -1 && errno == EINVAL);
    tam_loop_unwatch(l, -1);
    tam_loop_unwatch(l, 999);
    tam_loop_timer_cancel(l, 0);
    tam_loop_timer_cancel(l, -5);
    tam_loop_timer_cancel(l, 999);
    tam_loop_free(l);
}

/* --- FD watches: read, write, modify, HUP/NVAL error, unwatch ----------- */

typedef struct {
    int      hits;
    unsigned last_ev;
    int      last_fd;
    char     last_byte;
    bool     drain;
    tam_loop_t *unwatch_on_hit;
} fd_ctx_t;

static void on_fd_record(int fd, unsigned ev, void *data)
{
    fd_ctx_t *c = data;
    c->hits++;
    c->last_ev = ev;
    c->last_fd = fd;
    if (c->drain && (ev & TAM_FD_READ)) {
        char b = 0;
        if (read(fd, &b, 1) == 1)
            c->last_byte = b;
    }
    if (c->unwatch_on_hit != NULL)
        tam_loop_unwatch(c->unwatch_on_hit, fd);
}

static void test_fd_watches(void)
{
    tam_loop_t *l = tam_loop_new();
    assert(l != NULL);

    int p[2];
    assert(pipe(p) == 0);

    fd_ctx_t rctx = { .drain = true };
    assert(tam_loop_watch(l, p[0], TAM_FD_READ, on_fd_record, &rctx) == 0);

    /* Nothing ready yet. */
    assert(tam_loop_iterate(l, 0) == 0);
    assert(rctx.hits == 0);

    /* Write triggers READ. */
    assert(write(p[1], "A", 1) == 1);
    assert(tam_loop_iterate(l, 100) == 0);
    assert(rctx.hits == 1);
    assert((rctx.last_ev & TAM_FD_READ) != 0);
    assert(rctx.last_byte == 'A');

    /* Watching the same fd again modifies events and data in place. */
    fd_ctx_t wctx = {0};
    assert(tam_loop_watch(l, p[1], TAM_FD_READ, on_fd_record, &wctx) == 0);
    assert(tam_loop_iterate(l, 0) == 0);
    assert(wctx.hits == 0);
    assert(tam_loop_watch(l, p[1], TAM_FD_WRITE, on_fd_record, &wctx) == 0);
    assert(tam_loop_iterate(l, 0) == 0);
    assert(wctx.hits == 1);
    assert((wctx.last_ev & TAM_FD_WRITE) != 0);
    tam_loop_unwatch(l, p[1]);

    /* Closing write end triggers TAM_FD_ERROR (POLLHUP). */
    close(p[1]);
    rctx.drain = false;
    assert(tam_loop_iterate(l, 100) == 0);
    assert(rctx.hits == 2);
    assert((rctx.last_ev & TAM_FD_ERROR) != 0);

    /* Unwatching stops delivery. */
    tam_loop_unwatch(l, p[0]);
    assert(tam_loop_iterate(l, 0) == 0);
    assert(rctx.hits == 2);
    close(p[0]);

    /* POLLNVAL on a closed fd is reported as TAM_FD_ERROR. */
    int q[2];
    assert(pipe(q) == 0);
    int closed_fd = q[0];
    close(q[1]);
    fd_ctx_t nval = { .unwatch_on_hit = l };
    assert(tam_loop_watch(l, closed_fd, TAM_FD_READ, on_fd_record, &nval) == 0);
    close(closed_fd);
    assert(tam_loop_iterate(l, 100) == 0);
    assert(nval.hits == 1);
    assert((nval.last_ev & TAM_FD_ERROR) != 0);
    /* Already unwatched inside callback; next pass sees nothing. */
    assert(tam_loop_iterate(l, 0) == 0);
    assert(nval.hits == 1);

    tam_loop_free(l);
}

/* --- Timers: one-shot, repeating, 0ms non-repeat, due order, cached now - */

typedef struct {
    int order[16];
    int count;
} order_log_t;

typedef struct {
    order_log_t *log;
    int          tag;
} tag_ctx_t;

static bool on_timer_log(void *data)
{
    tag_ctx_t *t = data;
    t->log->order[t->log->count++] = t->tag;
    return false;
}

static bool on_timer_repeat_3(void *data)
{
    int *hits = data;
    return ++(*hits) < 3;
}

static bool on_timer_zero_true(void *data)
{
    int *hits = data;
    (*hits)++;
    return true; /* interval 0 must not spin */
}

static void test_timers(void)
{
    tam_loop_t *l = tam_loop_new();
    assert(l != NULL);

    /* Due-order dispatch: arm 30ms, 10ms, 20ms, sleep 45ms, iterate once. */
    order_log_t log = {0};
    tag_ctx_t t30 = { &log, 30 };
    tag_ctx_t t10 = { &log, 10 };
    tag_ctx_t t20 = { &log, 20 };
    assert(tam_loop_timer(l, 30, on_timer_log, &t30) > 0);
    assert(tam_loop_timer(l, 10, on_timer_log, &t10) > 0);
    assert(tam_loop_timer(l, 20, on_timer_log, &t20) > 0);
    sleep_ms(45);
    assert(tam_loop_iterate(l, 0) == 0);
    assert(log.count == 3);
    assert(log.order[0] == 10 && log.order[1] == 20 && log.order[2] == 30);

    /* Equal deadlines fire in registration order (FIFO tie-breaker). */
    log.count = 0;
    tag_ctx_t a = { &log, 1 }, b = { &log, 2 }, c = { &log, 3 };
    assert(tam_loop_timer(l, 0, on_timer_log, &a) > 0);
    assert(tam_loop_timer(l, 0, on_timer_log, &b) > 0);
    assert(tam_loop_timer(l, 0, on_timer_log, &c) > 0);
    assert(tam_loop_iterate(l, 0) == 0);
    assert(log.count == 3);
    assert(log.order[0] == 1 && log.order[1] == 2 && log.order[2] == 3);

    /* 0 ms timer returning true runs once and does not repeat. */
    int zero_hits = 0;
    assert(tam_loop_timer(l, 0, on_timer_zero_true, &zero_hits) > 0);
    assert(tam_loop_iterate(l, 0) == 0);
    assert(tam_loop_iterate(l, 0) == 0);
    assert(zero_hits == 1);

    /* Repeating timer + cancelled timer. */
    int rep_hits = 0;
    int dead_hits = 0;
    assert(tam_loop_timer(l, 5, on_timer_repeat_3, &rep_hits) > 0);
    int dead_id = tam_loop_timer(l, 1, on_timer_zero_true, &dead_hits);
    assert(dead_id > 0);
    tam_loop_timer_cancel(l, dead_id);
    for (int i = 0; i < 6 && rep_hits < 3; i++)
        assert(tam_loop_iterate(l, 50) == 0);
    assert(rep_hits == 3);
    assert(dead_hits == 0);

    tam_loop_free(l);
}

/* --- Cached loop timestamp consistency across one iteration ------------- */

typedef struct {
    tam_loop_t *l;
    uint64_t    fd_ts;
    uint64_t    timer_ts;
    uint64_t    job_ts;
} now_ctx_t;

static void on_now_fd(int fd, unsigned ev, void *data)
{
    (void)ev;
    now_ctx_t *c = data;
    char b;
    assert(read(fd, &b, 1) == 1);
    c->fd_ts = tam_loop_now_ms(c->l);
    sleep_ms(10);
}

static bool on_now_timer(void *data)
{
    now_ctx_t *c = data;
    c->timer_ts = tam_loop_now_ms(c->l);
    sleep_ms(10);
    return false;
}

static void on_now_job(void *data)
{
    now_ctx_t *c = data;
    c->job_ts = tam_loop_now_ms(c->l);
}

static void test_cached_now(void)
{
    tam_loop_t *l = tam_loop_new();
    assert(l != NULL);
    int p[2];
    assert(pipe(p) == 0);
    assert(write(p[1], "z", 1) == 1);

    now_ctx_t ctx = { .l = l };
    assert(tam_loop_watch(l, p[0], TAM_FD_READ, on_now_fd, &ctx) == 0);
    assert(tam_loop_timer(l, 0, on_now_timer, &ctx) > 0);
    assert(tam_loop_defer(l, on_now_job, &ctx) == 0);
    assert(tam_loop_iterate(l, 50) == 0);

    assert(ctx.fd_ts > 0);
    assert(ctx.fd_ts == ctx.timer_ts);
    assert(ctx.timer_ts == ctx.job_ts);

    close(p[0]);
    close(p[1]);
    tam_loop_free(l);
}

/* --- Deferred jobs: dedup, chaining bound, cancel ----------------------- */

typedef struct {
    tam_loop_t *l;
    int         a_hits;
    int         b_hits;
} pingpong_t;

static void job_inc(void *data)
{
    (*(int *)data)++;
}

static void job_ping(void *data);
static void job_pong(void *data)
{
    pingpong_t *pp = data;
    pp->b_hits++;
    assert(tam_loop_defer(pp->l, job_ping, pp) == 0);
}

static void job_ping(void *data)
{
    pingpong_t *pp = data;
    pp->a_hits++;
    assert(tam_loop_defer(pp->l, job_pong, pp) == 0);
}

typedef struct {
    tam_loop_t *l;
    int         victim_hits;
} cancel_job_ctx_t;

static void job_victim(void *data)
{
    cancel_job_ctx_t *c = data;
    c->victim_hits++;
}

static void job_killer(void *data)
{
    cancel_job_ctx_t *c = data;
    tam_loop_defer_cancel(c->l, job_victim, c);
}

static void test_jobs(void)
{
    tam_loop_t *l = tam_loop_new();
    assert(l != NULL);

    /* Deduplication on identical (fn, data), distinct data runs separately. */
    int c1 = 0, c2 = 0;
    assert(tam_loop_defer(l, job_inc, &c1) == 0);
    assert(tam_loop_defer(l, job_inc, &c1) == 0);
    assert(tam_loop_defer(l, job_inc, &c2) == 0);
    assert(tam_loop_iterate(l, 0) == 0);
    assert(c1 == 1 && c2 == 1);

    /* Cancel before iterate. */
    int c3 = 0;
    assert(tam_loop_defer(l, job_inc, &c3) == 0);
    tam_loop_defer_cancel(l, job_inc, &c3);
    assert(tam_loop_iterate(l, 0) == 0);
    assert(c3 == 0);

    /* Cancel another job already in the same dispatch batch. */
    cancel_job_ctx_t cj = { .l = l };
    assert(tam_loop_defer(l, job_killer, &cj) == 0);
    assert(tam_loop_defer(l, job_victim, &cj) == 0);
    assert(tam_loop_iterate(l, 0) == 0);
    assert(cj.victim_hits == 0);

    /* Ping-pong jobs are bounded to 8 rounds per iteration. */
    pingpong_t pp = { .l = l };
    assert(tam_loop_defer(l, job_ping, &pp) == 0);
    assert(tam_loop_iterate(l, 0) == 0);
    assert(pp.a_hits == 4 && pp.b_hits == 4);

    tam_loop_free(l);
}

/* --- Removal & mutation during dispatch (fds, timers, jobs, reuse gen) -- */

typedef struct {
    tam_loop_t *l;
    int         fd_b;
    int         reopen_pair[2];
    int         a_hits;
    int         b_old_hits;
    int         b_new_hits;
    bool        do_reuse;
} fd_mut_ctx_t;

static void on_fd_b_old(int fd, unsigned ev, void *data)
{
    (void)fd;
    (void)ev;
    fd_mut_ctx_t *m = data;
    m->b_old_hits++;
}

static void on_fd_b_new(int fd, unsigned ev, void *data)
{
    (void)fd;
    (void)ev;
    fd_mut_ctx_t *m = data;
    m->b_new_hits++;
}

static void on_fd_a_mut(int fd, unsigned ev, void *data)
{
    (void)ev;
    fd_mut_ctx_t *m = data;
    m->a_hits++;
    char b;
    assert(read(fd, &b, 1) == 1);

    /* Remove self and remove fd_b (which is also ready in this poll). */
    tam_loop_unwatch(m->l, fd);
    tam_loop_unwatch(m->l, m->fd_b);

    if (m->do_reuse) {
        /* Close fd_b and immediately open a pipe; Linux reuses the lowest free
         * fd, which is fd_b. Watching it must NOT receive old fd_b's revents. */
        close(m->fd_b);
        assert(pipe(m->reopen_pair) == 0);
        assert(m->reopen_pair[0] == m->fd_b);
        assert(tam_loop_watch(m->l, m->reopen_pair[0], TAM_FD_READ,
                              on_fd_b_new, m) == 0);
    }
}

typedef struct {
    tam_loop_t *l;
    int         self_id;
    int         other_id;
    int         self_hits;
    int         other_hits;
    int         spawned_hits;
} timer_mut_ctx_t;

static bool on_timer_spawned(void *data)
{
    timer_mut_ctx_t *m = data;
    m->spawned_hits++;
    return false;
}

static bool on_timer_other(void *data)
{
    timer_mut_ctx_t *m = data;
    m->other_hits++;
    return false;
}

static bool on_timer_self(void *data)
{
    timer_mut_ctx_t *m = data;
    m->self_hits++;
    tam_loop_timer_cancel(m->l, m->self_id);
    tam_loop_timer_cancel(m->l, m->other_id);
    /* Trigger timer table growth during dispatch (> 32 entries). */
    for (int i = 0; i < 40; i++)
        assert(tam_loop_timer(m->l, 0, on_timer_spawned, m) > 0);
    return true; /* cancelled self, so must not repeat */
}

static void test_mutation_during_dispatch(void)
{
    tam_loop_t *l = tam_loop_new();
    assert(l != NULL);

    /* FD self-removal, cross-removal, and fd-reuse generation guard. */
    int pa[2], pb[2];
    assert(pipe(pa) == 0);
    assert(pipe(pb) == 0);
    assert(write(pa[1], "1", 1) == 1);
    assert(write(pb[1], "2", 1) == 1);

    fd_mut_ctx_t fm = {
        .l = l,
        .fd_b = pb[0],
        .reopen_pair = { -1, -1 },
        .do_reuse = true
    };
    assert(tam_loop_watch(l, pa[0], TAM_FD_READ, on_fd_a_mut, &fm) == 0);
    assert(tam_loop_watch(l, pb[0], TAM_FD_READ, on_fd_b_old, &fm) == 0);
    assert(tam_loop_iterate(l, 100) == 0);
    assert(fm.a_hits == 1);
    assert(fm.b_old_hits == 0);
    assert(fm.b_new_hits == 0);

    /* Now writing to the reopened pipe DOES wake b_new on the next iteration. */
    assert(write(fm.reopen_pair[1], "3", 1) == 1);
    assert(tam_loop_iterate(l, 100) == 0);
    assert(fm.b_new_hits == 1);

    tam_loop_unwatch(l, fm.reopen_pair[0]);
    close(fm.reopen_pair[0]);
    close(fm.reopen_pair[1]);
    close(pa[0]);
    close(pa[1]);
    close(pb[1]);

    /* Timer self-cancel, cross-cancel, and growth during dispatch. */
    timer_mut_ctx_t tm = { .l = l };
    tm.self_id = tam_loop_timer(l, 0, on_timer_self, &tm);
    tm.other_id = tam_loop_timer(l, 0, on_timer_other, &tm);
    assert(tm.self_id > 0 && tm.other_id > 0);
    assert(tam_loop_iterate(l, 0) == 0);
    assert(tm.self_hits == 1);
    assert(tm.other_hits == 0);
    /* The 40 spawned timers run on the next iteration; self does not repeat. */
    assert(tam_loop_iterate(l, 0) == 0);
    assert(tm.self_hits == 1);
    assert(tm.spawned_hits == 40);

    tam_loop_free(l);
}

/* --- Growth past atom_loop's old 32-entry fixed limit ------------------- */

static void on_many_fd(int fd, unsigned ev, void *data)
{
    (void)ev;
    char b;
    assert(read(fd, &b, 1) == 1);
    (*(int *)data)++;
}

static bool on_many_timer(void *data)
{
    (*(int *)data)++;
    return false;
}

static void on_many_job(void *data)
{
    (*(int *)data)++;
}

static void test_growth_beyond_32(void)
{
    tam_loop_t *l = tam_loop_new();
    assert(l != NULL);

    enum { N = 48 };
    int pipes[N][2];
    int fd_hits = 0;
    for (int i = 0; i < N; i++) {
        assert(pipe(pipes[i]) == 0);
        assert(tam_loop_watch(l, pipes[i][0], TAM_FD_READ, on_many_fd, &fd_hits) == 0);
        assert(write(pipes[i][1], "x", 1) == 1);
    }

    int timer_hits = 0;
    for (int i = 0; i < 64; i++)
        assert(tam_loop_timer(l, 0, on_many_timer, &timer_hits) > 0);

    int job_counters[64];
    memset(job_counters, 0, sizeof(job_counters));
    for (int i = 0; i < 64; i++)
        assert(tam_loop_defer(l, on_many_job, &job_counters[i]) == 0);

    assert(tam_loop_iterate(l, 100) == 0);
    assert(fd_hits == N);
    assert(timer_hits == 64);
    for (int i = 0; i < 64; i++)
        assert(job_counters[i] == 1);

    for (int i = 0; i < N; i++) {
        tam_loop_unwatch(l, pipes[i][0]);
        close(pipes[i][0]);
        close(pipes[i][1]);
    }
    tam_loop_free(l);
}

/* --- poll() EINTR retry ------------------------------------------------- */

static volatile sig_atomic_t alarm_fired = 0;

static void on_sigalrm(int sig)
{
    (void)sig;
    alarm_fired = 1;
}

static void test_eintr_retry(void)
{
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = on_sigalrm;
    /* Intentionally no SA_RESTART so poll() returns EINTR. */
    struct sigaction old_sa;
    assert(sigaction(SIGALRM, &sa, &old_sa) == 0);

    tam_loop_t *l = tam_loop_new();
    assert(l != NULL);

    alarm_fired = 0;
    struct itimerval it = {
        .it_value = { .tv_sec = 0, .tv_usec = 10000 }
    };
    assert(setitimer(ITIMER_REAL, &it, NULL) == 0);

    uint64_t t0 = real_mono_ms();
    assert(tam_loop_iterate(l, 40) == 0);
    uint64_t elapsed = real_mono_ms() - t0;

    assert(alarm_fired == 1);
    assert(elapsed >= 30);

    tam_loop_free(l);
    assert(sigaction(SIGALRM, &old_sa, NULL) == 0);
}

/* --- run / quit / custom outer loop accessors --------------------------- */

static bool on_quit_timer(void *data)
{
    tam_loop_quit(data, 7);
    return false;
}

static void test_run_and_quit(void)
{
    tam_loop_t *l = tam_loop_new();
    assert(l != NULL);

    assert(!tam_loop_quitting(l));
    assert(tam_loop_timer(l, 15, on_quit_timer, l) > 0);
    assert(tam_loop_run(l) == 7);
    assert(tam_loop_quitting(l));
    assert(tam_loop_exit_code(l) == 7);

    /* Custom outer loop pattern (as used by tam-atom). */
    tam_loop_reset_quit(l);
    assert(!tam_loop_quitting(l));
    assert(tam_loop_exit_code(l) == 0);
    assert(tam_loop_timer(l, 5, on_quit_timer, l) > 0);
    while (!tam_loop_quitting(l))
        assert(tam_loop_iterate(l, -1) == 0);
    assert(tam_loop_exit_code(l) == 7);

    tam_loop_free(l);
}

/* --- Zero idle CPU while sleeping in poll() ----------------------------- */

static void test_idle_cpu(void)
{
    tam_loop_t *l = tam_loop_new();
    assert(l != NULL);

    uint64_t wall0 = real_mono_ms();
    uint64_t cpu0 = proc_cpu_ms();
    assert(tam_loop_iterate(l, 60) == 0);
    uint64_t wall = real_mono_ms() - wall0;
    uint64_t cpu = proc_cpu_ms() - cpu0;

    assert(wall >= 50);
    assert(cpu < 15);

    tam_loop_free(l);
}

/* --- Signal watchers (signalfd) & tam_tty coexistence ------------------- */

typedef struct {
    int         hits;
    int         last_sig;
    tam_loop_t *remove_on_hit;
} sig_ctx_t;

static void on_sig_record(int signo, void *data)
{
    sig_ctx_t *c = data;
    c->hits++;
    c->last_sig = signo;
    if (c->remove_on_hit != NULL)
        tam_loop_remove_signal(c->remove_on_hit, signo);
}

static void on_sig_dummy(int signo, void *data)
{
    (void)signo;
    (void)data;
}

static void test_signals(void)
{
    tam_loop_t *l = tam_loop_new();
    assert(l != NULL);

    /* Invalid args & forbidden fatal/uncatchable signals. */
    errno = 0;
    assert(tam_loop_add_signal(NULL, SIGUSR1, on_sig_dummy, NULL) == -1 && errno == EINVAL);
    errno = 0;
    assert(tam_loop_add_signal(l, 0, on_sig_dummy, NULL) == -1 && errno == EINVAL);
    errno = 0;
    assert(tam_loop_add_signal(l, SIGUSR1, NULL, NULL) == -1 && errno == EINVAL);
    static const int forbidden[] = {
        SIGKILL, SIGSTOP, SIGSEGV, SIGBUS, SIGFPE, SIGILL, SIGABRT, SIGSYS, SIGTRAP
    };
    for (size_t i = 0; i < TAM_ARRAY_LEN(forbidden); i++) {
        errno = 0;
        assert(tam_loop_add_signal(l, forbidden[i], on_sig_dummy, NULL) == -1);
        assert(errno == EINVAL);
    }

    /* Unblocked signal is refused with EINVAL. */
    sigset_t set, old;
    sigemptyset(&set);
    sigaddset(&set, SIGUSR1);
    sigaddset(&set, SIGUSR2);
    assert(sigprocmask(SIG_UNBLOCK, &set, &old) == 0);
    errno = 0;
    assert(tam_loop_add_signal(l, SIGUSR1, on_sig_dummy, NULL) == -1 && errno == EINVAL);

    /* Block SIGUSR1 and SIGUSR2, then watch both. */
    assert(sigprocmask(SIG_BLOCK, &set, NULL) == 0);

    sig_ctx_t c1 = {0}, c2 = {0};
    assert(tam_loop_add_signal(l, SIGUSR1, on_sig_record, &c1) == 0);
    assert(tam_loop_add_signal(l, SIGUSR2, on_sig_record, &c2) == 0);

    /* Update callback in place. */
    sig_ctx_t c1b = {0};
    assert(tam_loop_add_signal(l, SIGUSR1, on_sig_record, &c1b) == 0);

    /* Standard signals coalesce: raising SIGUSR1 twice before poll delivers once. */
    assert(kill(getpid(), SIGUSR1) == 0);
    assert(kill(getpid(), SIGUSR1) == 0);
    assert(kill(getpid(), SIGUSR2) == 0);

    assert(tam_loop_iterate(l, 200) == 0);
    assert(c1.hits == 0);
    assert(c1b.hits == 1 && c1b.last_sig == SIGUSR1);
    assert(c2.hits == 1 && c2.last_sig == SIGUSR2);

    /* Self-removal during dispatch, then re-adding after all signals removed. */
    c1b.remove_on_hit = l;
    assert(kill(getpid(), SIGUSR1) == 0);
    assert(tam_loop_iterate(l, 200) == 0);
    assert(c1b.hits == 2);

    tam_loop_remove_signal(l, SIGUSR2);
    tam_loop_remove_signal(l, SIGUSR2); /* idempotent */
    tam_loop_remove_signal(NULL, SIGUSR1);

    /* Re-add after sig_fd was closed. */
    c2.hits = 0;
    assert(tam_loop_add_signal(l, SIGUSR2, on_sig_record, &c2) == 0);
    assert(kill(getpid(), SIGUSR2) == 0);
    assert(tam_loop_iterate(l, 200) == 0);
    assert(c2.hits == 1);

    tam_loop_free(l);
    assert(sigprocmask(SIG_SETMASK, &old, NULL) == 0);
}

static volatile sig_atomic_t g_thread_caught_usr1 = 0;
static void thread_usr1_handler(int sig)
{
    (void)sig;
    g_thread_caught_usr1 = 1;
}

typedef struct {
    int ready_fd;
    int stop_fd;
} thread_sync_t;

static void *idle_worker(void *arg)
{
    thread_sync_t *s = arg;
    char b = '1';
    ssize_t w = write(s->ready_fd, &b, 1);
    (void)w;
    while (read(s->stop_fd, &b, 1) < 0 && errno == EINTR) {
    }
    return NULL;
}

static void test_signal_thread_rule(void)
{
    /* Run in forked children so the main test process stays single-threaded. */
    /* Case 1: block BEFORE pthread_create -> signalfd receives SIGUSR1. */
    pid_t pid = fork();
    assert(pid >= 0);
    if (pid == 0) {
        sigset_t set;
        sigemptyset(&set);
        sigaddset(&set, SIGUSR1);
        assert(pthread_sigmask(SIG_BLOCK, &set, NULL) == 0);

        int p_ready[2], p_stop[2];
        assert(pipe(p_ready) == 0 && pipe(p_stop) == 0);
        thread_sync_t sync = { .ready_fd = p_ready[1], .stop_fd = p_stop[0] };
        pthread_t th;
        assert(pthread_create(&th, NULL, idle_worker, &sync) == 0);
        char b;
        assert(read(p_ready[0], &b, 1) == 1);

        tam_loop_t *l = tam_loop_new();
        assert(l != NULL);
        sig_ctx_t ctx = {0};
        assert(tam_loop_add_signal(l, SIGUSR1, on_sig_record, &ctx) == 0);
        assert(kill(getpid(), SIGUSR1) == 0);
        assert(tam_loop_iterate(l, 200) == 0);

        assert(write(p_stop[1], "x", 1) == 1);
        pthread_join(th, NULL);
        tam_loop_free(l);
        _exit(ctx.hits == 1 ? 0 : 1);
    }
    int st = 0;
    assert(waitpid(pid, &st, 0) == pid && WIFEXITED(st) && WEXITSTATUS(st) == 0);

    /* Case 2: thread started BEFORE blocking -> unblocked thread intercepts
     * the signal instead of signalfd (demonstrating the documented pitfall). */
    pid = fork();
    assert(pid >= 0);
    if (pid == 0) {
        g_thread_caught_usr1 = 0;
        struct sigaction sa;
        memset(&sa, 0, sizeof(sa));
        sa.sa_handler = thread_usr1_handler;
        sigemptyset(&sa.sa_mask);
        assert(sigaction(SIGUSR1, &sa, NULL) == 0);

        int p_ready[2], p_stop[2];
        assert(pipe(p_ready) == 0 && pipe(p_stop) == 0);
        thread_sync_t sync = { .ready_fd = p_ready[1], .stop_fd = p_stop[0] };
        pthread_t th;
        assert(pthread_create(&th, NULL, idle_worker, &sync) == 0);
        char b;
        assert(read(p_ready[0], &b, 1) == 1);

        /* Too late: worker thread already inherited an unblocked mask. */
        sigset_t set;
        sigemptyset(&set);
        sigaddset(&set, SIGUSR1);
        assert(pthread_sigmask(SIG_BLOCK, &set, NULL) == 0);

        tam_loop_t *l = tam_loop_new();
        assert(l != NULL);
        sig_ctx_t ctx = {0};
        assert(tam_loop_add_signal(l, SIGUSR1, on_sig_record, &ctx) == 0);
        assert(kill(getpid(), SIGUSR1) == 0);
        /* The unblocked worker dequeues SIGUSR1 first; wait until it has. */
        sigset_t pending;
        do {
            assert(sigpending(&pending) == 0);
        } while (sigismember(&pending, SIGUSR1) || !g_thread_caught_usr1);
        assert(tam_loop_iterate(l, 50) == 0);

        assert(write(p_stop[1], "x", 1) == 1);
        pthread_join(th, NULL);
        tam_loop_free(l);
        /* The unblocked worker thread stole the signal from signalfd. */
        _exit((g_thread_caught_usr1 == 1 && ctx.hits == 0) ? 0 : 1);
    }
    assert(waitpid(pid, &st, 0) == pid && WIFEXITED(st) && WEXITSTATUS(st) == 0);
}

typedef struct {
    tam_tty_t *tty;
    int        resizes;
} tty_resize_ctx_t;

static void on_winch_fd(int fd, unsigned ev, void *data)
{
    tty_resize_ctx_t *c = data;
    (void)fd;
    if ((ev & TAM_FD_READ) && tam_tty_resized(c->tty))
        c->resizes++;
}

static void test_tty_coexistence(void)
{
    int p[2];
    assert(pipe(p) == 0);

    tam_tty_t tty;
    assert(tam_tty_open(&tty, p[0], p[1]) == 0);
    int wfd = tam_tty_watch_resize(&tty);
    assert(wfd >= 0);

    tam_loop_t *l = tam_loop_new();
    assert(l != NULL);

    /* Watch tam_tty_watch_resize()'s pipe fd in tam_loop. */
    tty_resize_ctx_t rctx = { .tty = &tty, .resizes = 0 };
    assert(tam_loop_watch(l, wfd, TAM_FD_READ, on_winch_fd, &rctx) == 0);
    assert(raise(SIGWINCH) == 0);
    assert(tam_loop_iterate(l, 200) == 0);
    assert(rctx.resizes == 1);

    /* Adding SIGWINCH to tam_loop while tam_tty_watch_resize is active fails with EBUSY. */
    sigset_t wset, old;
    sigemptyset(&wset);
    sigaddset(&wset, SIGWINCH);
    assert(sigprocmask(SIG_BLOCK, &wset, &old) == 0);
    errno = 0;
    assert(tam_loop_add_signal(l, SIGWINCH, on_sig_dummy, NULL) == -1 && errno == EBUSY);
    assert(sigprocmask(SIG_SETMASK, &old, NULL) == 0);

    tam_loop_unwatch(l, wfd);
    tam_tty_close(&tty);

    /* Reverse order: blocking SIGWINCH for tam_loop makes tam_tty_watch_resize fail with EBUSY. */
    assert(sigprocmask(SIG_BLOCK, &wset, &old) == 0);
    assert(tam_loop_add_signal(l, SIGWINCH, on_sig_dummy, NULL) == 0);
    tam_tty_t tty2;
    assert(tam_tty_open(&tty2, p[0], p[1]) == 0);
    errno = 0;
    assert(tam_tty_watch_resize(&tty2) == -1 && errno == EBUSY);
    tam_tty_close(&tty2);

    tam_loop_free(l);
    assert(sigprocmask(SIG_SETMASK, &old, NULL) == 0);
    close(p[0]);
    close(p[1]);
}

/* --- Child watchers (pidfd) --------------------------------------------- */

typedef struct {
    int   hits;
    pid_t pid;
    int   status;
} child_ctx_t;

static void on_child_record(pid_t pid, int status, void *data)
{
    child_ctx_t *c = data;
    c->hits++;
    c->pid = pid;
    c->status = status;
}

static void on_child_dummy(pid_t pid, int status, void *data)
{
    (void)pid;
    (void)status;
    (void)data;
}

static void test_children(void)
{
    tam_loop_t *l = tam_loop_new();
    assert(l != NULL);

    /* Invalid args. */
    errno = 0;
    assert(tam_loop_add_child(NULL, 1, on_child_dummy, NULL) == -1 && errno == EINVAL);
    errno = 0;
    assert(tam_loop_add_child(l, 0, on_child_dummy, NULL) == -1 && errno == EINVAL);
    errno = 0;
    assert(tam_loop_add_child(l, -1, on_child_dummy, NULL) == -1 && errno == EINVAL);
    errno = 0;
    assert(tam_loop_add_child(l, 1, NULL, NULL) == -1 && errno == EINVAL);
    tam_loop_remove_child(NULL, 1);
    tam_loop_remove_child(l, 0);
    tam_loop_remove_child(l, 999999);

    /* Normal child exit. */
    pid_t p1 = fork();
    assert(p1 >= 0);
    if (p1 == 0)
        _exit(42);

    child_ctx_t c1 = {0};
    assert(tam_loop_add_child(l, p1, on_child_record, &c1) == 0);
    /* Update in place. */
    child_ctx_t c1b = {0};
    assert(tam_loop_add_child(l, p1, on_child_record, &c1b) == 0);
    for (int i = 0; i < 20 && c1b.hits == 0; i++)
        assert(tam_loop_iterate(l, 100) == 0);
    assert(c1.hits == 0);
    assert(c1b.hits == 1 && c1b.pid == p1);
    assert(WIFEXITED(c1b.status) && WEXITSTATUS(c1b.status) == 42);

    /* Signal-terminated child. */
    pid_t p2 = fork();
    assert(p2 >= 0);
    if (p2 == 0) {
        for (;;)
            pause();
    }
    child_ctx_t c2 = {0};
    assert(tam_loop_add_child(l, p2, on_child_record, &c2) == 0);
    assert(kill(p2, SIGKILL) == 0);
    for (int i = 0; i < 20 && c2.hits == 0; i++)
        assert(tam_loop_iterate(l, 100) == 0);
    assert(c2.hits == 1 && c2.pid == p2);
    assert(WIFSIGNALED(c2.status) && WTERMSIG(c2.status) == SIGKILL);

    /* Already-exited (zombie) child watched after exit. */
    pid_t p3 = fork();
    assert(p3 >= 0);
    if (p3 == 0)
        _exit(7);
    siginfo_t exited;
    assert(waitid(P_PID, (id_t)p3, &exited, WEXITED | WNOWAIT) == 0);
    child_ctx_t c3 = {0};
    assert(tam_loop_add_child(l, p3, on_child_record, &c3) == 0);
    assert(tam_loop_iterate(l, 200) == 0);
    assert(c3.hits == 1 && c3.pid == p3);
    assert(WIFEXITED(c3.status) && WEXITSTATUS(c3.status) == 7);

    /* Remove before exit: callback does not fire, caller reaps. */
    pid_t p4 = fork();
    assert(p4 >= 0);
    if (p4 == 0) {
        sleep_ms(30);
        _exit(3);
    }
    child_ctx_t c4 = {0};
    assert(tam_loop_add_child(l, p4, on_child_record, &c4) == 0);
    tam_loop_remove_child(l, p4);
    assert(tam_loop_iterate(l, 60) == 0);
    assert(c4.hits == 0);
    int st = 0;
    assert(waitpid(p4, &st, 0) == p4 && WIFEXITED(st) && WEXITSTATUS(st) == 3);

    tam_loop_free(l);
}

/* --- Non-blocking tam_exec_start / tam_exec_finish ---------------------- */

typedef struct {
    int               done;
    int               exit_code;
    int               error;
    bool              timed_out;
    bool              truncated;
    char             *out;
    size_t            out_len;
    char             *err;
    size_t            err_len;
    tam_exec_proc_t **finish_in_cb;
    tam_loop_t       *quit_loop;
} exec_ctx_t;

static void on_exec_done(tam_exec_result_t *res, void *data)
{
    exec_ctx_t *c = data;
    c->done++;
    c->exit_code = res->exit_code;
    c->error = res->error;
    c->timed_out = res->timed_out;
    c->truncated = res->truncated;
    /* Steal buffers to test ownership transfer + auto-free of untouched fields. */
    c->out = res->stdout_buf;
    c->out_len = res->stdout_len;
    res->stdout_buf = NULL;
    c->err = res->stderr_buf;
    c->err_len = res->stderr_len;
    res->stderr_buf = NULL;
    if (c->finish_in_cb != NULL && *c->finish_in_cb != NULL) {
        tam_exec_finish(*c->finish_in_cb);
        *c->finish_in_cb = NULL;
    }
    if (c->quit_loop != NULL)
        tam_loop_quit(c->quit_loop, 0);
}

static void exec_ctx_free(exec_ctx_t *c)
{
    free(c->out);
    free(c->err);
    memset(c, 0, sizeof(*c));
}

static bool count_ticks_timer(void *data)
{
    int *ticks = data;
    (*ticks)++;
    return true;
}

static void test_exec_async(void)
{
    tam_loop_t *l = tam_loop_new();
    assert(l != NULL);

    /* Invalid args. */
    const char *ok_argv[] = { "/bin/true", NULL };
    errno = 0;
    assert(tam_exec_start(NULL, ok_argv, NULL, on_exec_done, NULL) == NULL && errno == EINVAL);
    errno = 0;
    assert(tam_exec_start(l, NULL, NULL, on_exec_done, NULL) == NULL && errno == EINVAL);
    errno = 0;
    assert(tam_exec_start(l, ok_argv, NULL, NULL, NULL) == NULL && errno == EINVAL);
    tam_exec_opts_t bad_opts = { .input = NULL, .input_len = 5 };
    errno = 0;
    assert(tam_exec_start(l, ok_argv, &bad_opts, on_exec_done, NULL) == NULL && errno == EINVAL);
    tam_exec_finish(NULL);

    /* 1. Stdout + stderr capture while a timer keeps ticking (non-blocking!). */
    const char *slow_argv[] = {
        "/bin/sh", "-c", "sleep 0.06; printf 'out-ok'; printf 'err-ok' >&2; exit 5", NULL
    };
    exec_ctx_t c1 = { .quit_loop = l };
    int ticks = 0;
    int tid = tam_loop_timer(l, 15, count_ticks_timer, &ticks);
    assert(tid > 0);
    tam_exec_proc_t *p1 = tam_exec_start(l, slow_argv, NULL, on_exec_done, &c1);
    assert(p1 != NULL);
    assert(tam_loop_run(l) == 0);
    tam_loop_timer_cancel(l, tid);
    assert(c1.done == 1 && c1.exit_code == 5 && c1.error == 0);
    assert(!c1.timed_out && !c1.truncated);
    assert(c1.out_len == 6 && strcmp(c1.out, "out-ok") == 0);
    assert(c1.err_len == 6 && strcmp(c1.err, "err-ok") == 0);
    assert(ticks >= 2);
    tam_exec_finish(p1);
    exec_ctx_free(&c1);

    /* 2. Large stdin (> pipe buffer) + caller frees input immediately after start. */
    size_t big_len = 131072;
    char *big_in = malloc(big_len);
    assert(big_in != NULL);
    memset(big_in, 'Z', big_len);
    const char *cat_argv[] = { "/bin/cat", NULL };
    tam_exec_opts_t o2 = { .timeout_ms = 5000, .input = big_in, .input_len = big_len };
    exec_ctx_t c2 = { .quit_loop = l };
    tam_exec_proc_t *p2 = tam_exec_start(l, cat_argv, &o2, on_exec_done, &c2);
    assert(p2 != NULL);
    /* Overwrite and free caller buffer immediately: tam_exec_start copied it. */
    memset(big_in, 'X', big_len);
    free(big_in);
    assert(tam_loop_run(l) == 0);
    assert(c2.done == 1 && c2.exit_code == 0 && c2.out_len == big_len);
    assert(c2.out[0] == 'Z' && c2.out[big_len - 1] == 'Z');
    tam_exec_finish(p2);
    exec_ctx_free(&c2);

    /* 3. Early child exit with large stdin (must not kill caller with SIGPIPE). */
    char *pipe_in = malloc(big_len);
    assert(pipe_in != NULL);
    memset(pipe_in, 'Q', big_len);
    tam_exec_opts_t o3 = { .timeout_ms = 5000, .input = pipe_in, .input_len = big_len };
    exec_ctx_t c3 = { .quit_loop = l };
    tam_exec_proc_t *p3 = tam_exec_start(l, ok_argv, &o3, on_exec_done, &c3);
    free(pipe_in);
    assert(p3 != NULL);
    assert(tam_loop_run(l) == 0);
    assert(c3.done == 1 && c3.exit_code == 0);
    tam_exec_finish(p3);
    exec_ctx_free(&c3);

    /* 4. Missing binary -> ENOENT, exit_code 127. */
    const char *miss_argv[] = { "/nonexistent/tam-exec-async-missing", NULL };
    exec_ctx_t c4 = { .quit_loop = l };
    tam_exec_proc_t *p4 = tam_exec_start(l, miss_argv, NULL, on_exec_done, &c4);
    assert(p4 != NULL);
    assert(tam_loop_run(l) == 0);
    assert(c4.done == 1 && c4.exit_code == 127 && c4.error == ENOENT);
    tam_exec_finish(p4);
    exec_ctx_free(&c4);

    /* 5. Deadline timeout kills process group, sets timed_out and exit_code -1. */
    const char *hang_argv[] = { "/bin/sh", "-c", "sleep 10 & sleep 10", NULL };
    tam_exec_opts_t o5 = { .timeout_ms = 80 };
    exec_ctx_t c5 = { .quit_loop = l };
    tam_exec_proc_t *p5 = tam_exec_start(l, hang_argv, &o5, on_exec_done, &c5);
    assert(p5 != NULL);
    assert(tam_loop_run(l) == 0);
    assert(c5.done == 1 && c5.timed_out && c5.exit_code == -1);
    tam_exec_finish(p5);
    exec_ctx_free(&c5);

    /* 6. Output cap -> truncated, exit_code -1, partial output kept. */
    const char *yes_argv[] = {
        "/bin/sh", "-c",
        "while printf '0123456789abcdef0123456789abcdef\\n'; do :; done", NULL
    };
    tam_exec_opts_t o6 = { .timeout_ms = 5000, .max_output = 4096 };
    exec_ctx_t c6 = { .quit_loop = l };
    tam_exec_proc_t *p6 = tam_exec_start(l, yes_argv, &o6, on_exec_done, &c6);
    assert(p6 != NULL);
    assert(tam_loop_run(l) == 0);
    assert(c6.done == 1 && c6.truncated && c6.exit_code == -1 && c6.out_len == 4096);
    tam_exec_finish(p6);
    exec_ctx_free(&c6);

    /* 7. Early cancellation via tam_exec_finish() suppresses callback. */
    const char *sleep_argv[] = { "/bin/sleep", "10", NULL };
    exec_ctx_t c7 = {0};
    tam_exec_proc_t *p7 = tam_exec_start(l, sleep_argv, NULL, on_exec_done, &c7);
    assert(p7 != NULL);
    assert(tam_loop_iterate(l, 15) == 0);
    tam_exec_finish(p7);
    assert(tam_loop_iterate(l, 15) == 0);
    assert(c7.done == 0);

    /* 8. Calling tam_exec_finish() from inside on_done is safe. */
    tam_exec_proc_t *p8 = NULL;
    exec_ctx_t c8 = { .finish_in_cb = &p8, .quit_loop = l };
    p8 = tam_exec_start(l, ok_argv, NULL, on_exec_done, &c8);
    assert(p8 != NULL);
    assert(tam_loop_run(l) == 0);
    assert(c8.done == 1 && p8 == NULL);
    exec_ctx_free(&c8);

    tam_loop_free(l);
}

/* --- Clean child signal masks (tam_exec_start, tam_proc) ---------------- */

/* A child that something else reaps still gets its one callback, with
 * status -1, and tam_exec_start / tam_exec / tam_spawn_detached finish
 * promptly under SIGCHLD = SIG_IGN instead of waiting for the deadline and
 * signalling a pid that may have been reused (B3). */
static void test_child_reaped_elsewhere(void)
{
    tam_loop_t *l = tam_loop_new();
    assert(l != NULL);

    /* Not our child: its exit could never be collected. */
    errno = 0;
    assert(tam_loop_add_child(l, 1, on_child_dummy, NULL) == -1 && errno == ECHILD);

    pid_t p = fork();
    assert(p >= 0);
    if (p == 0)
        _exit(9);
    child_ctx_t c = {0};
    assert(tam_loop_add_child(l, p, on_child_record, &c) == 0);
    int st = 0;
    assert(waitpid(p, &st, 0) == p);
    for (int i = 0; i < 20 && c.hits == 0; i++)
        assert(tam_loop_iterate(l, 100) == 0);
    assert(c.hits == 1 && c.pid == p && c.status == -1);

    struct sigaction ign, old;
    memset(&ign, 0, sizeof(ign));
    ign.sa_handler = SIG_IGN;
    sigemptyset(&ign.sa_mask);
    assert(sigaction(SIGCHLD, &ign, &old) == 0);

    const char *argv[] = { "/bin/sh", "-c", "printf hi", NULL };
    tam_exec_opts_t opts = { .timeout_ms = 10000 };
    exec_ctx_t ec = { .quit_loop = l };
    int64_t t0 = tam_monotonic_ms();
    tam_exec_proc_t *pr = tam_exec_start(l, argv, &opts, on_exec_done, &ec);
    assert(pr != NULL);
    assert(tam_loop_run(l) == 0);
    assert(tam_monotonic_ms() - t0 < 5000);
    assert(ec.done == 1 && !ec.timed_out && ec.error == ECHILD && ec.exit_code == -1);
    assert(ec.out_len == 2 && strcmp(ec.out, "hi") == 0);
    tam_exec_finish(pr);
    exec_ctx_free(&ec);

    t0 = tam_monotonic_ms();
    tam_exec_result_t r = tam_exec_opts(argv, &opts);
    assert(tam_monotonic_ms() - t0 < 5000);
    assert(!r.timed_out && r.error == ECHILD && r.exit_code == -1);
    assert(strcmp(r.stdout_buf, "hi") == 0);
    tam_exec_result_free(&r);

    const char *t[] = { "/bin/true", NULL };
    assert(tam_spawn_detached(t) == 0);

    assert(sigaction(SIGCHLD, &old, NULL) == 0);
    tam_loop_free(l);
}

static void test_child_clean_sigmask(void)
{
    sigset_t blk, old;
    sigemptyset(&blk);
    sigaddset(&blk, SIGUSR1);
    sigaddset(&blk, SIGUSR2);
    assert(sigprocmask(SIG_BLOCK, &blk, &old) == 0);

    /* 1. tam_exec_start child sees SigBlk == 0. */
    tam_loop_t *l = tam_loop_new();
    assert(l != NULL);
    const char *chk_argv[] = {
        "/bin/sh", "-c", "grep '^SigBlk:' /proc/self/status", NULL
    };
    exec_ctx_t c = { .quit_loop = l };
    tam_exec_proc_t *p = tam_exec_start(l, chk_argv, NULL, on_exec_done, &c);
    assert(p != NULL);
    assert(tam_loop_run(l) == 0);
    assert(c.done == 1 && c.exit_code == 0);
    assert(c.out != NULL && strncmp(c.out, "SigBlk:\t0000000000000000", 24) == 0);
    tam_exec_finish(p);
    exec_ctx_free(&c);
    tam_loop_free(l);

    /* 2. tam_run_foreground child sees SigBlk == 0. */
    const char *fg_argv[] = {
        "/bin/sh", "-c",
        "grep -q '^SigBlk:[[:space:]]*0000000000000000$' /proc/self/status", NULL
    };
    int rc = -1;
    assert(tam_run_foreground(fg_argv, &rc) == 0 && rc == 0);

    /* 3. tam_spawn_detached child sees SigBlk == 0. */
    char tmp[] = "/tmp/libtam-sigmask-XXXXXX";
    int fd = mkstemp(tmp);
    assert(fd >= 0);
    close(fd);
    char cmd[256];
    snprintf(cmd, sizeof(cmd),
             "grep '^SigBlk:' /proc/self/status > '%s'", tmp);
    const char *det_argv[] = { "/bin/sh", "-c", cmd, NULL };
    assert(tam_spawn_detached(det_argv) == 0);
    char *got = NULL;
    size_t glen = 0;
    for (int i = 0; i < 40; i++) {
        free(got);
        got = tam_fs_read(tmp, 4096, &glen);
        if (got != NULL && glen >= 24)
            break;
        sleep_ms(10);
    }
    unlink(tmp);
    assert(got != NULL && strncmp(got, "SigBlk:\t0000000000000000", 24) == 0);
    free(got);

    assert(sigprocmask(SIG_SETMASK, &old, NULL) == 0);
}

int main(void)
{
    test_invalid_args();
    test_fd_watches();
    test_timers();
    test_cached_now();
    test_jobs();
    test_mutation_during_dispatch();
    test_growth_beyond_32();
    test_eintr_retry();
    test_run_and_quit();
    test_idle_cpu();
    test_signals();
    test_signal_thread_rule();
    test_tty_coexistence();
    test_children();
    test_exec_async();
    test_child_reaped_elsewhere();
    test_child_clean_sigmask();

    printf("test_loop: passed\n");
    return 0;
}
