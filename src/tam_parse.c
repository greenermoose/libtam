#include "tam_parse.h"
#include "tam_chk.h"

#include <errno.h>
#include <locale.h>
#include <math.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>

static bool prepare_input(const char *s, size_t *len, unsigned flags,
                          const void *out) {
    if (!s || !out || (flags & ~TAM_PARSE_NEWLINE) != 0) {
        errno = EINVAL;
        return false;
    }
    size_t n = *len;
    if ((flags & TAM_PARSE_NEWLINE) && n > 0 && s[n - 1] == '\n') {
        n--;
    }
    if (n == 0) {
        errno = EINVAL;
        return false;
    }
    *len = n;
    return true;
}

static int digit_val(unsigned char c) {
    if (c >= '0' && c <= '9') return (int)(c - '0');
    if (c >= 'a' && c <= 'z') return (int)(c - 'a') + 10;
    if (c >= 'A' && c <= 'Z') return (int)(c - 'A') + 10;
    return -1;
}

int tam_parse_u64(const char *s, size_t len, int base, unsigned flags,
                  uint64_t *out) {
    if (base < 2 || base > 36) {
        errno = EINVAL;
        return -1;
    }
    if (!prepare_input(s, &len, flags, out)) return -1;

    uint64_t acc = 0;
    uint64_t ubase = (uint64_t)base;
    bool overflow = false;

    for (size_t i = 0; i < len; i++) {
        int d = digit_val((unsigned char)s[i]);
        if (d < 0 || d >= base) {
            errno = EINVAL;
            return -1;
        }
        if (!overflow) {
            if (tam_chk_mul_u64(acc, ubase, &acc) ||
                tam_chk_add_u64(acc, (uint64_t)d, &acc)) {
                overflow = true;
            }
        }
    }

    if (overflow) {
        errno = ERANGE;
        return -1;
    }
    *out = acc;
    return 0;
}

int tam_parse_i64(const char *s, size_t len, int base, unsigned flags,
                  int64_t *out) {
    if (base < 2 || base > 36) {
        errno = EINVAL;
        return -1;
    }
    if (!prepare_input(s, &len, flags, out)) return -1;

    bool neg = false;
    size_t i = 0;
    if (s[0] == '-') {
        neg = true;
        i = 1;
    } else if (s[0] == '+') {
        i = 1;
    }
    if (i >= len) {
        errno = EINVAL;
        return -1;
    }

    uint64_t limit = neg ? ((uint64_t)INT64_MAX + 1u) : (uint64_t)INT64_MAX;
    uint64_t acc = 0;
    uint64_t ubase = (uint64_t)base;
    bool overflow = false;

    for (; i < len; i++) {
        int d = digit_val((unsigned char)s[i]);
        if (d < 0 || d >= base) {
            errno = EINVAL;
            return -1;
        }
        if (!overflow) {
            if (tam_chk_mul_u64(acc, ubase, &acc) ||
                tam_chk_add_u64(acc, (uint64_t)d, &acc) ||
                acc > limit) {
                overflow = true;
            }
        }
    }

    if (overflow) {
        errno = ERANGE;
        return -1;
    }
    if (neg) {
        *out = (acc == (uint64_t)INT64_MAX + 1u) ? INT64_MIN : -(int64_t)acc;
    } else {
        *out = (int64_t)acc;
    }
    return 0;
}

static bool valid_dec_float(const char *s, size_t len) {
    size_t i = 0;
    if (i < len && (s[i] == '+' || s[i] == '-')) i++;

    bool has_digits = false;
    while (i < len && s[i] >= '0' && s[i] <= '9') {
        has_digits = true;
        i++;
    }
    if (i < len && s[i] == '.') {
        i++;
        while (i < len && s[i] >= '0' && s[i] <= '9') {
            has_digits = true;
            i++;
        }
    }
    if (!has_digits) return false;

    if (i < len && (s[i] == 'e' || s[i] == 'E')) {
        i++;
        if (i < len && (s[i] == '+' || s[i] == '-')) i++;
        size_t exp_start = i;
        while (i < len && s[i] >= '0' && s[i] <= '9') i++;
        if (i == exp_start) return false;
    }
    return i == len;
}

static pthread_mutex_t c_loc_mu = PTHREAD_MUTEX_INITIALIZER;
static locale_t c_loc = (locale_t)0;

static locale_t get_c_locale(void) {
    pthread_mutex_lock(&c_loc_mu);
    locale_t loc = c_loc;
    int saved = 0;
    if (loc == (locale_t)0) {
        errno = 0;
        loc = newlocale(LC_NUMERIC_MASK, "C", (locale_t)0);
        if (loc != (locale_t)0) {
            c_loc = loc;
        } else {
            saved = errno ? errno : ENOMEM;
        }
    }
    pthread_mutex_unlock(&c_loc_mu);
    if (loc == (locale_t)0) errno = saved;
    return loc;
}

int tam_parse_f64(const char *s, size_t len, unsigned flags, double *out) {
    if (!prepare_input(s, &len, flags, out)) return -1;
    if (!valid_dec_float(s, len)) {
        errno = EINVAL;
        return -1;
    }

    char stack_buf[128];
    char *heap_buf = NULL;
    char *buf = stack_buf;
    int ret = -1;
    int err = 0;

    if (len >= sizeof(stack_buf)) {
        size_t alloc_len = tam_size_add(len, 1);
        if (alloc_len == SIZE_MAX) {
            errno = ENOMEM;
            return -1;
        }
        heap_buf = malloc(alloc_len);
        if (!heap_buf) {
            errno = ENOMEM;
            return -1;
        }
        buf = heap_buf;
    }

    memcpy(buf, s, len);
    buf[len] = '\0';

    locale_t loc = get_c_locale();
    if (loc == (locale_t)0) {
        err = errno ? errno : ENOMEM;
        goto cleanup;
    }

    locale_t prev = uselocale(loc);
    if (prev == (locale_t)0) {
        err = errno ? errno : EINVAL;
        goto cleanup;
    }

    char *end = NULL;
    errno = 0;
    double val = strtod(buf, &end);
    int strtod_err = errno;
    (void)uselocale(prev);

    if (end != buf + len) {
        err = EINVAL;
        goto cleanup;
    }
    /* glibc and musl set ERANGE for a subnormal result too; that is a
     * valid double, so only overflow and underflow to zero fail. */
    if (!isfinite(val) || (strtod_err == ERANGE && val == 0.0)) {
        err = ERANGE;
        goto cleanup;
    }

    *out = val;
    ret = 0;

cleanup:
    free(heap_buf);
    if (ret != 0) errno = err;
    return ret;
}

static bool ascii_ieq(const char *s, size_t len, const char *lit) {
    size_t i = 0;
    for (; i < len && lit[i] != '\0'; i++) {
        unsigned char c = (unsigned char)s[i];
        if (c >= 'A' && c <= 'Z') c = (unsigned char)(c - 'A' + 'a');
        if (c != (unsigned char)lit[i]) return false;
    }
    return i == len && lit[i] == '\0';
}

int tam_parse_bool(const char *s, size_t len, unsigned flags, bool *out) {
    if (!prepare_input(s, &len, flags, out)) return -1;

    if (ascii_ieq(s, len, "1") ||
        ascii_ieq(s, len, "true") ||
        ascii_ieq(s, len, "yes") ||
        ascii_ieq(s, len, "on")) {
        *out = true;
        return 0;
    }
    if (ascii_ieq(s, len, "0") ||
        ascii_ieq(s, len, "false") ||
        ascii_ieq(s, len, "no") ||
        ascii_ieq(s, len, "off")) {
        *out = false;
        return 0;
    }

    errno = EINVAL;
    return -1;
}

int tam_parse_sv_i64(tam_sv_t sv, int base, unsigned flags, int64_t *out) {
    return tam_parse_i64(sv.ptr, sv.len, base, flags, out);
}

int tam_parse_sv_u64(tam_sv_t sv, int base, unsigned flags, uint64_t *out) {
    return tam_parse_u64(sv.ptr, sv.len, base, flags, out);
}

int tam_parse_sv_f64(tam_sv_t sv, unsigned flags, double *out) {
    return tam_parse_f64(sv.ptr, sv.len, flags, out);
}

int tam_parse_sv_bool(tam_sv_t sv, unsigned flags, bool *out) {
    return tam_parse_bool(sv.ptr, sv.len, flags, out);
}
