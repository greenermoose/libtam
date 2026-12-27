/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The bottom row: state on the left, hints and version on the right,
 * or the hints first, then the state, then the name and version. */
#include "internal.h"

#include <stdio.h>
#include <string.h>

/* The least of `left` worth showing beside a hint. */
#define LEFT_MIN 8

typedef struct {
    int    left_col;
    int    left_cols;     /* room for `left` */
    size_t hints_len;     /* bytes of hints kept */
    int    hints_col;     /* or -1 */
    char   version[64];   /* with the name, if any */
    int    version_col;   /* or -1 */
} plan_t;

/* The hints without their last item, or nothing. */
static size_t drop_hint(const char *hints, size_t len)
{
    for (size_t i = len; i >= 2; i--) {
        if (hints[i - 1] == ' ' && hints[i - 2] == ' ') {
            size_t end = i - 2;
            while (end > 0 && hints[end - 1] == ' ') end--;
            return end;
        }
    }
    return 0;
}

/* One blank at each edge and two between parts. */
static plan_t plan(const tam_tui_status_t *s, int width, bool ascii)
{
    plan_t p;
    memset(&p, 0, sizeof(p));
    int inner = width > 2 ? width - 2 : 0;
    int left = tui_width(s->left, TAM_TUI_NUL, ascii);
    size_t hints = s->hints != NULL ? strlen(s->hints) : 0;
    if (s->version != NULL && *s->version != '\0')
        snprintf(p.version, sizeof(p.version), "%s%sv%s",
                 s->name != NULL ? s->name : "", s->name != NULL ? " " : "",
                 s->version);
    int version = tui_width(p.version, TAM_TUI_NUL, ascii);
    int gap = left > 0 ? 2 : 0;

    int hint_w = tui_width(s->hints, hints, ascii);
    for (;;) {
        int right = hint_w + version + (hint_w && version ? 2 : 0);
        if (!right || left + gap + right <= inner) break;
        size_t fewer = drop_hint(s->hints != NULL ? s->hints : "", hints);
        if (fewer > 0) {
            hints = fewer;
            hint_w = tui_width(s->hints, hints, ascii);
        } else if (version > 0) {
            version = 0;
        } else {
            int room = inner - hint_w - gap;
            if (room < LEFT_MIN && left > 0) hint_w = 0, hints = 0;
            break;
        }
    }

    int right = hint_w + version + (hint_w && version ? 2 : 0);
    p.left_cols = inner - (right ? right + gap : 0);
    if (p.left_cols < 0 || hint_w > inner) {
        hint_w = 0;
        hints = 0;
        p.left_cols = inner;
    }
    p.hints_len = hints;
    p.version_col = version > 0 ? 1 + inner - version : -1;
    p.hints_col = hint_w > 0
                      ? 1 + inner - hint_w - (version > 0 ? version + 2 : 0)
                      : -1;
    p.left_col = 1;
    if (s->hints_left && hint_w > 0) {
        p.hints_col = 1;
        p.left_col = 1 + hint_w + 2;
    }
    return p;
}

/* Each hint of the view in use takes a click. */
static void hint_regions(tam_tui_t *t, const char *hints, size_t len, int col)
{
    const tam_tui_action_t *list[64];
    size_t n = tui_actions_list(t->actions, t->view, list, 64);
    for (size_t from = 0; from < len;) {
        size_t end = from;
        while (end < len && !(hints[end] == ' ' && end + 1 < len &&
                              hints[end + 1] == ' '))
            end++;
        int width = tui_width(hints + from, end - from, t->ascii);
        for (size_t i = 0; i < n; i++) {
            char key[TUI_PENDING], text[192];
            if (!(list[i]->flags & TAM_TUI_HINT) ||
                !tam_tui_actions_key(t->actions, t->view, list[i]->id, key,
                                     sizeof(key)))
                continue;
            int m = snprintf(text, sizeof(text), "%s %s", key,
                             list[i]->title);
            if (m > 0 && (size_t)m == end - from &&
                memcmp(text, hints + from, end - from) == 0) {
                tui_region(t, (tui_region_t){
                                  .at = {t->rows - 1, col, 1, width},
                                  .kind = TAM_TUI_HIT_ACTION,
                                  .action = list[i]->id});
                break;
            }
        }
        col += width;
        while (end < len && hints[end] == ' ') {
            end++;
            col++;
        }
        from = end;
    }
}

void tam_tui_status(tam_tui_t *t, const tam_tui_status_t *status)
{
    if (t == NULL || status == NULL) return;
    tam_tui_rect_t row = {t->rows - 1, 0, 1, t->cols};
    tam_tui_fill(t, row, TAM_TUI_ROLE_STATUS);
    plan_t p = plan(status, t->cols, t->ascii);
    int role = status->left_role > 0 ? status->left_role : TAM_TUI_ROLE_STATUS;
    tam_tui_rect_t left = {row.row, p.left_col, 1, p.left_cols};
    tui_draw(t, left, 0, 0, status->left, TAM_TUI_NUL, 0, role, NULL, NULL,
             true);
    if (p.hints_col >= 0) {
        tam_tui_put(t, row, 0, p.hints_col, status->hints, p.hints_len,
                    TAM_TUI_ROLE_STATUS);
        hint_regions(t, status->hints, p.hints_len, p.hints_col);
    }
    if (p.version_col >= 0)
        tam_tui_put(t, row, 0, p.version_col, p.version, TAM_TUI_NUL,
                    TAM_TUI_ROLE_DIM);
}

typedef struct {
    char  *out;
    size_t cap, len;
    int    col;
    bool   ascii, full;
} line_t;

static void add(line_t *l, const char *text, int width)
{
    size_t n = strlen(text);
    if (l->full || n >= l->cap - l->len) {
        l->full = true;
        return;
    }
    memcpy(l->out + l->len, text, n);
    l->len += n;
    l->col += width;
}

static void pad(line_t *l, int col)
{
    while (!l->full && l->col < col) add(l, " ", 1);
}

/* Add text from column `col`, in at most `room` columns. */
static void add_text(line_t *l, int col, int room, const char *s, size_t len)
{
    if (s == NULL || room <= 0) return;
    pad(l, col);
    bool cut = tui_width(s, len, l->ascii) > room;
    int limit = col + (cut ? room - 1 : room);
    int from = l->col;
    for (size_t i = 0; i < len && !l->full;) {
        char cell[TUI_TEXT] = " ";
        int w = 1;
        if (s[i] == '\t') { /* to the next multiple of 8, as drawn */
            int stop = l->col + 8 - (l->col - from) % 8;
            while (!l->full && l->col < stop && l->col < limit) add(l, " ", 1);
            i++;
            continue;
        }
        i += tui_cluster(s + i, len - i, l->ascii, cell, &w);
        if (l->col + w > limit) break;
        add(l, cell, w);
    }
    if (cut) add(l, l->ascii ? "~" : "\xe2\x80\xa6", 1);
}

size_t tam_tui_status_format(char *out, size_t cap, int width,
                             const tam_tui_status_t *status,
                             tam_tui_chars_t chars)
{
    if (out == NULL || cap == 0) return 0;
    out[0] = '\0';
    if (status == NULL || width < 1 || width > TUI_MAX_SIDE) return 0;
    line_t l = {out, cap, 0, 0, chars == TAM_TUI_CHARS_ASCII, false};
    plan_t p = plan(status, width, l.ascii);
    /* Text is added from the left, so the order follows the layout. */
    bool first = status->hints_left && p.hints_col >= 0;
    if (first)
        add_text(&l, p.hints_col, tui_width(status->hints, p.hints_len, l.ascii),
                 status->hints, p.hints_len);
    if (status->left != NULL)
        add_text(&l, p.left_col, p.left_cols, status->left,
                 strlen(status->left));
    if (!first && p.hints_col >= 0)
        add_text(&l, p.hints_col, tui_width(status->hints, p.hints_len, l.ascii),
                 status->hints, p.hints_len);
    if (p.version_col >= 0)
        add_text(&l, p.version_col, width - p.version_col, p.version,
                 strlen(p.version));
    pad(&l, width);
    if (l.full) {
        out[0] = '\0';
        return 0;
    }
    out[l.len] = '\0';
    return l.len;
}
