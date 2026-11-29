#include "tam_time.h"
#include <assert.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static void test_leap_and_month_days(void) {
    /* Standard Gregorian leap-year rules including century and 400-year rules. */
    assert(tam_is_leap_year(1600));
    assert(!tam_is_leap_year(1700));
    assert(!tam_is_leap_year(1800));
    assert(!tam_is_leap_year(1900));
    assert(tam_is_leap_year(1996));
    assert(tam_is_leap_year(2000));
    assert(tam_is_leap_year(2004));
    assert(tam_is_leap_year(2024));
    assert(!tam_is_leap_year(2025));
    assert(!tam_is_leap_year(2026));
    assert(tam_is_leap_year(2028));
    assert(!tam_is_leap_year(2100));
    assert(tam_is_leap_year(2400));

    /* Proleptic Gregorian year 0 (1 BCE) and negative years. */
    assert(tam_is_leap_year(0));
    assert(!tam_is_leap_year(-1));
    assert(tam_is_leap_year(-4));
    assert(!tam_is_leap_year(-100));
    assert(tam_is_leap_year(-400));

    /* Days in month. */
    assert(tam_days_in_month(2026, 0) == 0);
    assert(tam_days_in_month(2026, 13) == 0);
    assert(tam_days_in_month(2026, -1) == 0);
    assert(tam_days_in_month(2026, 1) == 31);
    assert(tam_days_in_month(2026, 2) == 28);
    assert(tam_days_in_month(2024, 2) == 29);
    assert(tam_days_in_month(1900, 2) == 28);
    assert(tam_days_in_month(2000, 2) == 29);
    assert(tam_days_in_month(2026, 4) == 30);
    assert(tam_days_in_month(2026, 12) == 31);

    /* Validation. */
    assert(tam_date_valid((tam_date_t){ 2024, 2, 29 }));
    assert(!tam_date_valid((tam_date_t){ 2025, 2, 29 }));
    assert(!tam_date_valid((tam_date_t){ 1900, 2, 29 }));
    assert(tam_date_valid((tam_date_t){ 2000, 2, 29 }));
    assert(!tam_date_valid((tam_date_t){ 2026, 0, 10 }));
    assert(!tam_date_valid((tam_date_t){ 2026, 13, 10 }));
    assert(!tam_date_valid((tam_date_t){ 2026, 4, 0 }));
    assert(!tam_date_valid((tam_date_t){ 2026, 4, 31 }));
    assert(tam_date_valid((tam_date_t){ 0, 2, 29 }));
    assert(!tam_date_valid((tam_date_t){ -1, 2, 29 }));
}

static void test_civil_roundtrip_and_landmarks(void) {
    /* Exhaustive day-by-day walk from 1900-01-01 through 2100-12-31. */
    int64_t expected_days = 0;
    assert(tam_date_to_days((tam_date_t){ 1900, 1, 1 }, &expected_days) == 0);
    assert(expected_days == -25567);
    assert(tam_weekday_from_days(expected_days) == TAM_WDAY_MON);

    int expected_wday = TAM_WDAY_MON;
    size_t count = 0;

    for (int64_t y = 1900; y <= 2100; y++) {
        int doy = 0;
        for (int m = 1; m <= 12; m++) {
            int dim = tam_days_in_month(y, m);
            for (int d = 1; d <= dim; d++) {
                doy++;
                tam_date_t cur = { y, m, d };
                int64_t days = 999999;
                assert(tam_date_to_days(cur, &days) == 0);
                assert(days == expected_days);

                tam_date_t rt = { 0, 0, 0 };
                assert(tam_days_to_date(days, &rt) == 0);
                assert(tam_date_cmp(cur, rt) == 0);

                assert((int)tam_weekday_from_days(days) == expected_wday);
                assert(tam_date_weekday(cur) == expected_wday);
                assert(tam_date_day_of_year(cur) == doy);

                expected_days++;
                expected_wday = (expected_wday + 1) % 7;
                count++;
            }
        }
    }
    /* 1900..2100 inclusive is 201 years with 49 leap years (1900 and 2100 are not leap). */
    assert(count == 201u * 365u + 49u);

    /* Known landmarks: pre-1970, Unix epoch, post-2038, far future, negative years. */
    struct {
        tam_date_t date;
        int64_t    days;
        tam_wday_t wday;
    } cases[] = {
        { { -1, 12, 31 }, -719529, TAM_WDAY_FRI },
        { {  0,  1,  1 }, -719528, TAM_WDAY_SAT },
        { {  0,  2, 29 }, -719469, TAM_WDAY_TUE },
        { {  0,  3,  1 }, -719468, TAM_WDAY_WED },
        { { 1776, 7, 4 },  -70672, TAM_WDAY_THU },
        { { 1969, 12, 31 },    -1, TAM_WDAY_WED },
        { { 1970,  1,  1 },     0, TAM_WDAY_THU },
        { { 2000,  2, 29 }, 11016, TAM_WDAY_TUE },
        { { 2026, 11, 29 }, 20786, TAM_WDAY_SUN },
        { { 2038,  1, 19 }, 24855, TAM_WDAY_TUE },
        { { 2038,  1, 20 }, 24856, TAM_WDAY_WED },
        { { 2099, 12, 31 }, 47481, TAM_WDAY_THU },
        { { 4000,  2, 29 }, 741501, TAM_WDAY_TUE },
        { { 9999, 12, 31 }, 2932896, TAM_WDAY_FRI },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        int64_t got = 0;
        assert(tam_date_to_days(cases[i].date, &got) == 0);
        assert(got == cases[i].days);
        assert(tam_weekday_from_days(got) == cases[i].wday);
        tam_date_t rt;
        assert(tam_days_to_date(got, &rt) == 0);
        assert(tam_date_cmp(rt, cases[i].date) == 0);
    }

    /* Extreme weekday safety (no UB on INT64_MIN / INT64_MAX). */
    tam_wday_t wmin = tam_weekday_from_days(INT64_MIN);
    tam_wday_t wmax = tam_weekday_from_days(INT64_MAX);
    assert(wmin >= TAM_WDAY_SUN && wmin <= TAM_WDAY_SAT);
    assert(wmax >= TAM_WDAY_SUN && wmax <= TAM_WDAY_SAT);

    /* Overflow and invalid inputs leave outputs untouched. */
    int64_t sentinel = 42;
    assert(tam_date_to_days((tam_date_t){ 2025, 2, 29 }, &sentinel) == -1);
    assert(errno == EINVAL && sentinel == 42);
    assert(tam_date_to_days((tam_date_t){ INT64_MAX, 1, 1 }, &sentinel) == -1);
    assert(errno == ERANGE && sentinel == 42);
    assert(tam_date_to_days((tam_date_t){ INT64_MIN, 1, 1 }, &sentinel) == -1);
    assert(errno == ERANGE && sentinel == 42);

    tam_date_t dsent = { 2000, 1, 1 };
    assert(tam_days_to_date(INT64_MAX, &dsent) == -1);
    assert(errno == ERANGE && tam_date_cmp(dsent, (tam_date_t){ 2000, 1, 1 }) == 0);
    tam_date_t dmin = { 0, 0, 0 };
    int64_t back_min = 0;
    assert(tam_days_to_date(INT64_MIN, &dmin) == 0);
    assert(tam_date_to_days(dmin, &back_min) == 0 && back_min == INT64_MIN);
    assert(tam_days_to_date(0, NULL) == -1 && errno == EINVAL);
}

static void test_date_arithmetic(void) {
    tam_date_t out;
    int64_t diff = 0;

    /* add_days across leap boundaries and epoch. */
    assert(tam_date_add_days((tam_date_t){ 2024, 2, 28 }, 1, &out) == 0);
    assert(tam_date_cmp(out, (tam_date_t){ 2024, 2, 29 }) == 0);
    assert(tam_date_add_days((tam_date_t){ 2025, 2, 28 }, 1, &out) == 0);
    assert(tam_date_cmp(out, (tam_date_t){ 2025, 3, 1 }) == 0);
    assert(tam_date_add_days((tam_date_t){ 1970, 1, 1 }, -1, &out) == 0);
    assert(tam_date_cmp(out, (tam_date_t){ 1969, 12, 31 }) == 0);

    /* diff_days. */
    assert(tam_date_diff_days((tam_date_t){ 2024, 3, 1 }, (tam_date_t){ 2024, 2, 1 }, &diff) == 0);
    assert(diff == 29);
    assert(tam_date_diff_days((tam_date_t){ 2025, 3, 1 }, (tam_date_t){ 2025, 2, 1 }, &diff) == 0);
    assert(diff == 28);
    assert(tam_date_diff_days((tam_date_t){ 1969, 12, 31 }, (tam_date_t){ 1970, 1, 1 }, &diff) == 0);
    assert(diff == -1);

    /* add_months with clamping and year rollovers. */
    assert(tam_date_add_months((tam_date_t){ 2026, 1, 31 }, 1, &out) == 0);
    assert(tam_date_cmp(out, (tam_date_t){ 2026, 2, 28 }) == 0);
    assert(tam_date_add_months((tam_date_t){ 2024, 1, 31 }, 1, &out) == 0);
    assert(tam_date_cmp(out, (tam_date_t){ 2024, 2, 29 }) == 0);
    assert(tam_date_add_months((tam_date_t){ 2024, 2, 29 }, 12, &out) == 0);
    assert(tam_date_cmp(out, (tam_date_t){ 2025, 2, 28 }) == 0);
    assert(tam_date_add_months((tam_date_t){ 2026, 1, 15 }, -1, &out) == 0);
    assert(tam_date_cmp(out, (tam_date_t){ 2025, 12, 15 }) == 0);
    assert(tam_date_add_months((tam_date_t){ 2026, 3, 31 }, -1, &out) == 0);
    assert(tam_date_cmp(out, (tam_date_t){ 2026, 2, 28 }) == 0);
    assert(tam_date_add_months((tam_date_t){ 2026, 11, 29 }, 14, &out) == 0);
    assert(tam_date_cmp(out, (tam_date_t){ 2028, 1, 29 }) == 0);

    /* Overflow in add_days / add_months. */
    out = (tam_date_t){ 1, 1, 1 };
    assert(tam_date_add_days((tam_date_t){ 2026, 1, 1 }, INT64_MAX, &out) == -1);
    assert(errno == ERANGE && tam_date_cmp(out, (tam_date_t){ 1, 1, 1 }) == 0);
    assert(tam_date_add_months((tam_date_t){ INT64_MAX, 1, 1 }, 12, &out) == -1);
    assert(errno == ERANGE);
}

static void test_instant_conversions(void) {
    /* Pre-1970 negative sec with non-negative nsec: -0.25 s = 1969-12-31T23:59:59.75Z. */
    tam_instant_t inst = { .sec = -1, .nsec = 750000000 };
    tam_datetime_t dt;
    assert(tam_instant_to_utc(inst, &dt) == 0);
    assert(dt.year == 1969 && dt.month == 12 && dt.day == 31);
    assert(dt.hour == 23 && dt.minute == 59 && dt.second == 59);
    assert(dt.nsec == 750000000 && dt.offset_sec == 0);

    tam_instant_t rt;
    assert(tam_datetime_to_instant(dt, &rt) == 0);
    assert(rt.sec == inst.sec && rt.nsec == inst.nsec);

    /* Post-2038 32-bit signed time_t overflow boundary (2147483647 -> 2147483648). */
    tam_instant_t y2038 = { .sec = 2147483648LL, .nsec = 123456789 };
    assert(tam_instant_to_utc(y2038, &dt) == 0);
    assert(dt.year == 2038 && dt.month == 1 && dt.day == 19);
    assert(dt.hour == 3 && dt.minute == 14 && dt.second == 8);
    assert(dt.nsec == 123456789);
    assert(tam_datetime_to_instant(dt, &rt) == 0);
    assert(rt.sec == y2038.sec && rt.nsec == y2038.nsec);

    /* Fixed offset conversion crossing midnight backward and forward. */
    tam_instant_t midnight = { .sec = 0, .nsec = 0 }; /* 1970-01-01T00:00:00Z */
    assert(tam_instant_to_offset(midnight, -5 * 3600, &dt) == 0);
    assert(dt.year == 1969 && dt.month == 12 && dt.day == 31 && dt.hour == 19);
    assert(dt.offset_sec == -18000);
    assert(tam_datetime_to_instant(dt, &rt) == 0);
    assert(rt.sec == 0 && rt.nsec == 0);

    assert(tam_instant_to_offset(midnight, 5 * 3600 + 30 * 60, &dt) == 0);
    assert(dt.year == 1970 && dt.month == 1 && dt.day == 1 && dt.hour == 5 && dt.minute == 30);
    assert(tam_datetime_to_instant(dt, &rt) == 0);
    assert(rt.sec == 0 && rt.nsec == 0);

    /* Invalid nsec / offset. */
    assert(tam_instant_to_utc((tam_instant_t){ 0, -1 }, &dt) == -1 && errno == EINVAL);
    assert(tam_instant_to_utc((tam_instant_t){ 0, 1000000000 }, &dt) == -1 && errno == EINVAL);
    assert(tam_instant_to_offset((tam_instant_t){ 0, 0 }, 86400, &dt) == -1 && errno == EINVAL);
    assert(tam_instant_to_offset((tam_instant_t){ 0, 0 }, -86400, &dt) == -1 && errno == EINVAL);
}

static void test_rfc3339_valid_and_format(void) {
    struct {
        const char *input;
        int64_t     sec;
        int32_t     nsec;
        int32_t     offset_sec;
        const char *canon_auto;
    } cases[] = {
        { "1970-01-01T00:00:00Z",                0LL,           0,      0,      "1970-01-01T00:00:00Z" },
        { "1970-01-01t00:00:00z",                0LL,           0,      0,      "1970-01-01T00:00:00Z" },
        { "1970-01-01T00:00:00+00:00",           0LL,           0,      0,      "1970-01-01T00:00:00Z" },
        { "1970-01-01T00:00:00-00:00",           0LL,           0,      0,      "1970-01-01T00:00:00Z" },
        { "1969-12-31T23:59:59.5Z",             -1LL,   500000000,      0,      "1969-12-31T23:59:59.5Z" },
        { "1969-12-31T18:59:59-05:00",          -1LL,           0, -18000,      "1969-12-31T18:59:59-05:00" },
        { "2026-11-29T08:25:16.001-05:00", 1795958716LL,  1000000, -18000,      "2026-11-29T08:25:16.001-05:00" },
        { "2038-01-19T03:14:08.123456789Z", 2147483648LL, 123456789,    0,      "2038-01-19T03:14:08.123456789Z" },
        { "2038-01-19T08:44:08.123456789999+05:30", 2147483648LL, 123456789, 19800, "2038-01-19T08:44:08.123456789+05:30" },
        { "0000-01-01T00:00:00Z",      -62167219200LL,          0,      0,      "0000-01-01T00:00:00Z" },
        { "9999-12-31T23:59:59.999999999Z", 253402300799LL, 999999999,  0,      "9999-12-31T23:59:59.999999999Z" },
        { "2000-02-29T23:59:59+23:59",    951782459LL,          0,  86340,      "2000-02-29T23:59:59+23:59" },
        { "2000-02-29T00:00:00-23:59",    951868740LL,          0, -86340,      "2000-02-29T00:00:00-23:59" },
    };

    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        tam_datetime_t dt = {0};
        tam_instant_t inst = {0};
        tam_sv_t sv = tam_sv_from_cstr(cases[i].input);
        assert(tam_rfc3339_parse_sv(sv, &dt, &inst) == 0);
        assert(inst.sec == cases[i].sec);
        assert(inst.nsec == cases[i].nsec);
        assert(dt.offset_sec == cases[i].offset_sec);

        /* NULL output pointers allowed. */
        assert(tam_rfc3339_parse(cases[i].input, strlen(cases[i].input), NULL, NULL) == 0);

        char buf[TAM_RFC3339_MAX_LEN];
        size_t flen = 0;
        assert(tam_rfc3339_format(dt, TAM_RFC3339_FRAC_AUTO, buf, sizeof buf, &flen) == 0);
        assert(flen == strlen(cases[i].canon_auto));
        assert(strcmp(buf, cases[i].canon_auto) == 0);

        /* Parse formatted string back and confirm identical instant & datetime. */
        tam_datetime_t dt2 = {0};
        tam_instant_t inst2 = {0};
        assert(tam_rfc3339_parse(buf, flen, &dt2, &inst2) == 0);
        assert(inst2.sec == inst.sec && inst2.nsec == inst.nsec);
        assert(dt2.year == dt.year && dt2.month == dt.month && dt2.day == dt.day);
        assert(dt2.hour == dt.hour && dt2.minute == dt.minute && dt2.second == dt.second);
        assert(dt2.nsec == dt.nsec && dt2.offset_sec == dt.offset_sec);
    }

    /* Fixed fractional digit formatting and UTC wrapper. */
    tam_instant_t sample = { .sec = 0, .nsec = 123456789 };
    char buf[TAM_RFC3339_MAX_LEN];
    size_t n = 0;
    assert(tam_rfc3339_format_utc(sample, 0, buf, sizeof buf, &n) == 0);
    assert(strcmp(buf, "1970-01-01T00:00:00Z") == 0 && n == 20);
    assert(tam_rfc3339_format_utc(sample, 3, buf, sizeof buf, &n) == 0);
    assert(strcmp(buf, "1970-01-01T00:00:00.123Z") == 0 && n == 24);
    assert(tam_rfc3339_format_utc(sample, 6, buf, sizeof buf, &n) == 0);
    assert(strcmp(buf, "1970-01-01T00:00:00.123456Z") == 0 && n == 27);
    assert(tam_rfc3339_format_utc(sample, 9, buf, sizeof buf, &n) == 0);
    assert(strcmp(buf, "1970-01-01T00:00:00.123456789Z") == 0 && n == 30);

    /* Length query (buf == NULL, size == 0) and ENOBUFS sizing. */
    n = 0;
    assert(tam_rfc3339_format_utc(sample, 3, NULL, 0, &n) == 0 && n == 24);
    n = 0;
    assert(tam_rfc3339_format_utc(sample, 3, buf, 24, &n) == -1);
    assert(errno == ENOBUFS && n == 24);
    assert(tam_rfc3339_format_utc(sample, 3, NULL, 10, &n) == -1 && errno == EINVAL);

    /* Invalid format parameters. */
    tam_datetime_t bad_dt = { 2026, 1, 1, 0, 0, 0, 0, 30 }; /* non-minute offset */
    assert(tam_rfc3339_format(bad_dt, 0, buf, sizeof buf, NULL) == -1 && errno == EINVAL);
    bad_dt.offset_sec = 0;
    bad_dt.year = -1;
    assert(tam_rfc3339_format(bad_dt, 0, buf, sizeof buf, NULL) == -1 && errno == EINVAL);
    bad_dt.year = 10000;
    assert(tam_rfc3339_format(bad_dt, 0, buf, sizeof buf, NULL) == -1 && errno == EINVAL);
    bad_dt.year = 2026;
    assert(tam_rfc3339_format(bad_dt, -2, buf, sizeof buf, NULL) == -1 && errno == EINVAL);
    assert(tam_rfc3339_format(bad_dt, 10, buf, sizeof buf, NULL) == -1 && errno == EINVAL);
}

static void test_rfc3339_rejects(void) {
    static const char *const bad[] = {
        "",
        "2026-11-29",
        "2026-11-29T08:25:16",              /* missing timezone */
        "2026-11-29 08:25:16Z",             /* space separator rejected */
        "2026-11-29_08:25:16Z",
        "2026/11/29T08:25:16Z",
        "2026-11-29T08-25-16Z",
        " 2026-11-29T08:25:16Z",            /* leading space */
        "2026-11-29T08:25:16Z ",            /* trailing space */
        "2026-11-29T08:25:16Z\n",           /* trailing newline */
        "2026-11-29T08:25:16ZZ",            /* trailing char */
        "2026-00-10T08:25:16Z",             /* month 00 */
        "2026-13-10T08:25:16Z",             /* month 13 */
        "2026-01-00T08:25:16Z",             /* day 00 */
        "2026-01-32T08:25:16Z",             /* day 32 */
        "2026-04-31T08:25:16Z",             /* Apr 31 */
        "2025-02-29T08:25:16Z",             /* non-leap Feb 29 */
        "1900-02-29T08:25:16Z",             /* century non-leap Feb 29 */
        "2026-11-29T24:00:00Z",             /* hour 24 */
        "2026-11-29T08:60:00Z",             /* minute 60 */
        "2026-11-29T08:25:60Z",             /* leap second 60 rejected */
        "2026-11-29T08:25:16.Z",            /* dot with no fractional digits */
        "2026-11-29T08:25:16.1aZ",          /* non-digit in fraction */
        "2026-11-29T08:25:16+24:00",        /* offset hour 24 */
        "2026-11-29T08:25:16-24:00",        /* offset hour -24 */
        "2026-11-29T08:25:16+05:60",        /* offset minute 60 */
        "2026-11-29T08:25:16+0500",         /* missing colon in offset */
        "2026-11-29T08:25:16+05",           /* truncated offset */
        "2026-11-29T08:25:16+05:000",       /* extra digit in offset */
        "2026-1-29T08:25:16Z",              /* 1-digit month */
        "+2026-11-29T08:25:16Z",            /* leading sign on year */
        "-2026-11-29T08:25:16Z",            /* negative year */
    };

    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        tam_datetime_t dt = { .year = 1234 };
        tam_instant_t inst = { .sec = 5678, .nsec = 9 };
        assert(tam_rfc3339_parse(bad[i], strlen(bad[i]), &dt, &inst) == -1);
        assert(errno == EINVAL);
        assert(dt.year == 1234 && inst.sec == 5678 && inst.nsec == 9);
    }

    /* Embedded NUL and NULL pointer. */
    const char with_nul[] = "1970-01-01T00:00:00Z\0";
    assert(tam_rfc3339_parse(with_nul, 20u, NULL, NULL) == 0);
    assert(tam_rfc3339_parse(with_nul, 21u, NULL, NULL) == -1 && errno == EINVAL);
    assert(tam_rfc3339_parse(NULL, 20u, NULL, NULL) == -1 && errno == EINVAL);
}

static void test_local_time(void) {
    /* tam_instant_now sanity. */
    tam_instant_t now = { 0, -1 };
    assert(tam_instant_now(&now) == 0);
    assert(now.sec > 1700000000LL);
    assert(now.nsec >= 0 && now.nsec < 1000000000);
    assert(tam_instant_now(NULL) == -1 && errno == EINVAL);

    /* Save existing TZ so we restore cleanly. */
    const char *orig_tz = getenv("TZ");
    char *saved_tz = orig_tz ? strdup(orig_tz) : NULL;

    /* 1. UTC0: verify 1969-12-31T23:59:59Z ((time_t)-1) disambiguation. */
    assert(setenv("TZ", "UTC0", 1) == 0);
    tzset();

    tam_datetime_t pre_epoch = {
        .year = 1969, .month = 12, .day = 31,
        .hour = 23, .minute = 59, .second = 59,
        .nsec = 250000000, .offset_sec = 9999 /* ignored by tam_local_to_instant */
    };
    tam_instant_t inst = { 0, 0 };
    assert(tam_local_to_instant(pre_epoch, 0, &inst) == 0);
    assert(inst.sec == -1 && inst.nsec == 250000000);

    tam_datetime_t back = {0};
    bool is_dst = true;
    assert(tam_instant_to_local(inst, &back, &is_dst) == 0);
    assert(!is_dst);
    assert(back.year == 1969 && back.month == 12 && back.day == 31);
    assert(back.hour == 23 && back.minute == 59 && back.second == 59);
    assert(back.nsec == 250000000 && back.offset_sec == 0);

    /* 2. Portable POSIX TZ rule (US Eastern: EST5EDT,M3.2.0,M11.1.0) works on
     * both glibc and minimal musl containers without /usr/share/zoneinfo. */
    assert(setenv("TZ", "EST5EDT,M3.2.0,M11.1.0", 1) == 0);
    tzset();

    /* Winter day (standard time, 24h = 86400s): 2026-01-15. */
    tam_instant_t dstart = {0}, dend = {0};
    assert(tam_local_day_bounds((tam_date_t){ 2026, 1, 15 }, &dstart, &dend) == 0);
    assert(dend.sec - dstart.sec == 86400);
    assert(tam_instant_to_local(dstart, &back, &is_dst) == 0);
    assert(!is_dst && back.offset_sec == -5 * 3600 && back.hour == 0);

    /* Spring-forward day (23h = 82800s): 2026-03-08 (2nd Sunday in March). */
    assert(tam_local_day_bounds((tam_date_t){ 2026, 3, 8 }, &dstart, &dend) == 0);
    assert(dend.sec - dstart.sec == 23 * 3600);
    assert(tam_instant_to_local(dstart, &back, &is_dst) == 0);
    assert(!is_dst && back.offset_sec == -5 * 3600);
    assert(tam_instant_to_local(dend, &back, &is_dst) == 0);
    assert(is_dst && back.offset_sec == -4 * 3600);

    /* Fall-back day (25h = 90000s): 2026-11-01 (1st Sunday in November). */
    assert(tam_local_day_bounds((tam_date_t){ 2026, 11, 1 }, &dstart, &dend) == 0);
    assert(dend.sec - dstart.sec == 25 * 3600);
    assert(tam_instant_to_local(dstart, &back, &is_dst) == 0);
    assert(is_dst && back.offset_sec == -4 * 3600);
    assert(tam_instant_to_local(dend, &back, &is_dst) == 0);
    assert(!is_dst && back.offset_sec == -5 * 3600);

    /* Invalid date rejected. */
    assert(tam_local_day_bounds((tam_date_t){ 2026, 2, 29 }, &dstart, &dend) == -1);
    assert(errno == EINVAL);

    if (saved_tz) {
        assert(setenv("TZ", saved_tz, 1) == 0);
        free(saved_tz);
    } else {
        unsetenv("TZ");
    }
    tzset();
}

int main(void) {
    test_leap_and_month_days();
    test_civil_roundtrip_and_landmarks();
    test_date_arithmetic();
    test_instant_conversions();
    test_rfc3339_valid_and_format();
    test_rfc3339_rejects();
    test_local_time();
    printf("test_time: all passed\n");
    return 0;
}
