#ifndef TAM_LINK_H
#define TAM_LINK_H

/* Messages between two programs over a connected stream socket (tam_link).
 * Part of libtam.a; included by tam.h.
 *
 * A message is one line: a name, then key=value fields separated by tabs. A
 * backslash, tab, newline or carriage return in a value is written \\, \t, \n
 * or \r, as tam-pane's event stream does. Text is UTF-8 without other control
 * characters. A side that breaks these rules, or a limit below, ends the
 * connection for the other side. Nothing here waits or uses a timer. */

#include <stdbool.h>
#include <stddef.h>
#include "tam_loop.h"

#ifdef __cplusplus
extern "C" {
#endif

#define TAM_LINK_LINE   65536   /* longest line, with its newline */
#define TAM_LINK_FIELDS 24      /* most fields in one message */
#define TAM_LINK_QUEUE  262144  /* most bytes waiting for the other side */

typedef struct tam_link tam_link_t;

/* Valid until the callback returns. */
typedef struct {
    const char *name;
    size_t count;
    const char *keys[TAM_LINK_FIELDS];
    const char *values[TAM_LINK_FIELDS];
} tam_link_msg_t;

typedef void (*tam_link_msg_fn)(tam_link_t *link, const tam_link_msg_t *msg,
                                void *data);
/* Called once, from the loop, after every whole message that arrived. error
 * is 0 when the other side closed, EPROTO when it broke the rules, ENOBUFS
 * when it stopped reading, or another errno. */
typedef void (*tam_link_end_fn)(tam_link_t *link, int error, void *data);

/* Take over fd, a connected stream socket: tam_link_free closes it. Returns
 * NULL with errno, leaving fd to the caller, on failure. */
tam_link_t *tam_link_new(tam_loop_t *loop, int fd, tam_link_msg_fn msg,
                         tam_link_end_fn end, void *data);
/* Safe from inside its own callbacks. NULL is allowed. */
void tam_link_free(tam_link_t *link);

/* Send name and its fields: const char * keys and values in pairs, then NULL.
 * What the socket does not take at once is kept and sent later. Returns 0, or
 * -1 with errno: EINVAL, EMSGSIZE, ENOMEM, ENOBUFS (the other side does not
 * read; the end callback follows) or EPIPE (the connection has ended). */
int tam_link_send(tam_link_t *link, const char *name, ...)
#if defined(__GNUC__)
    __attribute__((sentinel))
#endif
    ;
/* Bytes still waiting for the other side to read. */
size_t tam_link_waiting(const tam_link_t *link);

/* A field's value, or NULL. The first one counts. */
const char *tam_link_get(const tam_link_msg_t *msg, const char *key);
/* A whole number within the limits, or fallback. */
long tam_link_long(const tam_link_msg_t *msg, const char *key, long min,
                   long max, long fallback);

/* Split one line, without its newline, in place. Returns 0, or -1 with errno
 * EPROTO. tam_link_new does this for received lines. */
int tam_link_parse(char *line, size_t len, tam_link_msg_t *out);

#ifdef __cplusplus
}
#endif

#endif /* TAM_LINK_H */
