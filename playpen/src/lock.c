/* lock: two terminals compete for one libtam file lock (tam_fs_lock).
 *
 *   lock hold SECONDS   take the lock and keep it that long
 *   lock wait SECONDS   wait up to that long for it, and say how long it took */
#include "tam.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static void lock_path(char *out, size_t cap)
{
    const char *dir = getenv("XDG_RUNTIME_DIR");
    snprintf(out, cap, "%s/libtam-playpen.lock", dir && dir[0] == '/' ? dir : "/tmp");
}

int main(int argc, char **argv)
{
    if (argc != 3 || (strcmp(argv[1], "hold") != 0 && strcmp(argv[1], "wait") != 0)) {
        fprintf(stderr, "usage: lock hold SECONDS | lock wait SECONDS\n");
        return 2;
    }
    int seconds = atoi(argv[2]);
    char path[4096];
    lock_path(path, sizeof path);

    if (strcmp(argv[1], "hold") == 0) {
        int fd = tam_fs_lock(path, 0);
        if (fd < 0) {
            printf("someone else holds %s (%s)\n", path, strerror(errno));
            return 1;
        }
        printf("holding %s for %d s; run `bin/lock wait 30` in another terminal\n",
               path, seconds);
        fflush(stdout);
        struct timespec ts = {seconds, 0};
        nanosleep(&ts, NULL);
        tam_fs_unlock(fd);
        printf("released\n");
        return 0;
    }

    printf("waiting up to %d s for %s ...\n", seconds, path);
    fflush(stdout);
    int64_t t0 = tam_monotonic_ms();
    int fd = tam_fs_lock(path, seconds * 1000);
    int64_t waited = tam_monotonic_ms() - t0;
    if (fd < 0) {
        printf("gave up after %lld ms (%s)\n", (long long)waited, strerror(errno));
        return 1;
    }
    printf("got it after %lld ms\n", (long long)waited);
    tam_fs_unlock(fd);
    return 0;
}
