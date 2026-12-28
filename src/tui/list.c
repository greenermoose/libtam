/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Lists: rows by callback, so the list holds no copy of the data. */
#include "internal.h"

#include <string.h>

void tam_tui_list_set(tam_tui_list_t *list, size_t count, size_t index)
{
    if (list == NULL) return;
    if (count == 0) {
        list->current = list->top = 0;
        return;
    }
    list->current = index < count ? index : count - 1;
}

/* from + delta, kept in 0..last. */
static size_t moved(size_t from, long delta, size_t last)
{
    if (from > last) from = last;
    if (delta < 0) {
        size_t back = (size_t)-(delta + 1) + 1;
        return back > from ? 0 : from - back;
    }
    return (size_t)delta > last - from ? last : from + (size_t)delta;
}

void tam_tui_list_move(tam_tui_list_t *list, size_t count, long delta)
{
    if (list == NULL) return;
    tam_tui_list_set(list, count,
                     count ? moved(list->current, delta, count - 1) : 0);
}

void tam_tui_list_page(tam_tui_list_t *list, size_t count, int direction)
{
    if (list == NULL) return;
    long page = list->page > 1 ? list->page - 1 : 1;
    tam_tui_list_move(list, count, direction < 0 ? -page : page);
}

/* The furthest the list scrolls: the last row at the bottom. */
static size_t last_top(size_t count, int page)
{
    size_t rows = page > 0 ? (size_t)page : 1;
    return count > rows ? count - rows : 0;
}

static size_t fixed_rows(const tam_tui_list_t *list, size_t count)
{
    return list->fixed < count ? list->fixed : count;
}

/* `top` counts from the first row that scrolls. */
static size_t top_of(const tam_tui_list_t *list, size_t fixed)
{
    return list->top > fixed ? list->top - fixed : 0;
}

void tam_tui_list_scroll(tam_tui_list_t *list, size_t count, long delta)
{
    if (list == NULL || count == 0) return;
    size_t fixed = fixed_rows(list, count);
    list->top = fixed + moved(top_of(list, fixed), delta,
                              last_top(count - fixed, list->page));
    size_t rows = list->page > 0 ? (size_t)list->page : 1;
    if (list->current >= fixed) {
        if (list->current < list->top) list->current = list->top;
        if (list->current - list->top >= rows)
            list->current = list->top + rows - 1;
    }
    tam_tui_list_set(list, count, list->current);
}

bool tam_tui_list_action(tam_tui_list_t *list, size_t count, const char *id)
{
    if (list == NULL || id == NULL) return false;
    if (strcmp(id, "up") == 0) tam_tui_list_move(list, count, -1);
    else if (strcmp(id, "down") == 0) tam_tui_list_move(list, count, 1);
    else if (strcmp(id, "page-up") == 0) tam_tui_list_page(list, count, -1);
    else if (strcmp(id, "page-down") == 0) tam_tui_list_page(list, count, 1);
    else if (strcmp(id, "first") == 0) tam_tui_list_set(list, count, 0);
    else if (strcmp(id, "last") == 0) tam_tui_list_set(list, count, SIZE_MAX);
    else return false;
    return true;
}

static int compute_columns(const tam_tui_list_model_t *model, int width,
                           int size[TAM_TUI_COLUMNS_MAX])
{
    int ncolumns = model->columns != NULL ? model->ncolumns : 1;
    if (ncolumns < 1) ncolumns = 1;
    if (ncolumns > TAM_TUI_COLUMNS_MAX) ncolumns = TAM_TUI_COLUMNS_MAX;
    tam_tui_pane_t panes[TAM_TUI_COLUMNS_MAX] = {{1, 1, 0}};
    if (model->columns != NULL)
        for (int i = 0; i < ncolumns; i++) panes[i] = model->columns[i].size;
    tui_share(width, 1, panes, ncolumns, size);
    return ncolumns;
}

static bool has_headers(const tam_tui_list_model_t *model)
{
    if (model->columns == NULL || model->ncolumns <= 0) return false;
    int n = model->ncolumns > TAM_TUI_COLUMNS_MAX ? TAM_TUI_COLUMNS_MAX
                                                  : model->ncolumns;
    for (int i = 0; i < n; i++)
        if (model->columns[i].header != NULL) return true;
    return false;
}

static void draw_header(tam_tui_t *t, tam_tui_rect_t area,
                        const tam_tui_list_model_t *model)
{
    tam_tui_rect_t line = {area.row, area.col, 1, area.cols};
    tam_tui_fill(t, line, TAM_TUI_ROLE_DIM);
    int x = 2;
    int size[TAM_TUI_COLUMNS_MAX];
    int ncolumns = compute_columns(model, area.cols - x, size);
    for (int i = 0; i < ncolumns; i++) {
        if (size[i] <= 0) continue;
        tam_tui_rect_t cell = {line.row, line.col + x, 1, size[i]};
        if (cell.col + cell.cols > area.col + area.cols)
            cell.cols = area.col + area.cols - cell.col;
        const tam_tui_column_t *c = &model->columns[i];
        if (c->action != NULL && cell.cols > 0)
            tui_region(t, (tui_region_t){.at = cell,
                                         .kind = TAM_TUI_HIT_ACTION,
                                         .action = c->action});
        if (c->header != NULL && cell.cols > 0) {
            int col = 0;
            if (c->right) {
                int w = tui_width(c->header, TAM_TUI_NUL, t->ascii);
                if (w < cell.cols) col = cell.cols - w;
            }
            int role = c->header_role ? c->header_role : TAM_TUI_ROLE_DIM;
            tam_tui_fill(t, cell, role);
            tui_draw(t, cell, 0, col, c->header, TAM_TUI_NUL, 0, role, NULL,
                     NULL, true);
        }
        x += size[i] + 1;
    }
}

static void draw_row(tam_tui_t *t, tam_tui_rect_t area, int y,
                     const tam_tui_row_t *row, const tam_tui_list_model_t *model,
                     bool current, bool focused)
{
    int role = row->role;
    if (current && focused) role = TAM_TUI_ROLE_CURRENT;
    else if (row->marked) role = TAM_TUI_ROLE_MARKED;
    tam_tui_rect_t line = {area.row + y, area.col, 1, area.cols};
    tam_tui_fill(t, line, role);

    /* ">" for the current row, "*" for a marked one, both when it is both. */
    const char *first = current ? ">" : row->marked ? "*" : " ";
    tam_tui_put(t, line, 0, 0, first, 1, role);
    if (current && row->marked) tam_tui_put(t, line, 0, 1, "*", 1, role);

    int x = 2;
    int depth = row->depth < 0 ? 0 : row->depth > 64 ? 64 : row->depth;
    x += depth * 2;
    if (row->branch != TAM_TUI_NOT_A_TREE) {
        const char *sign = row->branch == TAM_TUI_BRANCH_CLOSED ? "+"
                           : row->branch == TAM_TUI_BRANCH_OPEN ? "-" : " ";
        tam_tui_put(t, line, 0, x, sign, 1, role);
        x += 2;
    }

    int size[TAM_TUI_COLUMNS_MAX];
    int ncolumns = compute_columns(model, area.cols - x, size);

    for (int i = 0; i < ncolumns; i++) {
        if (size[i] <= 0) continue;
        tam_tui_rect_t cell = {line.row, line.col + x, 1, size[i]};
        if (cell.col + cell.cols > area.col + area.cols)
            cell.cols = area.col + area.cols - cell.col;
        int cell_role = role;
        if (!(current && focused) && !row->marked && model->columns != NULL &&
            model->columns[i].cell_role != 0 && cell.cols > 0) {
            cell_role = model->columns[i].cell_role;
            tam_tui_fill(t, cell, cell_role);
        }
        const char *text = row->cells[i];
        if (text != NULL && cell.cols > 0) {
            int col = 0;
            if (model->columns != NULL && model->columns[i].right) {
                int w = tui_width(text, TAM_TUI_NUL, t->ascii);
                if (w < cell.cols) col = cell.cols - w;
            }
            tui_draw(t, cell, 0, col, text, TAM_TUI_NUL, 0, cell_role, NULL,
                     NULL, true);
        }
        x += size[i] + 1;
    }
}

void tam_tui_list_draw(tam_tui_t *t, tam_tui_rect_t area, tam_tui_list_t *list,
                       const tam_tui_list_model_t *model, bool focused)
{
    if (t == NULL || list == NULL || model == NULL || model->count == NULL ||
        model->row == NULL || area.rows <= 0 || area.cols <= 0)
        return;
    if (has_headers(model)) {
        draw_header(t, area, model);
        area.row++;
        area.rows--;
        if (area.rows <= 0) {
            list->page = 0;
            return;
        }
    }
    size_t count = model->count(model->ctx);
    /* At least one row scrolls, however low the window. */
    size_t fixed = fixed_rows(list, count);
    if (fixed >= (size_t)area.rows) fixed = (size_t)area.rows - 1;
    size_t rows = (size_t)area.rows - fixed;
    list->page = (int)rows;
    tam_tui_list_set(list, count, list->current);
    if (list->top < fixed) list->top = fixed;
    if (list->current >= fixed) {
        if (list->current < list->top) list->top = list->current;
        if (list->current - list->top >= rows)
            list->top = list->current - rows + 1;
    }
    if (list->top > fixed + last_top(count - fixed, list->page))
        list->top = fixed + last_top(count - fixed, list->page);

    tui_region(t, (tui_region_t){.at = area, .kind = TAM_TUI_HIT_LIST,
                                 .target = list, .count = count,
                                 .focused = focused});
    for (size_t y = 0; y < (size_t)area.rows; y++) {
        size_t index = y < fixed ? y : list->top + y - fixed;
        if (index >= count) break;
        tui_region(t, (tui_region_t){
                          .at = {area.row + (int)y, area.col, 1, area.cols},
                          .kind = TAM_TUI_HIT_ROW, .target = list,
                          .index = index, .count = count,
                          .focused = focused});
        tam_tui_row_t row;
        memset(&row, 0, sizeof(row));
        model->row(model->ctx, index, &row);
        draw_row(t, area, (int)y, &row, model, index == list->current,
                 focused);
    }
}
