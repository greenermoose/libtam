/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Splits, the title row and tabs. */
#include "internal.h"

#include <string.h>

int tui_share(int total, int gap, const tam_tui_pane_t *panes, int count,
              int *size)
{
    bool open[TAM_TUI_PANES_MAX];
    int min[TAM_TUI_PANES_MAX];
    int n = count;
    for (int i = 0; i < count; i++) {
        open[i] = true;
        min[i] = panes[i].min > 1 ? panes[i].min : 1;
        if (min[i] > TUI_MAX_SIDE) min[i] = TUI_MAX_SIDE;
        size[i] = 0;
    }
    if (total < 0) total = 0;
    for (;;) {
        long need = (long)gap * (n - 1);
        for (int i = 0; i < count; i++)
            if (open[i]) need += min[i];
        if (need <= total || n == 1) break;
        int worst = -1;
        for (int i = 0; i < count; i++)
            if (open[i] && (worst < 0 || panes[i].keep <= panes[worst].keep))
                worst = i;
        open[worst] = false;
        n--;
    }

    int extra = total - gap * (n - 1), best = -1;
    long weights = 0;
    for (int i = 0; i < count; i++) {
        if (!open[i]) continue;
        extra -= min[i];
        if (panes[i].weight > 0) weights += panes[i].weight;
        if (best < 0 || panes[i].keep > panes[best].keep) best = i;
    }
    if (extra < 0) { /* one pane left, narrower than its min */
        size[best] = total;
        return 1;
    }
    int left = extra;
    for (int i = 0; i < count; i++) {
        if (!open[i]) continue;
        int share = 0;
        if (weights > 0 && panes[i].weight > 0)
            share = (int)((long)extra * panes[i].weight / weights);
        size[i] = min[i] + share;
        left -= share;
    }
    size[best] += left;
    return n;
}

int tam_tui_split_layout(tam_tui_rect_t area, tam_tui_direction_t dir,
                         const tam_tui_pane_t *panes, int count,
                         tam_tui_rect_t *out)
{
    if (panes == NULL || out == NULL || count < 1 || count > TAM_TUI_PANES_MAX)
        return -1;
    int size[TAM_TUI_PANES_MAX];
    bool stacked = dir == TAM_TUI_STACKED;
    int total = stacked ? area.rows : area.cols;
    int n = tui_share(total, 1, panes, count, size);

    int at = 0;
    bool first = true;
    for (int i = 0; i < count; i++) {
        tam_tui_rect_t r = {area.row, area.col, 0, 0};
        if (size[i] > 0) {
            if (!first) at++;
            first = false;
            if (stacked) {
                r.row += at;
                r.rows = size[i];
                r.cols = area.cols;
            } else {
                r.col += at;
                r.rows = area.rows;
                r.cols = size[i];
            }
            at += size[i];
        }
        out[i] = r;
    }
    return n;
}

int tam_tui_split(tam_tui_t *t, tam_tui_rect_t area, tam_tui_direction_t dir,
                  const tam_tui_pane_t *panes, int count, tam_tui_rect_t *out)
{
    if (t == NULL) return -1;
    int n = tam_tui_split_layout(area, dir, panes, count, out);
    if (n < 2) return n;
    bool stacked = dir == TAM_TUI_STACKED;
    const char *line = stacked ? (t->ascii ? "-" : "\xe2\x94\x80")
                               : (t->ascii ? "|" : "\xe2\x94\x82");
    bool first = true;
    for (int i = 0; i < count; i++) {
        if (out[i].rows <= 0 || out[i].cols <= 0) continue;
        if (!first) {
            int at = stacked ? out[i].row - area.row - 1
                             : out[i].col - area.col - 1;
            int length = stacked ? area.cols : area.rows;
            for (int k = 0; k < length; k++)
                tam_tui_put(t, area, stacked ? at : k, stacked ? k : at,
                            line, TAM_TUI_NUL, TAM_TUI_ROLE_BORDER);
        }
        first = false;
    }
    return n;
}

tam_tui_rect_t tam_tui_title(tam_tui_t *t, const char *program,
                             const char *location)
{
    tam_tui_rect_t rest = {0, 0, 0, 0};
    if (t == NULL) return rest;
    tam_tui_rect_t row = {0, 0, 1, t->cols};
    int x = 1;
    x += tam_tui_put(t, row, 0, x, program, TAM_TUI_NUL, TAM_TUI_ROLE_TITLE);
    x += 3;
    rest.col = x < t->cols ? x : t->cols;
    rest.rows = 1;
    rest.cols = t->cols - rest.col;
    if (location == NULL || rest.cols <= 1) return rest;

    size_t len = strlen(location), from = 0;
    int width = tui_width(location, len, t->ascii);
    int col = 0;
    if (width > rest.cols) { /* keep the end, the part that tells places apart */
        int dots = 1, drop = width - (rest.cols - dots);
        int gone = 0;
        while (from < len && gone < drop) {
            char cell[TUI_TEXT];
            int w;
            from += tui_cluster(location + from, len - from, t->ascii, cell, &w);
            gone += w;
        }
        col = tam_tui_put(t, rest, 0, 0, t->ascii ? "~" : "\xe2\x80\xa6",
                          TAM_TUI_NUL, TAM_TUI_ROLE_DIM);
    }
    tam_tui_put(t, rest, 0, col, location + from, len - from, TAM_TUI_ROLE_TEXT);
    return rest;
}

/* Columns a tab takes: its name with a blank on each side. */
static int tab_width(const tam_tui_t *t, const char *name)
{
    return tui_width(name, TAM_TUI_NUL, t->ascii) + 2;
}

void tam_tui_tabs(tam_tui_t *t, tam_tui_rect_t area, const char *const *names,
                  size_t count, size_t active)
{
    if (t == NULL || names == NULL || count == 0 || area.cols <= 0 ||
        area.rows <= 0)
        return;
    if (active >= count) active = count - 1;
    area.rows = 1;

    /* The first tab shown: go left from the active one while they fit,
     * leaving a column for each "more" mark. */
    size_t first = active;
    int used = tab_width(t, names[active]);
    while (first > 0) {
        int w = tab_width(t, names[first - 1]);
        int marks = (first - 1 > 0) + (active + 1 < count);
        if (used + w + marks > area.cols) break;
        used += w;
        first--;
    }

    int x = 0;
    if (first > 0) {
        x += tam_tui_put(t, area, 0, 0, "<", 1, TAM_TUI_ROLE_DIM);
        if (x > 0)
            tui_region(t, (tui_region_t){.at = {area.row, area.col, 1, x},
                       .kind = TAM_TUI_HIT_TAB, .index = first - 1});
    }
    size_t i = first;
    for (; i < count; i++) {
        int w = tab_width(t, names[i]);
        int room = area.cols - x - (i + 1 < count ? 1 : 0);
        if (w > room && i != active) break;
        tam_tui_rect_t tab = {area.row, area.col + x, 1, w < room ? w : room};
        int role = i == active ? TAM_TUI_ROLE_CURRENT : TAM_TUI_ROLE_TEXT;
        tam_tui_fill(t, tab, role);
        tui_region(t, (tui_region_t){.at = tab, .kind = TAM_TUI_HIT_TAB,
                                     .index = i});
        tui_draw(t, tab, 0, 1, names[i], TAM_TUI_NUL, 0, role, NULL, NULL, true);
        x += tab.cols;
    }
    if (i < count) {
        int col = area.cols - 1;
        tam_tui_put(t, area, 0, col, ">", 1, TAM_TUI_ROLE_DIM);
        tui_region(t, (tui_region_t){.at = {area.row, area.col + col, 1, 1},
                   .kind = TAM_TUI_HIT_TAB, .index = i});
    }
}
