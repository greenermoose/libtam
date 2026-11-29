#ifndef TAM_VEC_H
#define TAM_VEC_H

/* Overflow-checked dynamic array (tam_vec). Part of libtam.a; included by
 * tam.h.
 *
 * All capacity and byte-size arithmetic is overflow-checked via tam_chk.h
 * and allocations use tam_reallocarray(). OOM or overflow returns -1 (or
 * NULL for tam_vec_push_uninit) with errno ENOMEM and leaves the vector
 * unchanged. */

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    void  *data;
    size_t len;
    size_t cap;
    size_t elem_size;
} tam_vec_t;

/* Static/stack initializer for a vector holding elements of type T. */
#define TAM_VEC_INIT(T) ((tam_vec_t){ NULL, 0u, 0u, sizeof(T) })

/* Initialize a vector for elements of `elem_size` bytes. Safe with NULL. */
void tam_vec_init(tam_vec_t *v, size_t elem_size);

/* Free the backing buffer and reset data/len/cap to zero while keeping
 * elem_size so the vector can be reused immediately. Safe with NULL. */
void tam_vec_free(tam_vec_t *v);

/* Set len to 0 while keeping allocated capacity. Safe with NULL. */
void tam_vec_clear(tam_vec_t *v);

/* Ensure capacity for at least `min_cap` elements. Returns 0 on success;
 * -1 with errno EINVAL (NULL or elem_size == 0) or ENOMEM (overflow or OOM),
 * leaving the vector unchanged. */
int tam_vec_reserve(tam_vec_t *v, size_t min_cap);

/* Shrink capacity to match len (freeing the buffer when len == 0). Returns
 * 0 on success; -1 with errno EINVAL or ENOMEM (leaving vector unchanged). */
int tam_vec_shrink(tam_vec_t *v);

/* Set length to `new_len`. When growing, new elements are zero-initialized;
 * when shrinking, capacity is retained. Returns 0 or -1 with errno. */
int tam_vec_resize(tam_vec_t *v, size_t new_len);

/* Append one element copied from `elem`. Safe even if `elem` points inside
 * `v->data`. Returns 0 on success, -1 with errno EINVAL/ENOMEM on failure. */
int tam_vec_push(tam_vec_t *v, const void *elem);

/* Like tam_vec_push(), but verifies `elem_size == v->elem_size` first
 * (returning -1 with errno EINVAL on mismatch). */
int tam_vec_push_sized(tam_vec_t *v, const void *elem, size_t elem_size);

/* Grow if needed, increment len by 1, and return a pointer to the new
 * uninitialized slot (or NULL with errno EINVAL/ENOMEM on failure, leaving
 * len and existing elements unchanged). */
void *tam_vec_push_uninit(tam_vec_t *v);

/* Append `count` contiguous elements from `elems`. Safe if `elems` points
 * inside `v->data`; `count == 0` is a no-op returning 0. */
int tam_vec_extend(tam_vec_t *v, const void *elems, size_t count);

/* Insert one element at `index` (0 <= index <= v->len), shifting trailing
 * elements right. Safe even if `elem` points inside `v->data`. Returns 0
 * on success, -1 with errno EINVAL/ENOMEM on failure. */
int tam_vec_insert(tam_vec_t *v, size_t index, const void *elem);

/* Remove the last element. If non-empty, copies it to `out_elem` (when
 * non-NULL), decrements len, and returns true; otherwise returns false. */
bool tam_vec_pop(tam_vec_t *v, void *out_elem);

/* Remove element at `index` (index < v->len), preserving order by shifting
 * trailing elements left. Copies removed element to `out_elem` if non-NULL.
 * Returns 0 on success, -1 with errno EINVAL if out of range. */
int tam_vec_remove(tam_vec_t *v, size_t index, void *out_elem);

/* Remove element at `index` in O(1) by moving the last element into its
 * slot. Copies removed element to `out_elem` if non-NULL. Returns 0 on
 * success, -1 with errno EINVAL if out of range. */
int tam_vec_swap_remove(tam_vec_t *v, size_t index, void *out_elem);

/* Bounds-checked pointer to element at `index`, or NULL with errno EINVAL
 * if `v == NULL`, `v->elem_size == 0`, or `index >= v->len`. */
void *tam_vec_at(const tam_vec_t *v, size_t index);

/* Pointer to the last element, or NULL with errno EINVAL if empty/invalid. */
void *tam_vec_back(const tam_vec_t *v);

/* Typed access helpers (no token pasting). */
#define TAM_VEC_DATA(v, T)      ((T *)(v)->data)
#define TAM_VEC_GET(v, T, idx)  ((T *)tam_vec_at((v), (idx)))
#define TAM_VEC_PUSH(v, T, val) tam_vec_push_sized((v), &(T){ (val) }, sizeof(T))

#ifdef __cplusplus
}
#endif

#endif /* TAM_VEC_H */
