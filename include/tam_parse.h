#ifndef TAM_PARSE_H
#define TAM_PARSE_H

/* Strict, locale-independent number and boolean parsing (tam_parse).
 * Part of libtam.a; included by tam.h. */

#include "tam_sv.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum tam_parse_flags {
    TAM_PARSE_NONE    = 0,
    TAM_PARSE_NEWLINE = 1u << 0  /* accept at most one trailing '\n' */
};

/* Parse a signed 64-bit integer from explicit bytes `(s, len)` in `base`
 * (2..36). Accepts an optional leading '+' or '-'. Rejects empty input,
 * leading or trailing whitespace (other than one trailing '\n' when
 * TAM_PARSE_NEWLINE is set), base 0, radix prefixes such as "0x", embedded
 * NUL bytes, and trailing garbage with EINVAL; rejects out-of-range values
 * with ERANGE. Returns 0 and writes `*out` on success, or -1 with errno set
 * and `*out` untouched on failure. */
int tam_parse_i64(const char *s, size_t len, int base, unsigned flags,
                  int64_t *out);

/* Parse an unsigned 64-bit integer from explicit bytes `(s, len)` in `base`
 * (2..36). Rejects leading '+' and '-' as well as everything rejected by
 * tam_parse_i64. Returns 0 on success, or -1 with errno (EINVAL or ERANGE)
 * and `*out` untouched on failure. */
int tam_parse_u64(const char *s, size_t len, int base, unsigned flags,
                  uint64_t *out);

/* Parse a finite decimal IEEE-754 double from explicit bytes `(s, len)`
 * independent of the process or thread LC_NUMERIC locale (always using the
 * "C" locale via POSIX newlocale/uselocale). Accepts optional leading '+' or
 * '-' and optional decimal exponent [eE][+-]?[0-9]+. Rejects whitespace,
 * hex floats, NaN, Inf/Infinity, and trailing garbage with EINVAL; rejects
 * overflow, and underflow to zero (1e-400), with ERANGE, while a subnormal
 * result such as 4.9e-324 parses; ENOMEM for very long inputs if temporary
 * allocation fails. Returns 0 on success, or -1 with errno set and `*out`
 * untouched on failure. */
int tam_parse_f64(const char *s, size_t len, unsigned flags, double *out);

/* Parse a boolean from explicit bytes `(s, len)` using ASCII
 * case-insensitive matching: "1", "true", "yes", "on" -> true; "0", "false",
 * "no", "off" -> false. Rejects everything else with EINVAL and leaves
 * `*out` untouched. */
int tam_parse_bool(const char *s, size_t len, unsigned flags, bool *out);

/* String-view (tam_sv_t) entry points with identical semantics to the
 * (s, len) functions above. */
int tam_parse_sv_i64(tam_sv_t sv, int base, unsigned flags, int64_t *out);
int tam_parse_sv_u64(tam_sv_t sv, int base, unsigned flags, uint64_t *out);
int tam_parse_sv_f64(tam_sv_t sv, unsigned flags, double *out);
int tam_parse_sv_bool(tam_sv_t sv, unsigned flags, bool *out);

#ifdef __cplusplus
}
#endif

#endif /* TAM_PARSE_H */
