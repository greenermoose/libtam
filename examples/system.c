/* Tour of process, socket, event-loop and file-watch primitives.
 *
 * Build from the libtam source tree:
 *   cc -std=c17 -D_GNU_SOURCE -D_FILE_OFFSET_BITS=64 -Iinclude \
 *      examples/system.c build/libtam.a -o /tmp/libtam-system-demo
 *
 * Only harmless children (/bin/true and /bin/echo) are started. Sockets
 * use an in-memory socketpair: nothing listens on a path on disk. The
 * one temporary directory is created with mkdtemp, holds a single file
 * for the watch demo, and is removed before main returns.
 */
#include <tam.h>

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

typedef struct {
    tam_loop_t *loop;
    tam_watch_t *watcher;
    int sock_done;
    int exec_done;
    int watch_done;
    int pending; /* demos started and not yet finished */
} demo_state_t;

/* Quit the loop once every demo that started has finished. */
static void finish_one(demo_state_t *st, int *flag)
{
    if (*flag)
        return;
    *flag = 1;
    if (--st->pending == 0)
        tam_loop_quit(st->loop, 0);
}

static void on_read(int fd, unsigned events, void *data)
{
    demo_state_t *st = data;
    char line[128];
    if (events & TAM_FD_ERROR) {
        puts("socket error event");
    } else {
        ssize_t n = tam_sock_read_line(fd, line, sizeof line, 200);
        if (n > 0)
            printf("received: %s\n", line);
        else
            printf("socket read returned %zd\n", n);
    }
    tam_loop_unwatch(st->loop, fd);
    finish_one(st, &st->sock_done);
}

static void queue_ping(void *data)
{
    int *fd = data;
    const char msg[] = "ping\n";
    if (tam_write_all(*fd, msg, sizeof msg - 1) != 0)
        puts("ping write failed");
}

static void on_change(int id, unsigned events, void *data)
{
    demo_state_t *st = data;
    printf("watch %d events %u\n", id, events);
    tam_watch_remove(st->watcher, id);
    finish_one(st, &st->watch_done);
}

static void touch_file(void *data)
{
    const char *path = data;
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (fd >= 0) {
        (void)tam_write_all(fd, "x", 1);
        close(fd);
    } else {
        puts("watch file create failed");
    }
}

static bool give_up(void *data)
{
    demo_state_t *st = data;
    puts("deadline reached with a demo unfinished");
    tam_loop_quit(st->loop, 1);
    return false;
}

static void on_exec_done(tam_exec_result_t *res, void *data)
{
    demo_state_t *st = data;
    printf("async exec exit: %d\n", res->exit_code);
    finish_one(st, &st->exec_done);
}

int main(void)
{
    demo_state_t st = {0};
    char *which = NULL;
    char dir_tmpl[] = "/tmp/libtam-system-XXXXXX";
    char *dir = NULL;
    char file_path[256];
    int rc = 1;
    int sv[2] = { -1, -1 };
    tam_exec_result_t res = {0};
    tam_exec_proc_t *proc = NULL;
    const char *true_argv[] = { "/bin/true", NULL };
    const char *echo_argv[] = { "/bin/echo", "ok", NULL };

    /* tam_proc: locate a program and start a harmless detached one. */
    which = tam_which("true");
    if (which) {
        printf("true: %s\n", which);
        free(which);
        which = NULL;
    } else {
        puts("true not found on PATH");
    }
    if (tam_spawn_detached(true_argv) != 0)
        puts("detached start unavailable");

    /* tam_exec: capture output under a deadline. */
    tam_exec_opts_t opts = {0};
    opts.timeout_ms = 1000;
    opts.max_output = 4096;
    res = tam_exec_opts(echo_argv, &opts);
    if (res.stdout_buf)
        printf("echo said: %s", res.stdout_buf);
    printf("exit %d, error %d\n", res.exit_code, res.error);
    tam_exec_result_free(&res);

    /* tam_loop: watch one end of a socketpair; a deferred job writes to
     * the other end so the descriptor becomes readable without a peer. */
    st.loop = tam_loop_new();
    if (socketpair(AF_UNIX, SOCK_STREAM, 0, sv) != 0) {
        puts("socketpair unavailable; skipping socket demo");
        sv[0] = sv[1] = -1;
    }
    if (st.loop && sv[0] >= 0 &&
        tam_loop_watch(st.loop, sv[0], TAM_FD_READ, on_read, &st) == 0) {
        st.pending++;
        (void)tam_loop_defer(st.loop, queue_ping, &sv[1]);
    }

    /* tam_exec_start: the same child driven by the loop. */
    if (st.loop) {
        proc = tam_exec_start(st.loop, true_argv, &opts, on_exec_done, &st);
        if (proc)
            st.pending++;
        else
            puts("async exec unavailable");
    }

    /* tam_watch: create a private temp directory and watch a file in it. */
    dir = mkdtemp(dir_tmpl);
    if (st.loop && dir) {
        int n = snprintf(file_path, sizeof file_path, "%s/watched.txt", dir);
        if (n > 0 && (size_t)n < sizeof file_path) {
            st.watcher = tam_watch_new(st.loop, 8);
            int id = st.watcher
                         ? tam_watch_add_file(st.watcher, file_path,
                                              on_change, &st)
                         : -1;
            if (id > 0) {
                st.pending++;
                (void)tam_loop_defer(st.loop, touch_file, file_path);
            } else {
                puts("watch add unavailable");
            }
        }
    }
    if (st.loop && st.pending > 0) {
        (void)tam_loop_timer(st.loop, 2000, give_up, &st);
        int code = tam_loop_run(st.loop);
        printf("loop exit: %d; socket %d, exec %d, watch %d\n", code,
               st.sock_done, st.exec_done, st.watch_done);
        if (code == 0 && st.sock_done && st.exec_done && st.watch_done)
            rc = 0;
    }

    /* Releasing a finished handle is safe; releasing a running one kills
     * and reaps the child. Do it before the loop is freed. */
    tam_exec_finish(proc);
    tam_watch_free(st.watcher);
    tam_loop_free(st.loop);
    if (dir) {
        if (snprintf(file_path, sizeof file_path, "%s/watched.txt", dir) > 0)
            (void)unlink(file_path);
        (void)rmdir(dir);
    }
    if (sv[0] >= 0)
        close(sv[0]);
    if (sv[1] >= 0)
        close(sv[1]);
    return rc;
}
