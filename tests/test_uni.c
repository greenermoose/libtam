#include "tam_uni.h"

#include <assert.h>
#include <ctype.h>
#include <inttypes.h>
#include <locale.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define UNICODE_MAX 0x110000u
#define PINNED_FNV64 UINT64_C(0xE362034EF190096F)

static uint64_t hash_all_widths(void)
{
    uint64_t h = UINT64_C(14695981039346656037);
    for (uint32_t cp = 0; cp < UNICODE_MAX; cp++) {
        int w = tam_uni_width(cp);
        assert(w >= 0 && w <= 2);
        if (cp < 0x20u || (cp >= 0x7Fu && cp < 0xA0u))
            assert(w == 0);
        else if (cp >= 0x20u && cp < 0x7Fu)
            assert(w == 1);
        else if (cp >= 0xD800u && cp <= 0xDFFFu)
            assert(w == 1);
        h ^= (uint64_t)(uint8_t)w;
        h *= UINT64_C(1099511628211);
    }
    return h;
}

static void check_known_codepoints(const char *label)
{
    assert(strcmp(TAM_UNICODE_VERSION, "17.0.0") == 0);

    /* Controls: C0, DEL, C1. */
    assert(tam_uni_width(0x0000) == 0);
    assert(tam_uni_width(0x0009) == 0);
    assert(tam_uni_width(0x001B) == 0);
    assert(tam_uni_width(0x007F) == 0);
    assert(tam_uni_width(0x0080) == 0);
    assert(tam_uni_width(0x009F) == 0);

    /* Printable ASCII. */
    assert(tam_uni_width(' ') == 1);
    assert(tam_uni_width('A') == 1);
    assert(tam_uni_width('~') == 1);

    /* Measurement table from ideas/unicode-text.md. */
    assert(tam_uni_width(0x4E00) == 2);  /* CJK ideograph */
    assert(tam_uni_width(0x4E2D) == 2);  /* CJK ideograph */
    assert(tam_uni_width(0x1F600) == 2); /* emoji, Unicode 6.1 */
    assert(tam_uni_width(0x1FA77) == 2); /* pink heart, Unicode 15.0 */
    assert(tam_uni_width(0x1F6DC) == 2); /* wireless, Unicode 15.0 */
    assert(tam_uni_width(0x1FAE8) == 2); /* shaking face, Unicode 15.0 */
    assert(tam_uni_width(0x1F1E6) == 1); /* regional indicator A */
    assert(tam_uni_width(0x1F1FF) == 1); /* regional indicator Z */

    /* Unicode 16.0 / 17.0 emoji with default Emoji_Presentation. */
    assert(tam_uni_width(0x1FA89) == 2); /* harp, Unicode 16.0 */
    assert(tam_uni_width(0x1FABE) == 2); /* leafless tree, Unicode 16.0 */
    assert(tam_uni_width(0x1FAC8) == 2); /* hairy creature, Unicode 17.0 */

    /* Combining marks (Mn, Me), including Mn + EastAsianWidth=W overlap. */
    assert(tam_uni_width(0x0301) == 0);  /* combining acute (Mn) */
    assert(tam_uni_width(0x20DD) == 0);  /* combining enclosing circle (Me) */
    assert(tam_uni_width(0x302A) == 0);  /* ideographic level tone mark (Mn, W) */
    assert(tam_uni_width(0x3099) == 0);  /* combining voiced sound mark (Mn, W) */
    assert(tam_uni_width(0x16FE4) == 0); /* Khitan small script filler (Mn, W) */

    /* Format characters (Cf) and variation selectors (Mn). */
    assert(tam_uni_width(0x00AD) == 0);  /* soft hyphen (Cf) */
    assert(tam_uni_width(0x200B) == 0);  /* ZWSP (Cf) */
    assert(tam_uni_width(0x200C) == 0);  /* ZWNJ (Cf) */
    assert(tam_uni_width(0x200D) == 0);  /* ZWJ (Cf) */
    assert(tam_uni_width(0xFEFF) == 0);  /* BOM / ZWNBSP (Cf) */
    assert(tam_uni_width(0xFE00) == 0);  /* VS1 (Mn) */
    assert(tam_uni_width(0xFE0E) == 0);  /* text presentation selector (Mn) */
    assert(tam_uni_width(0xFE0F) == 0);  /* emoji presentation selector (Mn) */
    assert(tam_uni_width(0xE0001) == 0); /* language tag (Cf) */
    assert(tam_uni_width(0xE0100) == 0); /* VS17 (Mn) */
    assert(tam_uni_width(0xE01EF) == 0); /* VS256 (Mn) */

    /* East Asian Ambiguous (A) -> 1, Fullwidth (F) -> 2, Halfwidth (H) -> 1. */
    assert(tam_uni_width(0x00B0) == 1);  /* degree sign (A) */
    assert(tam_uni_width(0x2026) == 1);  /* ellipsis (A) */
    assert(tam_uni_width(0x2500) == 1);  /* box drawing light horizontal (A) */
    assert(tam_uni_width(0x3248) == 1);  /* circled number ten on black square (A) */
    assert(tam_uni_width(0x3000) == 2);  /* ideographic space (F) */
    assert(tam_uni_width(0xFF01) == 2);  /* fullwidth exclamation mark (F) */
    assert(tam_uni_width(0xFF21) == 2);  /* fullwidth Latin capital A (F) */
    assert(tam_uni_width(0xFF61) == 1);  /* halfwidth ideographic full stop (H) */

    /* Planes 2-3 CJK extensions and out-of-range / surrogates. */
    assert(tam_uni_width(0x20000) == 2);
    assert(tam_uni_width(0x30000) == 2);
    assert(tam_uni_width(0xD800) == 1);
    assert(tam_uni_width(0xDFFF) == 1);
    assert(tam_uni_width(0x10FFFF) == 1);
    assert(tam_uni_width(0x110000) == 1);
    assert(tam_uni_width(UINT32_MAX) == 1);

    /* String width and fit under this locale. */
    const char *cjk = "\xe4\xb8\x80\xe4\xb8\xad"; /* 一中 */
    const char *emoji15 = "\xf0\x9f\xa9\xb7\xf0\x9f\x9b\x9c\xf0\x9f\xab\xa8"; /* 🩷🛜🫨 */
    assert(tam_uni_str_width(cjk, strlen(cjk)) == 4);
    assert(tam_uni_str_width(emoji15, strlen(emoji15)) == 6);
    assert(tam_uni_str_width("a\xcc\x81", 3) == 1);
    assert(tam_uni_str_width(NULL, 0) == 0);

    char buf[32];
    int used = tam_uni_fit(emoji15, strlen(emoji15), 5, buf, sizeof buf);
    assert(used == 4 && strcmp(buf, "\xf0\x9f\xa9\xb7\xf0\x9f\x9b\x9c") == 0);
    used = tam_uni_fit("a\xcc\x81" "b", 4, 1, buf, sizeof buf);
    assert(used == 1 && strcmp(buf, "a\xcc\x81") == 0);

    uint64_t got = hash_all_widths();
    if (got != PINNED_FNV64) {
        fprintf(stderr, "  [FAIL] %s: full-range digest 0x%016" PRIX64
                " != expected 0x%016" PRIX64 "\n", label, got, PINNED_FNV64);
        abort();
    }

    printf("  [PASS] %s (all 1,114,112 code points)\n", label);
}

/* Optional direct UCD verification against EastAsianWidth.txt, emoji-data.txt,
 * and DerivedGeneralCategory.txt / UnicodeData.txt. */
static char *trim_ws(char *s)
{
    while (*s != '\0' && isspace((unsigned char)*s))
        s++;
    size_t len = strlen(s);
    while (len > 0 && isspace((unsigned char)s[len - 1]))
        s[--len] = '\0';
    return s;
}

static bool parse_hex(const char *s, uint32_t *out)
{
    if (*s == '\0')
        return false;
    uint32_t v = 0;
    for (const unsigned char *p = (const unsigned char *)s; *p != '\0'; p++) {
        uint32_t d;
        if (*p >= '0' && *p <= '9') d = (uint32_t)(*p - '0');
        else if (*p >= 'A' && *p <= 'F') d = (uint32_t)(*p - 'A' + 10);
        else if (*p >= 'a' && *p <= 'f') d = (uint32_t)(*p - 'a' + 10);
        else return false;
        v = (v << 4) | d;
    }
    if (v >= UNICODE_MAX)
        return false;
    *out = v;
    return true;
}

static bool parse_range(char *s, uint32_t *lo, uint32_t *hi)
{
    s = trim_ws(s);
    char *dots = strstr(s, "..");
    if (dots != NULL) {
        *dots = '\0';
        return parse_hex(trim_ws(s), lo) &&
               parse_hex(trim_ws(dots + 2), hi) && *lo <= *hi;
    }
    if (!parse_hex(s, lo))
        return false;
    *hi = *lo;
    return true;
}

static FILE *open_ucd(const char *dir, const char *a, const char *b)
{
    char path[4096];
    snprintf(path, sizeof path, "%s/%s", dir, a);
    FILE *fp = fopen(path, "r");
    if (fp != NULL || b == NULL)
        return fp;
    snprintf(path, sizeof path, "%s/%s", dir, b);
    return fopen(path, "r");
}

static void verify_against_ucd(const char *dir)
{
    enum { F_ZERO = 1, F_EAW_W = 2, F_EP = 4, F_XP = 8 };
    uint8_t *flags = calloc(UNICODE_MAX, 1);
    assert(flags != NULL);

    FILE *fp = open_ucd(dir, "EastAsianWidth.txt", NULL);
    assert(fp != NULL);
    char line[1024];
    while (fgets(line, sizeof line, fp) != NULL) {
        char *h = strchr(line, '#');
        if (h != NULL) *h = '\0';
        char *s = trim_ws(line);
        char *semi = strchr(s, ';');
        if (semi == NULL) continue;
        *semi = '\0';
        uint32_t lo, hi;
        assert(parse_range(s, &lo, &hi));
        char *prop = trim_ws(semi + 1);
        if (strcmp(prop, "W") == 0 || strcmp(prop, "F") == 0) {
            for (uint32_t cp = lo; cp <= hi; cp++)
                flags[cp] |= F_EAW_W;
        }
    }
    fclose(fp);

    fp = open_ucd(dir, "emoji-data.txt", "emoji/emoji-data.txt");
    assert(fp != NULL);
    while (fgets(line, sizeof line, fp) != NULL) {
        char *h = strchr(line, '#');
        if (h != NULL) *h = '\0';
        char *s = trim_ws(line);
        char *semi = strchr(s, ';');
        if (semi == NULL) continue;
        *semi = '\0';
        uint32_t lo, hi;
        assert(parse_range(s, &lo, &hi));
        char *prop = trim_ws(semi + 1);
        uint8_t bit = 0;
        if (strcmp(prop, "Emoji_Presentation") == 0) bit = F_EP;
        else if (strcmp(prop, "Extended_Pictographic") == 0) bit = F_XP;
        if (bit != 0) {
            for (uint32_t cp = lo; cp <= hi; cp++)
                flags[cp] |= bit;
        }
    }
    fclose(fp);

    fp = open_ucd(dir, "DerivedGeneralCategory.txt", "extracted/DerivedGeneralCategory.txt");
    if (fp != NULL) {
        while (fgets(line, sizeof line, fp) != NULL) {
            char *h = strchr(line, '#');
            if (h != NULL) *h = '\0';
            char *s = trim_ws(line);
            char *semi = strchr(s, ';');
            if (semi == NULL) continue;
            *semi = '\0';
            uint32_t lo, hi;
            assert(parse_range(s, &lo, &hi));
            char *cat = trim_ws(semi + 1);
            if (strcmp(cat, "Mn") == 0 || strcmp(cat, "Me") == 0 ||
                strcmp(cat, "Cf") == 0 || strcmp(cat, "Cc") == 0) {
                for (uint32_t cp = lo; cp <= hi; cp++)
                    flags[cp] |= F_ZERO;
            }
        }
        fclose(fp);
    } else {
        fp = open_ucd(dir, "UnicodeData.txt", NULL);
        assert(fp != NULL);
        bool have_first = false;
        uint32_t first_cp = 0;
        while (fgets(line, sizeof line, fp) != NULL) {
            char *p1 = strchr(line, ';');
            if (p1 == NULL) continue;
            *p1++ = '\0';
            char *p2 = strchr(p1, ';');
            if (p2 == NULL) continue;
            *p2++ = '\0';
            char *p3 = strchr(p2, ';');
            if (p3 == NULL) continue;
            *p3 = '\0';
            uint32_t cp;
            assert(parse_hex(trim_ws(line), &cp));
            size_t nlen = strlen(p1);
            bool zero = strcmp(p2, "Mn") == 0 || strcmp(p2, "Me") == 0 ||
                        strcmp(p2, "Cf") == 0 || strcmp(p2, "Cc") == 0;
            if (nlen >= 8 && strcmp(p1 + nlen - 8, ", First>") == 0) {
                first_cp = cp;
                have_first = true;
            } else if (nlen >= 7 && strcmp(p1 + nlen - 7, ", Last>") == 0) {
                assert(have_first && first_cp <= cp);
                if (zero) {
                    for (uint32_t c = first_cp; c <= cp; c++)
                        flags[c] |= F_ZERO;
                }
                have_first = false;
            } else if (zero) {
                flags[cp] |= F_ZERO;
            }
        }
        fclose(fp);
    }

    for (uint32_t cp = 0; cp < UNICODE_MAX; cp++) {
        int expected;
        if ((flags[cp] & F_ZERO) != 0)
            expected = 0;
        else if ((flags[cp] & F_EAW_W) != 0 ||
                 (flags[cp] & (F_EP | F_XP)) == (F_EP | F_XP))
            expected = 2;
        else
            expected = 1;
        int got = tam_uni_width(cp);
        if (got != expected) {
            fprintf(stderr, "  [FAIL] UCD mismatch at U+%04X: got %d expected %d\n",
                    cp, got, expected);
            free(flags);
            abort();
        }
    }

    free(flags);
    printf("  [PASS] verify_against_ucd (%s)\n", dir);
}

int main(int argc, char **argv)
{
    printf("libtam Unicode width tests (Unicode %s)\n", TAM_UNICODE_VERSION);

    assert(setlocale(LC_ALL, "C") != NULL);
    check_known_codepoints("locale=C");

    if (setlocale(LC_ALL, "C.UTF-8") != NULL) {
        check_known_codepoints("locale=C.UTF-8");
    } else {
        printf("  [SKIP] locale=C.UTF-8 not installed\n");
    }

    if (argc > 1 && argv[1][0] != '\0')
        verify_against_ucd(argv[1]);

    printf("Unicode width tests passed\n");
    return 0;
}
