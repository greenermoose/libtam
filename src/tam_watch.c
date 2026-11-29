#include "tam_watch.h"
#include "tam_chk.h"

#include <errno.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <sys/inotify.h>
#include <unistd.h>

#define TAM_WATCH_INIT_CAP  8u
#define TAM_WATCH_MAX_READS 64

#define TAM_WATCH_INOTIFY_MASK \
    (IN_MODIFY | IN_CLOSE_WRITE | IN_ATTRIB | \
     IN_CREATE | IN_DELETE | IN_MOVED_FROM | IN_MOVED_TO | \
     IN_DELETE_SELF | IN_MOVE_SELF | IN_ONLYDIR)

typedef struct {
    int    wd;
    size_t refcount;
} tam_wd_slot_t;

typedef struct {
    int          id;
    int          wd;
    bool         is_dir;
    char        *name;
    tam_watch_fn fn;
    void        *data;
    unsigned     pending;
    bool         dead;
} tam_watch_entry_t;

struct tam_watch {
    tam_loop_t        *loop;
    int                ifd;
    size_t             max_watches;
    size_t             active_watches;
    int                next_id;
    tam_watch_entry_t *watches;
    size_t             nwatches;
    size_t             watches_cap;
    tam_wd_slot_t     *wds;
    size_t             nwds;
    size_t             wds_cap;
    bool               dispatching;
    bool               freed_in_cb;
};

static int next_cap(size_t cur, size_t *out)
{
    if (cur == 0) {
        *out = TAM_WATCH_INIT_CAP;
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

static int grow_watches(tam_watch_t *w)
{
    size_t cap;
    if (next_cap(w->watches_cap, &cap) < 0)
        return -1;
    tam_watch_entry_t *next = tam_reallocarray(w->watches, cap, sizeof(*next));
    if (next == NULL) {
        errno = ENOMEM;
        return -1;
    }
    w->watches = next;
    w->watches_cap = cap;
    return 0;
}

static int grow_wds(tam_watch_t *w)
{
    size_t cap;
    if (next_cap(w->wds_cap, &cap) < 0)
        return -1;
    tam_wd_slot_t *next = tam_reallocarray(w->wds, cap, sizeof(*next));
    if (next == NULL) {
        errno = ENOMEM;
        return -1;
    }
    w->wds = next;
    w->wds_cap = cap;
    return 0;
}

static ssize_t find_wd_slot(const tam_watch_t *w, int wd)
{
    for (size_t i = 0; i < w->nwds; i++) {
        if (w->wds[i].wd == wd)
            return (ssize_t)i;
    }
    return -1;
}

static void release_wd(tam_watch_t *w, int wd)
{
    if (wd < 0)
        return;
    ssize_t idx = find_wd_slot(w, wd);
    if (idx < 0)
        return;
    if (w->wds[idx].refcount > 1) {
        w->wds[idx].refcount--;
        return;
    }
    if (w->ifd >= 0)
        (void)inotify_rm_watch(w->ifd, wd);
    w->wds[idx] = w->wds[w->nwds - 1];
    w->nwds--;
}

static void detach_ignored_wd(tam_watch_t *w, int wd)
{
    for (size_t i = 0; i < w->nwatches; i++) {
        if (w->watches[i].wd == wd)
            w->watches[i].wd = -1;
    }
    ssize_t idx = find_wd_slot(w, wd);
    if (idx >= 0) {
        w->wds[idx] = w->wds[w->nwds - 1];
        w->nwds--;
    }
}

static void sweep_dead(tam_watch_t *w)
{
    size_t dst = 0;
    for (size_t i = 0; i < w->nwatches; i++) {
        if (w->watches[i].dead) {
            free(w->watches[i].name);
            release_wd(w, w->watches[i].wd);
            continue;
        }
        if (dst != i)
            w->watches[dst] = w->watches[i];
        dst++;
    }
    w->nwatches = dst;
}

static void finish_free(tam_watch_t *w)
{
    for (size_t i = 0; i < w->nwatches; i++)
        free(w->watches[i].name);
    free(w->watches);
    free(w->wds);
    free(w);
}

static void watch_dispatch_job(void *data)
{
    tam_watch_t *w = data;
    if (w->freed_in_cb)
        return;

    w->dispatching = true;
    size_t n = w->nwatches;
    for (size_t i = 0; i < n; i++) {
        if (w->watches[i].dead || w->watches[i].pending == 0)
            continue;
        int          id = w->watches[i].id;
        unsigned     ev = w->watches[i].pending;
        tam_watch_fn fn = w->watches[i].fn;
        void        *ud = w->watches[i].data;
        w->watches[i].pending = 0;
        fn(id, ev, ud);
        if (w->freed_in_cb)
            break;
    }
    w->dispatching = false;

    if (w->freed_in_cb) {
        finish_free(w);
        return;
    }
    sweep_dead(w);
}

static bool process_event_buf(tam_watch_t *w, const unsigned char *buf,
                              size_t len)
{
    bool any_pending = false;
    size_t off = 0;

    while (off + sizeof(struct inotify_event) <= len) {
        struct inotify_event ev;
        memcpy(&ev, buf + off, sizeof(ev));

        size_t avail = len - off - sizeof(ev);
        if (ev.len > avail)
            break;

        const char *ev_name = NULL;
        size_t ev_name_len = 0;
        if (ev.len > 0) {
            ev_name = (const char *)(buf + off + sizeof(ev));
            ev_name_len = strnlen(ev_name, ev.len);
        }
        off += sizeof(ev) + ev.len;

        if ((ev.mask & IN_Q_OVERFLOW) != 0) {
            for (size_t i = 0; i < w->nwatches; i++) {
                if (!w->watches[i].dead) {
                    w->watches[i].pending |= TAM_WATCH_RESCAN;
                    any_pending = true;
                }
            }
            continue;
        }

        if ((ev.mask & IN_IGNORED) != 0) {
            detach_ignored_wd(w, ev.wd);
            continue;
        }

        if ((ev.mask & (IN_DELETE_SELF | IN_MOVE_SELF | IN_UNMOUNT)) != 0) {
            unsigned bits = TAM_WATCH_REMOVED;
            if ((ev.mask & IN_MOVE_SELF) != 0)
                bits |= TAM_WATCH_RESCAN;
            for (size_t i = 0; i < w->nwatches; i++) {
                if (!w->watches[i].dead && w->watches[i].wd == ev.wd) {
                    w->watches[i].pending |= bits;
                    any_pending = true;
                }
            }
            continue;
        }

        bool is_changed = (ev.mask & (IN_MODIFY | IN_CLOSE_WRITE | IN_ATTRIB |
                                      IN_CREATE | IN_MOVED_TO)) != 0;
        bool is_removed = (ev.mask & (IN_DELETE | IN_MOVED_FROM)) != 0;
        if (!is_changed && !is_removed)
            continue;

        for (size_t i = 0; i < w->nwatches; i++) {
            tam_watch_entry_t *e = &w->watches[i];
            if (e->dead || e->wd != ev.wd)
                continue;
            if (e->is_dir) {
                e->pending |= TAM_WATCH_CHANGED;
                any_pending = true;
            } else if (ev_name_len > 0 &&
                       strlen(e->name) == ev_name_len &&
                       memcmp(e->name, ev_name, ev_name_len) == 0) {
                if (is_changed)
                    e->pending |= TAM_WATCH_CHANGED;
                if (is_removed)
                    e->pending |= TAM_WATCH_REMOVED;
                any_pending = true;
            }
        }
    }

    return any_pending;
}

static void on_inotify_readable(int fd, unsigned events, void *data)
{
    tam_watch_t *w = data;
    (void)fd;
    if ((events & (TAM_FD_READ | TAM_FD_ERROR)) == 0)
        return;

    bool any_pending = false;
    _Alignas(struct inotify_event) unsigned char buf[2048];

    for (int reads = 0; reads < TAM_WATCH_MAX_READS; reads++) {
        ssize_t n = read(w->ifd, buf, sizeof(buf));
        if (n < 0) {
            if (errno == EINTR)
                continue;
            break;
        }
        if (n == 0)
            break;
        if (process_event_buf(w, buf, (size_t)n))
            any_pending = true;
    }

    if (any_pending) {
        if (tam_loop_defer(w->loop, watch_dispatch_job, w) < 0)
            watch_dispatch_job(w);
    }
}

tam_watch_t *tam_watch_new(tam_loop_t *loop, size_t max_watches)
{
    if (loop == NULL) {
        errno = EINVAL;
        return NULL;
    }

    tam_watch_t *w = calloc(1, sizeof(*w));
    if (w == NULL) {
        errno = ENOMEM;
        return NULL;
    }
    w->loop = loop;
    w->ifd = -1;
    w->max_watches = max_watches > 0 ? max_watches : TAM_WATCH_DEFAULT_MAX;
    w->next_id = 1;

    w->ifd = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
    if (w->ifd < 0) {
        int saved = errno;
        free(w);
        errno = saved;
        return NULL;
    }

    if (tam_loop_watch(loop, w->ifd, TAM_FD_READ, on_inotify_readable, w) < 0) {
        int saved = errno;
        close(w->ifd);
        free(w);
        errno = saved;
        return NULL;
    }

    return w;
}

void tam_watch_free(tam_watch_t *w)
{
    if (w == NULL)
        return;

    if (w->ifd >= 0) {
        tam_loop_unwatch(w->loop, w->ifd);
        close(w->ifd);
        w->ifd = -1;
    }
    tam_loop_defer_cancel(w->loop, watch_dispatch_job, w);

    if (w->dispatching) {
        w->freed_in_cb = true;
        return;
    }

    finish_free(w);
}

static int add_watch_common(tam_watch_t *w, const char *dir_path,
                            const char *leaf_name, bool is_dir,
                            tam_watch_fn fn, void *data)
{
    if (w == NULL || dir_path == NULL || dir_path[0] == '\0' || fn == NULL) {
        errno = EINVAL;
        return -1;
    }
    if (w->ifd < 0 || w->freed_in_cb) {
        errno = EINVAL;
        return -1;
    }
    if (w->active_watches >= w->max_watches) {
        errno = ENOSPC;
        return -1;
    }
    if (w->next_id == INT_MAX) {
        errno = EOVERFLOW;
        return -1;
    }

    /* Pre-grow tables and duplicate the leaf name before calling
     * inotify_add_watch(), so an OOM failure never leaves a dangling kernel
     * watch behind. */
    if (w->nwatches == w->watches_cap && grow_watches(w) < 0)
        return -1;
    if (w->nwds == w->wds_cap && grow_wds(w) < 0)
        return -1;

    char *name_copy = NULL;
    if (!is_dir) {
        name_copy = strdup(leaf_name);
        if (name_copy == NULL) {
            errno = ENOMEM;
            return -1;
        }
    }

    int wd = inotify_add_watch(w->ifd, dir_path, TAM_WATCH_INOTIFY_MASK);
    if (wd < 0) {
        int saved = errno;
        free(name_copy);
        errno = saved;
        return -1;
    }

    ssize_t slot = find_wd_slot(w, wd);
    if (slot >= 0) {
        w->wds[slot].refcount++;
    } else {
        w->wds[w->nwds].wd = wd;
        w->wds[w->nwds].refcount = 1;
        w->nwds++;
    }

    int id = w->next_id++;
    tam_watch_entry_t *e = &w->watches[w->nwatches++];
    e->id = id;
    e->wd = wd;
    e->is_dir = is_dir;
    e->name = name_copy;
    e->fn = fn;
    e->data = data;
    e->pending = 0;
    e->dead = false;
    w->active_watches++;
    return id;
}

int tam_watch_add_file(tam_watch_t *w, const char *path,
                       tam_watch_fn fn, void *data)
{
    if (w == NULL || path == NULL || path[0] == '\0' || fn == NULL) {
        errno = EINVAL;
        return -1;
    }

    size_t len = strlen(path);
    if (path[len - 1] == '/') {
        errno = EINVAL;
        return -1;
    }

    const char *slash = strrchr(path, '/');
    const char *base = slash ? slash + 1 : path;
    if (base[0] == '\0' || strcmp(base, ".") == 0 || strcmp(base, "..") == 0) {
        errno = EINVAL;
        return -1;
    }

    const char *dir = ".";
    char *dir_alloc = NULL;
    if (slash != NULL) {
        size_t plen = (size_t)(slash - path);
        while (plen > 1 && path[plen - 1] == '/')
            plen--;
        if (plen == 0) {
            dir = "/";
        } else {
            dir_alloc = strndup(path, plen);
            if (dir_alloc == NULL) {
                errno = ENOMEM;
                return -1;
            }
            dir = dir_alloc;
        }
    }

    int id = add_watch_common(w, dir, base, false, fn, data);
    int saved = errno;
    free(dir_alloc);
    if (id < 0)
        errno = saved;
    return id;
}

int tam_watch_add_dir(tam_watch_t *w, const char *path,
                      tam_watch_fn fn, void *data)
{
    return add_watch_common(w, path, NULL, true, fn, data);
}

void tam_watch_remove(tam_watch_t *w, int id)
{
    if (w == NULL || id <= 0)
        return;

    for (size_t i = 0; i < w->nwatches; i++) {
        if (!w->watches[i].dead && w->watches[i].id == id) {
            w->watches[i].dead = true;
            w->watches[i].pending = 0;
            w->active_watches--;
            if (!w->dispatching)
                sweep_dead(w);
            return;
        }
    }
}
