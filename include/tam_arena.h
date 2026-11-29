#ifndef TAM_ARENA_H
#define TAM_ARENA_H

/* Chained-block region bump allocator (tam_arena). Part of libtam.a;
 * included by tam.h.
 *
 * Allocations are aligned to max_align_t, all size arithmetic is overflow-
 * checked via tam_chk.h, and OOM returns NULL with errno ENOMEM without
 * aborting or disturbing existing allocations. Under AddressSanitizer,
 * unused and rewound arena space is poisoned so use-after-rewind is caught
 * immediately. */

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define TAM_ARENA_DEFAULT_BLOCK_SIZE 4096u

typedef struct tam_arena tam_arena_t;

/* Opaque position snapshot captured by tam_arena_mark() and restored by
 * tam_arena_rewind(). Treat the fields as internal. */
typedef struct {
    void  *block_;
    size_t used_;
} tam_arena_mark_t;

/* Create a new arena whose default block payload is `block_size` bytes
 * (0 selects TAM_ARENA_DEFAULT_BLOCK_SIZE). Blocks are allocated lazily on
 * the first allocation. Returns NULL with errno ENOMEM on failure. */
tam_arena_t *tam_arena_new(size_t block_size);

/* Free all blocks and the arena handle itself. Safe with NULL. */
void tam_arena_free(tam_arena_t *a);

/* Reset the arena for reuse: frees overflow blocks, keeps the oldest base
 * block at offset 0 (avoiding malloc in steady-state per-frame reuse), and
 * re-poisons its payload under ASan. Safe with NULL. */
void tam_arena_reset(tam_arena_t *a);

/* Allocate `size` bytes aligned to max_align_t. A `size` of 0 returns a
 * unique non-NULL aligned pointer so NULL unambiguously signals an error.
 * Returns NULL with errno EINVAL (`a == NULL`) or ENOMEM (overflow or OOM),
 * leaving existing allocations intact. */
void *tam_arena_alloc(tam_arena_t *a, size_t size);

/* Like tam_arena_alloc(), but zero-initializes the returned `size` bytes. */
void *tam_arena_alloc_zero(tam_arena_t *a, size_t size);

/* Copy `len` bytes from `src` into arena memory. Returns NULL with errno
 * EINVAL if `a == NULL` or (`len > 0 && src == NULL`), or ENOMEM on OOM. */
void *tam_arena_dup(tam_arena_t *a, const void *src, size_t len);

/* Duplicate NUL-terminated string `s` into arena memory. Returns NULL with
 * errno EINVAL (`a == NULL || s == NULL`) or ENOMEM on OOM. */
char *tam_arena_strdup(tam_arena_t *a, const char *s);

/* Duplicate at most `max_len` bytes of `s` (stopping at the first NUL) and
 * append a terminating NUL byte. Returns NULL with errno EINVAL or ENOMEM. */
char *tam_arena_strndup(tam_arena_t *a, const char *s, size_t max_len);

/* Capture the arena's current position for a later tam_arena_rewind().
 * Safe with NULL (returns an empty mark). */
tam_arena_mark_t tam_arena_mark(const tam_arena_t *a);

/* Rewind the arena to `mark`, freeing any blocks allocated after `mark` and
 * re-poisoning the unused tail of `mark`'s block under ASan. A mark stays
 * valid until tam_arena_reset() or a rewind to an earlier mark; after that,
 * passing it is a caller error, because a freed block's address can be
 * reused. A NULL arena, or a mark that matches no live block, is a no-op. */
void tam_arena_rewind(tam_arena_t *a, tam_arena_mark_t mark);

#ifdef __cplusplus
}
#endif

#endif /* TAM_ARENA_H */
