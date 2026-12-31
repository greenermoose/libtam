#include "tam_sv.h"

#include <string.h>

static bool is_ascii_space(unsigned char c) {
    return c == ' ' || c == '\t' || c == '\n' ||
           c == '\r' || c == '\v' || c == '\f';
}

static unsigned char ascii_lower(unsigned char c) {
    if (c >= 'A' && c <= 'Z') {
        return (unsigned char)(c - 'A' + 'a');
    }
    return c;
}

tam_sv_t tam_sv_from_cstr(const char *s) {
    if (!s) return TAM_SV_EMPTY;
    return (tam_sv_t){ s, strlen(s) };
}

bool tam_sv_eq(tam_sv_t a, tam_sv_t b) {
    if (a.len != b.len) return false;
    if (a.len == 0u) return true;
    if (!a.ptr || !b.ptr) return false;
    return memcmp(a.ptr, b.ptr, a.len) == 0;
}

bool tam_sv_eq_cstr(tam_sv_t a, const char *b) {
    if (!b) return false;
    return tam_sv_eq(a, tam_sv_from_cstr(b));
}

bool tam_sv_ieq_ascii(tam_sv_t a, tam_sv_t b) {
    if (a.len != b.len) return false;
    if (a.len == 0u) return true;
    if (!a.ptr || !b.ptr) return false;
    for (size_t i = 0u; i < a.len; i++) {
        if (ascii_lower((unsigned char)a.ptr[i]) !=
            ascii_lower((unsigned char)b.ptr[i])) {
            return false;
        }
    }
    return true;
}

int tam_sv_cmp(tam_sv_t a, tam_sv_t b) {
    size_t alen = a.ptr ? a.len : 0u;
    size_t blen = b.ptr ? b.len : 0u;
    size_t min_len = alen < blen ? alen : blen;
    if (min_len > 0u) {
        int r = memcmp(a.ptr, b.ptr, min_len);
        if (r != 0) return r;
    }
    if (alen < blen) return -1;
    if (alen > blen) return 1;
    return 0;
}

bool tam_sv_starts_with(tam_sv_t sv, tam_sv_t prefix) {
    if (prefix.len == 0u) return true;
    if (!prefix.ptr || !sv.ptr || sv.len < prefix.len) return false;
    return memcmp(sv.ptr, prefix.ptr, prefix.len) == 0;
}

bool tam_sv_ends_with(tam_sv_t sv, tam_sv_t suffix) {
    if (suffix.len == 0u) return true;
    if (!suffix.ptr || !sv.ptr || sv.len < suffix.len) return false;
    return memcmp(sv.ptr + (sv.len - suffix.len), suffix.ptr, suffix.len) == 0;
}

bool tam_sv_strip_prefix(tam_sv_t *sv, tam_sv_t prefix) {
    if (!sv || !tam_sv_starts_with(*sv, prefix)) return false;
    if (prefix.len > 0u) {
        sv->ptr += prefix.len;
        sv->len -= prefix.len;
    }
    return true;
}

bool tam_sv_strip_suffix(tam_sv_t *sv, tam_sv_t suffix) {
    if (!sv || !tam_sv_ends_with(*sv, suffix)) return false;
    sv->len -= suffix.len;
    return true;
}

tam_sv_t tam_sv_slice(tam_sv_t sv, size_t start, size_t len) {
    if (!sv.ptr || start >= sv.len) return TAM_SV_EMPTY;
    size_t avail = sv.len - start;
    if (len > avail) len = avail;
    return (tam_sv_t){ sv.ptr + start, len };
}

tam_sv_t tam_sv_trim_left(tam_sv_t sv) {
    if (!sv.ptr || sv.len == 0u) return TAM_SV_EMPTY;
    size_t i = 0u;
    while (i < sv.len && is_ascii_space((unsigned char)sv.ptr[i])) {
        i++;
    }
    return (tam_sv_t){ sv.ptr + i, sv.len - i };
}

tam_sv_t tam_sv_trim_right(tam_sv_t sv) {
    if (!sv.ptr || sv.len == 0u) return TAM_SV_EMPTY;
    size_t n = sv.len;
    while (n > 0u && is_ascii_space((unsigned char)sv.ptr[n - 1u])) {
        n--;
    }
    return (tam_sv_t){ sv.ptr, n };
}

tam_sv_t tam_sv_trim(tam_sv_t sv) {
    return tam_sv_trim_right(tam_sv_trim_left(sv));
}

tam_sv_t tam_sv_trim_chars(tam_sv_t sv, tam_sv_t chars) {
    if (!sv.ptr || sv.len == 0u) return TAM_SV_EMPTY;
    if (!chars.ptr || chars.len == 0u) return sv;

    size_t start = 0u;
    while (start < sv.len &&
           memchr(chars.ptr, (unsigned char)sv.ptr[start], chars.len) != NULL) {
        start++;
    }

    size_t end = sv.len;
    while (end > start &&
           memchr(chars.ptr, (unsigned char)sv.ptr[end - 1u], chars.len) != NULL) {
        end--;
    }

    return (tam_sv_t){ sv.ptr + start, end - start };
}

bool tam_sv_find_byte(tam_sv_t sv, char c, size_t *out_pos) {
    if (!sv.ptr || sv.len == 0u) return false;
    const char *p = memchr(sv.ptr, (unsigned char)c, sv.len);
    if (!p) return false;
    if (out_pos) *out_pos = (size_t)(p - sv.ptr);
    return true;
}

bool tam_sv_rfind_byte(tam_sv_t sv, char c, size_t *out_pos) {
    if (!sv.ptr || sv.len == 0u) return false;
    for (size_t i = sv.len; i > 0u; i--) {
        if (sv.ptr[i - 1u] == c) {
            if (out_pos) *out_pos = i - 1u;
            return true;
        }
    }
    return false;
}

bool tam_sv_split_byte(tam_sv_t sv, char delim,
                       tam_sv_t *out_left, tam_sv_t *out_right) {
    size_t pos = 0u;
    if (!tam_sv_find_byte(sv, delim, &pos)) {
        if (out_left) *out_left = sv.ptr ? sv : TAM_SV_EMPTY;
        if (out_right) *out_right = TAM_SV_EMPTY;
        return false;
    }

    tam_sv_t left = { sv.ptr, pos };
    tam_sv_t right = { sv.ptr + pos + 1u, sv.len - pos - 1u };
    if (out_left) *out_left = left;
    if (out_right) *out_right = right;
    return true;
}

bool tam_sv_next_line(tam_sv_t *sv, tam_sv_t *out_line) {
    if (!sv || !sv->ptr || sv->len == 0u) {
        if (out_line) *out_line = TAM_SV_EMPTY;
        return false;
    }

    size_t pos = 0u;
    tam_sv_t line;
    if (tam_sv_find_byte(*sv, '\n', &pos)) {
        line = (tam_sv_t){ sv->ptr, pos };
        sv->ptr += pos + 1u;
        sv->len -= pos + 1u;
    } else {
        line = *sv;
        *sv = TAM_SV_EMPTY;
    }

    if (line.len > 0u && line.ptr[line.len - 1u] == '\r') {
        line.len--;
    }
    if (out_line) *out_line = line;
    return true;
}

bool tam_sv_list_contains(tam_sv_t list, char delim, const char *item) {
    if (!item || !*item) return false;
    while (!tam_sv_is_empty(list)) {
        tam_sv_t part;
        bool more = tam_sv_split_byte(list, delim, &part, &list);
        if (tam_sv_eq_cstr(part, item)) return true;
        if (!more) break;
    }
    return false;
}
