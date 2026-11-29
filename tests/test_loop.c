#include "tam_loop.h"

#include <assert.h>
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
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

    printf("test_loop: passed\n");
    return 0;
}
