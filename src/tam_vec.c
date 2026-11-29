#include "tam_vec.h"
#include "tam_chk.h"

#include <errno.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define TAM_VEC_INIT_CAP 8u

static bool vec_valid(const tam_vec_t *v) {
    if (!v || v->elem_size == 0u) return false;
    if (v->len > v->cap) return false;
    if (v->cap > 0u && !v->data) return false;
    return true;
}

/* Check whether `ptr` falls within the live elements of `v->data`. If so,
 * store its byte offset in `*out_off` and return true so we can rebase it
 * after a realloc. */
static bool vec_ptr_inside(const tam_vec_t *v, const void *ptr, size_t *out_off) {
    if (!v->data || v->len == 0u || !ptr) return false;
    size_t used_bytes = 0u;
    if (tam_chk_mul_size(v->len, v->elem_size, &used_bytes)) return false;
    uintptr_t base = (uintptr_t)v->data;
    uintptr_t p = (uintptr_t)ptr;
    if (p >= base && (size_t)(p - base) < used_bytes) {
        *out_off = (size_t)(p - base);
        return true;
    }
    return false;
}

void tam_vec_init(tam_vec_t *v, size_t elem_size) {
    if (!v) return;
    v->data = NULL;
    v->len = 0u;
    v->cap = 0u;
    v->elem_size = elem_size;
}

void tam_vec_free(tam_vec_t *v) {
    if (!v) return;
    free(v->data);
    v->data = NULL;
    v->len = 0u;
    v->cap = 0u;
}

void tam_vec_clear(tam_vec_t *v) {
    if (!v) return;
    v->len = 0u;
}

int tam_vec_reserve(tam_vec_t *v, size_t min_cap) {
    if (!vec_valid(v)) {
        errno = EINVAL;
        return -1;
    }
    if (min_cap <= v->cap) return 0;

    /* Double, but never past what elem_size allows, so a reserve that fits
     * is not refused by an overshooting growth step. */
    size_t limit = SIZE_MAX / v->elem_size;
    if (min_cap > limit) {
        errno = ENOMEM;
        return -1;
    }
    size_t new_cap = v->cap ? v->cap : TAM_VEC_INIT_CAP;
    if (new_cap > limit) new_cap = limit;
    while (new_cap < min_cap)
        new_cap = new_cap > limit / 2u ? limit : new_cap * 2u;

    void *p = tam_reallocarray(v->data, new_cap, v->elem_size);
    if (!p) {
        errno = ENOMEM;
        return -1;
    }
    v->data = p;
    v->cap = new_cap;
    return 0;
}

int tam_vec_shrink(tam_vec_t *v) {
    if (!vec_valid(v)) {
        errno = EINVAL;
        return -1;
    }
    if (v->len == v->cap) return 0;
    if (v->len == 0u) {
        free(v->data);
        v->data = NULL;
        v->cap = 0u;
        return 0;
    }
    void *p = tam_reallocarray(v->data, v->len, v->elem_size);
    if (!p) {
        errno = ENOMEM;
        return -1;
    }
    v->data = p;
    v->cap = v->len;
    return 0;
}

int tam_vec_resize(tam_vec_t *v, size_t new_len) {
    if (!vec_valid(v)) {
        errno = EINVAL;
        return -1;
    }
    if (new_len <= v->len) {
        v->len = new_len;
        return 0;
    }
    if (tam_vec_reserve(v, new_len) < 0) return -1;

    size_t start_off = v->len * v->elem_size;
    size_t zero_bytes = (new_len - v->len) * v->elem_size;
    memset((unsigned char *)v->data + start_off, 0, zero_bytes);
    v->len = new_len;
    return 0;
}

void *tam_vec_push_uninit(tam_vec_t *v) {
    if (!vec_valid(v)) {
        errno = EINVAL;
        return NULL;
    }
    size_t next_len = 0u;
    if (tam_chk_add_size(v->len, 1u, &next_len)) {
        errno = ENOMEM;
        return NULL;
    }
    if (next_len > v->cap && tam_vec_reserve(v, next_len) < 0) {
        return NULL;
    }
    unsigned char *slot = (unsigned char *)v->data + (v->len * v->elem_size);
    v->len = next_len;
    return slot;
}

int tam_vec_push(tam_vec_t *v, const void *elem) {
    if (!vec_valid(v) || !elem) {
        errno = EINVAL;
        return -1;
    }
    size_t next_len = 0u;
    if (tam_chk_add_size(v->len, 1u, &next_len)) {
        errno = ENOMEM;
        return -1;
    }
    size_t alias_off = 0u;
    bool aliased = vec_ptr_inside(v, elem, &alias_off);

    if (next_len > v->cap && tam_vec_reserve(v, next_len) < 0) {
        return -1;
    }
    if (aliased) {
        elem = (const unsigned char *)v->data + alias_off;
    }
    memcpy((unsigned char *)v->data + (v->len * v->elem_size), elem, v->elem_size);
    v->len = next_len;
    return 0;
}

int tam_vec_push_sized(tam_vec_t *v, const void *elem, size_t elem_size) {
    if (!v || elem_size != v->elem_size) {
        errno = EINVAL;
        return -1;
    }
    return tam_vec_push(v, elem);
}

int tam_vec_extend(tam_vec_t *v, const void *elems, size_t count) {
    if (!vec_valid(v)) {
        errno = EINVAL;
        return -1;
    }
    if (count == 0u) return 0;
    if (!elems) {
        errno = EINVAL;
        return -1;
    }
    size_t next_len = 0u;
    if (tam_chk_add_size(v->len, count, &next_len)) {
        errno = ENOMEM;
        return -1;
    }
    size_t copy_bytes = 0u;
    if (tam_chk_mul_size(count, v->elem_size, &copy_bytes)) {
        errno = ENOMEM;
        return -1;
    }

    size_t alias_off = 0u;
    bool aliased = vec_ptr_inside(v, elems, &alias_off);

    if (next_len > v->cap && tam_vec_reserve(v, next_len) < 0) {
        return -1;
    }
    if (aliased) {
        elems = (const unsigned char *)v->data + alias_off;
    }
    memmove((unsigned char *)v->data + (v->len * v->elem_size), elems, copy_bytes);
    v->len = next_len;
    return 0;
}

int tam_vec_insert(tam_vec_t *v, size_t index, const void *elem) {
    if (!vec_valid(v) || !elem || index > v->len) {
        errno = EINVAL;
        return -1;
    }
    size_t next_len = 0u;
    if (tam_chk_add_size(v->len, 1u, &next_len)) {
        errno = ENOMEM;
        return -1;
    }
    size_t alias_off = 0u;
    bool aliased = vec_ptr_inside(v, elem, &alias_off);

    if (next_len > v->cap && tam_vec_reserve(v, next_len) < 0) {
        return -1;
    }

    unsigned char *base = (unsigned char *)v->data;
    size_t idx_off = index * v->elem_size;
    if (index < v->len) {
        size_t tail_bytes = (v->len - index) * v->elem_size;
        memmove(base + idx_off + v->elem_size, base + idx_off, tail_bytes);
        if (aliased && alias_off >= idx_off) {
            alias_off += v->elem_size;
        }
    }
    if (aliased) {
        elem = base + alias_off;
    }
    memcpy(base + idx_off, elem, v->elem_size);
    v->len = next_len;
    return 0;
}

bool tam_vec_pop(tam_vec_t *v, void *out_elem) {
    if (!vec_valid(v) || v->len == 0u) return false;
    v->len--;
    if (out_elem) {
        memcpy(out_elem, (const unsigned char *)v->data + (v->len * v->elem_size),
               v->elem_size);
    }
    return true;
}

int tam_vec_remove(tam_vec_t *v, size_t index, void *out_elem) {
    if (!vec_valid(v) || index >= v->len) {
        errno = EINVAL;
        return -1;
    }
    unsigned char *base = (unsigned char *)v->data;
    size_t idx_off = index * v->elem_size;
    if (out_elem) {
        memcpy(out_elem, base + idx_off, v->elem_size);
    }
    if (index + 1u < v->len) {
        size_t tail_bytes = (v->len - index - 1u) * v->elem_size;
        memmove(base + idx_off, base + idx_off + v->elem_size, tail_bytes);
    }
    v->len--;
    return 0;
}

int tam_vec_swap_remove(tam_vec_t *v, size_t index, void *out_elem) {
    if (!vec_valid(v) || index >= v->len) {
        errno = EINVAL;
        return -1;
    }
    unsigned char *base = (unsigned char *)v->data;
    size_t idx_off = index * v->elem_size;
    if (out_elem) {
        memcpy(out_elem, base + idx_off, v->elem_size);
    }
    size_t last = v->len - 1u;
    if (index != last) {
        memcpy(base + idx_off, base + (last * v->elem_size), v->elem_size);
    }
    v->len = last;
    return 0;
}

void *tam_vec_at(const tam_vec_t *v, size_t index) {
    if (!vec_valid(v) || index >= v->len) {
        errno = EINVAL;
        return NULL;
    }
    return (unsigned char *)v->data + (index * v->elem_size);
}

void *tam_vec_back(const tam_vec_t *v) {
    if (!vec_valid(v) || v->len == 0u) {
        errno = EINVAL;
        return NULL;
    }
    return (unsigned char *)v->data + ((v->len - 1u) * v->elem_size);
}
