/* Out-of-memory fault-injection harness for libtam.
 *
 * Linked with -Wl,--wrap=malloc -Wl,--wrap=calloc -Wl,--wrap=realloc
 * -Wl,--wrap=strdup -Wl,--wrap=strndup under ASan/UBSan. For each covered
 * operation, fails the Nth allocation for N = 1, 2, ... until the operation
 * succeeds without triggering OOM, checking every failed run for a clean
 * error return, intact caller state, and zero leaks. */
#include "tam.h"
#include "tam_pager.h"
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

void *__real_malloc(size_t size);
void *__real_calloc(size_t nmemb, size_t size);
void *__real_realloc(void *ptr, size_t size);
char *__real_strdup(const char *s);
char *__real_strndup(const char *s, size_t n);

static int oom_armed = 0;
static size_t oom_remaining = 0;
static int oom_triggered = 0;

static int oom_fail_now(void) {
    if (!oom_armed) return 0;
    if (oom_remaining == 0) {
        oom_triggered = 1;
        errno = ENOMEM;
        return 1;
    }
    oom_remaining--;
    return 0;
}

void *__wrap_malloc(size_t size) {
    if (oom_fail_now()) return NULL;
    return __real_malloc(size);
}

void *__wrap_calloc(size_t nmemb, size_t size) {
    if (oom_fail_now()) return NULL;
    return __real_calloc(nmemb, size);
}

void *__wrap_realloc(void *ptr, size_t size) {
    if (oom_fail_now()) return NULL;
    return __real_realloc(ptr, size);
}

char *__wrap_strdup(const char *s) {
    if (oom_fail_now()) return NULL;
    return __real_strdup(s);
}

char *__wrap_strndup(const char *s, size_t n) {
    if (oom_fail_now()) return NULL;
    return __real_strndup(s, n);
}

static void oom_arm(size_t fail_on_call) {
    oom_remaining = fail_on_call - 1;
    oom_triggered = 0;
    oom_armed = 1;
}

static void oom_disarm(void) {
    oom_armed = 0;
}

/* Run fn(ctx) with OOM injected on call 1, 2, ... until it completes without
 * triggering OOM. fn returns 1 if the operation succeeded, 0 if it failed
 * cleanly. Asserts that at least one allocation was reached and that every
 * triggered run failed cleanly. */
typedef int (*oom_case_fn)(void *ctx);

static size_t total_injections = 0;

static void run_oom_case(const char *name, oom_case_fn fn, void *ctx) {
    size_t fail_at = 0;
    for (size_t n = 1; n <= 512; n++) {
        oom_arm(n);
        int ok = fn(ctx);
        int hit = oom_triggered;
        oom_disarm();
        if (hit) {
            if (ok) {
                fprintf(stderr, "oom: %s succeeded despite OOM at call %zu\n", name, n);
                abort();
            }
            fail_at = n;
            total_injections++;
        } else {
            if (!ok) {
                fprintf(stderr, "oom: %s failed without OOM at call %zu (errno=%d)\n",
                        name, n, errno);
                abort();
            }
            if (fail_at == 0) {
                fprintf(stderr, "oom: %s never performed a wrapped allocation\n", name);
                abort();
            }
            return;
        }
    }
    fprintf(stderr, "oom: %s exceeded 512 allocations\n", name);
    abort();
}

/* --- tam_str ------------------------------------------------------------ */

static int case_str_new_dup(void *ctx) {
    (void)ctx;
    tam_str_t s = tam_str_new("hello");
    if (!s) return 0;
    tam_str_t d = tam_str_dup(s);
    if (!d) {
        assert(strcmp(s, "hello") == 0);
        tam_str_free(s);
        return 0;
    }
    assert(strcmp(d, "hello") == 0);
    tam_str_free(d);
    tam_str_free(s);
    return 1;
}

static int case_str_appends(void *ctx) {
    (void)ctx;
    oom_disarm();
    tam_str_t s = tam_str_new("init");
    assert(s != NULL);
    oom_armed = 1;

    /* Force growth across cat, cat_len, cat_printf, and json helpers. */
    const char *chunk = "0123456789abcdef0123456789abcdef";
    tam_str_t next = tam_str_cat(s, chunk);
    if (!next) {
        assert(strcmp(s, "init") == 0);
        assert(tam_str_len(s) == 4);
        tam_str_free(s);
        return 0;
    }
    s = next;

    size_t len_before = tam_str_len(s);
    next = tam_str_cat_printf(s, "-%s-%s-%d", chunk, chunk, 42);
    if (!next) {
        assert(tam_str_len(s) == len_before);
        assert(strncmp(s, "init", 4) == 0);
        tam_str_free(s);
        return 0;
    }
    s = next;

    len_before = tam_str_len(s);
    next = tam_str_cat_json_kv(s, "key", "val\"with\\escapes\nand\tmore_text_to_grow_buffer");
    if (!next) {
        assert(tam_str_len(s) == len_before);
        tam_str_free(s);
        return 0;
    }
    s = next;

    tam_str_free(s);
    return 1;
}

/* --- tam_fs_read & tam_fd_read_all -------------------------------------- */

static int case_fs_read(void *ctx) {
    const char *path = ctx;
    size_t len = 999999;
    char *data = tam_fs_read(path, 65536, &len);
    if (!data) return 0;
    assert(len == 12000);
    assert(data[0] == 'A' && data[len - 1] == 'A');
    free(data);
    return 1;
}

static int case_fd_read_all(void *ctx) {
    const char *path = ctx;
    oom_disarm();
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    assert(fd >= 0);
    oom_armed = 1;

    size_t len = 0;
    char *data = tam_fd_read_all(fd, 65536, &len);
    oom_disarm();
    close(fd);
    if (!data) return 0;
    assert(len == 12000);
    free(data);
    return 1;
}

/* --- tam_exec ----------------------------------------------------------- */

static int case_exec(void *ctx) {
    (void)ctx;
    const char *argv[] = {
        "/bin/sh", "-c",
        "i=0; while [ $i -lt 200 ]; do printf '0123456789abcdef0123456789abcdef\\n'; i=$((i+1)); done; printf 'err\\n' >&2",
        NULL
    };
    tam_exec_result_t r = tam_exec(argv, 5000);
    if (r.error != 0) {
        assert(r.error == ENOMEM);
        tam_exec_result_free(&r);
        return 0;
    }
    assert(r.exit_code == 0);
    assert(r.stdout_buf != NULL && r.stdout_len == 200 * 33);
    assert(r.stderr_buf != NULL && strcmp(r.stderr_buf, "err\n") == 0);
    tam_exec_result_free(&r);
    return 1;
}

/* --- tam_ini ------------------------------------------------------------ */

static int ini_cb(void *user, const char *sec, const char *name, const char *val) {
    int *count = user;
    (void)sec; (void)name; (void)val;
    (*count)++;
    return 0;
}

static int case_ini_string(void *ctx) {
    (void)ctx;
    int count = 0;
    int rc = tam_ini_parse_string("[sec]\na = 1\nb = 2\n", ini_cb, &count);
    if (rc < 0) return 0;
    assert(rc == 0 && count == 2);
    return 1;
}

static int case_ini_file(void *ctx) {
    const char *path = ctx;
    int count = 0;
    int rc = tam_ini_parse_file(path, ini_cb, &count);
    if (rc < 0) return 0;
    assert(rc == 0 && count == 2);
    return 1;
}

/* --- tam_rec ------------------------------------------------------------ */

static int rec_cb(void *user, size_t line, int format, char **fields, size_t nfields) {
    int *count = user;
    (void)line; (void)format; (void)fields; (void)nfields;
    (*count)++;
    return 0;
}

static int case_rec_parse(void *ctx) {
    (void)ctx;
    const char *doc =
        "format 1\n"
        "alpha beta gamma\n"
        "short x\n"
        "long_record_name_0123456789abcdef0123456789abcdef0123456789abcdef tail value here\n";
    int count = 0;
    tam_rec_error_t err = {0};
    int rc = tam_rec_parse(doc, strlen(doc), 4, 2, rec_cb, &count, &err);
    if (rc < 0) return 0;
    assert(rc == 0 && count == 3);
    return 1;
}

static int case_rec_cat(void *ctx) {
    (void)ctx;
    oom_disarm();
    tam_str_t s = tam_str_new("format 1\n");
    assert(s != NULL);
    size_t orig_len = tam_str_len(s);
    oom_armed = 1;

    const char *fields[] = { "one", "two", "three four five six seven eight nine ten" };
    tam_str_t next = tam_rec_cat(s, fields, 3);
    if (!next) {
        assert(tam_str_len(s) == orig_len);
        assert(strcmp(s, "format 1\n") == 0);
        tam_str_free(s);
        return 0;
    }
    tam_str_free(next);
    return 1;
}

/* --- tam_path & tam_xdg ------------------------------------------------- */

static int case_path(void *ctx) {
    (void)ctx;
    char *p = tam_path_join("/var/lib", "tamlinux");
    if (!p) return 0;
    char *u = tam_path_join_under(p, "a/b/c");
    free(p);
    if (!u) return 0;
    assert(strcmp(u, "/var/lib/tamlinux/a/b/c") == 0);
    free(u);
    return 1;
}

static int xdg_visit(const char *dir, void *user) {
    int *n = user;
    (void)dir;
    (*n)++;
    return 0;
}

static int case_xdg(void *ctx) {
    (void)ctx;
    char *base = tam_xdg_base(TAM_XDG_STATE);
    if (!base) return 0;
    free(base);

    char *p = tam_xdg_path(TAM_XDG_STATE, "oomtest", "state.rec", true);
    if (!p) return 0;
    free(p);

    int visited = 0;
    if (tam_xdg_search(TAM_XDG_DATA, xdg_visit, &visited) != 0) return 0;
    assert(visited >= 1);

    char *rt = tam_runtime_dir("oomtest");
    if (!rt) return 0;
    free(rt);
    return 1;
}

/* --- newly heap-allocated buffers (0.16.0) ------------------------------ */

static int case_sha256_file(void *ctx) {
    const char *path = ctx;
    uint8_t digest[TAM_SHA256_LEN];
    if (tam_sha256_file(path, digest) != 0) return 0;
    return 1;
}

static int case_uri_resolve(void *ctx) {
    (void)ctx;
    char out[256];
    char frag[64];
    if (tam_uri_resolve_local("/tmp/base/doc.md", "sub%20dir/file.md#top",
                              out, sizeof out, frag, sizeof frag) != 0) {
        return 0;
    }
    assert(strcmp(out, "/tmp/base/sub dir/file.md") == 0);
    assert(strcmp(frag, "top") == 0);
    return 1;
}

static int case_reallocarray(void *ctx) {
    (void)ctx;
    uint32_t *a = tam_reallocarray(NULL, 4, sizeof *a);
    if (!a) {
        assert(errno == ENOMEM);
        return 0;
    }
    for (uint32_t i = 0; i < 4; i++) a[i] = i + 10;
    uint32_t *b = tam_reallocarray(a, 64, sizeof *a);
    if (!b) {
        assert(errno == ENOMEM);
        for (uint32_t i = 0; i < 4; i++) assert(a[i] == i + 10);
        free(a);
        return 0;
    }
    for (uint32_t i = 0; i < 4; i++) assert(b[i] == i + 10);
    free(b);
    return 1;
}

static int case_parse_f64_long(void *ctx) {
    (void)ctx;
    char buf[160];
    memcpy(buf, "3.25", 4);
    memset(buf + 4, '0', 150);
    double val = -99.5;
    if (tam_parse_f64(buf, 154, TAM_PARSE_NONE, &val) != 0) {
        assert(errno == ENOMEM);
        assert(val == -99.5);
        return 0;
    }
    assert(val == 3.25);
    return 1;
}

/* --- tam_loop growth (0.18.0) ------------------------------------------- */

static void oom_fd_cb(int fd, unsigned ev, void *data) {
    (void)fd;
    (void)ev;
    (*(int *)data)++;
}

static bool oom_timer_cb(void *data) {
    (*(int *)data)++;
    return false;
}

static void oom_job_cb(void *data) {
    (*(int *)data)++;
}

static int case_loop_growth(void *ctx) {
    (void)ctx;
    tam_loop_t *l = tam_loop_new();
    if (!l) {
        assert(errno == ENOMEM);
        return 0;
    }

    int fd_hits = 0;
    /* Grow fd table from 0 -> 8 -> 16. */
    for (int i = 0; i < 12; i++) {
        if (tam_loop_watch(l, i, TAM_FD_READ, oom_fd_cb, &fd_hits) != 0) {
            assert(errno == ENOMEM);
            /* Existing watches must still be cleanly unwatchable. */
            for (int j = 0; j < i; j++) tam_loop_unwatch(l, j);
            tam_loop_free(l);
            return 0;
        }
    }

    int timer_hits = 0;
    /* Grow timer table from 0 -> 8 -> 16. */
    for (int i = 0; i < 12; i++) {
        if (tam_loop_timer(l, 0, oom_timer_cb, &timer_hits) < 0) {
            assert(errno == ENOMEM);
            tam_loop_free(l);
            return 0;
        }
    }

    int job_hits[12];
    memset(job_hits, 0, sizeof(job_hits));
    /* Grow job table from 0 -> 8 -> 16. */
    for (int i = 0; i < 12; i++) {
        if (tam_loop_defer(l, oom_job_cb, &job_hits[i]) != 0) {
            assert(errno == ENOMEM);
            tam_loop_free(l);
            return 0;
        }
    }

    /* Cleanly remove watches and run one zero-allocation dispatch pass. */
    for (int i = 0; i < 12; i++) tam_loop_unwatch(l, i);
    assert(tam_loop_iterate(l, 0) == 0);
    assert(timer_hits == 12);
    for (int i = 0; i < 12; i++) assert(job_hits[i] == 1);

    tam_loop_free(l);
    return 1;
}

/* --- tam_loop signals, children, and tam_exec_start (0.18.1) ------------ */

static void oom_sig_cb(int signo, void *data) {
    (void)signo;
    (*(int *)data)++;
}

static void oom_child_cb(pid_t pid, int status, void *data) {
    (void)pid;
    (void)status;
    (*(int *)data)++;
}

static int case_loop_sig_child(void *ctx) {
    (void)ctx;
    oom_disarm();
    sigset_t set, old;
    sigemptyset(&set);
    sigaddset(&set, SIGUSR1);
    sigaddset(&set, SIGUSR2);
    assert(sigprocmask(SIG_BLOCK, &set, &old) == 0);
    pid_t pid = fork();
    assert(pid >= 0);
    if (pid == 0) _exit(0);
    oom_armed = 1;

    tam_loop_t *l = tam_loop_new();
    if (!l) {
        oom_disarm();
        int st = 0;
        waitpid(pid, &st, 0);
        sigprocmask(SIG_SETMASK, &old, NULL);
        return 0;
    }

    int sig_hits = 0;
    if (tam_loop_add_signal(l, SIGUSR1, oom_sig_cb, &sig_hits) < 0 ||
        tam_loop_add_signal(l, SIGUSR2, oom_sig_cb, &sig_hits) < 0) {
        assert(errno == ENOMEM);
        oom_disarm();
        tam_loop_free(l);
        int st = 0;
        waitpid(pid, &st, 0);
        sigprocmask(SIG_SETMASK, &old, NULL);
        return 0;
    }

    int ch_hits = 0;
    if (tam_loop_add_child(l, pid, oom_child_cb, &ch_hits) < 0) {
        assert(errno == ENOMEM);
        oom_disarm();
        tam_loop_free(l);
        int st = 0;
        waitpid(pid, &st, 0);
        sigprocmask(SIG_SETMASK, &old, NULL);
        return 0;
    }

    oom_disarm();
    for (int i = 0; i < 20 && ch_hits == 0; i++)
        assert(tam_loop_iterate(l, 100) == 0);
    assert(ch_hits == 1);
    tam_loop_free(l);
    sigprocmask(SIG_SETMASK, &old, NULL);
    return 1;
}

typedef struct {
    int        done;
    int        error;
    int        exit_code;
    size_t     out_len;
    tam_loop_t *loop;
} oom_exec_ctx_t;

static void oom_exec_done(tam_exec_result_t *res, void *data) {
    oom_exec_ctx_t *c = data;
    c->done = 1;
    c->error = res->error;
    c->exit_code = res->exit_code;
    c->out_len = res->stdout_len;
    tam_loop_quit(c->loop, 0);
}

static int case_exec_async(void *ctx) {
    const bool *wipe = ctx;
    oom_disarm();
    tam_loop_t *l = tam_loop_new();
    assert(l != NULL);
    oom_armed = 1;

    const char *argv[] = {
        "/bin/sh", "-c",
        "i=0; while [ $i -lt 200 ]; do printf '0123456789abcdef0123456789abcdef\\n'; i=$((i+1)); done",
        NULL
    };
    const char in_data[] = "hello";
    tam_exec_opts_t opts = { .timeout_ms = 5000, .input = in_data, .input_len = 5,
                             .wipe = *wipe };
    oom_exec_ctx_t c = { .loop = l };
    tam_exec_proc_t *p = tam_exec_start(l, argv, &opts, oom_exec_done, &c);
    if (!p) {
        assert(errno == ENOMEM);
        oom_disarm();
        tam_loop_free(l);
        return 0;
    }

    assert(tam_loop_run(l) == 0);
    oom_disarm();
    tam_exec_finish(p);
    tam_loop_free(l);

    if (c.error != 0) {
        assert(c.error == ENOMEM);
        assert(c.exit_code == -1);
        return 0;
    }
    assert(c.done == 1 && c.exit_code == 0 && c.out_len == 200 * 33);
    return 1;
}

/* --- tam_watch ---------------------------------------------------------- */

static void oom_watch_cb(int id, unsigned events, void *data) {
    (void)id; (void)events; (void)data;
}

static int case_watch_growth(void *ctx) {
    const char *dir = ctx;
    oom_disarm();
    tam_loop_t *l = tam_loop_new();
    assert(l != NULL);
    oom_armed = 1;

    tam_watch_t *w = tam_watch_new(l, 32);
    if (!w) {
        assert(errno == ENOMEM);
        oom_disarm();
        tam_loop_free(l);
        return 0;
    }

    /* Add 10 watches across subdirs to trigger both watches and wds growth
     * past TAM_WATCH_INIT_CAP (8). */
    for (int i = 0; i < 10; i++) {
        char path[256];
        snprintf(path, sizeof(path), "%s/w%d/file.ini", dir, i);
        if (tam_watch_add_file(w, path, oom_watch_cb, NULL) < 0) {
            assert(errno == ENOMEM);
            oom_disarm();
            tam_watch_free(w);
            tam_loop_free(l);
            return 0;
        }
    }

    if (tam_watch_add_dir(w, dir, oom_watch_cb, NULL) < 0) {
        assert(errno == ENOMEM);
        oom_disarm();
        tam_watch_free(w);
        tam_loop_free(l);
        return 0;
    }

    oom_disarm();
    tam_watch_free(w);
    tam_loop_free(l);
    return 1;
}

/* --- tam_arena ---------------------------------------------------------- */

static int case_arena_growth(void *ctx) {
    (void)ctx;
    tam_arena_t *a = tam_arena_new(64);
    if (!a) {
        assert(errno == ENOMEM);
        return 0;
    }

    char *first = tam_arena_strdup(a, "keep-me");
    if (!first) {
        assert(errno == ENOMEM);
        oom_disarm();
        tam_arena_free(a);
        return 0;
    }

    tam_arena_mark_t m = tam_arena_mark(a);

    void *z = tam_arena_alloc_zero(a, 80);
    if (!z) {
        assert(errno == ENOMEM);
        assert(strcmp(first, "keep-me") == 0);
        oom_disarm();
        tam_arena_free(a);
        return 0;
    }

    char *s = tam_arena_strndup(a, "overflow-block-string", 16);
    if (!s) {
        assert(errno == ENOMEM);
        assert(strcmp(first, "keep-me") == 0);
        oom_disarm();
        tam_arena_free(a);
        return 0;
    }

    void *d = tam_arena_dup(a, "0123456789abcdef", 16);
    if (!d) {
        assert(errno == ENOMEM);
        assert(strcmp(first, "keep-me") == 0);
        oom_disarm();
        tam_arena_free(a);
        return 0;
    }

    tam_arena_rewind(a, m);
    assert(strcmp(first, "keep-me") == 0);

    void *after = tam_arena_alloc(a, 128);
    if (!after) {
        assert(errno == ENOMEM);
        assert(strcmp(first, "keep-me") == 0);
        oom_disarm();
        tam_arena_free(a);
        return 0;
    }

    oom_disarm();
    tam_arena_free(a);
    return 1;
}

/* --- tam_vec ------------------------------------------------------------ */

static int case_vec_growth(void *ctx) {
    (void)ctx;
    tam_vec_t v = TAM_VEC_INIT(int);

    for (int i = 0; i < 20; i++) {
        if (TAM_VEC_PUSH(&v, int, i) < 0) {
            assert(errno == ENOMEM);
            assert(v.len == (size_t)i);
            for (int j = 0; j < i; j++) {
                assert(*TAM_VEC_GET(&v, int, (size_t)j) == j);
            }
            oom_disarm();
            tam_vec_free(&v);
            return 0;
        }
    }

    int extra[12] = { 100, 101, 102, 103, 104, 105, 106, 107, 108, 109, 110, 111 };
    if (tam_vec_extend(&v, extra, 12) < 0) {
        assert(errno == ENOMEM);
        assert(v.len == 20);
        assert(*TAM_VEC_GET(&v, int, 19) == 19);
        oom_disarm();
        tam_vec_free(&v);
        return 0;
    }

    int ins = -1;
    if (tam_vec_insert(&v, 0, &ins) < 0) {
        assert(errno == ENOMEM);
        assert(v.len == 32);
        oom_disarm();
        tam_vec_free(&v);
        return 0;
    }

    if (tam_vec_resize(&v, 80) < 0) {
        assert(errno == ENOMEM);
        assert(v.len == 33);
        oom_disarm();
        tam_vec_free(&v);
        return 0;
    }

    assert(tam_vec_resize(&v, 10) == 0);
    if (tam_vec_shrink(&v) < 0) {
        assert(errno == ENOMEM);
        assert(v.len == 10);
        assert(*TAM_VEC_GET(&v, int, 0) == -1);
        oom_disarm();
        tam_vec_free(&v);
        return 0;
    }

    oom_disarm();
    tam_vec_free(&v);
    return 1;
}

/* --- tam_map ------------------------------------------------------------ */

static int case_map_growth(void *ctx) {
    (void)ctx;
    tam_map_t *m = tam_map_new_seeded(0, 0x0102030405060708ULL, 0x1112131415161718ULL);
    if (!m) {
        assert(errno == ENOMEM);
        return 0;
    }

    for (uintptr_t i = 0; i < 20; i++) {
        char key[32];
        snprintf(key, sizeof(key), "key-%zu", (size_t)i);
        if (tam_map_put_cstr(m, key, (void *)(i + 1u), NULL) < 0) {
            assert(errno == ENOMEM);
            assert(tam_map_len(m) == (size_t)i);
            for (uintptr_t j = 0; j < i; j++) {
                char prev_key[32];
                snprintf(prev_key, sizeof(prev_key), "key-%zu", (size_t)j);
                void *v = NULL;
                assert(tam_map_get_cstr(m, prev_key, &v) == true);
                assert(v == (void *)(j + 1u));
            }
            oom_disarm();
            tam_map_free(m);
            return 0;
        }
    }

    if (tam_map_reserve(m, 100) < 0) {
        assert(errno == ENOMEM);
        assert(tam_map_len(m) == 20);
        void *v = NULL;
        assert(tam_map_get_cstr(m, "key-0", &v) == true && v == (void *)1u);
        oom_disarm();
        tam_map_free(m);
        return 0;
    }

    oom_disarm();
    tam_map_free(m);
    return 1;
}

static int case_json_strings(void *ctx) {
    (void)ctx;
    const char *doc =
        "{\"plain\":\"hello world\",\"escaped\":\"line1\\n\\u0041\\uD834\\uDD1E\"}";
    tam_arena_t *a = tam_arena_new(64);
    if (!a) {
        assert(errno == ENOMEM);
        return 0;
    }

    tam_json_t j;
    assert(tam_json_init(&j, doc, strlen(doc), NULL) == 0);
    assert(tam_json_next(&j) == TAM_JSON_OBJECT_START);

    for (int i = 0; i < 2; i++) {
        assert(tam_json_next(&j) == TAM_JSON_KEY);
        tam_sv_t ksv = TAM_SV_LIT("untouched");
        if (tam_json_string_arena(&j, a, &ksv) < 0) {
            assert(errno == ENOMEM);
            assert(tam_sv_eq(ksv, TAM_SV_LIT("untouched")));
            oom_disarm();
            tam_arena_free(a);
            return 0;
        }

        assert(tam_json_next(&j) == TAM_JSON_STRING);
        size_t dlen = 0;
        char *dup = tam_json_string_dup(&j, &dlen);
        if (!dup) {
            assert(errno == ENOMEM);
            oom_disarm();
            tam_arena_free(a);
            return 0;
        }
        free(dup);

        tam_sv_t vsv = TAM_SV_LIT("untouched");
        if (tam_json_string_arena(&j, a, &vsv) < 0) {
            assert(errno == ENOMEM);
            assert(tam_sv_eq(vsv, TAM_SV_LIT("untouched")));
            oom_disarm();
            tam_arena_free(a);
            return 0;
        }
    }

    assert(tam_json_next(&j) == TAM_JSON_OBJECT_END);
    assert(tam_json_next(&j) == TAM_JSON_END);
    oom_disarm();
    tam_arena_free(a);
    return 1;
}

int main(void) {
    char tmpdir[] = "/tmp/libtam-oom-XXXXXX";
    assert(mkdtemp(tmpdir) != NULL);

    /* Prepare test files with wrapping disarmed. */
    char bigpath[256];
    snprintf(bigpath, sizeof bigpath, "%s/big.bin", tmpdir);
    int fd = open(bigpath, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    assert(fd >= 0);
    char chunk[1000];
    memset(chunk, 'A', sizeof chunk);
    for (int i = 0; i < 12; i++) assert(write(fd, chunk, sizeof chunk) == (ssize_t)sizeof chunk);
    close(fd);

    char inipath[256];
    snprintf(inipath, sizeof inipath, "%s/test.ini", tmpdir);
    fd = open(inipath, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    assert(fd >= 0);
    const char *ini_text = "[sec]\na = 1\nb = 2\n";
    assert(write(fd, ini_text, strlen(ini_text)) == (ssize_t)strlen(ini_text));
    close(fd);

    char rtdir[256];
    snprintf(rtdir, sizeof rtdir, "%s/rt", tmpdir);
    assert(mkdir(rtdir, 0700) == 0);

    for (int i = 0; i < 10; i++) {
        char wdir[256];
        snprintf(wdir, sizeof wdir, "%s/w%d", tmpdir, i);
        assert(mkdir(wdir, 0700) == 0);
    }

    setenv("XDG_STATE_HOME", tmpdir, 1);
    setenv("XDG_DATA_HOME", tmpdir, 1);
    setenv("XDG_DATA_DIRS", "/usr/share:/usr/local/share", 1);
    setenv("XDG_RUNTIME_DIR", rtdir, 1);

    run_oom_case("tam_str_new_dup", case_str_new_dup, NULL);
    run_oom_case("tam_str_appends", case_str_appends, NULL);
    run_oom_case("tam_fs_read", case_fs_read, bigpath);
    run_oom_case("tam_fd_read_all", case_fd_read_all, bigpath);
    run_oom_case("tam_exec", case_exec, NULL);
    run_oom_case("tam_ini_parse_string", case_ini_string, NULL);
    run_oom_case("tam_ini_parse_file", case_ini_file, inipath);
    run_oom_case("tam_rec_parse", case_rec_parse, NULL);
    run_oom_case("tam_rec_cat", case_rec_cat, NULL);
    run_oom_case("tam_path", case_path, NULL);
    run_oom_case("tam_xdg", case_xdg, NULL);
    run_oom_case("tam_sha256_file", case_sha256_file, bigpath);
    run_oom_case("tam_uri_resolve_local", case_uri_resolve, NULL);
    run_oom_case("tam_reallocarray", case_reallocarray, NULL);
    run_oom_case("tam_parse_f64_long", case_parse_f64_long, NULL);
    run_oom_case("tam_loop_growth", case_loop_growth, NULL);
    run_oom_case("tam_loop_sig_child", case_loop_sig_child, NULL);
    run_oom_case("tam_exec_async", case_exec_async, &(bool){ false });
    run_oom_case("tam_exec_async wiped", case_exec_async, &(bool){ true });
    run_oom_case("tam_watch_growth", case_watch_growth, tmpdir);
    run_oom_case("tam_arena_growth", case_arena_growth, NULL);
    run_oom_case("tam_vec_growth", case_vec_growth, NULL);
    run_oom_case("tam_map_growth", case_map_growth, NULL);
    run_oom_case("tam_json_strings", case_json_strings, NULL);

    /* Clean up temp tree. */
    int parent = open("/tmp", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    assert(parent >= 0);
    const char *leaf = strrchr(tmpdir, '/') + 1;
    assert(tam_fs_remove_tree(parent, leaf) == 0);
    close(parent);

    printf("oom: passed (%zu allocation failure points verified)\n", total_injections);
    return 0;
}
