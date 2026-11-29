#include "tam_arena.h"
#include "tam_chk.h"

#include <errno.h>
#include <stdalign.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#if defined(__SANITIZE_ADDRESS__)
#define TAM_ARENA_HAVE_ASAN 1
#elif defined(__has_feature)
#if __has_feature(address_sanitizer)
#define TAM_ARENA_HAVE_ASAN 1
#endif
#endif

#ifdef TAM_ARENA_HAVE_ASAN
#include <sanitizer/asan_interface.h>
#define TAM_ARENA_POISON(addr, len)   ASAN_POISON_MEMORY_REGION((addr), (len))
#define TAM_ARENA_UNPOISON(addr, len) ASAN_UNPOISON_MEMORY_REGION((addr), (len))
#else
#define TAM_ARENA_POISON(addr, len)   ((void)(addr), (void)(len))
#define TAM_ARENA_UNPOISON(addr, len) ((void)(addr), (void)(len))
#endif

#define TAM_ARENA_ALIGN (_Alignof(max_align_t))

_Static_assert((TAM_ARENA_ALIGN & (TAM_ARENA_ALIGN - 1u)) == 0u,
               "max_align_t alignment must be a power of two");

struct tam_arena_block {
    struct tam_arena_block *prev;
    size_t cap;
    size_t used;
    _Alignas(max_align_t) unsigned char data[];
};

struct tam_arena {
    struct tam_arena_block *cur;
    size_t block_size;
};

static bool round_up_align(size_t n, size_t *out) {
    size_t mask = TAM_ARENA_ALIGN - 1u;
    size_t rem = n & mask;
    size_t add = rem ? (TAM_ARENA_ALIGN - rem) : 0u;
    return !tam_chk_add_size(n, add, out);
}

static struct tam_arena_block *alloc_block(size_t cap) {
    size_t total = tam_size_add(sizeof(struct tam_arena_block), cap);
    if (total == SIZE_MAX) {
        errno = ENOMEM;
        return NULL;
    }
    struct tam_arena_block *b = malloc(total);
    if (!b) {
        errno = ENOMEM;
        return NULL;
    }
    b->prev = NULL;
    b->cap = cap;
    b->used = 0u;
    /* ASan's poison call takes a const volatile pointer, so GCC reads it
     * as a use of the fresh, uninitialised payload. It only marks it. */
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wmaybe-uninitialized"
#endif
    TAM_ARENA_POISON(b->data, b->cap);
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic pop
#endif
    return b;
}

tam_arena_t *tam_arena_new(size_t block_size) {
    size_t bs = block_size ? block_size : TAM_ARENA_DEFAULT_BLOCK_SIZE;
    size_t aligned_bs = 0u;
    if (!round_up_align(bs, &aligned_bs) ||
        tam_size_add(sizeof(struct tam_arena_block), aligned_bs) == SIZE_MAX) {
        errno = ENOMEM;
        return NULL;
    }

    tam_arena_t *a = malloc(sizeof(*a));
    if (!a) {
        errno = ENOMEM;
        return NULL;
    }
    a->cur = NULL;
    a->block_size = aligned_bs;
    return a;
}

void tam_arena_free(tam_arena_t *a) {
    if (!a) return;
    struct tam_arena_block *b = a->cur;
    while (b) {
        struct tam_arena_block *prev = b->prev;
        TAM_ARENA_UNPOISON(b->data, b->cap);
        free(b);
        b = prev;
    }
    free(a);
}

void tam_arena_reset(tam_arena_t *a) {
    if (!a || !a->cur) return;
    while (a->cur->prev != NULL) {
        struct tam_arena_block *prev = a->cur->prev;
        TAM_ARENA_UNPOISON(a->cur->data, a->cur->cap);
        free(a->cur);
        a->cur = prev;
    }
    a->cur->used = 0u;
    TAM_ARENA_POISON(a->cur->data, a->cur->cap);
}

void *tam_arena_alloc(tam_arena_t *a, size_t size) {
    if (!a) {
        errno = EINVAL;
        return NULL;
    }

    size_t aligned = 0u;
    if (size == 0u) {
        aligned = TAM_ARENA_ALIGN;
    } else if (!round_up_align(size, &aligned)) {
        errno = ENOMEM;
        return NULL;
    }

    if (!a->cur || (a->cur->cap - a->cur->used) < aligned) {
        size_t cap = aligned > a->block_size ? aligned : a->block_size;
        struct tam_arena_block *b = alloc_block(cap);
        if (!b) return NULL;
        b->prev = a->cur;
        a->cur = b;
    }

    unsigned char *ptr = a->cur->data + a->cur->used;
    a->cur->used += aligned;
    if (size > 0u) {
        TAM_ARENA_UNPOISON(ptr, size);
    }
    return ptr;
}

void *tam_arena_alloc_zero(tam_arena_t *a, size_t size) {
    void *p = tam_arena_alloc(a, size);
    if (p && size > 0u) {
        memset(p, 0, size);
    }
    return p;
}

void *tam_arena_dup(tam_arena_t *a, const void *src, size_t len) {
    if (!a || (len > 0u && !src)) {
        errno = EINVAL;
        return NULL;
    }
    void *p = tam_arena_alloc(a, len);
    if (p && len > 0u) {
        memcpy(p, src, len);
    }
    return p;
}

char *tam_arena_strdup(tam_arena_t *a, const char *s) {
    if (!a || !s) {
        errno = EINVAL;
        return NULL;
    }
    size_t len = strlen(s);
    size_t total = tam_size_add(len, 1u);
    if (total == SIZE_MAX) {
        errno = ENOMEM;
        return NULL;
    }
    char *p = tam_arena_alloc(a, total);
    if (!p) return NULL;
    memcpy(p, s, total);
    return p;
}

char *tam_arena_strndup(tam_arena_t *a, const char *s, size_t max_len) {
    if (!a || !s) {
        errno = EINVAL;
        return NULL;
    }
    size_t len = strnlen(s, max_len);
    size_t total = tam_size_add(len, 1u);
    if (total == SIZE_MAX) {
        errno = ENOMEM;
        return NULL;
    }
    char *p = tam_arena_alloc(a, total);
    if (!p) return NULL;
    if (len > 0u) {
        memcpy(p, s, len);
    }
    p[len] = '\0';
    return p;
}

tam_arena_mark_t tam_arena_mark(const tam_arena_t *a) {
    if (!a || !a->cur) {
        return (tam_arena_mark_t){ NULL, 0u };
    }
    return (tam_arena_mark_t){ a->cur, a->cur->used };
}

void tam_arena_rewind(tam_arena_t *a, tam_arena_mark_t mark) {
    if (!a) return;

    if (mark.block_ != NULL) {
        struct tam_arena_block *b = a->cur;
        while (b && (void *)b != mark.block_) {
            b = b->prev;
        }
        if (!b || mark.used_ > b->used) {
            return;
        }
    } else if (mark.used_ != 0u) {
        return;
    }

    while ((void *)a->cur != mark.block_) {
        struct tam_arena_block *prev = a->cur->prev;
        TAM_ARENA_UNPOISON(a->cur->data, a->cur->cap);
        free(a->cur);
        a->cur = prev;
    }

    if (a->cur) {
        a->cur->used = mark.used_;
        TAM_ARENA_POISON(a->cur->data + a->cur->used,
                         a->cur->cap - a->cur->used);
    }
}
