#include "tam_uni.h"
#include "tam_uni_tables.h"

#include <langinfo.h>
#include <locale.h>
#include <string.h>

size_t tam_utf8_seq_len(unsigned char first)
{
    if (first < 0x80) return 1;
    if ((first & 0xE0) == 0xC0) return 2;
    if ((first & 0xF0) == 0xE0) return 3;
    if ((first & 0xF8) == 0xF0) return 4;
    return 0;
}

size_t tam_utf8_decode(const char *s, size_t len, uint32_t *cp)
{
    if (cp == NULL) return 0;
    if (s == NULL || len == 0) {
        *cp = 0xFFFD;
        return 0;
    }

    const unsigned char *b = (const unsigned char *)s;
    if (b[0] < 0x80) {
        *cp = b[0];
        return 1;
    }

    size_t need = tam_utf8_seq_len(b[0]);
    if (need == 0 || len < need) {
        *cp = 0xFFFD;
        return 1;
    }

    uint32_t value;
    switch (need) {
    case 2: value = (uint32_t)(b[0] & 0x1F); break;
    case 3: value = (uint32_t)(b[0] & 0x0F); break;
    default: value = (uint32_t)(b[0] & 0x07); break;
    }

    for (size_t i = 1; i < need; i++) {
        if ((b[i] & 0xC0) != 0x80) {
            *cp = 0xFFFD;
            return 1;
        }
        value = (value << 6) | (uint32_t)(b[i] & 0x3F);
    }

    if ((need == 2 && value < 0x80) ||
        (need == 3 && value < 0x800) ||
        (need == 4 && value < 0x10000) ||
        (value >= 0xD800 && value <= 0xDFFF) ||
        value > 0x10FFFF) {
        *cp = 0xFFFD;
        return 1;
    }

    *cp = value;
    return need;
}

size_t tam_utf8_encode(uint32_t cp, char out[4])
{
    if (out == NULL) return 0;
    if (cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) cp = 0xFFFD;

    if (cp < 0x80) {
        out[0] = (char)cp;
        return 1;
    }
    if (cp < 0x800) {
        out[0] = (char)(0xC0 | (cp >> 6));
        out[1] = (char)(0x80 | (cp & 0x3F));
        return 2;
    }
    if (cp < 0x10000) {
        out[0] = (char)(0xE0 | (cp >> 12));
        out[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
        out[2] = (char)(0x80 | (cp & 0x3F));
        return 3;
    }
    out[0] = (char)(0xF0 | (cp >> 18));
    out[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
    out[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
    out[3] = (char)(0x80 | (cp & 0x3F));
    return 4;
}

int tam_uni_width(uint32_t cp)
{
    if (cp >= 0x20u && cp < 0x7Fu)
        return 1;
    if (cp >= TAM_UNI_WIDTH_LIMIT)
        return 1;
    uint32_t blk = tam_uni_width_stage1[cp >> 8];
    uint32_t idx = cp & 0xFFu;
    return (int)((tam_uni_width_stage2[blk][idx >> 2] >> ((idx & 3u) * 2u)) & 3u);
}

static uint8_t tam_uni_gb_prop(uint32_t cp)
{
    if (cp >= 0x20u && cp < 0x7Fu)
        return TAM_UNI_GB_OTHER;
    if (cp >= TAM_UNI_GB_LIMIT)
        return TAM_UNI_GB_OTHER;
    return tam_uni_gb_stage2[tam_uni_gb_stage1[cp >> 8]][cp & 0xFFu];
}

#define GB_BIT(p) (UINT32_C(1) << (p))

#define GB_EXTEND_MASK ( \
    GB_BIT(TAM_UNI_GB_EXTEND) | \
    GB_BIT(TAM_UNI_GB_BOTH_EXTEND_ICB_EXTEND) | \
    GB_BIT(TAM_UNI_GB_BOTH_EXTEND_ICB_LINKER))

#define GB_ZWJ_MASK ( \
    GB_BIT(TAM_UNI_GB_ZWJ) | \
    GB_BIT(TAM_UNI_GB_BOTH_ZWJ_ICB_EXTEND))

#define GB_9_9A_MASK (GB_EXTEND_MASK | GB_ZWJ_MASK | GB_BIT(TAM_UNI_GB_SPACINGMARK))

static const uint32_t gb_dont_break[TAM_UNI_GB_COUNT] = {
    [TAM_UNI_GB_OTHER]                  = GB_9_9A_MASK,
    [TAM_UNI_GB_BOTH_EXTEND_ICB_EXTEND] = GB_9_9A_MASK,
    [TAM_UNI_GB_BOTH_EXTEND_ICB_LINKER] = GB_9_9A_MASK,
    [TAM_UNI_GB_BOTH_ZWJ_ICB_EXTEND]    = GB_9_9A_MASK,
    [TAM_UNI_GB_CONTROL]                = 0,
    [TAM_UNI_GB_CR]                     = GB_BIT(TAM_UNI_GB_LF),
    [TAM_UNI_GB_EXTEND]                 = GB_9_9A_MASK,
    [TAM_UNI_GB_EXTENDED_PICTOGRAPHIC]  = GB_9_9A_MASK,
    [TAM_UNI_GB_HANGUL_L]               = GB_9_9A_MASK |
                                          GB_BIT(TAM_UNI_GB_HANGUL_L) |
                                          GB_BIT(TAM_UNI_GB_HANGUL_V) |
                                          GB_BIT(TAM_UNI_GB_HANGUL_LV) |
                                          GB_BIT(TAM_UNI_GB_HANGUL_LVT),
    [TAM_UNI_GB_HANGUL_V]               = GB_9_9A_MASK |
                                          GB_BIT(TAM_UNI_GB_HANGUL_V) |
                                          GB_BIT(TAM_UNI_GB_HANGUL_T),
    [TAM_UNI_GB_HANGUL_T]               = GB_9_9A_MASK |
                                          GB_BIT(TAM_UNI_GB_HANGUL_T),
    [TAM_UNI_GB_HANGUL_LV]              = GB_9_9A_MASK |
                                          GB_BIT(TAM_UNI_GB_HANGUL_V) |
                                          GB_BIT(TAM_UNI_GB_HANGUL_T),
    [TAM_UNI_GB_HANGUL_LVT]             = GB_9_9A_MASK |
                                          GB_BIT(TAM_UNI_GB_HANGUL_T),
    [TAM_UNI_GB_ICB_CONSONANT]          = GB_9_9A_MASK,
    [TAM_UNI_GB_ICB_EXTEND]             = GB_9_9A_MASK,
    [TAM_UNI_GB_ICB_LINKER]             = GB_9_9A_MASK,
    [TAM_UNI_GB_LF]                     = 0,
    [TAM_UNI_GB_PREPEND]                = GB_9_9A_MASK |
                                          (UINT32_C(0xFFFFFFFF) & ~(
                                              GB_BIT(TAM_UNI_GB_CR) |
                                              GB_BIT(TAM_UNI_GB_LF) |
                                              GB_BIT(TAM_UNI_GB_CONTROL))),
    [TAM_UNI_GB_REGIONAL_INDICATOR]     = GB_9_9A_MASK,
    [TAM_UNI_GB_SPACINGMARK]            = GB_9_9A_MASK,
    [TAM_UNI_GB_ZWJ]                    = GB_9_9A_MASK,
};

static const uint32_t gb_flag_gb11[2 * TAM_UNI_GB_COUNT] = {
    [TAM_UNI_GB_EXTENDED_PICTOGRAPHIC] = GB_EXTEND_MASK | GB_ZWJ_MASK,
    [TAM_UNI_GB_EXTENDED_PICTOGRAPHIC + TAM_UNI_GB_COUNT] = GB_EXTEND_MASK | GB_ZWJ_MASK,
    [TAM_UNI_GB_EXTEND + TAM_UNI_GB_COUNT] = GB_EXTEND_MASK | GB_ZWJ_MASK,
    [TAM_UNI_GB_BOTH_EXTEND_ICB_EXTEND + TAM_UNI_GB_COUNT] = GB_EXTEND_MASK | GB_ZWJ_MASK,
    [TAM_UNI_GB_BOTH_EXTEND_ICB_LINKER + TAM_UNI_GB_COUNT] = GB_EXTEND_MASK | GB_ZWJ_MASK,
    [TAM_UNI_GB_ZWJ + TAM_UNI_GB_COUNT] = GB_BIT(TAM_UNI_GB_EXTENDED_PICTOGRAPHIC),
    [TAM_UNI_GB_BOTH_ZWJ_ICB_EXTEND + TAM_UNI_GB_COUNT] = GB_BIT(TAM_UNI_GB_EXTENDED_PICTOGRAPHIC),
};

static const uint32_t gb_dont_break_gb11[2 * TAM_UNI_GB_COUNT] = {
    [TAM_UNI_GB_ZWJ + TAM_UNI_GB_COUNT] = GB_BIT(TAM_UNI_GB_EXTENDED_PICTOGRAPHIC),
    [TAM_UNI_GB_BOTH_ZWJ_ICB_EXTEND + TAM_UNI_GB_COUNT] = GB_BIT(TAM_UNI_GB_EXTENDED_PICTOGRAPHIC),
};

static const uint32_t gb_flag_gb12_13[2 * TAM_UNI_GB_COUNT] = {
    [TAM_UNI_GB_REGIONAL_INDICATOR] = GB_BIT(TAM_UNI_GB_REGIONAL_INDICATOR),
};

static const uint32_t gb_dont_break_gb12_13[2 * TAM_UNI_GB_COUNT] = {
    [TAM_UNI_GB_REGIONAL_INDICATOR + TAM_UNI_GB_COUNT] = GB_BIT(TAM_UNI_GB_REGIONAL_INDICATOR),
};

bool tam_uni_grapheme_break(uint32_t cp1, uint32_t cp2, uint16_t *state)
{
    uint16_t local_state = 0;
    if (state == NULL)
        state = &local_state;

    uint16_t raw = *state;
    uint8_t p0 = (raw & (UINT16_C(1) << 8)) ? (uint8_t)(raw & 0xFFu)
                                            : tam_uni_gb_prop(cp1);
    if (p0 >= TAM_UNI_GB_COUNT)
        p0 = TAM_UNI_GB_OTHER;
    uint8_t p1 = tam_uni_gb_prop(cp2);

    bool gb11 = (raw & (UINT16_C(1) << 9)) != 0;
    bool gb12_13 = (raw & (UINT16_C(1) << 10)) != 0;
    uint8_t gb9c = (uint8_t)((raw >> 11) & 3u);

    uint32_t p1_bit = GB_BIT(p1);

    gb11 = (gb_flag_gb11[p0 + (gb11 ? TAM_UNI_GB_COUNT : 0)] & p1_bit) != 0;
    gb12_13 = (gb_flag_gb12_13[p0 + (gb12_13 ? TAM_UNI_GB_COUNT : 0)] & p1_bit) != 0;

    bool p0_icb_ext = (p0 == TAM_UNI_GB_ICB_EXTEND ||
                       p0 == TAM_UNI_GB_BOTH_EXTEND_ICB_EXTEND ||
                       p0 == TAM_UNI_GB_BOTH_ZWJ_ICB_EXTEND);
    bool p0_icb_lnk = (p0 == TAM_UNI_GB_ICB_LINKER ||
                       p0 == TAM_UNI_GB_BOTH_EXTEND_ICB_LINKER);

    if (gb9c == 0 && p0 == TAM_UNI_GB_ICB_CONSONANT)
        gb9c = 1;
    else if ((gb9c == 1 || gb9c == 2) && p0_icb_ext)
        gb9c = 2;
    else if ((gb9c == 1 || gb9c == 2) && p0_icb_lnk)
        gb9c = 3;
    else if (gb9c == 3 && (p0_icb_ext || p0_icb_lnk))
        gb9c = 3;
    else
        gb9c = (p0 == TAM_UNI_GB_ICB_CONSONANT) ? 1u : 0u;

    bool notbreak = ((gb_dont_break[p0] & p1_bit) != 0) ||
                    (gb9c == 3 && p1 == TAM_UNI_GB_ICB_CONSONANT) ||
                    ((gb_dont_break_gb11[p0 + (gb11 ? TAM_UNI_GB_COUNT : 0)] & p1_bit) != 0) ||
                    ((gb_dont_break_gb12_13[p0 + (gb12_13 ? TAM_UNI_GB_COUNT : 0)] & p1_bit) != 0);

    if (!notbreak) {
        gb11 = false;
        gb12_13 = false;
        gb9c = 0;
    }

    *state = (uint16_t)((uint16_t)p1 |
                        (UINT16_C(1) << 8) |
                        ((uint16_t)(gb11 ? 1u : 0u) << 9) |
                        ((uint16_t)(gb12_13 ? 1u : 0u) << 10) |
                        ((uint16_t)(gb9c & 3u) << 11));

    return !notbreak;
}

size_t tam_uni_grapheme_next(const char *s, size_t len)
{
    if (s == NULL || len == 0)
        return 0;

    uint32_t cp0 = 0;
    size_t pos = tam_utf8_decode(s, len, &cp0);
    if (pos == 0 || pos >= len)
        return pos;

    uint16_t state = 0;
    while (pos < len) {
        uint32_t cp1 = 0;
        size_t n = tam_utf8_decode(s + pos, len - pos, &cp1);
        if (n == 0)
            break;
        if (tam_uni_grapheme_break(cp0, cp1, &state))
            break;
        cp0 = cp1;
        pos += n;
    }
    return pos;
}

int tam_uni_cluster_width(const char *s, size_t len)
{
    if (s == NULL || len == 0)
        return 0;

    int base_w = 0;
    int ri_count = 0;
    bool has_ext_pict = false;
    bool has_zwj = false;
    bool has_vs16 = false;
    bool has_keycap = false;

    size_t i = 0;
    while (i < len) {
        uint32_t cp = 0;
        size_t n = tam_utf8_decode(s + i, len - i, &cp);
        if (n == 0)
            break;
        if (base_w == 0) {
            int w = tam_uni_width(cp);
            if (w > 0)
                base_w = w;
        }
        uint8_t prop = tam_uni_gb_prop(cp);
        if (prop == TAM_UNI_GB_REGIONAL_INDICATOR)
            ri_count++;
        else if (prop == TAM_UNI_GB_EXTENDED_PICTOGRAPHIC)
            has_ext_pict = true;
        else if (prop == TAM_UNI_GB_ZWJ || prop == TAM_UNI_GB_BOTH_ZWJ_ICB_EXTEND)
            has_zwj = true;

        if (cp == 0xFE0Fu)
            has_vs16 = true;
        else if (cp == 0x20E3u)
            has_keycap = true;

        i += n;
    }

    if (ri_count >= 2)
        return 2;
    if (has_ext_pict && (has_zwj || has_vs16))
        return 2;
    if (has_vs16 && has_keycap)
        return 2;
    return base_w;
}

int tam_uni_str_width(const char *s, size_t len)
{
    if (s == NULL || len == 0)
        return 0;

    int total = 0;
    size_t i = 0;
    while (i < len) {
        size_t n = tam_uni_grapheme_next(s + i, len - i);
        if (n == 0)
            break;
        int width = tam_uni_cluster_width(s + i, n);
        if (width > 0) {
            if (total > 0x3FFFFFFF - width)
                return 0x3FFFFFFF;
            total += width;
        }
        i += n;
    }
    return total;
}

int tam_uni_fit(const char *s, size_t len, int cells, char *out, size_t out_cap)
{
    if (out == NULL || out_cap == 0)
        return 0;
    out[0] = '\0';
    if (s == NULL || cells <= 0)
        return 0;

    size_t used_bytes = 0;
    int used_cells = 0;
    size_t i = 0;
    while (i < len) {
        size_t n = tam_uni_grapheme_next(s + i, len - i);
        if (n == 0)
            break;
        if (n > out_cap - 1 - used_bytes)
            break;

        int width = tam_uni_cluster_width(s + i, n);
        if (width > 0 && used_cells + width > cells)
            break;

        memcpy(out + used_bytes, s + i, n);
        used_bytes += n;
        if (width > 0)
            used_cells += width;
        i += n;
    }
    out[used_bytes] = '\0';
    return used_cells;
}

size_t tam_utf8_prev(const char *s, size_t pos)
{
    if (s == NULL || pos == 0) return 0;
    const unsigned char *b = (const unsigned char *)s;
    size_t start = pos - 1;
    for (int back = 0; back < 3 && start > 0 && (b[start] & 0xC0) == 0x80; back++)
        start--;
    uint32_t cp;
    size_t used = tam_utf8_decode(s + start, pos - start, &cp);
    return start + used == pos ? start : pos - 1;
}

bool tam_utf8_valid(const char *s, size_t len)
{
    if (s == NULL) return len == 0;
    const unsigned char *b = (const unsigned char *)s;
    size_t i = 0;
    while (i < len) {
        if (b[i] < 0x80) {
            i++;
            continue;
        }
        uint32_t cp;
        size_t used = tam_utf8_decode(s + i, len - i, &cp);
        /* A one-byte result for a byte >= 0x80 is the invalid case; a real
         * U+FFFD is three bytes long. */
        if (used <= 1) return false;
        i += used;
    }
    return true;
}

bool tam_locale_init(void)
{
    if (setlocale(LC_CTYPE, "") != NULL && strcmp(nl_langinfo(CODESET), "UTF-8") == 0)
        return true;
    if (setlocale(LC_CTYPE, "C.UTF-8") != NULL && strcmp(nl_langinfo(CODESET), "UTF-8") == 0)
        return true;
    return false;
}
