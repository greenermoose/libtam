#include "tam_link.h"
#include "tam.h"
#include "tam_parse.h"
#include "tam_uni.h"

#include <errno.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

struct tam_link {
    tam_loop_t *loop;
    int fd;
    tam_link_msg_fn msg;
    tam_link_end_fn end;
    void *data;
    char *in, *out;
    size_t in_len, in_cap, out_off, out_len, out_cap;
    int error;          /* why the connection ends, when failing */
    bool failing;       /* a job will call end */
    bool ended;         /* end was called: nothing more happens */
    bool deaf;          /* the other side takes no more output */
    unsigned busy;      /* callbacks on the stack */
    bool freed;         /* free when they have returned */
};

static bool grow(char **buf, size_t *cap, size_t need)
{
    if (need <= *cap) return true;
    size_t size = *cap ? *cap : 256;
    while (size < need) size *= 2;
    char *next = realloc(*buf, size);
    if (next == NULL) return false;
    *buf = next;
    *cap = size;
    return true;
}

static void release(tam_link_t *link)
{
    free(link->in);
    free(link->out);
    free(link);
}

static void finish(tam_link_t *link, int error)
{
    if (link->ended || link->freed) return;
    link->ended = true;
    tam_loop_unwatch(link->loop, link->fd);
    if (link->end == NULL) return;
    link->busy++;
    link->end(link, error, link->data);
    if (--link->busy == 0 && link->freed) release(link);
}

static void finish_later(void *data)
{
    tam_link_t *link = data;
    finish(link, link->error);
}

int tam_link_parse(char *line, size_t len, tam_link_msg_t *out)
{
    if (line == NULL || out == NULL || !tam_utf8_valid(line, len)) goto bad;
    for (size_t i = 0; i < len; i++)
        if (((unsigned char)line[i] < 0x20 && line[i] != '\t') || line[i] == 0x7f)
            goto bad;
    out->name = line;
    out->count = 0;
    char *p = line, *end = line + len;
    for (bool first = true; ; first = false) {
        char *stop = memchr(p, '\t', (size_t)(end - p));
        if (stop == NULL) stop = end;
        const bool last = stop == end;
        char *eq = memchr(p, '=', (size_t)(stop - p));
        if (first) {
            if (stop == p || eq != NULL || memchr(p, '\\', (size_t)(stop - p)) != NULL)
                goto bad;
            *stop = '\0';
        } else {
            if (eq == NULL || eq == p || out->count == TAM_LINK_FIELDS) goto bad;
            *eq = '\0';
            char *to = eq + 1;
            out->keys[out->count] = p;
            out->values[out->count++] = to;
            for (char *from = to; from < stop; from++) {
                char c = *from;
                if (c == '\\') {
                    if (++from == stop) goto bad;
                    c = *from == '\\' ? '\\' : *from == 't' ? '\t' :
                        *from == 'n' ? '\n' : *from == 'r' ? '\r' : '\0';
                    if (c == '\0') goto bad;
                }
                *to++ = c;
            }
            *to = '\0';
        }
        if (last) return 0;
        p = stop + 1;
    }
bad:
    errno = EPROTO;
    return -1;
}

const char *tam_link_get(const tam_link_msg_t *msg, const char *key)
{
    for (size_t i = 0; msg != NULL && key != NULL && i < msg->count; i++)
        if (strcmp(msg->keys[i], key) == 0) return msg->values[i];
    return NULL;
}

long tam_link_long(const tam_link_msg_t *msg, const char *key, long min,
                   long max, long fallback)
{
    const char *text = tam_link_get(msg, key);
    int64_t value;
    if (text == NULL ||
        tam_parse_sv_i64(tam_sv_from_cstr(text), 10, 0, &value) != 0 ||
        value < min || value > max)
        return fallback;
    return (long)value;
}

/* Send what waits, and watch for room when some is left. */
static void flush(tam_link_t *link);

static void ready(int fd, unsigned events, void *data)
{
    tam_link_t *link = data;
    (void)fd;
    link->busy++;
    if (events & TAM_FD_WRITE) flush(link);
    /* One read each time, so a side that sends without end does not keep the
     * rest of the program waiting. */
    char chunk[2048];
    ssize_t n = events & (TAM_FD_READ | TAM_FD_ERROR) ?
        recv(link->fd, chunk, sizeof chunk, MSG_DONTWAIT) : -1;
    if (n < 0) {
        const int error = events & (TAM_FD_READ | TAM_FD_ERROR) ? errno : EAGAIN;
        if (error != EAGAIN && error != EWOULDBLOCK && error != EINTR)
            finish(link, error == ECONNRESET ? 0 : error);
        goto out;
    }
    if (n == 0) {
        finish(link, 0);
        goto out;
    }
    if (!grow(&link->in, &link->in_cap, link->in_len + (size_t)n)) {
        finish(link, ENOMEM);
        goto out;
    }
    memcpy(link->in + link->in_len, chunk, (size_t)n);
    size_t scan = link->in_len, start = 0;
    link->in_len += (size_t)n;
    char *nl;
    while ((nl = memchr(link->in + scan, '\n', link->in_len - scan)) != NULL) {
        char *line = link->in + start;
        const size_t len = (size_t)(nl - line);
        scan = start = (size_t)(nl - link->in) + 1;
        tam_link_msg_t msg;
        *nl = '\0';
        if (len >= TAM_LINK_LINE || tam_link_parse(line, len, &msg) != 0) {
            finish(link, EPROTO);
            goto out;
        }
        link->msg(link, &msg, link->data);
        if (link->freed || link->ended) goto out;
    }
    link->in_len -= start;
    memmove(link->in, link->in + start, link->in_len);
    if (link->in_len >= TAM_LINK_LINE) finish(link, EPROTO);
out:
    if (--link->busy == 0 && link->freed) release(link);
}

static void flush(tam_link_t *link)
{
    while (link->out_len > 0 && !link->deaf) {
        ssize_t n = send(link->fd, link->out + link->out_off, link->out_len,
                         MSG_DONTWAIT | MSG_NOSIGNAL);
        if (n < 0 && errno == EINTR) continue;
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) break;
        /* What the other side sent before it closed is still to be read. */
        if (n < 0) link->deaf = true;
        else {
            link->out_off += (size_t)n;
            link->out_len -= (size_t)n;
        }
    }
    if (link->deaf) link->out_len = 0;
    if (link->out_len == 0) link->out_off = 0;
    if (!link->ended && !link->freed)
        (void)tam_loop_watch(link->loop, link->fd, TAM_FD_READ |
            (link->out_len > 0 ? TAM_FD_WRITE : 0), ready, link);
}

tam_link_t *tam_link_new(tam_loop_t *loop, int fd, tam_link_msg_fn msg,
                         tam_link_end_fn end, void *data)
{
    if (loop == NULL || fd < 0 || msg == NULL) {
        errno = EINVAL;
        return NULL;
    }
    tam_link_t *link = calloc(1, sizeof *link);
    if (link == NULL) return NULL;
    link->loop = loop;
    link->fd = fd;
    link->msg = msg;
    link->end = end;
    link->data = data;
    if (tam_loop_watch(loop, fd, TAM_FD_READ, ready, link) != 0) {
        const int saved = errno;
        free(link);
        errno = saved;
        return NULL;
    }
    return link;
}

void tam_link_free(tam_link_t *link)
{
    if (link == NULL || link->freed) return;
    link->freed = true;
    tam_loop_unwatch(link->loop, link->fd);
    tam_loop_defer_cancel(link->loop, finish_later, link);
    close(link->fd);
    if (link->busy == 0) release(link);
}

static bool put(tam_link_t *link, size_t *at, const char *text, bool value)
{
    for (; *text != '\0'; text++) {
        const char c = *text;
        const char code = c == '\\' ? '\\' : c == '\t' ? 't' : c == '\n' ? 'n' :
            c == '\r' ? 'r' : '\0';
        if ((unsigned char)c == 0x7f || ((unsigned char)c < 0x20 && code == '\0') ||
            (!value && (code != '\0' || c == '='))) {
            errno = EINVAL;
            return false;
        }
        if (!grow(&link->out, &link->out_cap, *at + 2)) return false;
        if (code != '\0') link->out[(*at)++] = '\\';
        link->out[(*at)++] = code != '\0' ? code : c;
    }
    return true;
}

static bool put_byte(tam_link_t *link, size_t *at, char c)
{
    if (!grow(&link->out, &link->out_cap, *at + 1)) return false;
    link->out[(*at)++] = c;
    return true;
}

int tam_link_send(tam_link_t *link, const char *name, ...)
{
    if (link == NULL || name == NULL || *name == '\0') {
        errno = EINVAL;
        return -1;
    }
    if (link->freed || link->ended || link->failing || link->deaf) {
        errno = EPIPE;
        return -1;
    }
    if (link->out_off > 0) {
        memmove(link->out, link->out + link->out_off, link->out_len);
        link->out_off = 0;
    }
    const size_t before = link->out_len;
    size_t at = before, count = 0;
    va_list args;
    va_start(args, name);
    bool ok = put(link, &at, name, false);
    for (const char *key; ok && (key = va_arg(args, const char *)) != NULL; ) {
        const char *value = va_arg(args, const char *);
        if (value == NULL || *key == '\0' || ++count > TAM_LINK_FIELDS) {
            errno = EINVAL;
            ok = false;
        } else {
            ok = put_byte(link, &at, '\t') && put(link, &at, key, false) &&
                put_byte(link, &at, '=') && put(link, &at, value, true);
        }
    }
    va_end(args);
    if (!ok || !put_byte(link, &at, '\n')) return -1;
    if (!tam_utf8_valid(link->out + before, at - before)) {
        errno = EINVAL;
        return -1;
    }
    if (at - before > TAM_LINK_LINE) {
        errno = EMSGSIZE;
        return -1;
    }
    if (at > TAM_LINK_QUEUE) {
        link->failing = true;
        link->error = ENOBUFS;
        (void)tam_loop_defer(link->loop, finish_later, link);
        errno = ENOBUFS;
        return -1;
    }
    link->out_len = at;
    flush(link);
    if (link->deaf) {
        errno = EPIPE;
        return -1;
    }
    return 0;
}

size_t tam_link_waiting(const tam_link_t *link)
{
    return link != NULL ? link->out_len : 0;
}
