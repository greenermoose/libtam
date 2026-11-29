#ifndef TAM_WATCH_H
#define TAM_WATCH_H

/* Bounded inotify filesystem change watcher (tam_watch). Part of libtam.a;
 * included by tam.h.
 *
 * Integrates a single Linux inotify(7) descriptor with tam_loop_t for
 * zero-idle-CPU file and directory watching:
 *  - File watches monitor the parent directory and match the file's basename,
 *    so atomic rename-over updates (such as tam_fs_write_atomic and text
 *    editors) and file creation/deletion are seen without losing the watch.
 *  - Events are coalesced into at most one deferred callback per watch per
 *    loop iteration.
 *  - On kernel queue overflow (IN_Q_OVERFLOW), every live watch receives
 *    TAM_WATCH_RESCAN once so callers can rescan state from disk.
 *  - Each watcher enforces a bounded watch cap and reports ENOSPC clearly
 *    when either that cap or fs.inotify.max_user_watches is reached. */

#include "tam_loop.h"
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define TAM_WATCH_DEFAULT_MAX 256u

typedef struct tam_watch tam_watch_t;

enum tam_watch_events {
    TAM_WATCH_CHANGED = 1u << 0, /* modified, created, renamed in, or dir entry changed */
    TAM_WATCH_REMOVED = 1u << 1, /* file deleted/moved away, or watched dir deleted/unmounted */
    TAM_WATCH_RESCAN  = 1u << 2  /* IN_Q_OVERFLOW or watch lost; caller must rescan disk */
};

/* Coalesced watch callback invoked once per watch per loop iteration with the
 * bitwise OR of TAM_WATCH_* events observed since the last dispatch. */
typedef void (*tam_watch_fn)(int id, unsigned events, void *data);

/* Create a filesystem watcher attached to `loop`. `max_watches` caps the
 * number of active watches in this watcher (0 uses TAM_WATCH_DEFAULT_MAX).
 * Returns NULL with errno set on failure (EINVAL, ENOMEM, EMFILE, ENFILE,
 * etc.). Call tam_watch_free() before tam_loop_free(loop). */
tam_watch_t *tam_watch_new(tam_loop_t *loop, size_t max_watches);

/* Detach from the loop, cancel any pending deferred dispatch, close the
 * inotify descriptor, and free all watch state. Safe with NULL and safe to
 * call from inside a watch callback. */
void tam_watch_free(tam_watch_t *w);

/* Watch a single file at `path` (which does not need to exist yet, provided
 * its parent directory exists). Watches the parent directory and matches the
 * leaf name, so atomic rename-over replacements stay watched; symbolic links
 * in the leaf itself are matched by link name, not target.
 * Returns a watch id (> 0), or -1 with errno (EINVAL, ENOENT, ENOTDIR,
 * EACCES, ENOSPC, ENOMEM, EOVERFLOW). Existing watches stay intact on
 * failure. */
int tam_watch_add_file(tam_watch_t *w, const char *path,
                       tam_watch_fn fn, void *data);

/* Watch a directory at `path` (non-recursive) for changes to its immediate
 * entries (reported as TAM_WATCH_CHANGED) and deletion, move, or unmount of
 * the directory itself (reported as TAM_WATCH_REMOVED).
 * Returns a watch id (> 0), or -1 with errno (EINVAL, ENOENT, ENOTDIR,
 * EACCES, ENOSPC, ENOMEM, EOVERFLOW). Existing watches stay intact on
 * failure. */
int tam_watch_add_dir(tam_watch_t *w, const char *path,
                      tam_watch_fn fn, void *data);

/* Remove a watch by id. Safe with id <= 0, an unknown id, or from inside any
 * callback (including the watch's own callback). */
void tam_watch_remove(tam_watch_t *w, int id);

#ifdef __cplusplus
}
#endif

#endif /* TAM_WATCH_H */
