#include "tam.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <stdint.h>
#include <errno.h>

struct tam_str_hdr {
    size_t len;
    size_t alloc;
    char buf[];
};

static inline struct tam_str_hdr *tam_str_get_hdr(const tam_str_t s) {
    return (struct tam_str_hdr *)((char *)s - sizeof(struct tam_str_hdr));
}

tam_str_t tam_str_new_len(const void *init, size_t len) {
    struct tam_str_hdr *hdr = NULL;
    size_t total = tam_size_add(tam_struct_size(hdr, buf, len), 1);
    if (total == SIZE_MAX) {
        errno = ENOMEM;
        return NULL;
    }
    hdr = malloc(total);
    if (!hdr) {
        return NULL;
    }
    hdr->len = len;
    hdr->alloc = len;
    if (len && init) {
        memcpy(hdr->buf, init, len);
    }
    hdr->buf[len] = '\0';
    return (tam_str_t)hdr->buf;
}

tam_str_t tam_str_new(const char *init) {
    size_t len = init ? strlen(init) : 0;
    return tam_str_new_len(init, len);
}

tam_str_t tam_str_dup(const tam_str_t s) {
    if (!s) return NULL;
    return tam_str_new_len(s, tam_str_len(s));
}

size_t tam_str_len(const tam_str_t s) {
    if (!s) return 0;
    return tam_str_get_hdr(s)->len;
}

size_t tam_str_avail(const tam_str_t s) {
    if (!s) return 0;
    struct tam_str_hdr *hdr = tam_str_get_hdr(s);
    return hdr->alloc - hdr->len;
}

void tam_str_free(tam_str_t s) {
    if (!s) return;
    free(tam_str_get_hdr(s));
}

/* Make room for addlen more bytes. On failure, NULL with errno, and s is
 * untouched and still allocated. */
static tam_str_t tam_str_make_room(tam_str_t s, size_t addlen) {
    if (!s) {
        errno = EINVAL;
        return NULL;
    }
    struct tam_str_hdr *hdr = tam_str_get_hdr(s);
    size_t avail = hdr->alloc - hdr->len;
    if (avail >= addlen) {
        return s;
    }
    size_t newlen;
    if (tam_chk_add_size(hdr->len, addlen, &newlen)) {
        errno = ENOMEM;
        return NULL;
    }
    const size_t limit = SIZE_MAX - sizeof(struct tam_str_hdr) - 1;
    if (newlen > limit) {
        errno = ENOMEM;
        return NULL;
    }
    size_t newalloc;
    if (newlen < 1024 * 1024) {
        newalloc = newlen * 2;
    } else {
        newalloc = newlen <= limit - 1024 * 1024 ? newlen + 1024 * 1024 : limit;
    }
    size_t total = tam_size_add(tam_struct_size(hdr, buf, newalloc), 1);
    if (total == SIZE_MAX) {
        errno = ENOMEM;
        return NULL;
    }
    struct tam_str_hdr *newhdr = realloc(hdr, total);
    if (!newhdr) {
        errno = ENOMEM;
        return NULL;
    }
    newhdr->alloc = newalloc;
    return (tam_str_t)newhdr->buf;
}

tam_str_t tam_str_cat_len(tam_str_t s, const void *t, size_t len) {
    if (!s || !t || len == 0) return s;
    s = tam_str_make_room(s, len);
    if (!s) return NULL;
    struct tam_str_hdr *hdr = tam_str_get_hdr(s);
    memcpy(s + hdr->len, t, len);
    hdr->len += len;
    s[hdr->len] = '\0';
    return s;
}

tam_str_t tam_str_cat(tam_str_t s, const char *t) {
    if (!s || !t) return s;
    return tam_str_cat_len(s, t, strlen(t));
}

tam_str_t tam_str_cat_printf(tam_str_t s, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    va_list ap_copy;
    va_copy(ap_copy, ap);
    int needed = vsnprintf(NULL, 0, fmt, ap_copy);
    va_end(ap_copy);
    if (needed < 0) {
        va_end(ap);
        errno = EOVERFLOW;
        return NULL;
    }
    s = tam_str_make_room(s, (size_t)needed);
    if (!s) {
        va_end(ap);
        return NULL;
    }
    struct tam_str_hdr *hdr = tam_str_get_hdr(s);
    vsnprintf(s + hdr->len, (size_t)needed + 1, fmt, ap);
    hdr->len += (size_t)needed;
    s[hdr->len] = '\0';
    va_end(ap);
    return s;
}

void tam_str_clear(tam_str_t s) {
    if (!s) return;
    struct tam_str_hdr *hdr = tam_str_get_hdr(s);
    hdr->len = 0;
    s[0] = '\0';
}

tam_str_t tam_str_trim(tam_str_t s, const char *cset) {
    if (!s || !cset) return s;
    struct tam_str_hdr *hdr = tam_str_get_hdr(s);
    size_t start = 0, end = hdr->len;
    while (start < end && strchr(cset, s[start])) start++;
    while (end > start && strchr(cset, s[end - 1])) end--;
    size_t len = end - start;
    if (start > 0) {
        memmove(s, s + start, len);
    }
    s[len] = '\0';
    hdr->len = len;
    return s;
}

/* The escape for byte c, or NULL when it is copied as it is. */
static const char *json_escape(unsigned char c, char tmp[7]) {
    switch (c) {
    case '"':  return "\\\"";
    case '\\': return "\\\\";
    case '\b': return "\\b";
    case '\f': return "\\f";
    case '\n': return "\\n";
    case '\r': return "\\r";
    case '\t': return "\\t";
    default:
        if (c < 0x20) {
            snprintf(tmp, 7, "\\u%04x", c);
            return tmp;
        }
        return NULL;
    }
}

tam_str_t tam_str_cat_json(tam_str_t s, const char *text) {
    if (!s || !text) return s;
    /* Size the escaped text first and grow once, so a failure leaves s
     * untouched, as for every other append. */
    char tmp[7];
    size_t need = 0;
    for (const unsigned char *p = (const unsigned char *)text; *p; p++) {
        const char *esc = json_escape(*p, tmp);
        size_t add = esc ? strlen(esc) : 1;
        need = tam_size_add(need, add);
        if (need == SIZE_MAX) {
            errno = ENOMEM;
            return NULL;
        }
    }
    s = tam_str_make_room(s, need);
    if (!s) return NULL;
    struct tam_str_hdr *hdr = tam_str_get_hdr(s);
    char *out = s + hdr->len;
    for (const unsigned char *p = (const unsigned char *)text; *p; p++) {
        const char *esc = json_escape(*p, tmp);
        if (esc) {
            size_t n = strlen(esc);
            memcpy(out, esc, n);
            out += n;
        } else {
            *out++ = (char)*p;
        }
    }
    hdr->len += need;
    s[hdr->len] = '\0';
    return s;
}

/* Bytes tam_str_cat_json appends for text, or SIZE_MAX on overflow. */
static size_t json_len(const char *text) {
    char tmp[7];
    size_t need = 0;
    for (const unsigned char *p = (const unsigned char *)text; *p; p++) {
        const char *esc = json_escape(*p, tmp);
        size_t add = esc ? strlen(esc) : 1;
        need = tam_size_add(need, add);
        if (need == SIZE_MAX) return SIZE_MAX;
    }
    return need;
}

/* Room for a quoted string, or null. */
static size_t json_str_len(const char *text) {
    if (!text) return 4;
    return tam_size_add(json_len(text), 2);
}

/* Every piece is sized and the room made at once, so after that no append
 * can fail and s is untouched on failure, as for every other append. */
tam_str_t tam_str_cat_json_str(tam_str_t s, const char *text) {
    if (!s) return NULL;
    size_t need = json_str_len(text);
    if (need == SIZE_MAX) {
        errno = ENOMEM;
        return NULL;
    }
    s = tam_str_make_room(s, need);
    if (!s) return NULL;
    if (!text) return tam_str_cat_len(s, "null", 4);
    s = tam_str_cat_len(s, "\"", 1);
    s = tam_str_cat_json(s, text);
    return tam_str_cat_len(s, "\"", 1);
}

tam_str_t tam_str_cat_json_kv(tam_str_t s, const char *key, const char *value) {
    if (!s || !key) return s;
    size_t need = tam_size_add(tam_size_add(json_str_len(key), 1), json_str_len(value));
    if (need == SIZE_MAX) {
        errno = ENOMEM;
        return NULL;
    }
    s = tam_str_make_room(s, need);
    if (!s) return NULL;
    s = tam_str_cat_json_str(s, key);
    s = tam_str_cat_len(s, ":", 1);
    return tam_str_cat_json_str(s, value);
}
