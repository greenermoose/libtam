/* Unit tests for tam_watch (bounded inotify watcher on tam_loop). */
#include "tam.h"

#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

typedef struct {
    int      calls;
    int      last_id;
    unsigned last_events;
    unsigned seen_events;
} watch_rec_t;

static void record_cb(int id, unsigned events, void *data)
{
    watch_rec_t *r = data;
    r->calls++;
    r->last_id = id;
    r->last_events = events;
    r->seen_events |= events;
}

static void write_file_str(const char *path, const char *text)
{
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    assert(fd >= 0);
    size_t len = strlen(text);
    assert(write(fd, text, len) == (ssize_t)len);
    assert(close(fd) == 0);
}

static void make_tmpdir(char buf[64])
{
    strcpy(buf, "/tmp/libtam-watch-XXXXXX");
    assert(mkdtemp(buf) != NULL);
}

static void rm_tmpdir(const char *dir)
{
    int parent = open("/tmp", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    assert(parent >= 0);
    const char *leaf = strrchr(dir, '/') + 1;
    assert(tam_fs_remove_tree(parent, leaf) == 0);
    close(parent);
}

/* Pump the loop briefly until events are delivered. */
static void pump(tam_loop_t *loop)
{
    assert(tam_loop_iterate(loop, 50) == 0);
}

static void test_invalid_args(void)
{
    errno = 0;
    assert(tam_watch_new(NULL, 0) == NULL && errno == EINVAL);
    tam_watch_free(NULL);
    tam_watch_remove(NULL, 1);

    tam_loop_t *loop = tam_loop_new();
    assert(loop != NULL);
    tam_watch_t *w = tam_watch_new(loop, 0);
    assert(w != NULL);

    watch_rec_t rec = {0};
    errno = 0;
    assert(tam_watch_add_file(NULL, "/tmp/x", record_cb, &rec) < 0 && errno == EINVAL);
    assert(tam_watch_add_file(w, NULL, record_cb, &rec) < 0 && errno == EINVAL);
    assert(tam_watch_add_file(w, "", record_cb, &rec) < 0 && errno == EINVAL);
    assert(tam_watch_add_file(w, "/", record_cb, &rec) < 0 && errno == EINVAL);
    assert(tam_watch_add_file(w, "/tmp/dir/", record_cb, &rec) < 0 && errno == EINVAL);
    assert(tam_watch_add_file(w, ".", record_cb, &rec) < 0 && errno == EINVAL);
    assert(tam_watch_add_file(w, "..", record_cb, &rec) < 0 && errno == EINVAL);
    assert(tam_watch_add_file(w, "/tmp/.", record_cb, &rec) < 0 && errno == EINVAL);
    assert(tam_watch_add_file(w, "/tmp/..", record_cb, &rec) < 0 && errno == EINVAL);
    assert(tam_watch_add_file(w, "/tmp/x", NULL, &rec) < 0 && errno == EINVAL);
    assert(tam_watch_add_file(w, "/nonexistent-libtam-dir/file", record_cb, &rec) < 0 &&
           errno == ENOENT);

    assert(tam_watch_add_dir(NULL, "/tmp", record_cb, &rec) < 0 && errno == EINVAL);
    assert(tam_watch_add_dir(w, NULL, record_cb, &rec) < 0 && errno == EINVAL);
    assert(tam_watch_add_dir(w, "", record_cb, &rec) < 0 && errno == EINVAL);
    assert(tam_watch_add_dir(w, "/tmp", NULL, &rec) < 0 && errno == EINVAL);
    assert(tam_watch_add_dir(w, "/nonexistent-libtam-dir", record_cb, &rec) < 0 &&
           errno == ENOENT);

    tam_watch_remove(w, -1);
    tam_watch_remove(w, 0);
    tam_watch_remove(w, 999);

    tam_watch_free(w);
    tam_loop_free(loop);
}

static void test_file_lifecycle_and_atomic_rename(void)
{
    char dir[64];
    make_tmpdir(dir);

    char target[128], sibling[128], tmpfile[128];
    snprintf(target, sizeof(target), "%s/theme.ini", dir);
    snprintf(sibling, sizeof(sibling), "%s/other.ini", dir);
    snprintf(tmpfile, sizeof(tmpfile), "%s/theme.tmp", dir);

    tam_loop_t *loop = tam_loop_new();
    tam_watch_t *w = tam_watch_new(loop, 0);
    assert(loop && w);

    /* Watch file before it exists. */
    watch_rec_t rec = {0};
    int id = tam_watch_add_file(w, target, record_cb, &rec);
    assert(id > 0);

    /* Unrelated sibling file must not trigger the file watch. */
    write_file_str(sibling, "ignored\n");
    pump(loop);
    assert(rec.calls == 0);

    /* Create target -> TAM_WATCH_CHANGED. */
    write_file_str(target, "v1\n");
    pump(loop);
    assert(rec.calls == 1);
    assert(rec.last_id == id);
    assert((rec.last_events & TAM_WATCH_CHANGED) != 0);
    assert((rec.last_events & TAM_WATCH_REMOVED) == 0);

    /* Atomic rename-over updates via tam_fs_write_atomic (repeated 3x). */
    for (int i = 0; i < 3; i++) {
        int prev_calls = rec.calls;
        char body[32];
        snprintf(body, sizeof(body), "atomic-%d\n", i);
        assert(tam_fs_write_atomic(target, body, strlen(body), 0, 0600) >= 0);
        pump(loop);
        assert(rec.calls == prev_calls + 1);
        assert(rec.last_events == TAM_WATCH_CHANGED);
    }

    /* Manual rename() over target. */
    write_file_str(tmpfile, "renamed\n");
    assert(rename(tmpfile, target) == 0);
    rec.calls = 0;
    rec.last_events = 0;
    pump(loop);
    assert(rec.calls == 1);
    assert(rec.last_events == TAM_WATCH_CHANGED);

    /* chmod -> IN_ATTRIB -> TAM_WATCH_CHANGED. */
    assert(chmod(target, 0640) == 0);
    rec.calls = 0;
    rec.last_events = 0;
    pump(loop);
    assert(rec.calls == 1);
    assert(rec.last_events == TAM_WATCH_CHANGED);

    /* unlink -> TAM_WATCH_REMOVED. */
    assert(unlink(target) == 0);
    rec.calls = 0;
    rec.last_events = 0;
    pump(loop);
    assert(rec.calls == 1);
    assert(rec.last_events == TAM_WATCH_REMOVED);

    /* Recreate after delete -> watch still works. */
    write_file_str(target, "recreated\n");
    rec.calls = 0;
    rec.last_events = 0;
    pump(loop);
    assert(rec.calls == 1);
    assert(rec.last_events == TAM_WATCH_CHANGED);

    tam_watch_free(w);
    tam_loop_free(loop);
    rm_tmpdir(dir);
}

static void test_coalescing(void)
{
    char dir[64];
    make_tmpdir(dir);

    char target[128];
    snprintf(target, sizeof(target), "%s/config", dir);

    tam_loop_t *loop = tam_loop_new();
    tam_watch_t *w = tam_watch_new(loop, 0);
    assert(loop && w);

    watch_rec_t rec = {0};
    int id = tam_watch_add_file(w, target, record_cb, &rec);
    assert(id > 0);

    /* Burst of multiple writes and a final unlink before pumping the loop. */
    write_file_str(target, "a\n");
    write_file_str(target, "b\n");
    write_file_str(target, "c\n");
    assert(unlink(target) == 0);

    pump(loop);
    assert(rec.calls == 1);
    assert(rec.last_events == (TAM_WATCH_CHANGED | TAM_WATCH_REMOVED));

    tam_watch_free(w);
    tam_loop_free(loop);
    rm_tmpdir(dir);
}

static void test_shared_parent_and_dir_watch(void)
{
    char dir[64];
    make_tmpdir(dir);

    char fa[128], fb[128], sub[128], subfile[128];
    snprintf(fa, sizeof(fa), "%s/a.ini", dir);
    snprintf(fb, sizeof(fb), "%s/b.ini", dir);
    snprintf(sub, sizeof(sub), "%s/sub", dir);
    snprintf(subfile, sizeof(subfile), "%s/sub/x", dir);
    assert(mkdir(sub, 0700) == 0);
    write_file_str(fa, "init\n");

    tam_loop_t *loop = tam_loop_new();
    tam_watch_t *w = tam_watch_new(loop, 0);
    assert(loop && w);

    /* Passing a regular file to tam_watch_add_dir must fail with ENOTDIR. */
    watch_rec_t dummy = {0};
    errno = 0;
    assert(tam_watch_add_dir(w, fa, record_cb, &dummy) < 0 && errno == ENOTDIR);

    /* Two file watches + one dir watch sharing the same parent dir wd. */
    watch_rec_t ra = {0}, rb = {0}, rd = {0}, rsub = {0};
    int ida = tam_watch_add_file(w, fa, record_cb, &ra);
    int idb = tam_watch_add_file(w, fb, record_cb, &rb);
    int idd = tam_watch_add_dir(w, dir, record_cb, &rd);
    int idsub = tam_watch_add_dir(w, sub, record_cb, &rsub);
    assert(ida > 0 && idb > 0 && idd > 0 && idsub > 0);

    /* Remove watch A; watch B and dir watch must stay active. */
    tam_watch_remove(w, ida);

    write_file_str(fb, "hello\n");
    pump(loop);
    assert(ra.calls == 0);
    assert(rb.calls == 1 && rb.last_events == TAM_WATCH_CHANGED);
    assert(rd.calls == 1 && rd.last_events == TAM_WATCH_CHANGED);

    /* Deleting a file inside dir triggers TAM_WATCH_CHANGED on dir, not REMOVED. */
    rd.calls = 0;
    rd.last_events = 0;
    assert(unlink(fb) == 0);
    pump(loop);
    assert(rd.calls == 1 && rd.last_events == TAM_WATCH_CHANGED);

    /* Deleting the watched subdir itself triggers TAM_WATCH_REMOVED. */
    assert(rmdir(sub) == 0);
    pump(loop);
    assert(rsub.calls == 1 && (rsub.last_events & TAM_WATCH_REMOVED) != 0);

    tam_watch_remove(w, idb);
    tam_watch_remove(w, idd);
    tam_watch_remove(w, idsub);

    tam_watch_free(w);
    tam_loop_free(loop);
    rm_tmpdir(dir);
}

static void test_watch_limit_enospc(void)
{
    char dir[64];
    make_tmpdir(dir);

    char f1[128], f2[128], f3[128];
    snprintf(f1, sizeof(f1), "%s/1", dir);
    snprintf(f2, sizeof(f2), "%s/2", dir);
    snprintf(f3, sizeof(f3), "%s/3", dir);

    tam_loop_t *loop = tam_loop_new();
    tam_watch_t *w = tam_watch_new(loop, 2);
    assert(loop && w);

    watch_rec_t r1 = {0}, r2 = {0}, r3 = {0};
    int id1 = tam_watch_add_file(w, f1, record_cb, &r1);
    int id2 = tam_watch_add_file(w, f2, record_cb, &r2);
    assert(id1 > 0 && id2 > 0);

    errno = 0;
    assert(tam_watch_add_file(w, f3, record_cb, &r3) < 0 && errno == ENOSPC);
    errno = 0;
    assert(tam_watch_add_dir(w, dir, record_cb, &r3) < 0 && errno == ENOSPC);

    /* Existing watches still work after ENOSPC. */
    write_file_str(f1, "ok\n");
    pump(loop);
    assert(r1.calls == 1 && r1.last_events == TAM_WATCH_CHANGED);

    /* Removing one frees a slot. */
    tam_watch_remove(w, id2);
    int id3 = tam_watch_add_file(w, f3, record_cb, &r3);
    assert(id3 > 0);

    write_file_str(f3, "ok3\n");
    pump(loop);
    assert(r3.calls == 1 && r3.last_events == TAM_WATCH_CHANGED);

    tam_watch_free(w);
    tam_loop_free(loop);
    rm_tmpdir(dir);
}

static void test_overflow_rescan(void)
{
    /* Read kernel fs.inotify.max_queued_events so we reliably trigger a real
     * IN_Q_OVERFLOW without needing root or sysctl changes. */
    int64_t limit = 16384;
    size_t slen = 0;
    char *txt = tam_fs_read("/proc/sys/fs/inotify/max_queued_events", 64, &slen);
    if (txt != NULL) {
        int64_t parsed = 0;
        if (tam_parse_i64(txt, slen, 10, TAM_PARSE_NEWLINE, &parsed) == 0 &&
            parsed > 0)
            limit = parsed;
        free(txt);
    }
    if (limit > 65536)
        limit = 65536;

    char dir[64];
    make_tmpdir(dir);

    char fwatch[128], p1[128], p2[128];
    snprintf(fwatch, sizeof(fwatch), "%s/target.ini", dir);
    snprintf(p1, sizeof(p1), "%s/a", dir);
    snprintf(p2, sizeof(p2), "%s/b", dir);
    write_file_str(p1, "x");

    tam_loop_t *loop = tam_loop_new();
    tam_watch_t *w = tam_watch_new(loop, 0);
    assert(loop && w);

    watch_rec_t rf = {0}, rd = {0};
    assert(tam_watch_add_file(w, fwatch, record_cb, &rf) > 0);
    assert(tam_watch_add_dir(w, dir, record_cb, &rd) > 0);

    /* Alternate renames between two names so the kernel cannot coalesce
     * consecutive identical events, overflowing the inotify queue. */
    int64_t total = limit + 128;
    for (int64_t i = 0; i < total; i++) {
        if ((i & 1) == 0)
            assert(rename(p1, p2) == 0);
        else
            assert(rename(p2, p1) == 0);
    }

    /* Drain all queued chunks until IN_Q_OVERFLOW is seen. */
    for (int iter = 0; iter < 64 && (rf.seen_events & TAM_WATCH_RESCAN) == 0; iter++)
        assert(tam_loop_iterate(loop, 20) == 0);

    assert((rf.seen_events & TAM_WATCH_RESCAN) != 0);
    assert((rd.seen_events & TAM_WATCH_RESCAN) != 0);

    tam_watch_free(w);
    tam_loop_free(loop);
    rm_tmpdir(dir);
}

typedef struct {
    tam_watch_t *w;
    int          other_id;
    const char  *new_path;
    int          added_id;
    int          calls;
} reenter_ctx_t;

static void self_and_cross_remove_cb(int id, unsigned events, void *data)
{
    (void)events;
    reenter_ctx_t *c = data;
    c->calls++;
    tam_watch_remove(c->w, id);
    if (c->other_id > 0)
        tam_watch_remove(c->w, c->other_id);
    if (c->new_path != NULL) {
        c->added_id = tam_watch_add_file(c->w, c->new_path, record_cb, c);
        assert(c->added_id > 0);
    }
}

static void free_in_cb(int id, unsigned events, void *data)
{
    (void)id;
    (void)events;
    reenter_ctx_t *c = data;
    c->calls++;
    tam_watch_free(c->w);
    c->w = NULL;
}

static void test_reentrancy_and_free_in_cb(void)
{
    char dir[64];
    make_tmpdir(dir);

    char f1[128], f2[128], f3[128];
    snprintf(f1, sizeof(f1), "%s/f1", dir);
    snprintf(f2, sizeof(f2), "%s/f2", dir);
    snprintf(f3, sizeof(f3), "%s/f3", dir);

    tam_loop_t *loop = tam_loop_new();
    tam_watch_t *w = tam_watch_new(loop, 2);
    assert(loop && w);

    /* Self-remove + cross-remove + add new watch while at cap=2 inside cb. */
    reenter_ctx_t ctx = { .w = w, .new_path = f3 };
    watch_rec_t r2 = {0};
    int id1 = tam_watch_add_file(w, f1, self_and_cross_remove_cb, &ctx);
    int id2 = tam_watch_add_file(w, f2, record_cb, &r2);
    assert(id1 > 0 && id2 > 0);
    ctx.other_id = id2;

    write_file_str(f1, "1\n");
    write_file_str(f2, "2\n");
    pump(loop);
    assert(ctx.calls == 1);
    assert(r2.calls == 0);
    assert(ctx.added_id > 0);

    tam_watch_free(w);

    /* Freeing tam_watch_t itself from inside a watch callback must be clean. */
    w = tam_watch_new(loop, 0);
    assert(w != NULL);
    reenter_ctx_t fctx = { .w = w };
    assert(tam_watch_add_file(w, f1, free_in_cb, &fctx) > 0);
    assert(tam_watch_add_file(w, f2, record_cb, &r2) > 0);
    write_file_str(f1, "boom\n");
    write_file_str(f2, "boom2\n");
    pump(loop);
    assert(fctx.calls == 1);
    assert(fctx.w == NULL);
    assert(r2.calls == 0);

    tam_loop_free(loop);
    rm_tmpdir(dir);
}

static void test_idle_sleep(void)
{
    char dir[64];
    make_tmpdir(dir);

    tam_loop_t *loop = tam_loop_new();
    tam_watch_t *w = tam_watch_new(loop, 0);
    assert(loop && w);

    watch_rec_t rec = {0};
    assert(tam_watch_add_dir(w, dir, record_cb, &rec) > 0);

    uint64_t t0 = tam_loop_now_ms(NULL);
    assert(tam_loop_iterate(loop, 40) == 0);
    uint64_t dt = tam_loop_now_ms(NULL) - t0;
    assert(dt >= 25);
    assert(rec.calls == 0);

    tam_watch_free(w);
    tam_loop_free(loop);
    rm_tmpdir(dir);
}

int main(void)
{
    test_invalid_args();
    test_file_lifecycle_and_atomic_rename();
    test_coalescing();
    test_shared_parent_and_dir_watch();
    test_watch_limit_enospc();
    test_overflow_rescan();
    test_reentrancy_and_free_in_cb();
    test_idle_sleep();
    printf("test_watch: all passed\n");
    return 0;
}
