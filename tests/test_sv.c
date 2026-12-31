#include "tam_sv.h"
#include "tam_parse.h"

#include <assert.h>
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

static void test_constructors_and_fmt(void) {
    tam_sv_t empty = TAM_SV_EMPTY;
    assert(empty.ptr == NULL && empty.len == 0u);
    assert(tam_sv_is_empty(empty));

    tam_sv_t lit = TAM_SV_LIT("tamlinux");
    assert(lit.len == 8u && !tam_sv_is_empty(lit));
    assert(tam_sv_eq_cstr(lit, "tamlinux"));

    tam_sv_t from_null = tam_sv_from_cstr(NULL);
    assert(tam_sv_is_empty(from_null) && from_null.ptr == NULL);

    tam_sv_t parts_null = tam_sv_from_parts(NULL, 10u);
    assert(tam_sv_is_empty(parts_null) && parts_null.ptr == NULL);

    tam_sv_t parts = tam_sv_from_parts("abcdef", 3u);
    assert(tam_sv_eq(parts, TAM_SV_LIT("abc")));

    char buf[64];
    int n = snprintf(buf, sizeof(buf), "[" TAM_SV_FMT "|" TAM_SV_FMT "]",
                     TAM_SV_ARG(parts), TAM_SV_ARG(empty));
    assert(n == 6 && strcmp(buf, "[abc|]") == 0);
}

static void test_comparisons(void) {
    assert(tam_sv_eq(TAM_SV_EMPTY, TAM_SV_LIT("")));
    assert(!tam_sv_eq(TAM_SV_LIT("a"), TAM_SV_LIT("ab")));
    assert(!tam_sv_eq_cstr(TAM_SV_EMPTY, NULL));
    assert(tam_sv_eq_cstr(TAM_SV_EMPTY, ""));

    /* Embedded NUL bytes */
    const char a_raw[] = { 'a', '\0', 'b' };
    const char b_raw[] = { 'a', '\0', 'c' };
    tam_sv_t a = tam_sv_from_parts(a_raw, 3u);
    tam_sv_t b = tam_sv_from_parts(b_raw, 3u);
    assert(tam_sv_eq(a, tam_sv_from_parts(a_raw, 3u)));
    assert(!tam_sv_eq(a, b));
    assert(tam_sv_cmp(a, b) < 0);
    assert(tam_sv_cmp(b, a) > 0);
    assert(tam_sv_cmp(a, a) == 0);

    /* Unsigned byte ordering for >= 0x80 */
    const char lo[] = { 0x7f };
    const char hi[] = { (char)0x80 };
    assert(tam_sv_cmp(tam_sv_from_parts(lo, 1u), tam_sv_from_parts(hi, 1u)) < 0);

    /* Empty comparisons */
    assert(tam_sv_cmp(TAM_SV_EMPTY, TAM_SV_LIT("")) == 0);
    assert(tam_sv_cmp(TAM_SV_EMPTY, TAM_SV_LIT("a")) < 0);
    assert(tam_sv_cmp(TAM_SV_LIT("a"), TAM_SV_EMPTY) > 0);

    /* ASCII case-insensitive equality */
    assert(tam_sv_ieq_ascii(TAM_SV_LIT("Content-Type"), TAM_SV_LIT("content-type")));
    assert(tam_sv_ieq_ascii(TAM_SV_EMPTY, TAM_SV_LIT("")));
    assert(!tam_sv_ieq_ascii(TAM_SV_LIT("abc"), TAM_SV_LIT("abcd")));
    assert(!tam_sv_ieq_ascii(TAM_SV_LIT("abc"), TAM_SV_LIT("abd")));
}

static void test_prefix_suffix_slice(void) {
    tam_sv_t s = TAM_SV_LIT("prefix:body:suffix");

    assert(tam_sv_starts_with(s, TAM_SV_LIT("prefix:")));
    assert(tam_sv_starts_with(s, TAM_SV_EMPTY));
    assert(!tam_sv_starts_with(s, TAM_SV_LIT("other")));
    assert(!tam_sv_starts_with(TAM_SV_EMPTY, TAM_SV_LIT("a")));

    assert(tam_sv_ends_with(s, TAM_SV_LIT(":suffix")));
    assert(tam_sv_ends_with(s, TAM_SV_EMPTY));
    assert(!tam_sv_ends_with(s, TAM_SV_LIT("other")));
    assert(!tam_sv_ends_with(TAM_SV_EMPTY, TAM_SV_LIT("a")));

    assert(!tam_sv_strip_prefix(NULL, TAM_SV_LIT("a")));
    assert(!tam_sv_strip_suffix(NULL, TAM_SV_LIT("a")));
    assert(!tam_sv_strip_prefix(&s, TAM_SV_LIT("nope")));
    assert(tam_sv_strip_prefix(&s, TAM_SV_LIT("prefix:")));
    assert(tam_sv_eq(s, TAM_SV_LIT("body:suffix")));

    assert(!tam_sv_strip_suffix(&s, TAM_SV_LIT("nope")));
    assert(tam_sv_strip_suffix(&s, TAM_SV_LIT(":suffix")));
    assert(tam_sv_eq(s, TAM_SV_LIT("body")));

    /* Bounded slicing */
    tam_sv_t word = TAM_SV_LIT("abcdef");
    assert(tam_sv_eq(tam_sv_slice(word, 2u, 3u), TAM_SV_LIT("cde")));
    assert(tam_sv_eq(tam_sv_slice(word, 4u, 99u), TAM_SV_LIT("ef")));
    assert(tam_sv_is_empty(tam_sv_slice(word, 6u, 5u)));
    assert(tam_sv_is_empty(tam_sv_slice(word, 999u, 5u)));
    assert(tam_sv_is_empty(tam_sv_slice(TAM_SV_EMPTY, 0u, 5u)));
}

static void test_trim(void) {
    tam_sv_t padded = TAM_SV_LIT(" \t\r\n\v\fhello world\n\t ");
    assert(tam_sv_eq(tam_sv_trim_left(padded), TAM_SV_LIT("hello world\n\t ")));
    assert(tam_sv_eq(tam_sv_trim_right(padded), TAM_SV_LIT(" \t\r\n\v\fhello world")));
    assert(tam_sv_eq(tam_sv_trim(padded), TAM_SV_LIT("hello world")));
    assert(tam_sv_is_empty(tam_sv_trim(TAM_SV_LIT("   \t\n  "))));
    assert(tam_sv_is_empty(tam_sv_trim(TAM_SV_EMPTY)));

    tam_sv_t quoted = TAM_SV_LIT("\"\"hello\"\"");
    assert(tam_sv_eq(tam_sv_trim_chars(quoted, TAM_SV_LIT("\"")), TAM_SV_LIT("hello")));
    assert(tam_sv_eq(tam_sv_trim_chars(quoted, TAM_SV_EMPTY), quoted));
    assert(tam_sv_is_empty(tam_sv_trim_chars(TAM_SV_LIT("///"), TAM_SV_LIT("/"))));
}

static void test_find_split_lines(void) {
    tam_sv_t s = TAM_SV_LIT("a:b:c");
    size_t pos = 99u;
    assert(tam_sv_find_byte(s, ':', &pos) && pos == 1u);
    assert(tam_sv_rfind_byte(s, ':', &pos) && pos == 3u);
    assert(!tam_sv_find_byte(s, 'x', &pos));
    assert(!tam_sv_rfind_byte(s, 'x', &pos));
    assert(!tam_sv_find_byte(TAM_SV_EMPTY, ':', &pos));
    assert(!tam_sv_rfind_byte(TAM_SV_EMPTY, ':', &pos));

    /* Split with aliasing (&rest passed as out_right) */
    tam_sv_t rest = TAM_SV_LIT("k1=v1,k2=v2,k3=v3");
    tam_sv_t tok = TAM_SV_EMPTY;
    assert(tam_sv_split_byte(rest, ',', &tok, &rest));
    assert(tam_sv_eq(tok, TAM_SV_LIT("k1=v1")));
    assert(tam_sv_split_byte(rest, ',', &tok, &rest));
    assert(tam_sv_eq(tok, TAM_SV_LIT("k2=v2")));
    assert(!tam_sv_split_byte(rest, ',', &tok, &rest));
    assert(tam_sv_eq(tok, TAM_SV_LIT("k3=v3")));
    assert(tam_sv_is_empty(rest));

    /* Key=value split */
    tam_sv_t k, v;
    assert(tam_sv_split_byte(TAM_SV_LIT("port=8080"), '=', &k, &v));
    assert(tam_sv_eq(k, TAM_SV_LIT("port")));
    assert(tam_sv_eq(v, TAM_SV_LIT("8080")));

    /* Line iteration (LF, CRLF, empty line, missing final newline) */
    tam_sv_t doc = TAM_SV_LIT("first\nsecond\r\n\nlast");
    tam_sv_t line = TAM_SV_EMPTY;
    assert(tam_sv_next_line(&doc, &line) && tam_sv_eq(line, TAM_SV_LIT("first")));
    assert(tam_sv_next_line(&doc, &line) && tam_sv_eq(line, TAM_SV_LIT("second")));
    assert(tam_sv_next_line(&doc, &line) && tam_sv_is_empty(line));
    assert(tam_sv_next_line(&doc, &line) && tam_sv_eq(line, TAM_SV_LIT("last")));
    assert(!tam_sv_next_line(&doc, &line) && tam_sv_is_empty(line));
    assert(!tam_sv_next_line(NULL, &line));
}

static void test_list_contains(void) {
    assert(!tam_sv_list_contains(TAM_SV_EMPTY, ',', "next"));
    assert(!tam_sv_list_contains(TAM_SV_LIT("refresh,next"), ',', NULL));
    assert(!tam_sv_list_contains(TAM_SV_LIT("refresh,next"), ',', ""));
    assert(!tam_sv_list_contains(TAM_SV_LIT(",,"), ',', ""));

    assert(tam_sv_list_contains(TAM_SV_LIT("only"), ',', "only"));
    assert(!tam_sv_list_contains(TAM_SV_LIT("only"), ',', "on"));

    tam_sv_t list = TAM_SV_LIT("refresh,next,prev");
    assert(tam_sv_list_contains(list, ',', "refresh"));
    assert(tam_sv_list_contains(list, ',', "next"));
    assert(tam_sv_list_contains(list, ',', "prev"));
    assert(!tam_sv_list_contains(list, ',', "nex"));
    assert(!tam_sv_list_contains(list, ',', "refresh,next"));

    tam_sv_t sparse = TAM_SV_LIT(",refresh,,next,");
    assert(tam_sv_list_contains(sparse, ',', "refresh"));
    assert(tam_sv_list_contains(sparse, ',', "next"));
    assert(!tam_sv_list_contains(sparse, ',', ""));
}

static void test_parse_sv(void) {
    /* Non-NUL-terminated sub-slices parsed directly */
    tam_sv_t buf = TAM_SV_LIT("id=-42,u=18446744073709551615,f=3.25e2,b=YES\n");
    tam_sv_t field, k, v;

    assert(tam_sv_split_byte(buf, ',', &field, &buf));
    assert(tam_sv_split_byte(field, '=', &k, &v));
    int64_t i64 = 0;
    assert(tam_parse_sv_i64(v, 10, TAM_PARSE_NONE, &i64) == 0 && i64 == -42);

    assert(tam_sv_split_byte(buf, ',', &field, &buf));
    assert(tam_sv_split_byte(field, '=', &k, &v));
    uint64_t u64 = 0;
    assert(tam_parse_sv_u64(v, 10, TAM_PARSE_NONE, &u64) == 0 && u64 == UINT64_MAX);

    assert(tam_sv_split_byte(buf, ',', &field, &buf));
    assert(tam_sv_split_byte(field, '=', &k, &v));
    double f64 = 0.0;
    assert(tam_parse_sv_f64(v, TAM_PARSE_NONE, &f64) == 0 && fabs(f64 - 325.0) < 1e-12);

    assert(!tam_sv_split_byte(buf, ',', &field, &buf));
    assert(tam_sv_split_byte(field, '=', &k, &v));
    bool bval = false;
    assert(tam_parse_sv_bool(v, TAM_PARSE_NONE, &bval) == -1 && errno == EINVAL);
    assert(tam_parse_sv_bool(v, TAM_PARSE_NEWLINE, &bval) == 0 && bval == true);

    /* Error cases leave out untouched */
    i64 = 77;
    assert(tam_parse_sv_i64(TAM_SV_EMPTY, 10, TAM_PARSE_NONE, &i64) == -1);
    assert(errno == EINVAL && i64 == 77);

    u64 = 88;
    assert(tam_parse_sv_u64(TAM_SV_LIT("9999999999999999999999999"), 10,
                            TAM_PARSE_NONE, &u64) == -1);
    assert(errno == ERANGE && u64 == 88);

    f64 = 1.5;
    assert(tam_parse_sv_f64(TAM_SV_LIT("NaN"), TAM_PARSE_NONE, &f64) == -1);
    assert(errno == EINVAL && f64 == 1.5);
}

int main(void) {
    test_constructors_and_fmt();
    test_comparisons();
    test_prefix_suffix_slice();
    test_trim();
    test_find_split_lines();
    test_list_contains();
    test_parse_sv();
    printf("test_sv: passed\n");
    return 0;
}
