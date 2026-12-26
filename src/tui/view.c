/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Views: lines by callback, with scrolling, a match and colored spans. */
#include "internal.h"

#include <string.h>

static size_t last_top(size_t count, int page)
{
    size_t rows = page > 0 ? (size_t)page : 1;
    return count > rows ? count - rows : 0;
}

void tam_tui_view_set(tam_tui_view_t *view, size_t count, size_t top)
{
    if (view == NULL) return;
    size_t last = last_top(count, view->page);
    view->top = top < last ? top : last;
}

void tam_tui_view_scroll(tam_tui_view_t *view, size_t count, long delta)
{
    if (view == NULL) return;
    size_t top = view->top;
    if (delta < 0) {
        size_t back = (size_t)-(delta + 1) + 1;
        top = back > top ? 0 : top - back;
    } else {
        top = (size_t)delta > SIZE_MAX - top ? SIZE_MAX : top + (size_t)delta;
    }
    tam_tui_view_set(view, count, top);
}

void tam_tui_view_page(tam_tui_view_t *view, size_t count, int direction)
{
    if (view == NULL) return;
    long page = view->page > 1 ? view->page - 1 : 1;
    tam_tui_view_scroll(view, count, direction < 0 ? -page : page);
}

void tam_tui_view_sideways(tam_tui_view_t *view, int delta)
{
    if (view == NULL) return;
    long left = (long)view->left + delta;
    if (left < 0) left = 0;
    if (left > 1000000) left = 1000000;
    view->left = (int)left;
}

void tam_tui_view_match(tam_tui_view_t *view, size_t count, size_t line,
                        size_t start, size_t len)
{
    if (view == NULL) return;
    view->has_match = len > 0 && line < count;
    view->reveal_match = view->has_match;
    if (!view->has_match) return;
    view->match_line = line;
    view->match_start = start;
    view->match_len = len;
    size_t rows = view->page > 0 ? (size_t)view->page : 1;
    if (line < view->top || line - view->top >= rows) {
        size_t above = rows / 3;
        tam_tui_view_set(view, count, line > above ? line - above : 0);
    }
}

bool tam_tui_view_action(tam_tui_view_t *view, size_t count, const char *id)
{
    if (view == NULL || id == NULL) return false;
    if (strcmp(id, "up") == 0) tam_tui_view_scroll(view, count, -1);
    else if (strcmp(id, "down") == 0) tam_tui_view_scroll(view, count, 1);
    else if (strcmp(id, "page-up") == 0) tam_tui_view_page(view, count, -1);
    else if (strcmp(id, "page-down") == 0) tam_tui_view_page(view, count, 1);
    else if (strcmp(id, "first") == 0) tam_tui_view_set(view, count, 0);
    else if (strcmp(id, "last") == 0) tam_tui_view_set(view, count, SIZE_MAX);
    else if (strcmp(id, "left") == 0) tam_tui_view_sideways(view, -8);
    else if (strcmp(id, "right") == 0) tam_tui_view_sideways(view, 8);
    else return false;
    return true;
}

typedef struct {
    const tam_tui_view_t *view;
    const tam_tui_line_t *line;
    bool matched;
} roles_t;

static int role_at(const void *ctx, size_t offset)
{
    const roles_t *r = ctx;
    if (r->matched && offset >= r->view->match_start &&
        offset - r->view->match_start < r->view->match_len)
        return TAM_TUI_ROLE_MATCH;
    for (size_t i = 0; i < r->line->nspans; i++) {
        const tam_tui_span_t *s = &r->line->spans[i];
        if (offset >= s->start && offset - s->start < s->len) return s->role;
    }
    return r->line->role;
}

/* Scroll sideways so that the match shows. */
static void reveal(tam_tui_t *t, tam_tui_view_t *view, int cols,
                   const tam_tui_line_t *line, size_t len)
{
    size_t start = view->match_start < len ? view->match_start : len;
    size_t end = view->match_len < len - start ? start + view->match_len : len;
    int from = tui_width(line->text, start, t->ascii);
    int to = tui_width(line->text, end, t->ascii);
    if (from >= view->left && to <= view->left + cols) return;
    int left = to <= cols ? 0 : from - cols / 3;
    view->left = left > 0 ? left : 0;
}

void tam_tui_view_draw(tam_tui_t *t, tam_tui_rect_t area, tam_tui_view_t *view,
                       const tam_tui_view_model_t *model)
{
    if (t == NULL || view == NULL || model == NULL || model->count == NULL ||
        model->line == NULL || area.rows <= 0 || area.cols <= 0)
        return;
    size_t count = model->count(model->ctx);
    view->page = area.rows;
    tam_tui_view_set(view, count, view->top);

    /* The match may move the view sideways, so look at it first. */
    if (view->reveal_match && view->match_line < count) {
        tam_tui_line_t line;
        memset(&line, 0, sizeof(line));
        model->line(model->ctx, view->match_line, &line);
        if (line.text != NULL) {
            size_t len = line.len == TAM_TUI_NUL ? strlen(line.text) : line.len;
            reveal(t, view, area.cols, &line, len);
        }
        view->reveal_match = false;
    }

    tui_region(t, (tui_region_t){.at = area, .kind = TAM_TUI_HIT_VIEW,
                                 .target = view, .count = count});
    for (size_t y = 0; y < (size_t)area.rows && view->top + y < count; y++) {
        tam_tui_line_t line;
        memset(&line, 0, sizeof(line));
        model->line(model->ctx, view->top + y, &line);
        roles_t roles = {view, &line,
                         view->has_match && view->match_line == view->top + y};
        tui_draw(t, area, (int)y, 0, line.text, line.len, view->left,
                 line.role, role_at, &roles, false);
    }
}
