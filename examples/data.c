/* Small, self-contained demonstration of the libtam data helpers.
 * Build with: cc -std=c17 -D_GNU_SOURCE -D_FILE_OFFSET_BITS=64 \
 *                 -Iinclude examples/data.c libtam.a -o data
 * All inputs are fixed; nothing is read, written, or executed. */
#include <tam.h>

#include <stdio.h>
#include <stdlib.h>

int main(void)
{
    unsigned char *decoded = NULL;
    tam_str_t s = NULL;
    int rc = 1;

    /* tam_sv: views borrow their bytes and need no cleanup. */
    tam_sv_t trimmed = tam_sv_trim(TAM_SV_LIT("  answer=42  "));
    printf("view: " TAM_SV_FMT "\n", TAM_SV_ARG(trimmed));

    tam_sv_t key = TAM_SV_EMPTY;
    tam_sv_t value = TAM_SV_EMPTY;
    if (!tam_sv_split_byte(trimmed, '=', &key, &value))
        goto done;
    printf("pair: " TAM_SV_FMT " -> " TAM_SV_FMT "\n",
           TAM_SV_ARG(key), TAM_SV_ARG(value));

    /* tam_parse: strict parsing of an explicit slice. */
    int64_t n = 0;
    bool enabled = false;
    if (tam_parse_sv_i64(value, 10, TAM_PARSE_NONE, &n) != 0)
        goto done;
    if (tam_parse_sv_bool(TAM_SV_LIT("on"), TAM_PARSE_NONE, &enabled) != 0)
        goto done;
    printf("parsed: %lld, enabled=%s\n", (long long)n,
           enabled ? "yes" : "no");

    /* tam_chk: reject overflow instead of wrapping. */
    size_t bytes = 0;
    if (tam_chk_mul_size((size_t)n, 8, &bytes) != false)
        goto done;
    printf("bytes: %zu\n", bytes);

    /* tam_time: integer civil-date math and fixed formatting. */
    tam_date_t d = { 2026, 11, 30 };
    tam_date_t next = { 0, 0, 0 };
    int64_t days = 0;
    if (tam_date_to_days(d, &days) != 0)
        goto done;
    if (tam_date_add_days(d, 1, &next) != 0)
        goto done;
    printf("date: %lld -> %lld-%02d-%02d\n", (long long)days,
           (long long)next.year, next.month, next.day);

    tam_datetime_t dt = { 2026, 11, 30, 12, 0, 0, 0, 0 };
    char stamp[TAM_RFC3339_MAX_LEN];
    size_t stamp_len = 0;
    if (tam_rfc3339_format(dt, TAM_RFC3339_FRAC_AUTO,
                           stamp, sizeof stamp, &stamp_len) != 0)
        goto done;
    printf("stamp: %.*s\n", (int)stamp_len, stamp);

    /* tam_b64: encode, decode, and release the decoded buffer. */
    char encoded[16];
    size_t encoded_len = tam_b64_encode("foo", 3, encoded);
    size_t decoded_len = 0;
    decoded = tam_b64_decode(encoded, encoded_len, &decoded_len);
    if (!decoded)
        goto done;
    printf("base64: %s -> %.*s\n", encoded, (int)decoded_len, decoded);

    /* tam_str: keep the old pointer until each append has been checked. */
    s = tam_str_new("{");
    if (!s)
        goto done;
    tam_str_t grown = tam_str_cat_json_kv(s, "name", "tam");
    if (!grown)
        goto done;
    s = grown;
    grown = tam_str_cat_printf(s, ",\"n\":%lld}", (long long)n);
    if (!grown)
        goto done;
    s = grown;
    printf("json: %s\n", s);

    rc = 0;
done:
    tam_str_free(s);
    free(decoded);
    return rc;
}
