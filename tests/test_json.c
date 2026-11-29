#include "tam.h"
#include <assert.h>
#include <dirent.h>
#include <errno.h>
#include <locale.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void test_init_args(void) {
    tam_json_t j;
    assert(tam_json_init(NULL, "{}", 2, NULL) == -1 && errno == EINVAL);
    assert(tam_json_init(&j, NULL, 1, NULL) == -1 && errno == EINVAL);
    assert(tam_json_next(&j) == TAM_JSON_ERROR);
    assert(tam_json_error(&j).reason != NULL);

    /* NULL with len == 0 is valid (empty input -> unexpected end of input). */
    assert(tam_json_init(&j, NULL, 0, NULL) == 0);
    assert(tam_json_next(&j) == TAM_JSON_ERROR);
    assert(tam_json_error(&j).offset == 0u);
    assert(tam_json_error(&j).line == 1u);

    tam_json_opts_t bad_depth = { .flags = TAM_JSON_STRICT, .max_depth = TAM_JSON_MAX_DEPTH + 1u };
    assert(tam_json_init(&j, "{}", 2, &bad_depth) == -1 && errno == EINVAL);

    tam_json_opts_t bad_flags = { .flags = 1u << 10, .max_depth = 0 };
    assert(tam_json_init(&j, "{}", 2, &bad_flags) == -1 && errno == EINVAL);

    tam_json_opts_t max_ok = { .flags = TAM_JSON_STRICT, .max_depth = TAM_JSON_MAX_DEPTH };
    assert(tam_json_init(&j, "{}", 2, &max_ok) == 0);
    assert(tam_json_next(&j) == TAM_JSON_OBJECT_START);
    assert(tam_json_next(&j) == TAM_JSON_OBJECT_END);
    assert(tam_json_next(&j) == TAM_JSON_END);
    assert(tam_json_next(&j) == TAM_JSON_END); /* sticky */

    /* NULL reader accessors */
    assert(tam_json_next(NULL) == TAM_JSON_ERROR);
    assert(tam_json_skip(NULL) == -1 && errno == EINVAL);
    assert(tam_json_depth(NULL) == 0u);
    assert(tam_json_error(NULL).reason == NULL);
    assert(tam_sv_is_empty(tam_json_raw(NULL)));
    assert(!tam_json_has_escapes(NULL));
    assert(!tam_json_string_eq_cstr(NULL, "x"));
}

static void test_basic_events_and_numbers(void) {
    const char *doc =
        " { \"name\" : \"tam\" , \"n\" : -42 , \"u\" : 18446744073709551615 ,"
        " \"f\" : 3.25e+2 , \"t\" : true , \"fa\" : false , \"z\" : null ,"
        " \"arr\" : [ 1 , {} , [] ] } ";
    tam_json_t j;
    assert(tam_json_init(&j, doc, strlen(doc), NULL) == 0);

    assert(tam_json_next(&j) == TAM_JSON_OBJECT_START);
    assert(tam_json_depth(&j) == 1u);

    assert(tam_json_next(&j) == TAM_JSON_KEY);
    assert(tam_json_string_eq_cstr(&j, "name"));
    assert(!tam_json_has_escapes(&j));
    assert(tam_json_next(&j) == TAM_JSON_STRING);
    assert(tam_json_string_eq(&j, TAM_SV_LIT("tam")));

    assert(tam_json_next(&j) == TAM_JSON_KEY);
    assert(tam_json_string_eq_cstr(&j, "n"));
    assert(tam_json_next(&j) == TAM_JSON_NUMBER);
    assert(tam_sv_eq_cstr(tam_json_raw(&j), "-42"));
    int64_t iv = 0;
    assert(tam_json_i64(&j, &iv) == 0 && iv == -42);
    uint64_t uv = 99;
    assert(tam_json_u64(&j, &uv) == -1 && errno == EINVAL && uv == 99);

    assert(tam_json_next(&j) == TAM_JSON_KEY);
    assert(tam_json_string_eq_cstr(&j, "u"));
    assert(tam_json_next(&j) == TAM_JSON_NUMBER);
    assert(tam_json_u64(&j, &uv) == 0 && uv == UINT64_MAX);
    assert(tam_json_i64(&j, &iv) == -1 && errno == ERANGE && iv == -42);

    assert(tam_json_next(&j) == TAM_JSON_KEY);
    assert(tam_json_string_eq_cstr(&j, "f"));
    assert(tam_json_next(&j) == TAM_JSON_NUMBER);
    double dv = 0.0;
    assert(tam_json_f64(&j, &dv) == 0 && fabs(dv - 325.0) < 1e-12);
    assert(tam_json_i64(&j, &iv) == -1 && errno == EINVAL);

    assert(tam_json_next(&j) == TAM_JSON_KEY);
    assert(tam_json_next(&j) == TAM_JSON_TRUE);
    assert(tam_sv_eq_cstr(tam_json_raw(&j), "true"));

    assert(tam_json_next(&j) == TAM_JSON_KEY);
    assert(tam_json_next(&j) == TAM_JSON_FALSE);
    assert(tam_sv_eq_cstr(tam_json_raw(&j), "false"));

    assert(tam_json_next(&j) == TAM_JSON_KEY);
    assert(tam_json_next(&j) == TAM_JSON_NULL);
    assert(tam_sv_eq_cstr(tam_json_raw(&j), "null"));

    assert(tam_json_next(&j) == TAM_JSON_KEY);
    assert(tam_json_string_eq_cstr(&j, "arr"));
    assert(tam_json_next(&j) == TAM_JSON_ARRAY_START);
    assert(tam_json_depth(&j) == 2u);
    assert(tam_json_next(&j) == TAM_JSON_NUMBER);
    assert(tam_json_next(&j) == TAM_JSON_OBJECT_START);
    assert(tam_json_depth(&j) == 3u);
    assert(tam_json_next(&j) == TAM_JSON_OBJECT_END);
    assert(tam_json_depth(&j) == 2u);
    assert(tam_json_next(&j) == TAM_JSON_ARRAY_START);
    assert(tam_json_next(&j) == TAM_JSON_ARRAY_END);
    assert(tam_json_next(&j) == TAM_JSON_ARRAY_END);
    assert(tam_json_depth(&j) == 1u);

    assert(tam_json_next(&j) == TAM_JSON_OBJECT_END);
    assert(tam_json_depth(&j) == 0u);
    assert(tam_json_next(&j) == TAM_JSON_END);
    assert(tam_json_error(&j).reason == NULL);
}

static void test_strings_and_escapes(void) {
    /* All 8 escapes + BMP \u + surrogate pair (U+1D11E = F0 9D 84 9E) + \u0000 */
    const char *doc =
        "\"\\\"\\\\\\/\\b\\f\\n\\r\\t\\u00e9\\uD834\\uDD1E\\u0000end\"";
    const char expected[] = "\"\\/\b\f\n\r\t\xC3\xA9\xF0\x9D\x84\x9E\0end";
    const size_t expected_len = sizeof(expected) - 1u;

    tam_json_t j;
    assert(tam_json_init(&j, doc, strlen(doc), NULL) == 0);
    assert(tam_json_next(&j) == TAM_JSON_STRING);
    assert(tam_json_has_escapes(&j));
    assert(tam_json_string_eq(&j, tam_sv_from_parts(expected, expected_len)));
    assert(!tam_json_string_eq(&j, tam_sv_from_parts(expected, expected_len - 1u)));
    assert(!tam_json_string_eq_cstr(&j, "short"));

    /* Measure mode */
    size_t len = 0;
    assert(tam_json_string_buf(&j, NULL, 0u, &len) == 0);
    assert(len == expected_len);

    /* Too small -> ENOBUFS, NUL-terminated buf[0] */
    char small[4] = "xxx";
    assert(tam_json_string_buf(&j, small, sizeof(small), &len) == -1);
    assert(errno == ENOBUFS);
    assert(len == expected_len);
    assert(small[0] == '\0');

    /* Exact fit (decoded_len + 1) */
    char exact[64];
    assert(tam_json_string_buf(&j, exact, expected_len + 1u, &len) == 0);
    assert(len == expected_len);
    assert(memcmp(exact, expected, expected_len) == 0);
    assert(exact[expected_len] == '\0');

    /* Arena decoding */
    tam_arena_t *a = tam_arena_new(0);
    assert(a != NULL);
    tam_sv_t asv = TAM_SV_EMPTY;
    assert(tam_json_string_arena(&j, a, &asv) == 0);
    assert(asv.len == expected_len);
    assert(memcmp(asv.ptr, expected, expected_len) == 0);
    assert(asv.ptr[expected_len] == '\0');
    tam_arena_free(a);

    /* Heap dup decoding */
    size_t dlen = 0;
    char *dup = tam_json_string_dup(&j, &dlen);
    assert(dup != NULL);
    assert(dlen == expected_len);
    assert(memcmp(dup, expected, expected_len) == 0);
    assert(dup[expected_len] == '\0');
    free(dup);

    /* Empty string */
    assert(tam_json_init(&j, "\"\"", 2, NULL) == 0);
    assert(tam_json_next(&j) == TAM_JSON_STRING);
    assert(!tam_json_has_escapes(&j));
    assert(tam_json_string_eq_cstr(&j, ""));
    char one[1] = { 'x' };
    assert(tam_json_string_buf(&j, one, 1, &len) == 0 && len == 0 && one[0] == '\0');
    assert(tam_json_next(&j) == TAM_JSON_END);
}

static void test_skip(void) {
    const char *doc =
        "{\"skip_obj\":{\"a\":[1,2,{\"b\":true}],\"c\":\"ok\"},"
        "\"keep\":42,\"skip_arr\":[1,[2,3]],\"skip_scalar\":\"bye\",\"last\":true}";
    tam_json_t j;
    assert(tam_json_init(&j, doc, strlen(doc), NULL) == 0);
    assert(tam_json_next(&j) == TAM_JSON_OBJECT_START);

    /* Skip nested object directly after KEY */
    assert(tam_json_next(&j) == TAM_JSON_KEY);
    assert(tam_json_string_eq_cstr(&j, "skip_obj"));
    assert(tam_json_skip(&j) == 0);
    assert(tam_json_depth(&j) == 1u);

    /* Read kept value */
    assert(tam_json_next(&j) == TAM_JSON_KEY);
    assert(tam_json_string_eq_cstr(&j, "keep"));
    assert(tam_json_next(&j) == TAM_JSON_NUMBER);
    int64_t iv = 0;
    assert(tam_json_i64(&j, &iv) == 0 && iv == 42);
    /* Skip after scalar is a no-op */
    assert(tam_json_skip(&j) == 0);

    /* Skip array after reading ARRAY_START */
    assert(tam_json_next(&j) == TAM_JSON_KEY);
    assert(tam_json_string_eq_cstr(&j, "skip_arr"));
    assert(tam_json_next(&j) == TAM_JSON_ARRAY_START);
    assert(tam_json_skip(&j) == 0);
    assert(tam_json_depth(&j) == 1u);

    /* Skip scalar directly after KEY */
    assert(tam_json_next(&j) == TAM_JSON_KEY);
    assert(tam_json_string_eq_cstr(&j, "skip_scalar"));
    assert(tam_json_skip(&j) == 0);

    /* Final member */
    assert(tam_json_next(&j) == TAM_JSON_KEY);
    assert(tam_json_string_eq_cstr(&j, "last"));
    assert(tam_json_next(&j) == TAM_JSON_TRUE);
    assert(tam_json_next(&j) == TAM_JSON_OBJECT_END);
    assert(tam_json_next(&j) == TAM_JSON_END);

    /* Skip entire root before first next() */
    assert(tam_json_init(&j, doc, strlen(doc), NULL) == 0);
    assert(tam_json_skip(&j) == 0);
    assert(tam_json_next(&j) == TAM_JSON_END);

    /* Invalid skipped content must still fail */
    const char *bad = "{\"a\":{\"broken\":\\x},\"b\":1}";
    assert(tam_json_init(&j, bad, strlen(bad), NULL) == 0);
    assert(tam_json_next(&j) == TAM_JSON_OBJECT_START);
    assert(tam_json_next(&j) == TAM_JSON_KEY);
    assert(tam_json_skip(&j) == -1 && errno == EILSEQ);
    assert(tam_json_error(&j).reason != NULL);
}

static void test_depth_cap(void) {
    /* Exact boundary: depth 64 succeeds, depth 65 fails with default opts. */
    char ok64[129];
    memset(ok64, '[', 64);
    memset(ok64 + 64, ']', 64);
    ok64[128] = '\0';

    tam_json_t j;
    assert(tam_json_init(&j, ok64, 128, NULL) == 0);
    size_t max_seen = 0;
    tam_json_type_t ev;
    while ((ev = tam_json_next(&j)) > 0) {
        if (tam_json_depth(&j) > max_seen) max_seen = tam_json_depth(&j);
    }
    assert(ev == TAM_JSON_END && max_seen == 64u);

    char bad65[131];
    memset(bad65, '[', 65);
    memset(bad65 + 65, ']', 65);
    bad65[130] = '\0';
    assert(tam_json_init(&j, bad65, 130, NULL) == 0);
    while ((ev = tam_json_next(&j)) > 0) {}
    assert(ev == TAM_JSON_ERROR);
    assert(tam_json_error(&j).offset == 64u);

    /* Custom max_depth = 256 succeeds at 256, fails at 257 */
    char ok256[512];
    memset(ok256, '[', 256);
    memset(ok256 + 256, ']', 256);
    tam_json_opts_t opts = { .flags = TAM_JSON_STRICT, .max_depth = 256u };
    assert(tam_json_init(&j, ok256, 512, &opts) == 0);
    while ((ev = tam_json_next(&j)) > 0) {}
    assert(ev == TAM_JSON_END);

    char bad257[514];
    memset(bad257, '[', 257);
    memset(bad257 + 257, ']', 257);
    assert(tam_json_init(&j, bad257, 514, &opts) == 0);
    while ((ev = tam_json_next(&j)) > 0) {}
    assert(ev == TAM_JSON_ERROR && tam_json_error(&j).offset == 256u);
}

static void test_jsonc_and_errors(void) {
    const char *jsonc =
        "// top comment\n"
        "{\n"
        "  /* block\n"
        "     comment */\n"
        "  \"a\": [1, 2, ], // trailing array comma\n"
        "  \"b\": 3,\n"
        "} // trailing eof comment";

    /* Strict mode rejects comments */
    tam_json_t j;
    assert(tam_json_init(&j, jsonc, strlen(jsonc), NULL) == 0);
    assert(tam_json_next(&j) == TAM_JSON_ERROR);
    assert(tam_json_error(&j).line == 1u && tam_json_error(&j).offset == 0u);

    /* JSONC mode accepts comments and trailing commas */
    tam_json_opts_t jopts = { .flags = TAM_JSON_JSONC, .max_depth = 0 };
    assert(tam_json_init(&j, jsonc, strlen(jsonc), &jopts) == 0);
    tam_json_type_t ev;
    int count = 0;
    while ((ev = tam_json_next(&j)) > 0) count++;
    assert(ev == TAM_JSON_END && count == 9);

    /* Comments-only flag rejects trailing comma */
    tam_json_opts_t copts = { .flags = TAM_JSON_COMMENTS, .max_depth = 0 };
    const char *tc = "[1,]";
    assert(tam_json_init(&j, tc, strlen(tc), &copts) == 0);
    assert(tam_json_next(&j) == TAM_JSON_ARRAY_START);
    assert(tam_json_next(&j) == TAM_JSON_NUMBER);
    assert(tam_json_next(&j) == TAM_JSON_ERROR);

    /* JSONC still rejects leading/double commas and unterminated block comments */
    const char *bad_jsonc[] = {
        "[,]", "[1,,2]", "{,}", "{\"a\":1,,}", "/* unterminated", "1 / 2"
    };
    for (size_t i = 0; i < TAM_ARRAY_LEN(bad_jsonc); i++) {
        assert(tam_json_init(&j, bad_jsonc[i], strlen(bad_jsonc[i]), &jopts) == 0);
        while ((ev = tam_json_next(&j)) > 0) {}
        assert(ev == TAM_JSON_ERROR);
        assert(tam_json_error(&j).reason != NULL);
    }

    /* Line number accuracy after multiline block comment */
    const char *err_line = "{\n  /* line2\n     line3 */\n  \"x\": bad\n}";
    assert(tam_json_init(&j, err_line, strlen(err_line), &jopts) == 0);
    while ((ev = tam_json_next(&j)) > 0) {}
    assert(ev == TAM_JSON_ERROR);
    assert(tam_json_error(&j).line == 4u);
}

static void test_utf8_and_truncation(void) {
    /* Invalid UTF-8 byte sequences inside strings */
    const char *bad_utf8[] = {
        "\"\x80\"",                 /* stray continuation */
        "\"\xC0\xAF\"",             /* overlong 2-byte '/' */
        "\"\xC1\xBF\"",             /* overlong 2-byte */
        "\"\xE0\x80\xAF\"",         /* overlong 3-byte */
        "\"\xED\xA0\x80\"",         /* UTF-8 surrogate U+D800 */
        "\"\xED\xBF\xBF\"",         /* UTF-8 surrogate U+DFFF */
        "\"\xF0\x80\x80\xAF\"",     /* overlong 4-byte */
        "\"\xF4\x90\x80\x80\"",     /* > U+10FFFF */
        "\"\xF5\x80\x80\x80\"",     /* invalid 4-byte lead */
        "\"\xC2\"",                 /* truncated 2-byte */
        "\"\xE2\x82\"",             /* truncated 3-byte */
        "\"\xF0\x9D\x84\"",         /* truncated 4-byte */
        "\"\\uD800\"",              /* lone high surrogate */
        "\"\\uDC00\"",              /* lone low surrogate */
        "\"\\uDC00\\uD800\"",       /* inverted surrogate pair */
        "\"\\uD800\\u0041\"",       /* high surrogate + non-low */
        "\"\\u123\"",               /* short \u */
        "\"\\u123G\""               /* non-hex \u */
    };
    for (size_t i = 0; i < TAM_ARRAY_LEN(bad_utf8); i++) {
        tam_json_t j;
        assert(tam_json_init(&j, bad_utf8[i], strlen(bad_utf8[i]), NULL) == 0);
        assert(tam_json_next(&j) == TAM_JSON_ERROR);
        assert(tam_json_error(&j).reason != NULL);
    }

    /* Truncation of a valid document at every prefix length must fail cleanly */
    const char *full = "{\"k\":\"v\\n\\u0041\",\"n\":123.45e-6,\"a\":[true,false,null]}";
    size_t flen = strlen(full);
    for (size_t cut = 0; cut < flen; cut++) {
        tam_json_t j;
        assert(tam_json_init(&j, full, cut, NULL) == 0);
        tam_json_type_t ev;
        while ((ev = tam_json_next(&j)) > 0) {}
        assert(ev == TAM_JSON_ERROR);
    }
}

/* Recorded decisions for all 35 JSONTestSuite i_ (implementation-defined) files.
 * true = accept, false = reject. */
typedef struct {
    const char *name;
    bool        accept;
} i_decision_t;

static const i_decision_t I_DECISIONS[] = {
    /* 10 syntactically valid RFC 8259 numbers: accepted as raw validated slices */
    { "i_number_double_huge_neg_exp.json",                     true  },
    { "i_number_huge_exp.json",                                true  },
    { "i_number_neg_int_huge_exp.json",                        true  },
    { "i_number_pos_double_huge_exp.json",                     true  },
    { "i_number_real_neg_overflow.json",                       true  },
    { "i_number_real_pos_overflow.json",                       true  },
    { "i_number_real_underflow.json",                          true  },
    { "i_number_too_big_neg_int.json",                         true  },
    { "i_number_too_big_pos_int.json",                         true  },
    { "i_number_very_big_negative_int.json",                   true  },
    /* 23 invalid UTF-8, surrogate, UTF-16, and Latin-1 string/key files: rejected */
    { "i_object_key_lone_2nd_surrogate.json",                  false },
    { "i_string_1st_surrogate_but_2nd_missing.json",           false },
    { "i_string_1st_valid_surrogate_2nd_invalid.json",         false },
    { "i_string_incomplete_surrogate_and_escape_valid.json",   false },
    { "i_string_incomplete_surrogate_pair.json",               false },
    { "i_string_incomplete_surrogates_escape_valid.json",      false },
    { "i_string_invalid_lonely_surrogate.json",                false },
    { "i_string_invalid_surrogate.json",                       false },
    { "i_string_invalid_utf-8.json",                           false },
    { "i_string_inverted_surrogates_U+1D11E.json",             false },
    { "i_string_iso_latin_1.json",                             false },
    { "i_string_lone_second_surrogate.json",                   false },
    { "i_string_lone_utf8_continuation_byte.json",             false },
    { "i_string_not_in_unicode_range.json",                    false },
    { "i_string_overlong_sequence_2_bytes.json",               false },
    { "i_string_overlong_sequence_6_bytes.json",               false },
    { "i_string_overlong_sequence_6_bytes_null.json",          false },
    { "i_string_truncated-utf-8.json",                         false },
    { "i_string_utf16BE_no_BOM.json",                          false },
    { "i_string_utf16LE_no_BOM.json",                          false },
    { "i_string_UTF-16LE_with_BOM.json",                       false },
    { "i_string_UTF-8_invalid_sequence.json",                  false },
    { "i_string_UTF8_surrogate_U+D800.json",                   false },
    /* Structure limits & BOM: rejected under default cap (64) and strict no-BOM */
    { "i_structure_500_nested_arrays.json",                    false },
    { "i_structure_UTF-8_BOM_empty_object.json",               false }
};

static bool parse_whole_doc(const char *buf, size_t len) {
    tam_json_t j;
    assert(tam_json_init(&j, buf, len, NULL) == 0);
    tam_json_type_t ev;
    while ((ev = tam_json_next(&j)) > 0) {
        if (ev == TAM_JSON_KEY || ev == TAM_JSON_STRING) {
            size_t dlen = 0;
            char *s = tam_json_string_dup(&j, &dlen);
            assert(s != NULL);
            assert(tam_json_string_eq(&j, tam_sv_from_parts(s, dlen)));
            free(s);
        }
    }
    if (ev == TAM_JSON_END) {
        assert(tam_json_depth(&j) == 0u);
        assert(tam_json_error(&j).reason == NULL);
        return true;
    }
    assert(ev == TAM_JSON_ERROR);
    assert(tam_json_error(&j).reason != NULL);
    return false;
}

static void test_json_test_suite(void) {
    const char *dir = "tests/data/json-test-suite";
    DIR *d = opendir(dir);
    assert(d != NULL);

    size_t y_count = 0, n_count = 0, i_count = 0;
    bool i_seen[TAM_ARRAY_LEN(I_DECISIONS)];
    memset(i_seen, 0, sizeof(i_seen));

    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        const char *name = de->d_name;
        if (name[0] == '.') continue;
        char path[512];
        int pn = snprintf(path, sizeof(path), "%s/%s", dir, name);
        assert(pn > 0 && (size_t)pn < sizeof(path));

        size_t flen = 0;
        char *buf = tam_fs_read(path, 1024u * 1024u, &flen);
        assert(buf != NULL);

        bool parsed = parse_whole_doc(buf, flen);
        if (strncmp(name, "y_", 2) == 0) {
            if (!parsed) {
                fprintf(stderr, "FAIL y_ rejected: %s\n", name);
                abort();
            }
            y_count++;
        } else if (strncmp(name, "n_", 2) == 0) {
            if (parsed) {
                fprintf(stderr, "FAIL n_ accepted: %s\n", name);
                abort();
            }
            n_count++;
        } else if (strncmp(name, "i_", 2) == 0) {
            bool found = false;
            for (size_t k = 0; k < TAM_ARRAY_LEN(I_DECISIONS); k++) {
                if (strcmp(name, I_DECISIONS[k].name) == 0) {
                    found = true;
                    i_seen[k] = true;
                    if (parsed != I_DECISIONS[k].accept) {
                        fprintf(stderr, "FAIL i_ mismatch (%s): expected %s, got %s\n",
                                name, I_DECISIONS[k].accept ? "accept" : "reject",
                                parsed ? "accept" : "reject");
                        abort();
                    }
                    break;
                }
            }
            if (!found) {
                fprintf(stderr, "FAIL unrecorded i_ file: %s\n", name);
                abort();
            }
            i_count++;
        }
        free(buf);
    }
    closedir(d);

    assert(y_count == 95u);
    assert(n_count == 188u);
    assert(i_count == 35u);
    assert(TAM_ARRAY_LEN(I_DECISIONS) == 35u);
    for (size_t k = 0; k < TAM_ARRAY_LEN(I_DECISIONS); k++)
        assert(i_seen[k]);
}

int main(void) {
    (void)setlocale(LC_ALL, "C");
    test_init_args();
    test_basic_events_and_numbers();
    test_strings_and_escapes();
    test_skip();
    test_depth_cap();
    test_jsonc_and_errors();
    test_utf8_and_truncation();
    test_json_test_suite();
    printf("test_json: passed (unit + JSONTestSuite: 95 y_, 188 n_, 35 i_)\n");
    return 0;
}
