/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Making text safe to put on a terminal. */
#include "internal.h"

#include <string.h>

/* Characters that would act on the terminal or reorder the line. */
static bool hostile(uint32_t cp)
{
    return cp < 0x20 || (cp >= 0x7F && cp <= 0x9F) || cp == 0x061C ||
           cp == 0x200E || cp == 0x200F || (cp >= 0x2028 && cp <= 0x202E) ||
           (cp >= 0x2066 && cp <= 0x2069);
}

size_t tui_cluster(const char *s, size_t len, bool ascii, char out[TUI_TEXT],
                   int *width)
{
    out[0] = '\0';
    *width = 0;
    if (len == 0) return 0;

    unsigned char first = (unsigned char)s[0];
    /* A plain ASCII character not followed by a combining one. */
    if (first >= 0x20 && first < 0x7F &&
        (len == 1 || (unsigned char)s[1] < 0x80)) {
        out[0] = (char)first;
        out[1] = '\0';
        *width = 1;
        return 1;
    }

    size_t n = tam_uni_grapheme_next(s, len);
    if (n == 0) n = 1;
    bool bad = false, wide_text = false;
    for (size_t i = 0; i < n;) {
        uint32_t cp = 0;
        size_t used = tam_utf8_decode(s + i, n - i, &cp);
        if (used == 0) used = 1;
        /* One byte that is not ASCII is invalid UTF-8. */
        if (hostile(cp) || (used == 1 && (unsigned char)s[i] >= 0x80)) bad = true;
        if (cp >= 0x80) wide_text = true;
        i += used;
    }
    int w = bad ? 1 : tam_uni_cluster_width(s, n);

    if (bad || w == 0 || (ascii && wide_text)) {
        memcpy(out, "?", 2);
        *width = 1;
    } else if (n >= TUI_TEXT) {
        /* Too long to keep: a replacement character of the same width. */
        memcpy(out, w == 2 ? "\xef\xbf\xbd " : "\xef\xbf\xbd", w == 2 ? 5 : 4);
        *width = w;
    } else {
        memcpy(out, s, n);
        out[n] = '\0';
        *width = w;
    }
    return n;
}

int tui_width(const char *s, size_t len, bool ascii)
{
    if (s == NULL) return 0;
    if (len == TAM_TUI_NUL) len = strlen(s);
    int x = 0;
    for (size_t i = 0; i < len && x < TUI_MAX_SIDE * 8;) {
        if (s[i] == '\t') {
            x += 8 - x % 8;
            i++;
            continue;
        }
        char cell[TUI_TEXT];
        int w;
        i += tui_cluster(s + i, len - i, ascii, cell, &w);
        x += w;
    }
    return x;
}
