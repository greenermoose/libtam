#include "tam.h"
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static tam_log_level_t g_log_level = TAM_LOG_INFO;

void tam_log_set_level(tam_log_level_t level) {
    g_log_level = level;
}

/* True when stderr is the stream systemd connected to the journal:
 * JOURNAL_STREAM holds that stream's "device:inode" (systemd.exec(5)). */
static bool stderr_is_journal(void) {
    const char *js = getenv("JOURNAL_STREAM");
    const char *colon = js ? strchr(js, ':') : NULL;
    uint64_t dev = 0, ino = 0;
    struct stat st;
    return colon &&
           tam_parse_u64(js, (size_t)(colon - js), 10, TAM_PARSE_NONE, &dev) == 0 &&
           tam_parse_u64(colon + 1, strlen(colon + 1), 10, TAM_PARSE_NONE, &ino) == 0 &&
           fstat(STDERR_FILENO, &st) == 0 &&
           (uint64_t)st.st_dev == dev && (uint64_t)st.st_ino == ino;
}

/* Colour only on a terminal, and never with NO_COLOR set (no-color.org). */
static bool stderr_wants_color(void) {
    const char *nc = getenv("NO_COLOR");
    return isatty(STDERR_FILENO) && !(nc && nc[0]);
}

static void tam_log_v(tam_log_level_t level, const char *tag, int priority,
                      const char *color, const char *fmt, va_list ap) {
    if (level < g_log_level || fmt == NULL) {
        return;
    }
    int saved_errno = errno;

    /* The journal records the priority and the time itself. */
    char prefix[32];
    if (stderr_is_journal())
        snprintf(prefix, sizeof prefix, "<%d>", priority);
    else if (stderr_wants_color())
        snprintf(prefix, sizeof prefix, "%s[%s]\033[0m ", color, tag);
    else
        snprintf(prefix, sizeof prefix, "[%s] ", tag);
    size_t plen = strlen(prefix);

    /* Format the whole line, so it goes out in one write and lines from
     * threads or processes sharing stderr never interleave. */
    char stack[1024];
    char *line = stack;
    size_t cap = sizeof stack;
    va_list copy;
    va_copy(copy, ap);
    int n = vsnprintf(stack + plen, cap - plen - 1, fmt, copy);
    va_end(copy);
    if (n < 0) {
        errno = saved_errno;
        return;
    }
    size_t mlen = (size_t)n;
    if (mlen >= cap - plen - 1) {
        size_t need = tam_size_add(tam_size_add(plen, mlen), 2);
        char *heap = need != SIZE_MAX ? malloc(need) : NULL;
        if (heap) {
            line = heap;
            cap = need;
            vsnprintf(line + plen, cap - plen - 1, fmt, ap);
        } else {
            mlen = cap - plen - 2; /* out of memory: keep what fits */
        }
    }
    memcpy(line, prefix, plen);
    line[plen + mlen] = '\n';
    (void)tam_write_all(STDERR_FILENO, line, plen + mlen + 1);
    if (line != stack)
        free(line);
    errno = saved_errno;
}

void tam_log_info(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    tam_log_v(TAM_LOG_INFO, "INFO", 6, "\033[1;32m", fmt, ap);
    va_end(ap);
}

void tam_log_warn(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    tam_log_v(TAM_LOG_WARN, "WARN", 4, "\033[1;33m", fmt, ap);
    va_end(ap);
}

void tam_log_error(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    tam_log_v(TAM_LOG_ERROR, "ERROR", 3, "\033[1;31m", fmt, ap);
    va_end(ap);
}

void tam_log_debug(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    tam_log_v(TAM_LOG_DEBUG, "DEBUG", 7, "\033[1;34m", fmt, ap);
    va_end(ap);
}
