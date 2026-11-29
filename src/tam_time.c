#include "tam_time.h"
#include "tam_chk.h"
#include <errno.h>
#include <limits.h>
#include <string.h>
#include <time.h>

#define NS_PER_SEC     1000000000
#define MAX_OFFSET_SEC 86399
#define RFC_MAX_OFFSET (23 * 3600 + 59 * 60)

/* ========================================================================= */
/* Civil Dates                                                               */
/* ========================================================================= */

bool tam_is_leap_year(int64_t year) {
    return (year % 4 == 0) && (year % 100 != 0 || year % 400 == 0);
}

int tam_days_in_month(int64_t year, int month) {
    static const int days[12] = {
        31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31
    };
    if (month < 1 || month > 12) return 0;
    if (month == 2 && tam_is_leap_year(year)) return 29;
    return days[month - 1];
}

bool tam_date_valid(tam_date_t d) {
    if (d.month < 1 || d.month > 12) return false;
    int dim = tam_days_in_month(d.year, d.month);
    return d.day >= 1 && d.day <= dim;
}

int tam_date_cmp(tam_date_t a, tam_date_t b) {
    if (a.year != b.year) return (a.year < b.year) ? -1 : 1;
    if (a.month != b.month) return (a.month < b.month) ? -1 : 1;
    if (a.day != b.day) return (a.day < b.day) ? -1 : 1;
    return 0;
}

int tam_date_to_days(tam_date_t d, int64_t *out_days) {
    if (!out_days || !tam_date_valid(d)) {
        errno = EINVAL;
        return -1;
    }

    /* Hinnant's days_from_civil, overflow-checked across all int64_t. */
    int64_t y = d.year;
    if (d.month <= 2) {
        if (tam_chk_sub_i64(y, 1, &y)) {
            errno = ERANGE;
            return -1;
        }
    }

    int64_t era;
    if (y >= 0) {
        era = y / 400;
    } else {
        int64_t y_adj;
        if (tam_chk_sub_i64(y, 399, &y_adj)) {
            errno = ERANGE;
            return -1;
        }
        era = y_adj / 400;
    }

    uint64_t yoe = (uint64_t)(y - era * 400);
    unsigned mp  = (unsigned)(d.month > 2 ? d.month - 3 : d.month + 9);
    unsigned doy = (153u * mp + 2u) / 5u + (unsigned)d.day - 1u;
    uint64_t doe = yoe * 365u + yoe / 4u - yoe / 100u + (uint64_t)doy;

    int64_t era_days;
    if (tam_chk_mul_i64(era, 146097, &era_days)) {
        errno = ERANGE;
        return -1;
    }

    int64_t total;
    if (tam_chk_add_i64(era_days, (int64_t)doe - 719468, &total)) {
        errno = ERANGE;
        return -1;
    }

    *out_days = total;
    return 0;
}

int tam_days_to_date(int64_t days, tam_date_t *out) {
    if (!out) {
        errno = EINVAL;
        return -1;
    }

    /* Hinnant's civil_from_days, overflow-checked across all int64_t. */
    int64_t z;
    if (tam_chk_add_i64(days, 719468, &z)) {
        errno = ERANGE;
        return -1;
    }

    int64_t era;
    if (z >= 0) {
        era = z / 146097;
    } else {
        int64_t z_adj;
        if (tam_chk_sub_i64(z, 146096, &z_adj)) {
            errno = ERANGE;
            return -1;
        }
        era = z_adj / 146097;
    }

    uint64_t doe = (uint64_t)(z - era * 146097);
    uint64_t yoe = (doe - doe / 1460u + doe / 36524u - doe / 146096u) / 365u;

    int64_t y;
    if (tam_chk_mul_i64(era, 400, &y) || tam_chk_add_i64(y, (int64_t)yoe, &y)) {
        errno = ERANGE;
        return -1;
    }

    uint64_t doy = doe - (365u * yoe + yoe / 4u - yoe / 100u);
    uint64_t mp  = (5u * doy + 2u) / 153u;
    int day      = (int)(doy - (153u * mp + 2u) / 5u + 1u);
    int month    = (int)(mp < 10u ? mp + 3u : mp - 9u);

    if (month <= 2 && tam_chk_add_i64(y, 1, &y)) {
        errno = ERANGE;
        return -1;
    }

    out->year  = y;
    out->month = month;
    out->day   = day;
    return 0;
}

tam_wday_t tam_weekday_from_days(int64_t days) {
    /* 1970-01-01 (days == 0) is Thursday (4).
     * days % 7 is in [-6, 6]; adding 11 keeps it in [5, 17] with no overflow. */
    int w = (int)((days % 7 + 11) % 7);
    return (tam_wday_t)w;
}

int tam_date_weekday(tam_date_t d) {
    int64_t days;
    if (tam_date_to_days(d, &days) < 0) return -1;
    return (int)tam_weekday_from_days(days);
}

int tam_date_day_of_year(tam_date_t d) {
    static const int prefix[12] = {
        0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334
    };
    if (!tam_date_valid(d)) {
        errno = EINVAL;
        return -1;
    }
    int doy = prefix[d.month - 1] + d.day;
    if (d.month > 2 && tam_is_leap_year(d.year)) doy += 1;
    return doy;
}

int tam_date_add_days(tam_date_t d, int64_t delta_days, tam_date_t *out) {
    if (!out) {
        errno = EINVAL;
        return -1;
    }
    int64_t days;
    if (tam_date_to_days(d, &days) < 0) return -1;

    int64_t sum;
    if (tam_chk_add_i64(days, delta_days, &sum)) {
        errno = ERANGE;
        return -1;
    }
    return tam_days_to_date(sum, out);
}

int tam_date_diff_days(tam_date_t a, tam_date_t b, int64_t *out_days) {
    if (!out_days) {
        errno = EINVAL;
        return -1;
    }
    int64_t da, db;
    if (tam_date_to_days(a, &da) < 0) return -1;
    if (tam_date_to_days(b, &db) < 0) return -1;

    int64_t diff;
    if (tam_chk_sub_i64(da, db, &diff)) {
        errno = ERANGE;
        return -1;
    }
    *out_days = diff;
    return 0;
}

int tam_date_add_months(tam_date_t d, int64_t delta_months, tam_date_t *out) {
    if (!out || !tam_date_valid(d)) {
        errno = EINVAL;
        return -1;
    }

    int64_t dy = delta_months / 12;
    int dm = (int)(delta_months % 12);
    int m0 = (d.month - 1) + dm;
    if (m0 < 0) {
        m0 += 12;
        dy -= 1;
    } else if (m0 >= 12) {
        m0 -= 12;
        dy += 1;
    }

    int64_t ny;
    if (tam_chk_add_i64(d.year, dy, &ny)) {
        errno = ERANGE;
        return -1;
    }

    int nm = m0 + 1;
    int max_day = tam_days_in_month(ny, nm);
    out->year  = ny;
    out->month = nm;
    out->day   = (d.day > max_day) ? max_day : d.day;
    return 0;
}

/* ========================================================================= */
/* Instants and UTC / Fixed-Offset Conversions                               */
/* ========================================================================= */

static bool datetime_civil_valid(tam_datetime_t dt) {
    tam_date_t d = { dt.year, dt.month, dt.day };
    if (!tam_date_valid(d)) return false;
    if (dt.hour < 0 || dt.hour > 23) return false;
    if (dt.minute < 0 || dt.minute > 59) return false;
    if (dt.second < 0 || dt.second > 59) return false;
    if (dt.nsec < 0 || dt.nsec >= NS_PER_SEC) return false;
    return true;
}

bool tam_datetime_valid(tam_datetime_t dt) {
    if (!datetime_civil_valid(dt)) return false;
    if (dt.offset_sec < -MAX_OFFSET_SEC || dt.offset_sec > MAX_OFFSET_SEC) {
        return false;
    }
    return true;
}

int tam_datetime_to_instant(tam_datetime_t dt, tam_instant_t *out) {
    if (!out || !tam_datetime_valid(dt)) {
        errno = EINVAL;
        return -1;
    }

    int64_t days;
    tam_date_t d = { dt.year, dt.month, dt.day };
    if (tam_date_to_days(d, &days) < 0) return -1;

    int64_t sec;
    if (tam_chk_mul_i64(days, 86400, &sec)) {
        errno = ERANGE;
        return -1;
    }

    int64_t tod = (int64_t)dt.hour * 3600 +
                  (int64_t)dt.minute * 60 +
                  (int64_t)dt.second;
    int64_t adj = tod - (int64_t)dt.offset_sec;

    if (tam_chk_add_i64(sec, adj, &sec)) {
        errno = ERANGE;
        return -1;
    }

    out->sec  = sec;
    out->nsec = dt.nsec;
    return 0;
}

int tam_instant_to_offset(tam_instant_t inst, int32_t offset_sec,
                          tam_datetime_t *out) {
    if (!out || inst.nsec < 0 || inst.nsec >= NS_PER_SEC ||
        offset_sec < -MAX_OFFSET_SEC || offset_sec > MAX_OFFSET_SEC) {
        errno = EINVAL;
        return -1;
    }

    int64_t local_sec;
    if (tam_chk_add_i64(inst.sec, (int64_t)offset_sec, &local_sec)) {
        errno = ERANGE;
        return -1;
    }

    /* Euclidean floor division by 86400 so pre-1970 negative sec works. */
    int64_t days = local_sec / 86400;
    int64_t rem  = local_sec % 86400;
    if (rem < 0) {
        days -= 1;
        rem  += 86400;
    }

    tam_date_t d;
    if (tam_days_to_date(days, &d) < 0) return -1;

    out->year       = d.year;
    out->month      = d.month;
    out->day        = d.day;
    out->hour       = (int)(rem / 3600);
    out->minute     = (int)((rem % 3600) / 60);
    out->second     = (int)(rem % 60);
    out->nsec       = inst.nsec;
    out->offset_sec = offset_sec;
    return 0;
}

int tam_instant_to_utc(tam_instant_t inst, tam_datetime_t *out) {
    return tam_instant_to_offset(inst, 0, out);
}

/* ========================================================================= */
/* Strict RFC 3339 Parsing and Formatting                                    */
/* ========================================================================= */

static bool parse_digits(const char *p, size_t n, int *out) {
    int val = 0;
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)p[i];
        if (c < '0' || c > '9') return false;
        val = val * 10 + (int)(c - '0');
    }
    *out = val;
    return true;
}

int tam_rfc3339_parse(const char *s, size_t len,
                      tam_datetime_t *out_dt, tam_instant_t *out_inst) {
    if (!s || len < 20u) {
        errno = EINVAL;
        return -1;
    }

    int year, month, day, hour, minute, second;
    if (!parse_digits(s + 0, 4u, &year) || s[4] != '-' ||
        !parse_digits(s + 5, 2u, &month) || s[7] != '-' ||
        !parse_digits(s + 8, 2u, &day) ||
        (s[10] != 'T' && s[10] != 't') ||
        !parse_digits(s + 11, 2u, &hour) || s[13] != ':' ||
        !parse_digits(s + 14, 2u, &minute) || s[16] != ':' ||
        !parse_digits(s + 17, 2u, &second)) {
        errno = EINVAL;
        return -1;
    }

    size_t pos = 19u;
    int32_t nsec = 0;

    if (pos < len && s[pos] == '.') {
        pos++;
        size_t frac_start = pos;
        int32_t scale = 100000000;
        while (pos < len) {
            unsigned char c = (unsigned char)s[pos];
            if (c < '0' || c > '9') break;
            if (scale > 0) {
                nsec += (int32_t)(c - '0') * scale;
                scale /= 10;
            }
            pos++;
        }
        if (pos == frac_start) {
            errno = EINVAL;
            return -1;
        }
    }

    if (pos >= len) {
        errno = EINVAL;
        return -1;
    }

    int32_t offset_sec = 0;
    if (s[pos] == 'Z' || s[pos] == 'z') {
        pos++;
    } else if (s[pos] == '+' || s[pos] == '-') {
        int sign = (s[pos] == '-') ? -1 : 1;
        pos++;
        if (len - pos != 5u) {
            errno = EINVAL;
            return -1;
        }
        int oh, om;
        if (!parse_digits(s + pos, 2u, &oh) || s[pos + 2u] != ':' ||
            !parse_digits(s + pos + 3u, 2u, &om)) {
            errno = EINVAL;
            return -1;
        }
        if (oh > 23 || om > 59) {
            errno = EINVAL;
            return -1;
        }
        offset_sec = (int32_t)(sign * (oh * 3600 + om * 60));
        pos += 5u;
    } else {
        errno = EINVAL;
        return -1;
    }

    if (pos != len) {
        errno = EINVAL;
        return -1;
    }

    tam_datetime_t dt = {
        .year       = (int64_t)year,
        .month      = month,
        .day        = day,
        .hour       = hour,
        .minute     = minute,
        .second     = second,
        .nsec       = nsec,
        .offset_sec = offset_sec
    };

    if (!tam_datetime_valid(dt)) {
        errno = EINVAL;
        return -1;
    }

    tam_instant_t inst;
    if (tam_datetime_to_instant(dt, &inst) < 0) return -1;

    if (out_dt) *out_dt = dt;
    if (out_inst) *out_inst = inst;
    return 0;
}

int tam_rfc3339_parse_sv(tam_sv_t sv,
                         tam_datetime_t *out_dt, tam_instant_t *out_inst) {
    return tam_rfc3339_parse(sv.ptr, sv.len, out_dt, out_inst);
}

static void write_2d(char *dst, int v) {
    dst[0] = (char)('0' + (v / 10));
    dst[1] = (char)('0' + (v % 10));
}

static void write_4d(char *dst, int v) {
    dst[0] = (char)('0' + (v / 1000) % 10);
    dst[1] = (char)('0' + (v / 100) % 10);
    dst[2] = (char)('0' + (v / 10) % 10);
    dst[3] = (char)('0' + (v % 10));
}

int tam_rfc3339_format(tam_datetime_t dt, int frac_digits,
                       char *buf, size_t size, size_t *out_len) {
    if ((!buf && size > 0u) ||
        frac_digits < TAM_RFC3339_FRAC_AUTO || frac_digits > 9 ||
        dt.year < 0 || dt.year > 9999 ||
        !tam_datetime_valid(dt) ||
        dt.offset_sec < -RFC_MAX_OFFSET || dt.offset_sec > RFC_MAX_OFFSET ||
        (dt.offset_sec % 60) != 0) {
        errno = EINVAL;
        return -1;
    }

    char tmp[TAM_RFC3339_MAX_LEN];
    size_t pos = 0u;

    write_4d(tmp + pos, (int)dt.year); pos += 4u;
    tmp[pos++] = '-';
    write_2d(tmp + pos, dt.month);     pos += 2u;
    tmp[pos++] = '-';
    write_2d(tmp + pos, dt.day);       pos += 2u;
    tmp[pos++] = 'T';
    write_2d(tmp + pos, dt.hour);      pos += 2u;
    tmp[pos++] = ':';
    write_2d(tmp + pos, dt.minute);    pos += 2u;
    tmp[pos++] = ':';
    write_2d(tmp + pos, dt.second);    pos += 2u;

    int emit_frac = frac_digits;
    char frac_buf[9];
    if (emit_frac != 0) {
        int32_t ns = dt.nsec;
        for (int i = 8; i >= 0; i--) {
            frac_buf[i] = (char)('0' + (ns % 10));
            ns /= 10;
        }
        if (emit_frac == TAM_RFC3339_FRAC_AUTO) {
            emit_frac = 9;
            while (emit_frac > 0 && frac_buf[emit_frac - 1] == '0') {
                emit_frac--;
            }
        }
        if (emit_frac > 0) {
            tmp[pos++] = '.';
            memcpy(tmp + pos, frac_buf, (size_t)emit_frac);
            pos += (size_t)emit_frac;
        }
    }

    if (dt.offset_sec == 0) {
        tmp[pos++] = 'Z';
    } else {
        int32_t off = dt.offset_sec;
        tmp[pos++] = (off < 0) ? '-' : '+';
        if (off < 0) off = -off;
        int oh = (int)(off / 3600);
        int om = (int)((off % 3600) / 60);
        write_2d(tmp + pos, oh); pos += 2u;
        tmp[pos++] = ':';
        write_2d(tmp + pos, om); pos += 2u;
    }

    if (out_len) *out_len = pos;

    if (!buf && size == 0u) return 0;

    if (size <= pos) {
        errno = ENOBUFS;
        return -1;
    }

    memcpy(buf, tmp, pos);
    buf[pos] = '\0';
    return 0;
}

int tam_rfc3339_format_utc(tam_instant_t inst, int frac_digits,
                           char *buf, size_t size, size_t *out_len) {
    tam_datetime_t dt;
    if (tam_instant_to_utc(inst, &dt) < 0) return -1;
    return tam_rfc3339_format(dt, frac_digits, buf, size, out_len);
}

/* ========================================================================= */
/* Local Time (Process Time Zone Only)                                       */
/* ========================================================================= */

int tam_instant_now(tam_instant_t *out) {
    if (!out) {
        errno = EINVAL;
        return -1;
    }
    struct timespec ts;
    if (clock_gettime(CLOCK_REALTIME, &ts) < 0) return -1;
    out->sec  = (int64_t)ts.tv_sec;
    out->nsec = (int32_t)ts.tv_nsec;
    return 0;
}

int tam_instant_to_local(tam_instant_t inst, tam_datetime_t *out,
                         bool *out_is_dst) {
    if (!out || inst.nsec < 0 || inst.nsec >= NS_PER_SEC) {
        errno = EINVAL;
        return -1;
    }

    time_t t = (time_t)inst.sec;
    if ((int64_t)t != inst.sec) {
        errno = ERANGE;
        return -1;
    }

    struct tm tm;
    errno = 0;
    if (!localtime_r(&t, &tm)) {
        if (errno == 0) errno = EOVERFLOW;
        return -1;
    }

    int sec = tm.tm_sec;
    if (sec < 0) sec = 0;
    if (sec > 59) sec = 59;

    out->year       = (int64_t)tm.tm_year + 1900;
    out->month      = tm.tm_mon + 1;
    out->day        = tm.tm_mday;
    out->hour       = tm.tm_hour;
    out->minute     = tm.tm_min;
    out->second     = sec;
    out->nsec       = inst.nsec;
    out->offset_sec = (int32_t)tm.tm_gmtoff;
    if (out_is_dst) *out_is_dst = (tm.tm_isdst > 0);
    return 0;
}

int tam_local_to_instant(tam_datetime_t dt, int is_dst, tam_instant_t *out) {
    if (!out || !datetime_civil_valid(dt)) {
        errno = EINVAL;
        return -1;
    }

    if (dt.year < (int64_t)INT_MIN + 1900 ||
        dt.year > (int64_t)INT_MAX + 1900) {
        errno = ERANGE;
        return -1;
    }

    struct tm tm;
    memset(&tm, 0, sizeof tm);
    tm.tm_year  = (int)(dt.year - 1900);
    tm.tm_mon   = dt.month - 1;
    tm.tm_mday  = dt.day;
    tm.tm_hour  = dt.hour;
    tm.tm_min   = dt.minute;
    tm.tm_sec   = dt.second;
    tm.tm_isdst = (is_dst < 0) ? -1 : (is_dst > 0 ? 1 : 0);
    tm.tm_wday  = -1;

    errno = 0;
    time_t t = mktime(&tm);
    if (t == (time_t)-1 && tm.tm_wday == -1) {
        if (errno == 0) errno = EOVERFLOW;
        return -1;
    }

    out->sec  = (int64_t)t;
    out->nsec = dt.nsec;
    return 0;
}

int tam_local_day_bounds(tam_date_t d,
                         tam_instant_t *out_start, tam_instant_t *out_end) {
    if (!tam_date_valid(d)) {
        errno = EINVAL;
        return -1;
    }

    tam_date_t next_d;
    if (tam_date_add_days(d, 1, &next_d) < 0) return -1;

    tam_datetime_t dt_start = {
        .year = d.year, .month = d.month, .day = d.day,
        .hour = 0, .minute = 0, .second = 0, .nsec = 0, .offset_sec = 0
    };
    tam_datetime_t dt_end = {
        .year = next_d.year, .month = next_d.month, .day = next_d.day,
        .hour = 0, .minute = 0, .second = 0, .nsec = 0, .offset_sec = 0
    };

    tam_instant_t start_inst, end_inst;
    if (tam_local_to_instant(dt_start, -1, &start_inst) < 0) return -1;
    if (tam_local_to_instant(dt_end, -1, &end_inst) < 0) return -1;

    if (out_start) *out_start = start_inst;
    if (out_end) *out_end = end_inst;
    return 0;
}

int64_t tam_monotonic_ns(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) return 0;
    return (int64_t)ts.tv_sec * 1000000000 + ts.tv_nsec;
}

int64_t tam_monotonic_ms(void) {
    return tam_monotonic_ns() / 1000000;
}
