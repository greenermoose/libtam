#ifndef TAM_TIME_H
#define TAM_TIME_H

/* Time and calendar helpers (tam_time): integer civil-date math, strict
 * RFC 3339 parsing and formatting, and process-zone local time.
 * Part of libtam.a; included by tam.h.
 *
 * Civil-date math uses Howard Hinnant's proleptic Gregorian algorithms on
 * int64_t day counts with no time zone and no struct tm, so results are
 * identical across glibc and musl. RFC 3339 parsing and formatting are
 * hand-written and locale-independent (no strptime, no timegm). Leap seconds
 * (second == 60) are rejected, matching POSIX time. Local time uses only the
 * process's current zone via localtime_r and mktime. */

#include "tam_sv.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Weekday (0 = Sunday .. 6 = Saturday, matching struct tm.tm_wday). */
typedef enum {
    TAM_WDAY_SUN = 0,
    TAM_WDAY_MON = 1,
    TAM_WDAY_TUE = 2,
    TAM_WDAY_WED = 3,
    TAM_WDAY_THU = 4,
    TAM_WDAY_FRI = 5,
    TAM_WDAY_SAT = 6
} tam_wday_t;

/* Civil date in the proleptic Gregorian calendar (no time zone). */
typedef struct {
    int64_t year;   /* e.g. 2026; 0 = 1 BCE, -1 = 2 BCE */
    int     month;  /* 1..12 */
    int     day;    /* 1..31 */
} tam_date_t;

/* POSIX Unix-epoch instant (seconds since 1970-01-01T00:00:00Z).
 * `nsec` is always in [0, 999999999], even when `sec < 0`
 * (for example, -0.25 s is sec = -1, nsec = 750000000). */
typedef struct {
    int64_t sec;
    int32_t nsec;
} tam_instant_t;

/* Civil date-time with a fixed UTC offset (seconds east of UTC). */
typedef struct {
    int64_t year;       /* proleptic Gregorian year */
    int     month;      /* 1..12 */
    int     day;        /* 1..31 */
    int     hour;       /* 0..23 */
    int     minute;     /* 0..59 */
    int     second;     /* 0..59 */
    int32_t nsec;       /* 0..999999999 */
    int32_t offset_sec; /* east of UTC in seconds, in [-86399, +86399] */
} tam_datetime_t;

/* Max bytes for an RFC 3339 string including the trailing NUL:
 * "YYYY-MM-DDTHH:MM:SS.123456789+HH:MM\0" = 36 bytes. */
#define TAM_RFC3339_MAX_LEN   36u

/* Pass as `frac_digits` to tam_rfc3339_format* to omit fractional seconds
 * when nsec == 0, or emit the minimal digits without trailing zeros. */
#define TAM_RFC3339_FRAC_AUTO (-1)

/* ========================================================================= */
/* Civil Dates (proleptic Gregorian, no time zone, no struct tm)             */
/* ========================================================================= */

/* True if `year` is a leap year in the proleptic Gregorian calendar. */
bool tam_is_leap_year(int64_t year);

/* Number of days in `month` (1..12) of `year`, or 0 if `month` is invalid. */
int tam_days_in_month(int64_t year, int month);

/* True if `d` is a valid proleptic Gregorian calendar date. */
bool tam_date_valid(tam_date_t d);

/* Chronological comparison of two dates (< 0, 0, or > 0). */
int tam_date_cmp(tam_date_t a, tam_date_t b);

/* Convert a civil date to days since 1970-01-01 (1970-01-01 -> 0,
 * 1969-12-31 -> -1). Returns 0 on success, or -1 with errno (EINVAL on
 * invalid date or NULL `out_days`, ERANGE on overflow) leaving `*out_days`
 * untouched. */
int tam_date_to_days(tam_date_t d, int64_t *out_days);

/* Convert days since 1970-01-01 to a civil date. Returns 0 on success, or -1
 * with errno (EINVAL on NULL `out`, ERANGE on overflow) leaving `*out`
 * untouched. */
int tam_days_to_date(int64_t days, tam_date_t *out);

/* Weekday for a day count since 1970-01-01 (infallible for all int64_t). */
tam_wday_t tam_weekday_from_days(int64_t days);

/* Weekday for a civil date (0..6 as tam_wday_t), or -1 with errno (EINVAL or
 * ERANGE). */
int tam_date_weekday(tam_date_t d);

/* 1-based day of year (1..366; Jan 1 is 1), or -1 with errno EINVAL. */
int tam_date_day_of_year(tam_date_t d);

/* Add `delta_days` (positive or negative) to `d`. Returns 0 on success, or -1
 * with errno (EINVAL or ERANGE) leaving `*out` untouched. */
int tam_date_add_days(tam_date_t d, int64_t delta_days, tam_date_t *out);

/* Compute `days(a) - days(b)`. Returns 0 on success, or -1 with errno (EINVAL
 * or ERANGE) leaving `*out_days` untouched. */
int tam_date_diff_days(tam_date_t a, tam_date_t b, int64_t *out_days);

/* Add `delta_months` (positive or negative) to `d`, clamping the day to the
 * last day of the target month (e.g. 2026-01-31 + 1 month -> 2026-02-28).
 * Returns 0 on success, or -1 with errno (EINVAL or ERANGE) leaving `*out`
 * untouched. */
int tam_date_add_months(tam_date_t d, int64_t delta_months, tam_date_t *out);

/* ========================================================================= */
/* Instants and UTC / Fixed-Offset Conversions                               */
/* ========================================================================= */

/* True if all fields of `dt` are in range (valid civil date, hour 0..23,
 * minute 0..59, second 0..59, nsec 0..999999999, offset_sec in
 * [-86399, +86399]). */
bool tam_datetime_valid(tam_datetime_t dt);

/* Convert a civil date-time with its fixed UTC offset to a Unix-epoch instant
 * using integer civil-date math (no timegm). Returns 0 on success, or -1 with
 * errno (EINVAL or ERANGE) leaving `*out` untouched. */
int tam_datetime_to_instant(tam_datetime_t dt, tam_instant_t *out);

/* Convert a Unix-epoch instant to UTC (offset_sec = 0). Returns 0 on success,
 * or -1 with errno (EINVAL or ERANGE) leaving `*out` untouched. */
int tam_instant_to_utc(tam_instant_t inst, tam_datetime_t *out);

/* Convert a Unix-epoch instant to a fixed UTC offset (in [-86399, +86399]
 * seconds east of UTC). Returns 0 on success, or -1 with errno (EINVAL or
 * ERANGE) leaving `*out` untouched. */
int tam_instant_to_offset(tam_instant_t inst, int32_t offset_sec,
                          tam_datetime_t *out);

/* ========================================================================= */
/* Strict RFC 3339 Parsing and Formatting                                    */
/* ========================================================================= */

/* Strictly parse an RFC 3339 timestamp:
 *   YYYY-MM-DD[Tt]HH:MM:SS[.frac](Z|z|+HH:MM|-HH:MM)
 * Exact field ranges are enforced; space separators, missing timezones,
 * leap second 60, trailing dot without digits, leading/trailing whitespace,
 * and embedded NUL bytes are rejected with EINVAL. Fractional digits beyond
 * 9 are validated as ASCII digits and truncated to nanoseconds.
 *
 * Either or both of `out_dt` and `out_inst` may be NULL. Returns 0 on
 * success, or -1 with errno set leaving caller outputs untouched. */
int tam_rfc3339_parse(const char *s, size_t len,
                      tam_datetime_t *out_dt, tam_instant_t *out_inst);

/* String-view wrapper around tam_rfc3339_parse(). */
int tam_rfc3339_parse_sv(tam_sv_t sv,
                         tam_datetime_t *out_dt, tam_instant_t *out_inst);

/* Format `dt` as canonical RFC 3339 (uppercase 'T', 'Z' when offset_sec == 0,
 * else '+HH:MM'/'-HH:MM'). Requires year in [0, 9999], tam_datetime_valid(dt),
 * and a whole-minute offset in [-86340, +86340].
 *
 * `frac_digits` is 0..9 for fixed fractional digits (truncated from nsec) or
 * TAM_RFC3339_FRAC_AUTO (-1) to omit when nsec == 0 and strip trailing zeros
 * otherwise.
 *
 * Writes the formatted length (excluding NUL) to `*out_len` if non-NULL.
 * When `buf == NULL && size == 0`, computes `*out_len` without writing.
 * Returns 0 on success, or -1 with errno (EINVAL on invalid arguments,
 * ENOBUFS if `size` cannot hold length + 1; `*out_len` still receives the
 * required length on ENOBUFS). */
int tam_rfc3339_format(tam_datetime_t dt, int frac_digits,
                       char *buf, size_t size, size_t *out_len);

/* Convenience wrapper: convert `inst` to UTC and format as RFC 3339. */
int tam_rfc3339_format_utc(tam_instant_t inst, int frac_digits,
                           char *buf, size_t size, size_t *out_len);

/* ========================================================================= */
/* Local Time (Process Time Zone Only)                                       */
/* ========================================================================= */

/* Current wall-clock instant from CLOCK_REALTIME. Returns 0 on success, or -1
 * with errno leaving `*out` untouched. */
int tam_instant_now(tam_instant_t *out);

/* Convert a Unix-epoch instant to local civil date-time in the process's
 * current time zone via localtime_r(). Sets `out->offset_sec` from tm_gmtoff
 * and `*out_is_dst` (if non-NULL) from tm_isdst > 0. Returns 0 on success,
 * or -1 with errno leaving `*out` untouched. */
int tam_instant_to_local(tam_instant_t inst, tam_datetime_t *out,
                         bool *out_is_dst);

/* Convert a local civil date-time in the process's current time zone to a
 * Unix-epoch instant via mktime(). `dt.offset_sec` is ignored. `is_dst` is
 * < 0 to auto-detect, 0 for standard time, or > 0 for daylight saving time.
 * Distinguishes 1969-12-31T23:59:59Z ((time_t)-1) from mktime errors.
 * Returns 0 on success, or -1 with errno leaving `*out` untouched. */
int tam_local_to_instant(tam_datetime_t dt, int is_dst, tam_instant_t *out);

/* Compute the local midnight-to-next-midnight instant range [start, end) for
 * civil date `d` in the process's current time zone (handles 23-hour and
 * 25-hour DST transition days). Either `out_start` or `out_end` may be NULL.
 * Returns 0 on success, or -1 with errno leaving outputs untouched. */
int tam_local_day_bounds(tam_date_t d,
                         tam_instant_t *out_start, tam_instant_t *out_end);

/* ========================================================================= */
/* Monotonic Clock                                                           */
/* ========================================================================= */

/* Time on CLOCK_MONOTONIC, which never jumps when the wall clock is set:
 * milliseconds and nanoseconds since an arbitrary start. */
int64_t tam_monotonic_ms(void);
int64_t tam_monotonic_ns(void);

#ifdef __cplusplus
}
#endif

#endif /* TAM_TIME_H */
