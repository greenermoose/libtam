/* Secrets must not stay in freed memory: tam_ini always wipes its copy of
 * the text, and tam_exec wipes what it held when opts.wipe is set.
 *
 * Linked with -Wl,--wrap=free -Wl,--wrap=realloc. While armed, every block
 * libtam gives back is searched for a marker first. */
#include "tam.h"

#include <assert.h>
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define MARK "s3cr3t-marker"

void __real_free(void *ptr);
void *__real_realloc(void *ptr, size_t size);

static bool armed;
static int leaks;     /* released blocks that still held the marker */
static int released;  /* released blocks in all */

static void look(const void *ptr)
{
    if (!armed || !ptr) return;
    released++;
    const char *p = ptr;
    size_t n = malloc_usable_size((void *)ptr), m = strlen(MARK);
    for (size_t i = 0; i + m <= n; i++) {
        if (memcmp(p + i, MARK, m) == 0) {
            leaks++;
            return;
        }
    }
}

void __wrap_free(void *ptr)
{
    look(ptr);
    __real_free(ptr);
}

/* A realloc that moves the block frees the old one without wiping it, and
 * whether it moves is up to the allocator: count each one. */
void *__wrap_realloc(void *ptr, size_t size)
{
    look(ptr);
    return __real_realloc(ptr, size);
}

static void arm(void)
{
    leaks = released = 0;
    armed = true;
}

static int disarm(void)
{
    armed = false;
    assert(released > 0);
    return leaks;
}

static int on_pair(void *user, const char *section, const char *name,
                   const char *value)
{
    (void)section; (void)name;
    assert(strstr(value, MARK) != NULL);
    return *(int *)user;
}

static void test_ini(void)
{
    static const char text[] = "[a]\nclient_secret = " MARK "\n";
    int go_on = 0, stop = 1;

    arm();
    assert(tam_ini_parse_string(text, on_pair, &go_on) == 0);
    assert(disarm() == 0);

    /* A handler that stops the parsing takes the other way out. */
    arm();
    assert(tam_ini_parse_string(text, on_pair, &stop) == 2);
    assert(disarm() == 0);

    char path[] = "/tmp/test_wipe_XXXXXX";
    int fd = mkstemp(path);
    assert(fd >= 0);
    assert(write(fd, text, sizeof(text) - 1) == (ssize_t)sizeof(text) - 1);
    close(fd);
    arm();
    assert(tam_ini_parse_file(path, on_pair, &go_on) == 0);
    assert(disarm() == 0);
    unlink(path);
}

/* Over 4 KiB on both streams, in pieces, so each buffer grows. */
static const char *const big[] = {
    "/bin/sh", "-c",
    "i=0; while [ $i -lt 1200 ]; do echo " MARK "; echo " MARK " >&2; "
    "i=$((i+1)); done", NULL
};
#define BIG_LEN (1200 * (sizeof(MARK)))

static void test_exec(void)
{
    tam_exec_opts_t opts = { .timeout_ms = 10000, .wipe = true };
    arm();
    tam_exec_result_t r = tam_exec_opts(big, &opts);
    assert(r.exit_code == 0 && r.error == 0);
    assert(r.stdout_len == BIG_LEN && r.stderr_len == BIG_LEN);
    assert(strncmp(r.stdout_buf, MARK "\n" MARK, 2 * sizeof(MARK) - 1) == 0);
    tam_exec_result_free(&r);
    assert(disarm() == 0);
    assert(r.stdout_buf == NULL && r.stdout_len == 0);
    tam_exec_result_free(&r);

    /* Output past the cap is cut, and still wiped. */
    opts.max_output = 5000;
    arm();
    r = tam_exec_opts(big, &opts);
    assert(r.truncated && (r.stdout_len == 5000 || r.stderr_len == 5000));
    tam_exec_result_free(&r);
    assert(disarm() == 0);

    /* Without the option nothing is wiped: this shows the test can see it. */
    opts = (tam_exec_opts_t){ .timeout_ms = 10000 };
    arm();
    r = tam_exec_opts(big, &opts);
    tam_exec_result_free(&r);
    assert(disarm() > 0);
}

static void on_done(tam_exec_result_t *res, void *data)
{
    assert(res->exit_code == 0 && res->stdout_len == BIG_LEN);
    tam_loop_quit(data, 0);
}

static void on_cat(tam_exec_result_t *res, void *data)
{
    assert(res->exit_code == 0 && strcmp(res->stdout_buf, MARK) == 0);
    tam_loop_quit(data, 0);
}

static bool on_tick(void *data)
{
    tam_loop_quit(data, 0);
    return false;
}

static void test_exec_async(void)
{
    tam_loop_t *l = tam_loop_new();
    assert(l != NULL);
    tam_exec_opts_t opts = { .timeout_ms = 10000, .wipe = true };

    arm();
    tam_exec_proc_t *p = tam_exec_start(l, big, &opts, on_done, l);
    assert(p != NULL && tam_loop_run(l) == 0);
    tam_exec_finish(p);
    assert(disarm() == 0);

    /* The copy of the input is wiped too. */
    const char *const cat[] = { "/bin/cat", NULL };
    opts.input = MARK;
    opts.input_len = strlen(MARK);
    arm();
    p = tam_exec_start(l, cat, &opts, on_cat, l);
    assert(p != NULL && tam_loop_run(l) == 0);
    tam_exec_finish(p);
    assert(disarm() == 0);

    /* Given up while the child runs, with output and unread input held. */
    static char input[262144];
    for (size_t i = 0; i + sizeof(MARK) <= sizeof(input); i += sizeof(MARK))
        memcpy(input + i, MARK, sizeof(MARK));
    const char *const slow[] = { "/bin/sh", "-c", "echo " MARK "; sleep 20", NULL };
    opts.input = input;
    opts.input_len = sizeof(input);
    arm();
    p = tam_exec_start(l, slow, &opts, on_done, l);
    assert(p != NULL && tam_loop_timer(l, 200, on_tick, l) > 0);
    assert(tam_loop_run(l) == 0);
    tam_exec_finish(p);
    assert(disarm() == 0);
    tam_loop_free(l);
}

int main(void)
{
    test_ini();
    test_exec();
    test_exec_async();
    puts("test_wipe: ok");
    return 0;
}
