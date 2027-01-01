/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The screen: a grid of cells, and writing only what changed. */
#include "internal.h"
#include "tam_ui.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define S(fg, bg, attrs) {(fg), (bg), (attrs)}
#define PLAIN S(-1, -1, 0)

/* Indexed by set (256, eight, none) and role. */
static const tam_tui_style_t defaults[TUI_SETS][TAM_TUI_ROLE_PROGRAM] = {
    {PLAIN, S(245, -1, 0), S(-1, -1, TAM_TUI_BOLD), S(-1, -1, TAM_TUI_REVERSE),
     S(220, -1, 0), S(75, -1, 0), S(214, -1, TAM_TUI_BOLD),
     S(203, -1, TAM_TUI_BOLD), S(16, 220, 0), S(240, -1, 0), PLAIN},
    {PLAIN, S(-1, -1, TAM_TUI_DIM), S(-1, -1, TAM_TUI_BOLD),
     S(-1, -1, TAM_TUI_REVERSE), S(3, -1, TAM_TUI_BOLD), S(6, -1, 0),
     S(3, -1, TAM_TUI_BOLD), S(1, -1, TAM_TUI_BOLD), S(0, 3, 0),
     S(4, -1, 0), PLAIN},
    {PLAIN, PLAIN, S(-1, -1, TAM_TUI_BOLD), S(-1, -1, TAM_TUI_REVERSE),
     S(-1, -1, TAM_TUI_BOLD), S(-1, -1, TAM_TUI_UNDERLINE),
     S(-1, -1, TAM_TUI_BOLD), S(-1, -1, TAM_TUI_BOLD | TAM_TUI_REVERSE),
     S(-1, -1, TAM_TUI_BOLD | TAM_TUI_UNDERLINE), PLAIN, PLAIN},
};

static bool locale_is_utf8(void)
{
    const char *v = getenv("LC_ALL");
    if (v == NULL || *v == '\0') v = getenv("LC_CTYPE");
    if (v == NULL || *v == '\0') v = getenv("LANG");
    if (v == NULL) return false;
    return strstr(v, "UTF-8") != NULL || strstr(v, "utf-8") != NULL ||
           strstr(v, "UTF8") != NULL || strstr(v, "utf8") != NULL;
}

static int clamp_side(int n)
{
    if (n < 1) return 1;
    return n > TUI_MAX_SIDE ? TUI_MAX_SIDE : n;
}

static void blank(tui_cell_t *c, int role)
{
    c->text[0] = ' ';
    c->text[1] = '\0';
    c->role = (uint8_t)role;
    if (role != TAM_TUI_ROLES) c->style = (tam_tui_style_t)PLAIN;
}

static void clear_cells(tui_cell_t *cells, size_t count)
{
    for (size_t i = 0; i < count; i++) blank(&cells[i], TAM_TUI_ROLE_TEXT);
}

int tam_tui_resize(tam_tui_t *t, int rows, int cols)
{
    if (t == NULL) {
        errno = EINVAL;
        return -1;
    }
    rows = clamp_side(rows);
    cols = clamp_side(cols);
    size_t count = (size_t)rows * (size_t)cols;
    tui_cell_t *back = malloc(count * sizeof(*back));
    tui_cell_t *front = malloc(count * sizeof(*front));
    if (back == NULL || front == NULL) {
        free(back);
        free(front);
        t->full = true;
        errno = ENOMEM;
        return -1;
    }
    clear_cells(back, count);
    clear_cells(front, count);
    free(t->back);
    free(t->front);
    t->back = back;
    t->front = front;
    t->rows = rows;
    t->cols = cols;
    t->full = true;
    return 0;
}

tam_tui_t *tam_tui_open(const tam_tui_options_t *options)
{
    if (options == NULL || options->colors > TAM_TUI_COLORS_NONE ||
        options->chars > TAM_TUI_CHARS_ASCII) {
        errno = EINVAL;
        return NULL;
    }
    tam_tui_t *t = calloc(1, sizeof(*t));
    if (t == NULL) return NULL;
    t->tty = options->tty;
    if (t->tty) (void)tam_tty_guide_watch(t->tty);
    t->write = options->write;
    t->ctx = options->ctx;
    tam_key_init(&t->keys);
    for (int set = 0; set < TUI_SETS; set++) {
        for (int role = 0; role < TAM_TUI_ROLES; role++) {
            tam_tui_style_t plain = PLAIN;
            t->styles[set][role] =
                role < TAM_TUI_ROLE_PROGRAM ? defaults[set][role] : plain;
        }
    }

    tam_tui_colors_t colors = options->colors;
    if (colors == TAM_TUI_COLORS_AUTO) {
        if (t->tty != NULL) {
            colors = t->tty->colors >= 256 ? TAM_TUI_COLORS_256
                     : t->tty->colors > 0  ? TAM_TUI_COLORS_8
                                           : TAM_TUI_COLORS_NONE;
        } else {
            colors = getenv("NO_COLOR") != NULL ? TAM_TUI_COLORS_NONE
                                                : TAM_TUI_COLORS_256;
        }
    }
    t->set = (int)colors - (int)TAM_TUI_COLORS_256;
    t->ascii = options->chars == TAM_TUI_CHARS_ASCII ||
               (options->chars == TAM_TUI_CHARS_AUTO && !locale_is_utf8());

    int rows = options->rows, cols = options->cols;
    if (t->tty != NULL) (void)tam_tty_size(t->tty, &rows, &cols);
    t->truecolor = options->truecolor;
    t->editor_input = options->editor_input;
    t->ctrl_backspace = options->ctrl_backspace;
    if (tam_tui_resize(t, rows, cols) < 0) {
        free(t);
        errno = ENOMEM;
        return NULL;
    }

    if (t->tty != NULL) {
        if (tam_tty_raw(t->tty, true) < 0 ||
            tam_tty_install_restore(t->tty) < 0 ||
            tam_tty_alt_screen(t->tty, true) < 0 ||
            tam_tty_cursor_visible(t->tty, false) < 0 ||
            tam_tty_paste(t->tty, true) < 0 ||
            (!options->no_mouse && tam_tty_mouse(t->tty, true) < 0)) {
            int err = errno;
            tam_tui_close(t);
            errno = err;
            return NULL;
        }
    }
    /* What it starts shows itself as text too. */
    (void)tam_ui_pass_on(TAM_UI_TUI);
    return t;
}

void tam_tui_close(tam_tui_t *t)
{
    if (t == NULL) return;
    if (t->tty != NULL) tam_tty_close(t->tty);
    tui_modal_free(t);
    free(t->drawing.items);
    free(t->shown.items);
    free(t->clipboard.data);
    free(t->back);
    free(t->front);
    free(t);
}

int tam_tui_suspend(tam_tui_t *t)
{
    if (t == NULL) {
        errno = EINVAL;
        return -1;
    }
    t->suspended = true;
    return t->tty != NULL ? tam_tty_suspend(t->tty) : 0;
}

int tam_tui_resume(tam_tui_t *t)
{
    if (t == NULL) {
        errno = EINVAL;
        return -1;
    }
    t->suspended = false;
    t->full = true;
    if (t->tty == NULL) return 0;
    if (tam_tty_resume(t->tty) < 0) return -1;
    int rows = t->rows, cols = t->cols;
    (void)tam_tty_size(t->tty, &rows, &cols);
    if (rows == t->rows && cols == t->cols) return 0;
    return tam_tui_resize(t, rows, cols);
}

void tam_tui_invalidate(tam_tui_t *t)
{
    if (t != NULL) t->full = true;
}

void tam_tui_truecolor(tam_tui_t *t, bool on)
{
    if (t != NULL && t->truecolor != on) {
        t->truecolor = on;
        t->full = true;
    }
}

int tam_tui_style(tam_tui_t *t, tam_tui_colors_t set, int role,
                  tam_tui_style_t style)
{
    if (t == NULL || set < TAM_TUI_COLORS_256 || set > TAM_TUI_COLORS_NONE ||
        role < 0 || role >= TAM_TUI_ROLES) {
        errno = EINVAL;
        return -1;
    }
    tam_tui_style_t *old = &t->styles[(int)set - (int)TAM_TUI_COLORS_256][role];
    if (old->fg != style.fg || old->bg != style.bg || old->attrs != style.attrs) {
        *old = style;
        t->full = true;
    }
    return 0;
}

tam_tui_rect_t tam_tui_screen(const tam_tui_t *t)
{
    tam_tui_rect_t r = {0, 0, t->rows, t->cols};
    return r;
}

tam_tui_rect_t tam_tui_body(const tam_tui_t *t)
{
    tam_tui_rect_t r = {1, 0, t->rows > 2 ? t->rows - 2 : 0, t->cols};
    return r;
}

bool tam_tui_too_small(const tam_tui_t *t)
{
    return t->rows < TUI_MIN_ROWS || t->cols < TUI_MIN_COLS;
}

/* ---- Drawing --------------------------------------------------------- */

/* The part of the area on the screen. */
static tam_tui_rect_t clip(const tam_tui_t *t, tam_tui_rect_t a)
{
    if (a.row < 0) { a.rows += a.row; a.row = 0; }
    if (a.col < 0) { a.cols += a.col; a.col = 0; }
    if (a.rows > t->rows - a.row) a.rows = t->rows - a.row;
    if (a.cols > t->cols - a.col) a.cols = t->cols - a.col;
    if (a.rows < 0) a.rows = 0;
    if (a.cols < 0) a.cols = 0;
    return a;
}

static tui_cell_t *cell_at(tam_tui_t *t, int row, int col)
{
    return &t->back[(size_t)row * (size_t)t->cols + (size_t)col];
}

/* Put one cluster at a screen cell that has room for it, blanking the rest
 * of any wide cluster it covers in part. */
static void set_cell(tam_tui_t *t, int row, int col, const char *text,
                     int width, int role, const tam_tui_style_t *style)
{
    tui_cell_t *c = cell_at(t, row, col);
    if (c->text[0] == '\0' && col > 0) blank(c - 1, c[-1].role);
    if (col + width < t->cols && c[width].text[0] == '\0')
        blank(c + width, c[width].role);
    size_t n = strlen(text);
    memcpy(c->text, text, n + 1);
    c->role = (uint8_t)role;
    if (style != NULL) c->style = *style;
    if (width == 2) {
        c[1].text[0] = '\0';
        c[1].role = (uint8_t)role;
        if (style != NULL) c[1].style = *style;
    }
}

static int safe_role(int role)
{
    return role >= 0 && role < TAM_TUI_ROLES ? role : TAM_TUI_ROLE_TEXT;
}

static int draw(tam_tui_t *t, tam_tui_rect_t area, int row, int col,
             const char *s, size_t len, int skip, int role,
             tui_role_fn role_at, const void *ctx, bool mark,
             const tam_tui_style_t *style)
{
    if (s == NULL || row < 0 || row >= area.rows || col >= area.cols) return 0;
    if (len == TAM_TUI_NUL) len = strlen(s);
    int y = area.row + row;
    if (y < 0 || y >= t->rows) return 0;
    int left = area.col, right = area.col + area.cols;
    if (left < 0) left = 0;
    if (right > t->cols) right = t->cols;
    int origin = area.col + col - skip; /* screen column of the text's start */

    int x = 0, used = 0;
    bool cut = false;
    size_t i = 0;
    while (i < len) {
        char text[TUI_TEXT] = " ";
        int w = 1, count = 1;
        int r = style != NULL ? TAM_TUI_ROLES :
                safe_role(role_at != NULL ? role_at(ctx, i) : role);
        if (s[i] == '\t') {
            count = 8 - x % 8;
            i++;
        } else {
            i += tui_cluster(s + i, len - i, t->ascii, text, &w);
        }
        for (int k = 0; k < count; k++, x += w) {
            int sx = origin + x;
            if (sx >= right || (sx + w > right && sx >= left)) {
                cut = true;
                goto done;
            }
            if (sx + w <= left) continue;
            if (sx < left) { /* a wide cluster cut by the left edge */
                set_cell(t, y, left, " ", 1, r, style);
                used = left + 1 - (area.col + col);
                continue;
            }
            set_cell(t, y, sx, text, w, r, style);
            used = sx + w - (area.col + col);
        }
    }
done:
    if (cut && mark && right - left > 0) {
        int sx = right - 1;
        if (sx >= area.col + col) {
            set_cell(t, y, sx, t->ascii ? "~" : "\xe2\x80\xa6", 1,
                     safe_role(role), style);
            used = right - (area.col + col);
        }
    }
    return used > 0 ? used : 0;
}

int tui_draw(tam_tui_t *t, tam_tui_rect_t area, int row, int col,
             const char *s, size_t len, int skip, int role,
             tui_role_fn role_at, const void *ctx, bool mark)
{
    return draw(t, area, row, col, s, len, skip, role, role_at, ctx, mark, NULL);
}

int tam_tui_put(tam_tui_t *t, tam_tui_rect_t area, int row, int col,
                const char *text, size_t len, int role)
{
    if (t == NULL || col < 0) return 0;
    return tui_draw(t, area, row, col, text, len, 0, role, NULL, NULL, false);
}

void tam_tui_fill(tam_tui_t *t, tam_tui_rect_t area, int role)
{
    if (t == NULL) return;
    tam_tui_rect_t a = clip(t, area);
    for (int y = a.row; y < a.row + a.rows; y++)
        for (int x = a.col; x < a.col + a.cols; x++)
            set_cell(t, y, x, " ", 1, safe_role(role), NULL);
}

int tam_tui_put_styled(tam_tui_t *t, tam_tui_rect_t area, int row, int col,
                       const char *text, size_t len, tam_tui_style_t style)
{
    if (t == NULL || col < 0) return 0;
    return draw(t, area, row, col, text, len, 0, 0, NULL, NULL, false, &style);
}

void tam_tui_fill_styled(tam_tui_t *t, tam_tui_rect_t area, tam_tui_style_t style)
{
    if (t == NULL) return;
    tam_tui_rect_t a = clip(t, area);
    for (int y = a.row; y < a.row + a.rows; y++)
        for (int x = a.col; x < a.col + a.cols; x++)
            set_cell(t, y, x, " ", 1, TAM_TUI_ROLES, &style);
}

void tam_tui_cursor(tam_tui_t *t, tam_tui_rect_t area, int row, int col)
{
    if (t == NULL || row < 0 || col < 0 || row >= area.rows || col >= area.cols)
        return;
    int y = area.row + row, x = area.col + col;
    if (y < 0 || y >= t->rows || x < 0 || x >= t->cols) return;
    t->cursor_wanted = true;
    t->cursor_row = y;
    t->cursor_col = x;
}

bool tam_tui_cell(const tam_tui_t *t, int row, int col, tam_tui_cell_t *out)
{
    if (t == NULL || out == NULL || row < 0 || col < 0 || row >= t->rows ||
        col >= t->cols)
        return false;
    const tui_cell_t *c = &t->front[(size_t)row * (size_t)t->cols + (size_t)col];
    out->text = c->text;
    out->role = c->role;
    return true;
}

/* ---- Writing --------------------------------------------------------- */

void tam_tui_frame_begin(tam_tui_t *t)
{
    if (t == NULL) return;
    clear_cells(t->back, (size_t)t->rows * (size_t)t->cols);
    t->cursor_wanted = false;
    t->drawing.len = 0;
}

void tui_region(tam_tui_t *t, tui_region_t region)
{
    tui_hits_t *h = &t->drawing;
    if (h->len == h->cap) {
        size_t cap = h->cap != 0 ? h->cap * 2 : 64;
        tui_region_t *items = realloc(h->items, cap * sizeof(*items));
        if (items == NULL) return; /* that part cannot be clicked */
        h->items = items;
        h->cap = cap;
    }
    region.front = t->drawing_front;
    h->items[h->len++] = region;
}

bool tam_tui_hit(const tam_tui_t *t, int row, int col, tam_tui_hit_t *out)
{
    if (t == NULL || out == NULL) return false;
    memset(out, 0, sizeof(*out));
    for (size_t i = t->shown.len; i-- > 0;) {
        const tui_region_t *r = &t->shown.items[i];
        if (row < r->at.row || row - r->at.row >= r->at.rows ||
            col < r->at.col || col - r->at.col >= r->at.cols)
            continue;
        /* A box that has closed is still on screen until the next frame. */
        if ((t->modal != NULL) != r->front) return false;
        out->kind = r->kind;
        out->target = r->target;
        out->index = r->index;
        out->action = r->action;
        return true;
    }
    return false;
}

typedef struct {
    tam_tui_t *t;
    char       buf[2048];
    size_t     len;
    bool       began, failed;
    int        error;
} out_t;

static void out_flush(out_t *o)
{
    if (o->len == 0 || o->failed) {
        o->len = 0;
        return;
    }
    tam_tui_t *t = o->t;
    int rc = 0;
    if (t->tty != NULL) rc = tam_tty_write(t->tty, o->buf, o->len);
    else if (t->write != NULL) rc = t->write(t->ctx, o->buf, o->len);
    if (rc < 0) {
        o->failed = true;
        o->error = errno != 0 ? errno : EIO;
    }
    o->len = 0;
}

static void out(out_t *o, const char *s)
{
    size_t n = strlen(s);
    if (o->len + n > sizeof(o->buf)) out_flush(o);
    memcpy(o->buf + o->len, s, n);
    o->len += n;
}

static void out_begin(out_t *o)
{
    if (o->began) return;
    o->began = true;
    if (o->t->tty != NULL && o->t->tty->sync_output) out(o, "\x1b[?2026h");
}

static void out_move(out_t *o, int row, int col)
{
    char seq[32];
    snprintf(seq, sizeof(seq), "\x1b[%d;%dH", row + 1, col + 1);
    out(o, seq);
}

static void color_param(char *seq, size_t cap, int color, int base,
                         int set, bool truecolor)
{
    size_t n = strlen(seq);
    if (color >= 0x1000000 && color <= 0x1ffffff) {
        int r = (color >> 16) & 255, g = (color >> 8) & 255, b = color & 255;
        if (set == 0 && truecolor) {
            snprintf(seq + n, cap - n, ";%d;2;%d;%d;%d", base + 8, r, g, b);
            return;
        }
        color = set == 1 ? ((r >= 128) | ((g >= 128) << 1) | ((b >= 128) << 2))
                         : 16 + 36 * ((r * 5 + 127) / 255) +
                            6 * ((g * 5 + 127) / 255) + ((b * 5 + 127) / 255);
    }
    if (color < 0 || color > 255) return;
    if (set == 1 && color >= 8) color %= 8;
    if (color < 8) snprintf(seq + n, cap - n, ";%d", base + color);
    else snprintf(seq + n, cap - n, ";%d;5;%d", base + 8, color);
}

static bool same_style(tam_tui_style_t a, tam_tui_style_t b)
{
    return a.fg == b.fg && a.bg == b.bg && a.attrs == b.attrs;
}

static void out_style(out_t *o, const tam_tui_style_t *s)
{
    char seq[72] = "\x1b[0";
    if (s->attrs & TAM_TUI_BOLD) strcat(seq, ";1");
    if (s->attrs & TAM_TUI_DIM) strcat(seq, ";2");
    if (s->attrs & TAM_TUI_UNDERLINE) strcat(seq, ";4");
    if (s->attrs & TAM_TUI_REVERSE) strcat(seq, ";7");
    if (s->attrs & TAM_TUI_ITALIC) strcat(seq, ";3");
    if (o->t->set != 2) { /* never a color in the set without colors */
        color_param(seq, sizeof(seq), s->fg, 30, o->t->set, o->t->truecolor);
        color_param(seq, sizeof(seq), s->bg, 40, o->t->set, o->t->truecolor);
    }
    strcat(seq, "m");
    out(o, seq);
}

static void too_small(tam_tui_t *t)
{
    static const char *const words[] = {"Window", "too", "small"};
    clear_cells(t->back, (size_t)t->rows * (size_t)t->cols);
    t->cursor_wanted = false;
    tam_tui_rect_t all = tam_tui_screen(t);
    int row = 0, col = 0;
    for (size_t i = 0; i < 3; i++) {
        int w = (int)strlen(words[i]);
        if (col > 0 && col + 1 + w > t->cols) {
            row++;
            col = 0;
        }
        if (col > 0) col++;
        col += tam_tui_put(t, all, row, col, words[i], TAM_TUI_NUL,
                           TAM_TUI_ROLE_WARNING);
    }
}

int tam_tui_frame_end(tam_tui_t *t)
{
    if (t == NULL) {
        errno = EINVAL;
        return -1;
    }
    if (t->suspended) return 0;
    if (tam_tui_too_small(t)) {
        too_small(t);
        t->drawing.len = 0;
    } else {
        tui_modal_draw(t);
    }
    tui_hits_t hits = t->shown;
    t->shown = t->drawing;
    t->drawing = hits;
    t->drawing.len = 0;

    out_t o;
    o.t = t;
    o.len = 0;
    o.began = o.failed = false;
    o.error = 0;

    int at_row = -1, at_col = -1, role = -1;
    tam_tui_style_t style = PLAIN;
    bool full = t->full;
    for (int y = 0; y < t->rows; y++) {
        for (int x = 0; x < t->cols; x++) {
            size_t i = (size_t)y * (size_t)t->cols + (size_t)x;
            tui_cell_t *b = &t->back[i];
            if (!full && b->role == t->front[i].role &&
                (b->role != TAM_TUI_ROLES || same_style(b->style, t->front[i].style)) &&
                strcmp(b->text, t->front[i].text) == 0)
                continue;
            t->front[i] = *b;
            if (b->text[0] == '\0') continue; /* drawn by the cell before */
            out_begin(&o);
            if (y != at_row || x != at_col) out_move(&o, y, x);
            if (b->role != role || (role == TAM_TUI_ROLES && !same_style(style, b->style))) {
                role = b->role;
                style = role == TAM_TUI_ROLES ? b->style : t->styles[t->set][role];
                out_style(&o, &style);
            }
            out(&o, b->text);
            /* Terminals disagree about some widths, so after anything but
             * ASCII the next cell is placed explicitly. */
            at_row = y;
            at_col = (unsigned char)b->text[0] < 0x80 && b->text[1] == '\0'
                         ? x + 1 : -1;
        }
    }
    bool drew = o.began;
    if (role >= 0) out(&o, "\x1b[0m");

    if (t->cursor_wanted) {
        if (full || drew || !t->cursor_shown || t->shown_row != t->cursor_row ||
            t->shown_col != t->cursor_col) {
            out_begin(&o);
            out_move(&o, t->cursor_row, t->cursor_col);
        }
    }
    bool toggle = full || t->cursor_wanted != t->cursor_shown;
    if (toggle && t->tty == NULL) {
        out_begin(&o);
        out(&o, t->cursor_wanted ? "\x1b[?25h" : "\x1b[?25l");
    }
    if (o.began && t->tty != NULL && t->tty->sync_output) out(&o, "\x1b[?2026l");
    out_flush(&o);

    if (o.failed) {
        t->full = true;
        errno = o.error;
        return -1;
    }
    /* Through tam_tty, so that restoring after a crash knows the state. */
    if (toggle && t->tty != NULL &&
        tam_tty_cursor_visible(t->tty, t->cursor_wanted) < 0) {
        t->full = true;
        return -1;
    }
    t->cursor_shown = t->cursor_wanted;
    t->shown_row = t->cursor_row;
    t->shown_col = t->cursor_col;
    t->full = false;
    return 0;
}
