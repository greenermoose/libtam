/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Telling running programs to read their keys again: a file written in
 * $XDG_RUNTIME_DIR/tamlinux/keys-reload, named for the program or "all",
 * which each program watches. No signals, daemon or timers. */
#include "internal.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/inotify.h>
#include <sys/stat.h>
#include <unistd.h>

/* The directory, made if need be. */
static int reload_dir(char *out, size_t cap)
{
    const char *run = getenv("XDG_RUNTIME_DIR");
    if (run == NULL || run[0] != '/') {
        errno = ENOENT;
        return -1;
    }
    static const char *const part[] = {"tamlinux", "keys-reload"};
    int n = snprintf(out, cap, "%s", run);
    for (size_t i = 0; i < 2; i++) {
        if (n < 0 || (size_t)n >= cap) break;
        n += snprintf(out + n, cap - (size_t)n, "/%s", part[i]);
        if ((size_t)n < cap && mkdir(out, 0700) < 0 && errno != EEXIST)
            return -1;
    }
    if (n < 0 || (size_t)n >= cap) {
        errno = ENAMETOOLONG;
        return -1;
    }
    return 0;
}

int tam_tui_keys_watch(const tam_tui_actions_t *a)
{
    char dir[512];
    if (a == NULL) {
        errno = EINVAL;
        return -1;
    }
    if (reload_dir(dir, sizeof(dir)) < 0) return -1;
    int fd = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
    if (fd < 0) return -1;
    if (inotify_add_watch(fd, dir, IN_CLOSE_WRITE) < 0) {
        int saved = errno;
        close(fd);
        errno = saved;
        return -1;
    }
    return fd;
}

bool tam_tui_keys_signaled(const tam_tui_actions_t *a, int fd)
{
    const char *program = tui_actions_program(a);
    _Alignas(struct inotify_event) char buf[1024];
    bool told = false;
    ssize_t n;
    if (program == NULL || fd < 0) return false;
    while ((n = read(fd, buf, sizeof(buf))) > 0) {
        for (char *p = buf; p < buf + n;) {
            const struct inotify_event *e = (const struct inotify_event *)p;
            if ((e->mask & IN_Q_OVERFLOW) != 0 ||
                (e->len > 0 && (strcmp(e->name, "all") == 0 ||
                                strcmp(e->name, program) == 0)))
                told = true;
            p += sizeof(*e) + e->len;
        }
    }
    return told;
}

int tam_tui_keys_signal(const char *program)
{
    char dir[512], path[600];
    const char *name = program != NULL ? program : "all";
    if (name[0] == '\0' || name[0] == '.' || strchr(name, '/') != NULL ||
        strlen(name) > 32) {
        errno = EINVAL;
        return -1;
    }
    if (reload_dir(dir, sizeof(dir)) < 0) return -1;
    snprintf(path, sizeof(path), "%s/%s", dir, name);
    int fd = open(path, O_WRONLY | O_CREAT | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd < 0) return -1;
    return close(fd);
}
