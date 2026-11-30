#include "tam_parse.h"

#include <assert.h>
#include <errno.h>
#include <locale.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void expect_u64_ok(const char *s, size_t len, int base, unsigned flags,
                          uint64_t expected) {
    uint64_t out = 0xDEADBEEFCAFEBABEULL;
    errno = 0;
    assert(tam_parse_u64(s, len, base, flags, &out) == 0);
    assert(out == expected);
}

static void expect_u64_err(const char *s, size_t len, int base, unsigned flags,
                           int expected_errno) {
    uint64_t out = 0xDEADBEEFCAFEBABEULL;
    errno = 0;
    assert(tam_parse_u64(s, len, base, flags, &out) == -1);
    assert(errno == expected_errno);
    assert(out == 0xDEADBEEFCAFEBABEULL);
}

static void expect_i64_ok(const char *s, size_t len, int base, unsigned flags,
                          int64_t expected) {
    int64_t out = 0x123456789ABCDEF0LL;
    errno = 0;
    assert(tam_parse_i64(s, len, base, flags, &out) == 0);
    assert(out == expected);
}

static void expect_i64_err(const char *s, size_t len, int base, unsigned flags,
                           int expected_errno) {
    int64_t out = 0x123456789ABCDEF0LL;
    errno = 0;
    assert(tam_parse_i64(s, len, base, flags, &out) == -1);
    assert(errno == expected_errno);
    assert(out == 0x123456789ABCDEF0LL);
}

static void expect_f64_ok(const char *s, size_t len, unsigned flags,
                          double expected) {
    double out = 98765.4321;
    errno = 0;
    assert(tam_parse_f64(s, len, flags, &out) == 0);
    assert(fabs(out - expected) <= 1e-12 * (1.0 + fabs(expected)));
}

static void expect_f64_err(const char *s, size_t len, unsigned flags,
                           int expected_errno) {
    double out = 98765.4321;
    errno = 0;
    assert(tam_parse_f64(s, len, flags, &out) == -1);
    assert(errno == expected_errno);
    assert(out == 98765.4321);
}

static void expect_bool_ok(const char *s, size_t len, unsigned flags,
                           bool expected) {
    bool out = !expected;
    errno = 0;
    assert(tam_parse_bool(s, len, flags, &out) == 0);
    assert(out == expected);
}

static void expect_bool_err(const char *s, size_t len, unsigned flags) {
    bool out = true;
    errno = 0;
    assert(tam_parse_bool(s, len, flags, &out) == -1);
    assert(errno == EINVAL);
    assert(out == true);

    out = false;
    errno = 0;
    assert(tam_parse_bool(s, len, flags, &out) == -1);
    assert(errno == EINVAL);
    assert(out == false);
}

static void test_u64(void) {
    /* Valid inputs across bases */
    expect_u64_ok("0", 1, 10, TAM_PARSE_NONE, 0);
    expect_u64_ok("000", 3, 10, TAM_PARSE_NONE, 0);
    expect_u64_ok("42", 2, 10, TAM_PARSE_NONE, 42);
    expect_u64_ok("18446744073709551615", 20, 10, TAM_PARSE_NONE, UINT64_MAX);
    expect_u64_ok("101010", 6, 2, TAM_PARSE_NONE, 42);
    expect_u64_ok("0777", 4, 8, TAM_PARSE_NONE, 0777);
    expect_u64_ok("deadBEEF", 8, 16, TAM_PARSE_NONE, 0xDEADBEEFULL);
    expect_u64_ok("FFFFFFFFFFFFFFFF", 16, 16, TAM_PARSE_NONE, UINT64_MAX);
    expect_u64_ok("zz", 2, 36, TAM_PARSE_NONE, 35 * 36 + 35);

    /* Explicit slice length (non-NUL-terminated prefix) */
    expect_u64_ok("12345abc", 5, 10, TAM_PARSE_NONE, 12345);

    /* TAM_PARSE_NEWLINE */
    expect_u64_ok("600\n", 4, 10, TAM_PARSE_NEWLINE, 600);
    expect_u64_ok("600", 3, 10, TAM_PARSE_NEWLINE, 600);
    expect_u64_err("600\n", 4, 10, TAM_PARSE_NONE, EINVAL);
    expect_u64_err("\n", 1, 10, TAM_PARSE_NEWLINE, EINVAL);
    expect_u64_err("600\n\n", 5, 10, TAM_PARSE_NEWLINE, EINVAL);
    expect_u64_err("600\r\n", 5, 10, TAM_PARSE_NEWLINE, EINVAL);

    /* Overflow vs trailing garbage after overflow */
    expect_u64_err("18446744073709551616", 20, 10, TAM_PARSE_NONE, ERANGE);
    expect_u64_err("10000000000000000", 17, 16, TAM_PARSE_NONE, ERANGE);
    expect_u64_err("999999999999999999999999999", 27, 10, TAM_PARSE_NONE, ERANGE);
    expect_u64_err("999999999999999999999999999x", 28, 10, TAM_PARSE_NONE, EINVAL);

    /* Invalid arguments & syntax */
    uint64_t dummy = 0;
    assert(tam_parse_u64(NULL, 1, 10, TAM_PARSE_NONE, &dummy) == -1 && errno == EINVAL);
    assert(tam_parse_u64("1", 1, 10, TAM_PARSE_NONE, NULL) == -1 && errno == EINVAL);
    expect_u64_err("", 0, 10, TAM_PARSE_NONE, EINVAL);
    expect_u64_err("1", 1, 0, TAM_PARSE_NONE, EINVAL);
    expect_u64_err("1", 1, 1, TAM_PARSE_NONE, EINVAL);
    expect_u64_err("1", 1, 37, TAM_PARSE_NONE, EINVAL);
    expect_u64_err("1", 1, -10, TAM_PARSE_NONE, EINVAL);
    expect_u64_err("1", 1, 10, 0x80u, EINVAL);
    expect_u64_err("-1", 2, 10, TAM_PARSE_NONE, EINVAL);
    expect_u64_err("+1", 2, 10, TAM_PARSE_NONE, EINVAL);
    expect_u64_err("-0", 2, 10, TAM_PARSE_NONE, EINVAL);
    expect_u64_err(" 1", 2, 10, TAM_PARSE_NONE, EINVAL);
    expect_u64_err("1 ", 2, 10, TAM_PARSE_NONE, EINVAL);
    expect_u64_err("\t1", 2, 10, TAM_PARSE_NONE, EINVAL);
    expect_u64_err("0x10", 4, 16, TAM_PARSE_NONE, EINVAL);
    expect_u64_err("0X10", 4, 16, TAM_PARSE_NONE, EINVAL);
    expect_u64_err("12\0" "34", 5, 10, TAM_PARSE_NONE, EINVAL);
    expect_u64_err("2", 1, 2, TAM_PARSE_NONE, EINVAL);
    expect_u64_err("8", 1, 8, TAM_PARSE_NONE, EINVAL);
    expect_u64_err("g", 1, 16, TAM_PARSE_NONE, EINVAL);
}

static void test_i64(void) {
    /* Valid inputs */
    expect_i64_ok("0", 1, 10, TAM_PARSE_NONE, 0);
    expect_i64_ok("-0", 2, 10, TAM_PARSE_NONE, 0);
    expect_i64_ok("+0", 2, 10, TAM_PARSE_NONE, 0);
    expect_i64_ok("+42", 3, 10, TAM_PARSE_NONE, 42);
    expect_i64_ok("-42", 3, 10, TAM_PARSE_NONE, -42);
    expect_i64_ok("9223372036854775807", 19, 10, TAM_PARSE_NONE, INT64_MAX);
    expect_i64_ok("+9223372036854775807", 20, 10, TAM_PARSE_NONE, INT64_MAX);
    expect_i64_ok("-9223372036854775808", 20, 10, TAM_PARSE_NONE, INT64_MIN);
    expect_i64_ok("-8000000000000000", 17, 16, TAM_PARSE_NONE, INT64_MIN);
    expect_i64_ok("7fffffffffffffff", 16, 16, TAM_PARSE_NONE, INT64_MAX);
    expect_i64_ok("-101", 4, 2, TAM_PARSE_NONE, -5);
    expect_i64_ok("-42\n", 4, 10, TAM_PARSE_NEWLINE, -42);

    /* Explicit slice length */
    expect_i64_ok("-99xyz", 3, 10, TAM_PARSE_NONE, -99);

    /* Overflow / underflow vs trailing garbage */
    expect_i64_err("9223372036854775808", 19, 10, TAM_PARSE_NONE, ERANGE);
    expect_i64_err("-9223372036854775809", 20, 10, TAM_PARSE_NONE, ERANGE);
    expect_i64_err("9999999999999999999999", 22, 10, TAM_PARSE_NONE, ERANGE);
    expect_i64_err("-9999999999999999999999", 23, 10, TAM_PARSE_NONE, ERANGE);
    expect_i64_err("-9999999999999999999999!", 24, 10, TAM_PARSE_NONE, EINVAL);

    /* Syntax errors */
    int64_t dummy = 0;
    assert(tam_parse_i64(NULL, 1, 10, TAM_PARSE_NONE, &dummy) == -1 && errno == EINVAL);
    assert(tam_parse_i64("1", 1, 10, TAM_PARSE_NONE, NULL) == -1 && errno == EINVAL);
    expect_i64_err("", 0, 10, TAM_PARSE_NONE, EINVAL);
    expect_i64_err("-", 1, 10, TAM_PARSE_NONE, EINVAL);
    expect_i64_err("+", 1, 10, TAM_PARSE_NONE, EINVAL);
    expect_i64_err("--1", 3, 10, TAM_PARSE_NONE, EINVAL);
    expect_i64_err("+-1", 3, 10, TAM_PARSE_NONE, EINVAL);
    expect_i64_err("- 1", 3, 10, TAM_PARSE_NONE, EINVAL);
    expect_i64_err(" -1", 3, 10, TAM_PARSE_NONE, EINVAL);
    expect_i64_err("-1 ", 3, 10, TAM_PARSE_NONE, EINVAL);
    expect_i64_err("-\n", 2, 10, TAM_PARSE_NEWLINE, EINVAL);
    expect_i64_err("-1\n\n", 4, 10, TAM_PARSE_NEWLINE, EINVAL);
    expect_i64_err("0x10", 4, 16, TAM_PARSE_NONE, EINVAL);
    expect_i64_err("-1\0" "2", 4, 10, TAM_PARSE_NONE, EINVAL);
    expect_i64_err("1", 1, 0, TAM_PARSE_NONE, EINVAL);
    expect_i64_err("1", 1, 37, TAM_PARSE_NONE, EINVAL);
}

static void test_f64(void) {
    /* Valid finite decimals */
    expect_f64_ok("0", 1, TAM_PARSE_NONE, 0.0);
    expect_f64_ok("-0.0", 4, TAM_PARSE_NONE, 0.0);
    expect_f64_ok("+3.141592653589793", 18, TAM_PARSE_NONE, 3.141592653589793);
    expect_f64_ok(".5", 2, TAM_PARSE_NONE, 0.5);
    expect_f64_ok("5.", 2, TAM_PARSE_NONE, 5.0);
    expect_f64_ok("-1.25e-3", 8, TAM_PARSE_NONE, -1.25e-3);
    expect_f64_ok("1E+10", 5, TAM_PARSE_NONE, 1e10);
    expect_f64_ok("2.5\n", 4, TAM_PARSE_NEWLINE, 2.5);
    expect_f64_ok("1.5abc", 3, TAM_PARSE_NONE, 1.5);

    /* Long input (>128 bytes) exercising heap fallback */
    char long_num[200];
    memset(long_num, '0', 180);
    long_num[0] = '0';
    long_num[1] = '.';
    memcpy(long_num + 180, "e+10", 4); /* 0.000...0e+10 == 0.0 */
    expect_f64_ok(long_num, 184, TAM_PARSE_NONE, 0.0);

    char long_val[160];
    memcpy(long_val, "3.25", 4);
    memset(long_val + 4, '0', 150);
    expect_f64_ok(long_val, 154, TAM_PARSE_NONE, 3.25);

    /* Overflow / underflow */
    expect_f64_err("1e309", 5, TAM_PARSE_NONE, ERANGE);
    expect_f64_err("-1e309", 6, TAM_PARSE_NONE, ERANGE);
    expect_f64_err("1e-9999", 7, TAM_PARSE_NONE, ERANGE);
    expect_f64_err("1e-400", 6, TAM_PARSE_NONE, ERANGE); /* underflows to zero */
    /* Subnormal results are valid doubles (strtod still sets ERANGE). */
    expect_f64_ok("4.9e-324", 8, TAM_PARSE_NONE, 4.9e-324);
    expect_f64_ok("-1e-310", 7, TAM_PARSE_NONE, -1e-310);
    expect_f64_ok("2.2250738585072014e-308", 23, TAM_PARSE_NONE, 2.2250738585072014e-308);

    /* Syntax rejections */
    double dummy = 0.0;
    assert(tam_parse_f64(NULL, 1, TAM_PARSE_NONE, &dummy) == -1 && errno == EINVAL);
    assert(tam_parse_f64("1.0", 3, TAM_PARSE_NONE, NULL) == -1 && errno == EINVAL);
    expect_f64_err("", 0, TAM_PARSE_NONE, EINVAL);
    expect_f64_err(".", 1, TAM_PARSE_NONE, EINVAL);
    expect_f64_err("+", 1, TAM_PARSE_NONE, EINVAL);
    expect_f64_err("-", 1, TAM_PARSE_NONE, EINVAL);
    expect_f64_err("+.", 2, TAM_PARSE_NONE, EINVAL);
    expect_f64_err("1e", 2, TAM_PARSE_NONE, EINVAL);
    expect_f64_err("1e+", 3, TAM_PARSE_NONE, EINVAL);
    expect_f64_err("1e-", 3, TAM_PARSE_NONE, EINVAL);
    expect_f64_err("1.2.3", 5, TAM_PARSE_NONE, EINVAL);
    expect_f64_err("0x1.fp3", 7, TAM_PARSE_NONE, EINVAL);
    expect_f64_err("nan", 3, TAM_PARSE_NONE, EINVAL);
    expect_f64_err("NaN", 3, TAM_PARSE_NONE, EINVAL);
    expect_f64_err("inf", 3, TAM_PARSE_NONE, EINVAL);
    expect_f64_err("-Infinity", 9, TAM_PARSE_NONE, EINVAL);
    expect_f64_err(" 1.5", 4, TAM_PARSE_NONE, EINVAL);
    expect_f64_err("1.5 ", 4, TAM_PARSE_NONE, EINVAL);
    expect_f64_err("1,5", 3, TAM_PARSE_NONE, EINVAL);
    expect_f64_err("1.5\n", 4, TAM_PARSE_NONE, EINVAL);
    expect_f64_err("1.5\n\n", 5, TAM_PARSE_NEWLINE, EINVAL);
    expect_f64_err("1.5\r\n", 5, TAM_PARSE_NEWLINE, EINVAL);
    expect_f64_err("1.5\0" "0", 5, TAM_PARSE_NONE, EINVAL);
    expect_f64_err("1.5", 3, 0x10u, EINVAL);

    /* Locale independence: try comma-decimal locales if installed, and always
     * verify the caller's thread locale is preserved across tam_parse_f64. */
    static const char *const comma_locales[] = {
        "de_DE.UTF-8", "fr_FR.UTF-8", "es_ES.UTF-8", "it_IT.UTF-8", NULL
    };
    for (size_t i = 0; comma_locales[i] != NULL; i++) {
        locale_t loc = newlocale(LC_NUMERIC_MASK, comma_locales[i], (locale_t)0);
        if (loc != (locale_t)0) {
            locale_t prev = uselocale(loc);
            assert(prev != (locale_t)0);
            expect_f64_ok("3.14", 4, TAM_PARSE_NONE, 3.14);
            expect_f64_err("3,14", 4, TAM_PARSE_NONE, EINVAL);
            /* Thread locale must still be `loc`, not overwritten with C. */
            assert(uselocale((locale_t)0) == loc);
            (void)uselocale(prev);
            freelocale(loc);
            break;
        }
    }
}

static void test_bool(void) {
    /* True spellings */
    expect_bool_ok("1", 1, TAM_PARSE_NONE, true);
    expect_bool_ok("true", 4, TAM_PARSE_NONE, true);
    expect_bool_ok("TRUE", 4, TAM_PARSE_NONE, true);
    expect_bool_ok("True", 4, TAM_PARSE_NONE, true);
    expect_bool_ok("yes", 3, TAM_PARSE_NONE, true);
    expect_bool_ok("YES", 3, TAM_PARSE_NONE, true);
    expect_bool_ok("on", 2, TAM_PARSE_NONE, true);
    expect_bool_ok("ON", 2, TAM_PARSE_NONE, true);
    expect_bool_ok("true\n", 5, TAM_PARSE_NEWLINE, true);
    expect_bool_ok("true_extra", 4, TAM_PARSE_NONE, true);

    /* False spellings */
    expect_bool_ok("0", 1, TAM_PARSE_NONE, false);
    expect_bool_ok("false", 5, TAM_PARSE_NONE, false);
    expect_bool_ok("FALSE", 5, TAM_PARSE_NONE, false);
    expect_bool_ok("False", 5, TAM_PARSE_NONE, false);
    expect_bool_ok("no", 2, TAM_PARSE_NONE, false);
    expect_bool_ok("NO", 2, TAM_PARSE_NONE, false);
    expect_bool_ok("off", 3, TAM_PARSE_NONE, false);
    expect_bool_ok("OFF", 3, TAM_PARSE_NONE, false);
    expect_bool_ok("off\n", 4, TAM_PARSE_NEWLINE, false);

    /* Rejections */
    bool dummy = false;
    assert(tam_parse_bool(NULL, 1, TAM_PARSE_NONE, &dummy) == -1 && errno == EINVAL);
    assert(tam_parse_bool("1", 1, TAM_PARSE_NONE, NULL) == -1 && errno == EINVAL);
    expect_bool_err("", 0, TAM_PARSE_NONE);
    expect_bool_err("\n", 1, TAM_PARSE_NEWLINE);
    expect_bool_err("t", 1, TAM_PARSE_NONE);
    expect_bool_err("f", 1, TAM_PARSE_NONE);
    expect_bool_err("y", 1, TAM_PARSE_NONE);
    expect_bool_err("n", 1, TAM_PARSE_NONE);
    expect_bool_err("2", 1, TAM_PARSE_NONE);
    expect_bool_err("-1", 2, TAM_PARSE_NONE);
    expect_bool_err("true ", 5, TAM_PARSE_NONE);
    expect_bool_err(" true", 5, TAM_PARSE_NONE);
    expect_bool_err("true\n", 5, TAM_PARSE_NONE);
    expect_bool_err("true\n\n", 6, TAM_PARSE_NEWLINE);
    expect_bool_err("true\r\n", 6, TAM_PARSE_NEWLINE);
    expect_bool_err("tru", 3, TAM_PARSE_NONE);
    expect_bool_err("truee", 5, TAM_PARSE_NONE);
    expect_bool_err("on\0" "x", 4, TAM_PARSE_NONE);
    expect_bool_err("1", 1, 0x20u);
}

int main(void) {
    test_u64();
    test_i64();
    test_f64();
    test_bool();
    puts("tam_parse tests passed");
    return 0;
}
