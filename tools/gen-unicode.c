/* Generate src/tam_uni_tables.h from pinned Unicode Character Database files.
 *
 * Reads:
 *   - EastAsianWidth.txt
 *   - emoji-data.txt (or emoji/emoji-data.txt)
 *   - DerivedGeneralCategory.txt (or extracted/DerivedGeneralCategory.txt),
 *     falling back to UnicodeData.txt
 *   - GraphemeBreakProperty.txt (or auxiliary/GraphemeBreakProperty.txt)
 *   - DerivedCoreProperties.txt (for InCB; Consonant / Extend / Linker)
 *
 * Usage:
 *   gen-unicode [--version V] <ucd-dir> [output-path]
 *   gen-unicode --check [--version V] <ucd-dir> [header-path]
 */

#include <ctype.h>
#include <errno.h>
#include <inttypes.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define UNICODE_MAX        0x110000u
#define BLOCK_SHIFT        8u
#define BLOCK_SIZE         (1u << BLOCK_SHIFT)
#define BLOCK_BYTES        (BLOCK_SIZE / 4u)
#define MAX_BLOCKS         (UNICODE_MAX / BLOCK_SIZE)
#define DEFAULT_VERSION    "17.0.0"
#define DEFAULT_OUTPUT     "src/tam_uni_tables.h"

#define FLAG_ZERO          (1u << 0)
#define FLAG_EAW_WIDE      (1u << 1)
#define FLAG_EMOJI_PRES    (1u << 2)
#define FLAG_EXT_PICT      (1u << 3)

enum gb_prop {
    GB_OTHER = 0,
    GB_BOTH_EXTEND_ICB_EXTEND,
    GB_BOTH_EXTEND_ICB_LINKER,
    GB_BOTH_ZWJ_ICB_EXTEND,
    GB_CONTROL,
    GB_CR,
    GB_EXTEND,
    GB_EXTENDED_PICTOGRAPHIC,
    GB_HANGUL_L,
    GB_HANGUL_V,
    GB_HANGUL_T,
    GB_HANGUL_LV,
    GB_HANGUL_LVT,
    GB_ICB_CONSONANT,
    GB_ICB_EXTEND,
    GB_ICB_LINKER,
    GB_LF,
    GB_PREPEND,
    GB_REGIONAL_INDICATOR,
    GB_SPACINGMARK,
    GB_ZWJ,
    GB_COUNT
};

static uint8_t cp_flags[UNICODE_MAX];
static uint8_t cp_width[UNICODE_MAX];
static uint16_t stage1[MAX_BLOCKS];
static uint8_t stage2[MAX_BLOCKS][BLOCK_BYTES];

static uint8_t cp_gb[UNICODE_MAX];
static uint16_t gb_stage1[MAX_BLOCKS];
static uint8_t gb_stage2[MAX_BLOCKS][BLOCK_SIZE];

static void die(const char *msg)
{
    fprintf(stderr, "gen-unicode: %s\n", msg);
    exit(1);
}

static void die_path(const char *msg, const char *path)
{
    fprintf(stderr, "gen-unicode: %s: %s: %s\n", msg, path, strerror(errno));
    exit(1);
}

static FILE *open_first(const char *dir, const char *rel1, const char *rel2,
                        char *out_path, size_t out_cap)
{
    int n = snprintf(out_path, out_cap, "%s/%s", dir, rel1);
    if (n < 0 || (size_t)n >= out_cap)
        die("path too long");
    FILE *fp = fopen(out_path, "r");
    if (fp != NULL || rel2 == NULL)
        return fp;

    n = snprintf(out_path, out_cap, "%s/%s", dir, rel2);
    if (n < 0 || (size_t)n >= out_cap)
        die("path too long");
    return fopen(out_path, "r");
}

static char *trim_ws(char *s)
{
    while (*s != '\0' && isspace((unsigned char)*s))
        s++;
    size_t len = strlen(s);
    while (len > 0 && isspace((unsigned char)s[len - 1]))
        s[--len] = '\0';
    return s;
}

static bool parse_hex_u32(const char *s, uint32_t *out)
{
    if (s == NULL || *s == '\0')
        return false;
    uint32_t v = 0;
    size_t digits = 0;
    for (const unsigned char *p = (const unsigned char *)s; *p != '\0'; p++) {
        uint32_t d;
        if (*p >= '0' && *p <= '9')
            d = (uint32_t)(*p - '0');
        else if (*p >= 'A' && *p <= 'F')
            d = (uint32_t)(*p - 'A' + 10);
        else if (*p >= 'a' && *p <= 'f')
            d = (uint32_t)(*p - 'a' + 10);
        else
            return false;
        if (digits >= 8)
            return false;
        v = (v << 4) | d;
        digits++;
    }
    if (digits == 0 || v >= UNICODE_MAX)
        return false;
    *out = v;
    return true;
}

static bool parse_range(char *field, uint32_t *lo, uint32_t *hi)
{
    field = trim_ws(field);
    char *dots = strstr(field, "..");
    if (dots != NULL) {
        *dots = '\0';
        if (!parse_hex_u32(trim_ws(field), lo) ||
            !parse_hex_u32(trim_ws(dots + 2), hi) ||
            *lo > *hi)
            return false;
        return true;
    }
    if (!parse_hex_u32(field, lo))
        return false;
    *hi = *lo;
    return true;
}

static void parse_east_asian_width(const char *dir, const char *expected_ver)
{
    char path[4096];
    FILE *fp = open_first(dir, "EastAsianWidth.txt", NULL, path, sizeof path);
    if (fp == NULL)
        die_path("cannot open", path);

    char line[1024];
    bool first_line = true;
    while (fgets(line, sizeof line, fp) != NULL) {
        if (first_line) {
            first_line = false;
            if (expected_ver != NULL && expected_ver[0] != '\0') {
                char prefix[128];
                snprintf(prefix, sizeof prefix, "# EastAsianWidth-%s.txt", expected_ver);
                if (strncmp(line, prefix, strlen(prefix)) != 0) {
                    fprintf(stderr, "gen-unicode: %s: expected header '%s', got '%s'\n",
                            path, prefix, trim_ws(line));
                    fclose(fp);
                    exit(1);
                }
            }
        }
        char *hash = strchr(line, '#');
        if (hash != NULL)
            *hash = '\0';
        char *s = trim_ws(line);
        if (*s == '\0')
            continue;
        char *semi = strchr(s, ';');
        if (semi == NULL)
            continue;
        *semi = '\0';
        uint32_t lo, hi;
        if (!parse_range(s, &lo, &hi)) {
            fprintf(stderr, "gen-unicode: %s: bad range '%s'\n", path, s);
            fclose(fp);
            exit(1);
        }
        char *prop = trim_ws(semi + 1);
        if (strcmp(prop, "W") == 0 || strcmp(prop, "F") == 0) {
            for (uint32_t cp = lo; cp <= hi; cp++)
                cp_flags[cp] |= FLAG_EAW_WIDE;
        }
    }
    if (ferror(fp))
        die_path("read error", path);
    fclose(fp);
}

static void parse_emoji_data(const char *dir)
{
    char path[4096];
    FILE *fp = open_first(dir, "emoji-data.txt", "emoji/emoji-data.txt", path, sizeof path);
    if (fp == NULL)
        die_path("cannot open", path);

    char line[1024];
    while (fgets(line, sizeof line, fp) != NULL) {
        char *hash = strchr(line, '#');
        if (hash != NULL)
            *hash = '\0';
        char *s = trim_ws(line);
        if (*s == '\0')
            continue;
        char *semi = strchr(s, ';');
        if (semi == NULL)
            continue;
        *semi = '\0';
        uint32_t lo, hi;
        if (!parse_range(s, &lo, &hi)) {
            fprintf(stderr, "gen-unicode: %s: bad range '%s'\n", path, s);
            fclose(fp);
            exit(1);
        }
        char *prop = trim_ws(semi + 1);
        uint8_t bit = 0;
        if (strcmp(prop, "Emoji_Presentation") == 0)
            bit = FLAG_EMOJI_PRES;
        else if (strcmp(prop, "Extended_Pictographic") == 0)
            bit = FLAG_EXT_PICT;
        if (bit != 0) {
            for (uint32_t cp = lo; cp <= hi; cp++)
                cp_flags[cp] |= bit;
        }
    }
    if (ferror(fp))
        die_path("read error", path);
    fclose(fp);
}

static bool is_zero_gc(const char *cat)
{
    return strcmp(cat, "Mn") == 0 || strcmp(cat, "Me") == 0 ||
           strcmp(cat, "Cf") == 0 || strcmp(cat, "Cc") == 0;
}

static void parse_general_category(const char *dir)
{
    char path[4096];
    FILE *fp = open_first(dir, "DerivedGeneralCategory.txt",
                          "extracted/DerivedGeneralCategory.txt", path, sizeof path);
    if (fp != NULL) {
        char line[1024];
        while (fgets(line, sizeof line, fp) != NULL) {
            char *hash = strchr(line, '#');
            if (hash != NULL)
                *hash = '\0';
            char *s = trim_ws(line);
            if (*s == '\0')
                continue;
            char *semi = strchr(s, ';');
            if (semi == NULL)
                continue;
            *semi = '\0';
            uint32_t lo, hi;
            if (!parse_range(s, &lo, &hi)) {
                fprintf(stderr, "gen-unicode: %s: bad range '%s'\n", path, s);
                fclose(fp);
                exit(1);
            }
            char *cat = trim_ws(semi + 1);
            if (is_zero_gc(cat)) {
                for (uint32_t cp = lo; cp <= hi; cp++)
                    cp_flags[cp] |= FLAG_ZERO;
            }
        }
        if (ferror(fp))
            die_path("read error", path);
        fclose(fp);
        return;
    }

    fp = open_first(dir, "UnicodeData.txt", NULL, path, sizeof path);
    if (fp == NULL)
        die("need DerivedGeneralCategory.txt or UnicodeData.txt in UCD directory");

    char line[1024];
    bool have_first = false;
    uint32_t first_cp = 0;
    while (fgets(line, sizeof line, fp) != NULL) {
        char *p1 = strchr(line, ';');
        if (p1 == NULL)
            continue;
        *p1++ = '\0';
        char *p2 = strchr(p1, ';');
        if (p2 == NULL)
            continue;
        *p2++ = '\0';
        char *p3 = strchr(p2, ';');
        if (p3 == NULL)
            continue;
        *p3 = '\0';

        uint32_t cp;
        if (!parse_hex_u32(trim_ws(line), &cp)) {
            fprintf(stderr, "gen-unicode: %s: bad code point '%s'\n", path, line);
            fclose(fp);
            exit(1);
        }
        const char *name = p1;
        const char *cat = p2;
        size_t nlen = strlen(name);
        if (nlen >= 8 && strcmp(name + nlen - 8, ", First>") == 0) {
            first_cp = cp;
            have_first = true;
            continue;
        }
        if (nlen >= 7 && strcmp(name + nlen - 7, ", Last>") == 0) {
            if (!have_first || first_cp > cp) {
                fprintf(stderr, "gen-unicode: %s: unmatched range end U+%04X\n", path, cp);
                fclose(fp);
                exit(1);
            }
            if (is_zero_gc(cat)) {
                for (uint32_t c = first_cp; c <= cp; c++)
                    cp_flags[c] |= FLAG_ZERO;
            }
            have_first = false;
            continue;
        }
        if (is_zero_gc(cat))
            cp_flags[cp] |= FLAG_ZERO;
    }
    if (ferror(fp))
        die_path("read error", path);
    fclose(fp);
}

static void assign_gb_prop(uint32_t cp, uint8_t prop)
{
    uint8_t cur = cp_gb[cp];
    if (cur == GB_OTHER || cur == prop) {
        cp_gb[cp] = prop;
        return;
    }
    if ((cur == GB_EXTEND && prop == GB_ICB_EXTEND) ||
        (cur == GB_ICB_EXTEND && prop == GB_EXTEND)) {
        cp_gb[cp] = GB_BOTH_EXTEND_ICB_EXTEND;
        return;
    }
    if ((cur == GB_EXTEND && prop == GB_ICB_LINKER) ||
        (cur == GB_ICB_LINKER && prop == GB_EXTEND)) {
        cp_gb[cp] = GB_BOTH_EXTEND_ICB_LINKER;
        return;
    }
    if ((cur == GB_ZWJ && prop == GB_ICB_EXTEND) ||
        (cur == GB_ICB_EXTEND && prop == GB_ZWJ)) {
        cp_gb[cp] = GB_BOTH_ZWJ_ICB_EXTEND;
        return;
    }
    fprintf(stderr, "gen-unicode: unexpected grapheme property conflict at U+%04X (%u vs %u)\n",
            cp, (unsigned)cur, (unsigned)prop);
    exit(1);
}

static void parse_grapheme_break_property(const char *dir, const char *expected_ver)
{
    char path[4096];
    FILE *fp = open_first(dir, "GraphemeBreakProperty.txt",
                          "auxiliary/GraphemeBreakProperty.txt", path, sizeof path);
    if (fp == NULL)
        die_path("cannot open", path);

    char line[1024];
    bool first_line = true;
    while (fgets(line, sizeof line, fp) != NULL) {
        if (first_line) {
            first_line = false;
            if (expected_ver != NULL && expected_ver[0] != '\0') {
                char prefix[128];
                snprintf(prefix, sizeof prefix, "# GraphemeBreakProperty-%s.txt", expected_ver);
                if (strncmp(line, prefix, strlen(prefix)) != 0) {
                    fprintf(stderr, "gen-unicode: %s: expected header '%s', got '%s'\n",
                            path, prefix, trim_ws(line));
                    fclose(fp);
                    exit(1);
                }
            }
        }
        char *hash = strchr(line, '#');
        if (hash != NULL)
            *hash = '\0';
        char *s = trim_ws(line);
        if (*s == '\0')
            continue;
        char *semi = strchr(s, ';');
        if (semi == NULL)
            continue;
        *semi = '\0';
        uint32_t lo, hi;
        if (!parse_range(s, &lo, &hi)) {
            fprintf(stderr, "gen-unicode: %s: bad range '%s'\n", path, s);
            fclose(fp);
            exit(1);
        }
        char *prop = trim_ws(semi + 1);
        uint8_t val = GB_OTHER;
        if (strcmp(prop, "Control") == 0) val = GB_CONTROL;
        else if (strcmp(prop, "CR") == 0) val = GB_CR;
        else if (strcmp(prop, "LF") == 0) val = GB_LF;
        else if (strcmp(prop, "Extend") == 0) val = GB_EXTEND;
        else if (strcmp(prop, "ZWJ") == 0) val = GB_ZWJ;
        else if (strcmp(prop, "Prepend") == 0) val = GB_PREPEND;
        else if (strcmp(prop, "SpacingMark") == 0) val = GB_SPACINGMARK;
        else if (strcmp(prop, "Regional_Indicator") == 0) val = GB_REGIONAL_INDICATOR;
        else if (strcmp(prop, "L") == 0) val = GB_HANGUL_L;
        else if (strcmp(prop, "V") == 0) val = GB_HANGUL_V;
        else if (strcmp(prop, "T") == 0) val = GB_HANGUL_T;
        else if (strcmp(prop, "LV") == 0) val = GB_HANGUL_LV;
        else if (strcmp(prop, "LVT") == 0) val = GB_HANGUL_LVT;

        if (val != GB_OTHER) {
            for (uint32_t cp = lo; cp <= hi; cp++)
                assign_gb_prop(cp, val);
        }
    }
    if (ferror(fp))
        die_path("read error", path);
    fclose(fp);
}

static void parse_derived_core_properties(const char *dir)
{
    char path[4096];
    FILE *fp = open_first(dir, "DerivedCoreProperties.txt", NULL, path, sizeof path);
    if (fp == NULL)
        die_path("cannot open", path);

    char line[1024];
    while (fgets(line, sizeof line, fp) != NULL) {
        char *hash = strchr(line, '#');
        if (hash != NULL)
            *hash = '\0';
        char *s = trim_ws(line);
        if (*s == '\0')
            continue;
        char *s1 = strchr(s, ';');
        if (s1 == NULL)
            continue;
        *s1++ = '\0';
        char *s2 = strchr(s1, ';');
        if (s2 == NULL)
            continue;
        *s2++ = '\0';
        if (strcmp(trim_ws(s1), "InCB") != 0)
            continue;
        uint32_t lo, hi;
        if (!parse_range(s, &lo, &hi)) {
            fprintf(stderr, "gen-unicode: %s: bad range '%s'\n", path, s);
            fclose(fp);
            exit(1);
        }
        char *sub = trim_ws(s2);
        uint8_t val = GB_OTHER;
        if (strcmp(sub, "Consonant") == 0) val = GB_ICB_CONSONANT;
        else if (strcmp(sub, "Extend") == 0) val = GB_ICB_EXTEND;
        else if (strcmp(sub, "Linker") == 0) val = GB_ICB_LINKER;

        if (val != GB_OTHER) {
            for (uint32_t cp = lo; cp <= hi; cp++)
                assign_gb_prop(cp, val);
        }
    }
    if (ferror(fp))
        die_path("read error", path);
    fclose(fp);
}

static uint64_t finalize_grapheme_props(void)
{
    for (uint32_t cp = 0; cp < UNICODE_MAX; cp++) {
        if ((cp_flags[cp] & FLAG_EXT_PICT) != 0)
            assign_gb_prop(cp, GB_EXTENDED_PICTOGRAPHIC);
    }

    uint64_t hash = UINT64_C(14695981039346656037);
    for (uint32_t cp = 0; cp < UNICODE_MAX; cp++) {
        hash ^= (uint64_t)cp_gb[cp];
        hash *= UINT64_C(1099511628211);
    }
    return hash;
}

static void build_gb_tables(uint32_t *out_num_blocks, uint32_t *out_unique)
{
    uint32_t last_non0 = 0;
    for (uint32_t cp = 0; cp < UNICODE_MAX; cp++) {
        if (cp_gb[cp] != GB_OTHER)
            last_non0 = cp >> BLOCK_SHIFT;
    }
    uint32_t num_blocks = last_non0 + 1u;
    uint32_t unique = 0;

    for (uint32_t b = 0; b < num_blocks; b++) {
        const uint8_t *blk = cp_gb + (b << BLOCK_SHIFT);
        uint32_t found = unique;
        for (uint32_t u = 0; u < unique; u++) {
            if (memcmp(gb_stage2[u], blk, BLOCK_SIZE) == 0) {
                found = u;
                break;
            }
        }
        if (found == unique) {
            memcpy(gb_stage2[unique], blk, BLOCK_SIZE);
            unique++;
        }
        gb_stage1[b] = (uint16_t)found;
    }

    *out_num_blocks = num_blocks;
    *out_unique = unique;
}

static uint64_t compute_widths(void)
{
    uint64_t hash = UINT64_C(14695981039346656037);
    for (uint32_t cp = 0; cp < UNICODE_MAX; cp++) {
        uint8_t f = cp_flags[cp];
        uint8_t w;
        if ((f & FLAG_ZERO) != 0)
            w = 0;
        else if ((f & FLAG_EAW_WIDE) != 0 ||
                 ((f & (FLAG_EXT_PICT | FLAG_EMOJI_PRES)) ==
                  (FLAG_EXT_PICT | FLAG_EMOJI_PRES)))
            w = 2;
        else
            w = 1;
        cp_width[cp] = w;
        hash ^= (uint64_t)w;
        hash *= UINT64_C(1099511628211);
    }
    return hash;
}

static void build_tables(uint32_t *out_num_blocks, uint32_t *out_unique)
{
    uint32_t last_non1 = 0;
    for (uint32_t cp = 0; cp < UNICODE_MAX; cp++) {
        if (cp_width[cp] != 1)
            last_non1 = cp >> BLOCK_SHIFT;
    }
    uint32_t num_blocks = last_non1 + 1u;
    uint32_t unique = 0;

    for (uint32_t b = 0; b < num_blocks; b++) {
        uint8_t packed[BLOCK_BYTES];
        memset(packed, 0, sizeof packed);
        uint32_t base = b << BLOCK_SHIFT;
        for (uint32_t i = 0; i < BLOCK_SIZE; i++) {
            uint8_t w = cp_width[base + i];
            packed[i >> 2] |= (uint8_t)(w << ((i & 3u) * 2u));
        }

        uint32_t found = unique;
        for (uint32_t u = 0; u < unique; u++) {
            if (memcmp(stage2[u], packed, BLOCK_BYTES) == 0) {
                found = u;
                break;
            }
        }
        if (found == unique) {
            memcpy(stage2[unique], packed, BLOCK_BYTES);
            unique++;
        }
        stage1[b] = (uint16_t)found;
    }

    *out_num_blocks = num_blocks;
    *out_unique = unique;
}

static void emit_header(FILE *out, const char *version,
                        uint64_t width_fnv64, uint32_t w_blocks, uint32_t w_unique,
                        uint64_t gb_fnv64, uint32_t gb_blocks, uint32_t gb_unique)
{
    const char *ws1_type = w_unique <= 256u ? "uint8_t" : "uint16_t";
    size_t ws1_bytes = (size_t)w_blocks * (w_unique <= 256u ? 1u : 2u);
    size_t ws2_bytes = (size_t)w_unique * BLOCK_BYTES;

    const char *gs1_type = gb_unique <= 256u ? "uint8_t" : "uint16_t";
    size_t gs1_bytes = (size_t)gb_blocks * (gb_unique <= 256u ? 1u : 2u);
    size_t gs2_bytes = (size_t)gb_unique * BLOCK_SIZE;

    fprintf(out,
        "/* Generated by tools/gen-unicode from Unicode %s UCD data.\n"
        " * Do not edit by hand; regenerate with:\n"
        " *   tools/gen-unicode <ucd-dir> src/tam_uni_tables.h\n"
        " *\n"
        " * Derived from EastAsianWidth.txt, emoji-data.txt,\n"
        " * DerivedGeneralCategory.txt / UnicodeData.txt,\n"
        " * GraphemeBreakProperty.txt, and DerivedCoreProperties.txt.\n"
        " * Unicode data: Copyright (c) 1991-2025 Unicode, Inc.\n"
        " * Distributed under the Unicode License V3 (see UPSTREAM.md, COPYRIGHT).\n"
        " *\n"
        " * Width table: 2-bit widths packed into %u-codepoint blocks\n"
        " *   (%u stage1 entries, %u unique stage2 blocks, %zu bytes).\n"
        " * Grapheme table: 8-bit UAX #29 properties in %u-codepoint blocks\n"
        " *   (%u stage1 entries, %u unique stage2 blocks, %zu bytes).\n"
        " */\n"
        "\n"
        "#ifndef TAM_UNI_TABLES_H\n"
        "#define TAM_UNI_TABLES_H\n"
        "\n"
        "#include <stdint.h>\n"
        "\n"
        "#define TAM_UNI_TABLES_VERSION \"%s\"\n"
        "#define TAM_UNI_WIDTH_LIMIT 0x%Xu\n"
        "#define TAM_UNI_WIDTH_FNV64 UINT64_C(0x%016" PRIX64 ")\n"
        "#define TAM_UNI_GB_LIMIT 0x%Xu\n"
        "#define TAM_UNI_GB_FNV64 UINT64_C(0x%016" PRIX64 ")\n"
        "\n"
        "enum tam_uni_gb_prop {\n"
        "    TAM_UNI_GB_OTHER = 0,\n"
        "    TAM_UNI_GB_BOTH_EXTEND_ICB_EXTEND,\n"
        "    TAM_UNI_GB_BOTH_EXTEND_ICB_LINKER,\n"
        "    TAM_UNI_GB_BOTH_ZWJ_ICB_EXTEND,\n"
        "    TAM_UNI_GB_CONTROL,\n"
        "    TAM_UNI_GB_CR,\n"
        "    TAM_UNI_GB_EXTEND,\n"
        "    TAM_UNI_GB_EXTENDED_PICTOGRAPHIC,\n"
        "    TAM_UNI_GB_HANGUL_L,\n"
        "    TAM_UNI_GB_HANGUL_V,\n"
        "    TAM_UNI_GB_HANGUL_T,\n"
        "    TAM_UNI_GB_HANGUL_LV,\n"
        "    TAM_UNI_GB_HANGUL_LVT,\n"
        "    TAM_UNI_GB_ICB_CONSONANT,\n"
        "    TAM_UNI_GB_ICB_EXTEND,\n"
        "    TAM_UNI_GB_ICB_LINKER,\n"
        "    TAM_UNI_GB_LF,\n"
        "    TAM_UNI_GB_PREPEND,\n"
        "    TAM_UNI_GB_REGIONAL_INDICATOR,\n"
        "    TAM_UNI_GB_SPACINGMARK,\n"
        "    TAM_UNI_GB_ZWJ,\n"
        "    TAM_UNI_GB_COUNT\n"
        "};\n"
        "\n"
        "static const %s tam_uni_width_stage1[%u] = {\n",
        version,
        BLOCK_SIZE, w_blocks, w_unique, ws1_bytes + ws2_bytes,
        BLOCK_SIZE, gb_blocks, gb_unique, gs1_bytes + gs2_bytes,
        version,
        w_blocks << BLOCK_SHIFT, width_fnv64,
        gb_blocks << BLOCK_SHIFT, gb_fnv64,
        ws1_type, w_blocks);

    for (uint32_t i = 0; i < w_blocks; i++) {
        if (i % 16u == 0)
            fputs("    ", out);
        fprintf(out, "%3u", (unsigned)stage1[i]);
        if (i + 1u < w_blocks)
            fputc(',', out);
        if (i % 16u == 15u || i + 1u == w_blocks)
            fputc('\n', out);
        else
            fputc(' ', out);
    }

    fprintf(out,
        "};\n"
        "\n"
        "static const uint8_t tam_uni_width_stage2[%u][%u] = {\n",
        w_unique, BLOCK_BYTES);

    for (uint32_t u = 0; u < w_unique; u++) {
        fputs("    {\n", out);
        for (uint32_t j = 0; j < BLOCK_BYTES; j++) {
            if (j % 12u == 0)
                fputs("        ", out);
            fprintf(out, "0x%02Xu", (unsigned)stage2[u][j]);
            if (j + 1u < BLOCK_BYTES)
                fputc(',', out);
            if (j % 12u == 11u || j + 1u == BLOCK_BYTES)
                fputc('\n', out);
            else
                fputc(' ', out);
        }
        fprintf(out, "    }%s\n", u + 1u < w_unique ? "," : "");
    }

    fprintf(out,
        "};\n"
        "\n"
        "static const %s tam_uni_gb_stage1[%u] = {\n",
        gs1_type, gb_blocks);

    for (uint32_t i = 0; i < gb_blocks; i++) {
        if (i % 16u == 0)
            fputs("    ", out);
        fprintf(out, "%3u", (unsigned)gb_stage1[i]);
        if (i + 1u < gb_blocks)
            fputc(',', out);
        if (i % 16u == 15u || i + 1u == gb_blocks)
            fputc('\n', out);
        else
            fputc(' ', out);
    }

    fprintf(out,
        "};\n"
        "\n"
        "static const uint8_t tam_uni_gb_stage2[%u][%u] = {\n",
        gb_unique, BLOCK_SIZE);

    for (uint32_t u = 0; u < gb_unique; u++) {
        fputs("    {\n", out);
        for (uint32_t j = 0; j < BLOCK_SIZE; j++) {
            if (j % 16u == 0)
                fputs("        ", out);
            fprintf(out, "%2u", (unsigned)gb_stage2[u][j]);
            if (j + 1u < BLOCK_SIZE)
                fputc(',', out);
            if (j % 16u == 15u || j + 1u == BLOCK_SIZE)
                fputc('\n', out);
            else
                fputc(' ', out);
        }
        fprintf(out, "    }%s\n", u + 1u < gb_unique ? "," : "");
    }

    fputs(
        "};\n"
        "\n"
        "#endif\n",
        out);
}

static char *read_entire_file(const char *path, size_t *out_len)
{
    FILE *fp = fopen(path, "rb");
    if (fp == NULL)
        return NULL;
    if (fseek(fp, 0, SEEK_END) != 0) {
        fclose(fp);
        return NULL;
    }
    long sz = ftell(fp);
    if (sz < 0) {
        fclose(fp);
        return NULL;
    }
    if (fseek(fp, 0, SEEK_SET) != 0) {
        fclose(fp);
        return NULL;
    }
    char *buf = malloc((size_t)sz + 1u);
    if (buf == NULL) {
        fclose(fp);
        return NULL;
    }
    size_t got = fread(buf, 1, (size_t)sz, fp);
    fclose(fp);
    if (got != (size_t)sz) {
        free(buf);
        return NULL;
    }
    buf[got] = '\0';
    *out_len = got;
    return buf;
}

int main(int argc, char **argv)
{
    bool check_only = false;
    const char *version = DEFAULT_VERSION;
    int argi = 1;

    while (argi < argc && argv[argi][0] == '-') {
        if (strcmp(argv[argi], "--check") == 0) {
            check_only = true;
            argi++;
        } else if (strcmp(argv[argi], "--version") == 0 && argi + 1 < argc) {
            version = argv[argi + 1];
            argi += 2;
        } else {
            fprintf(stderr,
                "usage: gen-unicode [--check] [--version V] <ucd-dir> [output-path]\n");
            return 2;
        }
    }

    if (argi >= argc || argi + 2 < argc) {
        fprintf(stderr,
            "usage: gen-unicode [--check] [--version V] <ucd-dir> [output-path]\n");
        return 2;
    }

    const char *ucd_dir = argv[argi];
    const char *out_path = (argi + 1 < argc) ? argv[argi + 1] : DEFAULT_OUTPUT;

    parse_east_asian_width(ucd_dir, version);
    parse_emoji_data(ucd_dir);
    parse_general_category(ucd_dir);
    parse_grapheme_break_property(ucd_dir, version);
    parse_derived_core_properties(ucd_dir);

    uint64_t fnv64 = compute_widths();
    uint32_t num_blocks = 0, unique = 0;
    build_tables(&num_blocks, &unique);

    uint64_t gb_fnv64 = finalize_grapheme_props();
    uint32_t gb_blocks = 0, gb_unique = 0;
    build_gb_tables(&gb_blocks, &gb_unique);

    if (check_only) {
        FILE *tmp = tmpfile();
        if (tmp == NULL)
            die("tmpfile failed");
        emit_header(tmp, version, fnv64, num_blocks, unique,
                    gb_fnv64, gb_blocks, gb_unique);
        if (ferror(tmp) || fflush(tmp) != 0)
            die("failed to render header");
        long gen_sz = ftell(tmp);
        if (gen_sz < 0 || fseek(tmp, 0, SEEK_SET) != 0)
            die("failed to seek tmpfile");
        char *gen_buf = malloc((size_t)gen_sz + 1u);
        if (gen_buf == NULL)
            die("out of memory");
        if (fread(gen_buf, 1, (size_t)gen_sz, tmp) != (size_t)gen_sz)
            die("failed to read tmpfile");
        fclose(tmp);

        size_t cur_sz = 0;
        char *cur_buf = read_entire_file(out_path, &cur_sz);
        if (cur_buf == NULL) {
            free(gen_buf);
            die_path("cannot read", out_path);
        }
        bool match = (cur_sz == (size_t)gen_sz &&
                      memcmp(cur_buf, gen_buf, cur_sz) == 0);
        free(cur_buf);
        free(gen_buf);
        if (!match) {
            fprintf(stderr, "gen-unicode: %s does not match generated output\n", out_path);
            return 1;
        }
        printf("gen-unicode: %s matches Unicode %s byte-for-byte\n", out_path, version);
        return 0;
    }

    FILE *out = fopen(out_path, "wb");
    if (out == NULL)
        die_path("cannot open for writing", out_path);
    emit_header(out, version, fnv64, num_blocks, unique,
                gb_fnv64, gb_blocks, gb_unique);
    if (ferror(out) || fclose(out) != 0)
        die_path("write error", out_path);

    size_t w_total = (size_t)num_blocks * (unique <= 256u ? 1u : 2u) +
                     (size_t)unique * BLOCK_BYTES;
    size_t gb_total = (size_t)gb_blocks * (gb_unique <= 256u ? 1u : 2u) +
                      (size_t)gb_unique * BLOCK_SIZE;
    printf("gen-unicode: wrote %s (Unicode %s, width=%zu bytes [%u/%u], gb=%zu bytes [%u/%u])\n",
           out_path, version, w_total, num_blocks, unique,
           gb_total, gb_blocks, gb_unique);
    return 0;
}
