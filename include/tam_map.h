#ifndef TAM_MAP_H
#define TAM_MAP_H

/* SipHash-1-3 keyed open-addressing hash map (tam_map). Part of libtam.a;
 * included by tam.h.
 *
 * Uses power-of-two capacity, linear probing, and backward-shift deletion
 * (no tombstones). Keys are binary-safe tam_sv_t slices copied on insert
 * (stored NUL-terminated) and freed on delete/clear/free; values are void *.
 * Default construction seeds SipHash-1-3 from tam_random_bytes() to resist
 * hash-flooding attacks; tam_map_new_seeded() accepts an explicit 128-bit
 * seed for deterministic tests. */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "tam_sv.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct tam_map tam_map_t;

/* Stack-allocated cursor for tam_map_next(). Treat fields as internal. */
typedef struct {
    size_t index_;
} tam_map_iter_t;

#define TAM_MAP_ITER_INIT ((tam_map_iter_t){ 0u })

/* Keyed SipHash-1-3 (64-bit hash with 128-bit key k0/k1). */
uint64_t tam_siphash13(const void *data, size_t len, uint64_t k0, uint64_t k1);

/* Create a new hash map seeded from tam_random_bytes(). `initial_cap` is the
 * expected entry count (0 allocates buckets lazily on first insert). Returns
 * NULL with errno on failure. */
tam_map_t *tam_map_new(size_t initial_cap);

/* Create a new hash map with an explicit 128-bit SipHash-1-3 seed. */
tam_map_t *tam_map_new_seeded(size_t initial_cap, uint64_t k0, uint64_t k1);

/* Free all copied keys, buckets, and the map handle. Safe with NULL. */
void tam_map_free(tam_map_t *m);

/* Remove all entries and free their copied keys, keeping the bucket array
 * and hash seed intact for reuse. Safe with NULL. */
void tam_map_clear(tam_map_t *m);

/* Current entry count and allocated bucket capacity (0 if m == NULL). */
size_t tam_map_len(const tam_map_t *m);
size_t tam_map_cap(const tam_map_t *m);

/* Pre-size buckets so at least `min_entries` can be held without resizing.
 * Returns 0 on success, -1 with errno EINVAL/ENOMEM on failure (leaving the
 * map unchanged). */
int tam_map_reserve(tam_map_t *m, size_t min_entries);

/* Insert or update `key` -> `val`.
 * Returns 1 if `key` was newly inserted, 0 if `key` already existed and its
 * value was replaced (writing the previous value to `*out_prev` if non-NULL),
 * or -1 with errno EINVAL/ENOMEM on failure (leaving the map unchanged). */
int tam_map_put(tam_map_t *m, tam_sv_t key, void *val, void **out_prev);

/* Look up `key`. Returns true if found (writing its value to `*out_val` if
 * non-NULL), false otherwise. */
bool tam_map_get(const tam_map_t *m, tam_sv_t key, void **out_val);

/* Delete `key` using backward-shift deletion (no tombstones). Returns true
 * if found and removed (writing its value to `*out_val` if non-NULL), false
 * otherwise. */
bool tam_map_del(tam_map_t *m, tam_sv_t key, void **out_val);

/* Convenience wrappers for NUL-terminated C string keys. A NULL `key`
 * returns -1 with errno EINVAL (put) or false (get/del). */
int  tam_map_put_cstr(tam_map_t *m, const char *key, void *val, void **out_prev);
bool tam_map_get_cstr(const tam_map_t *m, const char *key, void **out_val);
bool tam_map_del_cstr(tam_map_t *m, const char *key, void **out_val);

/* Advance iterator `it` to the next occupied entry. Writes key (whose `ptr`
 * is NUL-terminated) to `*out_key` and value to `*out_val` (either may be
 * NULL) and returns true, or returns false when exhausted. Mutating the map
 * invalidates active iterators. */
bool tam_map_next(const tam_map_t *m, tam_map_iter_t *it,
                  tam_sv_t *out_key, void **out_val);

#ifdef __cplusplus
}
#endif

#endif /* TAM_MAP_H */
