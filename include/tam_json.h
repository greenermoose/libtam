#ifndef TAM_JSON_H
#define TAM_JSON_H

/* Bounded, non-recursive JSON pull reader (tam_json). Part of libtam.a;
 * included by tam.h.
 *
 * Operates on an in-memory bounded buffer (read files with tam_fs_read or
 * tam_fd_read_all). Strict RFC 8259 JSON with strict UTF-8 and surrogate-pair
 * validation is the default; opt-in JSONC flags allow line and block comments
 * and trailing commas. Nesting is tracked in a fixed bitset with a mandatory
 * depth cap (default 64, ceiling 256) and zero heap allocations in the reader
 * itself. Numbers are returned as validated raw text (tam_sv_t) for exact,
 * locale-independent parsing via tam_parse_sv_* or tam_json_{i64,u64,f64}. */

#include "tam_arena.h"
#include "tam_sv.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define TAM_JSON_DEFAULT_DEPTH 64u
#define TAM_JSON_MAX_DEPTH     256u

enum tam_json_flags {
    TAM_JSON_STRICT         = 0,
    TAM_JSON_COMMENTS       = 1u << 0, /* allow // and block comments */
    TAM_JSON_TRAILING_COMMA = 1u << 1, /* allow trailing comma before } or ] */
    TAM_JSON_JSONC          = TAM_JSON_COMMENTS | TAM_JSON_TRAILING_COMMA
};

typedef struct {
    unsigned flags;      /* bitmask of enum tam_json_flags (0 = strict) */
    size_t   max_depth;  /* 0 -> TAM_JSON_DEFAULT_DEPTH; > 256 -> EINVAL */
} tam_json_opts_t;

typedef enum {
    TAM_JSON_ERROR = -1,
    TAM_JSON_END   = 0,
    TAM_JSON_OBJECT_START,
    TAM_JSON_OBJECT_END,
    TAM_JSON_ARRAY_START,
    TAM_JSON_ARRAY_END,
    TAM_JSON_KEY,
    TAM_JSON_STRING,
    TAM_JSON_NUMBER,
    TAM_JSON_TRUE,
    TAM_JSON_FALSE,
    TAM_JSON_NULL
} tam_json_type_t;

typedef struct {
    size_t      line;    /* 1-based line number of the error */
    size_t      offset;  /* 0-based byte offset in the input buffer */
    const char *reason;  /* static English description, or NULL if no error */
} tam_json_error_t;

/* Stack-allocated pull reader. Treat all fields as internal. */
typedef struct {
    const char      *src_;
    size_t           len_;
    size_t           pos_;
    size_t           line_;
    uint32_t         flags_;
    uint16_t         max_depth_;
    uint16_t         depth_;
    uint64_t         stack_[4];
    uint8_t          state_;
    int8_t           cur_type_;
    bool             cur_has_escapes_;
    size_t           tok_off_;
    size_t           tok_len_;
    tam_json_error_t err_;
} tam_json_t;

/* Initialize a pull reader over `(data, len)`. `opts` may be NULL for strict
 * JSON with TAM_JSON_DEFAULT_DEPTH (64). Returns 0 on success, or -1 with
 * errno EINVAL if `j == NULL`, `(len > 0 && data == NULL)`, `opts->max_depth`
 * exceeds TAM_JSON_MAX_DEPTH, or `opts->flags` has unknown bits. */
int tam_json_init(tam_json_t *j, const char *data, size_t len,
                  const tam_json_opts_t *opts);

/* Advance to and return the next JSON event. Returns TAM_JSON_END once the
 * root value completes cleanly with no trailing garbage, or TAM_JSON_ERROR
 * on syntax, UTF-8, or depth errors (inspect via tam_json_error()). Both
 * terminal states are sticky on subsequent calls. */
tam_json_type_t tam_json_next(tam_json_t *j);

/* Skip the current value, validating all skipped JSON against the same strict
 * rules and depth cap:
 *   - After TAM_JSON_KEY: consumes and skips the member's value.
 *   - After TAM_JSON_OBJECT_START / TAM_JSON_ARRAY_START: skips through the
 *     matching OBJECT_END / ARRAY_END.
 *   - After a scalar (STRING, NUMBER, TRUE, FALSE, NULL): no-op, returns 0.
 *   - Before the first tam_json_next(): skips the entire root value.
 * Returns 0 on success, or -1 with errno EINVAL (misuse) or EILSEQ (JSON
 * error; inspect via tam_json_error()). */
int tam_json_skip(tam_json_t *j);

/* Current nesting depth (0 at root; 1 inside a top-level object/array). */
size_t tam_json_depth(const tam_json_t *j);

/* Error details for the reader (`reason == NULL` when no error occurred). */
tam_json_error_t tam_json_error(const tam_json_t *j);

/* Raw slice for the current token:
 *   - TAM_JSON_NUMBER: validated RFC 8259 number bytes.
 *   - TAM_JSON_KEY / TAM_JSON_STRING: raw bytes inside the quotes (still
 *     escaped if tam_json_has_escapes() is true).
 *   - TAM_JSON_TRUE / FALSE / NULL: "true", "false", or "null".
 *   - Other events: TAM_SV_EMPTY. */
tam_sv_t tam_json_raw(const tam_json_t *j);

/* True when the current TAM_JSON_KEY or TAM_JSON_STRING contains at least one
 * backslash escape sequence. When false, tam_json_raw() is already the exact
 * decoded UTF-8 string. */
bool tam_json_has_escapes(const tam_json_t *j);

/* Unescape the current TAM_JSON_KEY or TAM_JSON_STRING into `buf` (size `cap`)
 * with a trailing NUL byte. Always stores the exact decoded byte length
 * (excluding NUL; may include embedded NULs from \u0000) in `*out_len` if
 * non-NULL. Passing `buf == NULL && cap == 0` measures the decoded length
 * without writing. Returns 0 on success, or -1 with errno EINVAL (wrong event
 * or bad args) or ENOBUFS (decoded_len + 1 > cap; `buf[0]` is set to '\0'
 * when `cap > 0`). */
int tam_json_string_buf(const tam_json_t *j, char *buf, size_t cap,
                        size_t *out_len);

/* Unescape the current TAM_JSON_KEY or TAM_JSON_STRING into `arena` as a
 * NUL-terminated buffer and store `{ ptr, len }` in `*out`. Returns 0 on
 * success, or -1 with errno EINVAL or ENOMEM leaving `*out` untouched. */
int tam_json_string_arena(const tam_json_t *j, tam_arena_t *arena,
                          tam_sv_t *out);

/* Unescape the current TAM_JSON_KEY or TAM_JSON_STRING into a newly malloc'd
 * NUL-terminated buffer (caller frees). Stores byte length in `*out_len` if
 * non-NULL. Returns NULL with errno EINVAL or ENOMEM on failure. */
char *tam_json_string_dup(const tam_json_t *j, size_t *out_len);

/* Zero-allocation exact UTF-8 equality comparison of the current TAM_JSON_KEY
 * or TAM_JSON_STRING against `expected` (handles escapes without allocating).
 * Returns false if `j` is NULL or not positioned on a key or string. */
bool tam_json_string_eq(const tam_json_t *j, tam_sv_t expected);
bool tam_json_string_eq_cstr(const tam_json_t *j, const char *expected);

/* Parse the current TAM_JSON_NUMBER token using libtam's strict, locale-
 * independent parsers (tam_parse_sv_i64 / u64 / f64). Returns 0 on success,
 * or -1 with errno EINVAL (not a number or wrong format, e.g. fraction for
 * i64), ERANGE (overflow/underflow), or ENOMEM, leaving `*out` untouched. */
int tam_json_i64(const tam_json_t *j, int64_t *out);
int tam_json_u64(const tam_json_t *j, uint64_t *out);
int tam_json_f64(const tam_json_t *j, double *out);

#ifdef __cplusplus
}
#endif

#endif /* TAM_JSON_H */
