#ifndef TAM_UNI_H
#define TAM_UNI_H

#include "tam.h"

#ifdef __cplusplus
extern "C" {
#endif

/* UTF-8, terminal display width, and UAX #29 extended grapheme clusters. All
 * functions in this header use libtam's own built-in Unicode tables and do not
 * depend on the C library or the process locale. */

#define TAM_UNICODE_VERSION "17.0.0"

/* Expected length of a UTF-8 sequence from its first byte, or 0 if the byte
 * cannot begin a sequence. */
size_t tam_utf8_seq_len(unsigned char first);

/* Decode one UTF-8 sequence. Returns the bytes consumed, 1 to 4. Invalid or
 * truncated input consumes one byte and yields U+FFFD. */
size_t tam_utf8_decode(const char *s, size_t len, uint32_t *cp);

/* Encode one code point and return the bytes written, 1 to 4. Surrogates and
 * values above U+10FFFF are encoded as U+FFFD. out must have room for 4. */
size_t tam_utf8_encode(uint32_t cp, char out[4]);

/* Display width in terminal cells from libtam's pinned Unicode width table
 * (TAM_UNICODE_VERSION), independent of libc and locale:
 *   0  C0, DEL and C1 control characters (Cc), combining marks (Mn, Me), and
 *      format characters (Cf, including ZWJ, ZWNJ, ZWSP, tags and soft hyphen)
 *      plus variation selectors (Mn).
 *   2  East Asian Wide (W) and Fullwidth (F), and Extended_Pictographic code
 *      points with default Emoji_Presentation (unless zero-width above).
 *   1  All other code points (including East Asian Ambiguous, Regional
 *      Indicators, surrogates and values above U+10FFFF). */
int tam_uni_width(uint32_t cp);

/* Extended grapheme cluster break test (UAX #29, TAM_UNICODE_VERSION).
 * Returns true if there is a break between cp1 and cp2, false if they stay
 * in the same cluster. Initialize *state to 0 before the first pair of a
 * stream and pass it unchanged to each subsequent call. Passing state == NULL
 * performs a stateless single-pair check. */
bool tam_uni_grapheme_break(uint32_t cp1, uint32_t cp2, uint16_t *state);

/* Byte length of the next extended grapheme cluster (UAX #29) at s[0..len).
 * Returns 0 only when s == NULL or len == 0; otherwise returns 1..len.
 * Invalid UTF-8 bytes are decoded as U+FFFD (1 byte each). */
size_t tam_uni_grapheme_next(const char *s, size_t len);

/* Display width in terminal cells (0, 1, or 2) of a single extended grapheme
 * cluster in s[0..len) (typically bounded by tam_uni_grapheme_next):
 *   - Regional Indicator pair (flag): 2
 *   - Extended_Pictographic ZWJ sequence or VS16 emoji presentation: 2
 *   - Keycap sequence (VS16 + U+20E3): 2
 *   - Otherwise: width of the first non-zero-width code point in the cluster
 *     (0 if all code points are zero-width, e.g. CRLF or standalone marks). */
int tam_uni_cluster_width(const char *s, size_t len);

/* Width of a UTF-8 string measured by extended grapheme clusters. Control
 * bytes count as zero cells and invalid bytes count as one. */
int tam_uni_str_width(const char *s, size_t len);

/* Copy at most cells columns of s into out, never splitting an extended
 * grapheme cluster or UTF-8 sequence, and NUL-terminate. A zero-width cluster
 * after the last fitting cluster is included. Returns the width used. */
int tam_uni_fit(const char *s, size_t len, int cells, char *out, size_t out_cap);

/* Start of the character before byte offset `pos` in s: the offset of the
 * UTF-8 sequence that ends at pos, or pos - 1 when the bytes there are not a
 * valid sequence (so stepping back always makes progress). 0 when pos is 0. */
size_t tam_utf8_prev(const char *s, size_t pos);

/* True when all `len` bytes of s are valid UTF-8 (no overlong forms,
 * surrogates or values above U+10FFFF). */
bool tam_utf8_valid(const char *s, size_t len);

/* Set LC_CTYPE from the environment, falling back to C.UTF-8 when that
 * locale is not UTF-8, for callers that still use libc wide-character APIs
 * (such as mbrtowc). Does not affect tam_uni_width. True when the resulting
 * locale is UTF-8. Call it once at startup. */
bool tam_locale_init(void);

#ifdef __cplusplus
}
#endif

#endif
