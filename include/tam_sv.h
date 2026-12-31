#ifndef TAM_SV_H
#define TAM_SV_H

/* Non-owning zero-copy string slices (tam_sv). Part of libtam.a; included
 * by tam.h and tam_parse.h.
 *
 * A tam_sv_t is a lightweight `{ const char *ptr; size_t len; }` value type
 * that may point into any buffer (not necessarily NUL-terminated) and may
 * contain embedded NUL bytes. All helpers are locale-independent and safe
 * with empty (`len == 0`) or NULL-backed views. */

#include <limits.h>
#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    const char *ptr;
    size_t      len;
} tam_sv_t;

#define TAM_SV_EMPTY ((tam_sv_t){ NULL, 0u })

/* Construct a tam_sv_t from a string literal. Concatenation with "" rejects
 * non-literal pointers at compile time. */
#define TAM_SV_LIT(lit) ((tam_sv_t){ "" lit, sizeof("" lit) - 1u })

/* printf formatting helpers: printf("key=" TAM_SV_FMT "\n", TAM_SV_ARG(sv)); */
#define TAM_SV_FMT "%.*s"
#define TAM_SV_ARG(sv) \
    (int)((sv).len > (size_t)INT_MAX ? (size_t)INT_MAX : (sv).len), \
    ((sv).ptr ? (sv).ptr : "")

static inline tam_sv_t tam_sv_from_parts(const char *ptr, size_t len) {
    return (tam_sv_t){ ptr, ptr ? len : 0u };
}

static inline bool tam_sv_is_empty(tam_sv_t sv) {
    return sv.len == 0u;
}

/* Wrap a NUL-terminated string. NULL returns TAM_SV_EMPTY. */
tam_sv_t tam_sv_from_cstr(const char *s);

/* Exact byte comparison. Two empty views are equal even if ptr is NULL. */
bool tam_sv_eq(tam_sv_t a, tam_sv_t b);

/* Exact byte comparison against a NUL-terminated string (NULL -> false). */
bool tam_sv_eq_cstr(tam_sv_t a, const char *b);

/* Locale-independent ASCII case-insensitive equality. */
bool tam_sv_ieq_ascii(tam_sv_t a, tam_sv_t b);

/* Lexicographical unsigned-byte comparison (< 0, 0, or > 0). */
int tam_sv_cmp(tam_sv_t a, tam_sv_t b);

/* Prefix and suffix tests. An empty prefix/suffix always matches. */
bool tam_sv_starts_with(tam_sv_t sv, tam_sv_t prefix);
bool tam_sv_ends_with(tam_sv_t sv, tam_sv_t suffix);

/* If *sv starts/ends with prefix/suffix, remove it in place and return true;
 * otherwise leave *sv unchanged and return false. */
bool tam_sv_strip_prefix(tam_sv_t *sv, tam_sv_t prefix);
bool tam_sv_strip_suffix(tam_sv_t *sv, tam_sv_t suffix);

/* Bounded sub-slice starting at `start` of at most `len` bytes. Clamps
 * out-of-range offsets safely without wrapping. */
tam_sv_t tam_sv_slice(tam_sv_t sv, size_t start, size_t len);

/* Locale-independent ASCII whitespace trimming (' ', '\t', '\n', '\r',
 * '\v', '\f'). */
tam_sv_t tam_sv_trim_left(tam_sv_t sv);
tam_sv_t tam_sv_trim_right(tam_sv_t sv);
tam_sv_t tam_sv_trim(tam_sv_t sv);

/* Trim leading and trailing bytes present in `chars`. */
tam_sv_t tam_sv_trim_chars(tam_sv_t sv, tam_sv_t chars);

/* Search for first/last occurrence of byte `c`. When found, writes its
 * index to *out_pos (if non-NULL) and returns true. */
bool tam_sv_find_byte(tam_sv_t sv, char c, size_t *out_pos);
bool tam_sv_rfind_byte(tam_sv_t sv, char c, size_t *out_pos);

/* Split `sv` on the first occurrence of `delim`.
 * If found: writes the prefix to *out_left, the suffix after `delim` to
 * *out_right (either may be NULL or alias the caller's variable), and
 * returns true.
 * If not found: writes `sv` to *out_left, TAM_SV_EMPTY to *out_right, and
 * returns false. */
bool tam_sv_split_byte(tam_sv_t sv, char delim,
                       tam_sv_t *out_left, tam_sv_t *out_right);

/* Advance *sv by one line (delimited by '\n', stripping an optional
 * preceding '\r') and store it in *out_line (may be NULL). Returns true
 * while lines remain, false when *sv is empty. */
bool tam_sv_next_line(tam_sv_t *sv, tam_sv_t *out_line);

/* True when item is non-empty and matches one delim-separated entry of list. */
bool tam_sv_list_contains(tam_sv_t list, char delim, const char *item);

#ifdef __cplusplus
}
#endif

#endif /* TAM_SV_H */
