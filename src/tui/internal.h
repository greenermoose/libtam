/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef TAM_TUI_INTERNAL_H
#define TAM_TUI_INTERNAL_H

#include "tam_tty.h"
#include "tam_tui.h"
#include "tam_uni.h"

/* The most bytes of one cluster a cell keeps, with its NUL. */
#define TUI_TEXT 23
#define TUI_SETS 3
#define TUI_MIN_ROWS 5
#define TUI_MIN_COLS 20
#define TUI_MAX_SIDE 2000

typedef struct {
    char    text[TUI_TEXT]; /* "" in the tail of a wide cluster */
    uint8_t role;
} tui_cell_t;

struct tam_tui {
    struct tam_tty  *tty;
    tam_tui_write_fn write;
    void            *ctx;
    int              rows, cols;
    int              set; /* 0: 256 colors, 1: eight, 2: none */
    bool             ascii;
    bool             full; /* write every cell next frame */
    bool             suspended;
    tui_cell_t      *back, *front;
    tam_tui_style_t  styles[TUI_SETS][TAM_TUI_ROLES];
    bool             cursor_wanted, cursor_shown;
    int              cursor_row, cursor_col;
    int              shown_row, shown_col;
};

/* One cluster made safe to draw: what to write and how many columns it takes.
 * Returns the bytes of s consumed (at least 1 while len > 0). */
size_t tui_cluster(const char *s, size_t len, bool ascii, char out[TUI_TEXT],
                   int *width);
/* Columns the text takes once made safe; tabs counted from column 0. */
int tui_width(const char *s, size_t len, bool ascii);

typedef int (*tui_role_fn)(const void *ctx, size_t offset);

/* Draw text into a row of `area` from column `col`, leaving out its first
 * `skip` columns. The role is `role`, or what role_at says for each byte
 * offset. With `mark`, cut text ends in an ellipsis. Returns columns used. */
int tui_draw(tam_tui_t *t, tam_tui_rect_t area, int row, int col,
             const char *s, size_t len, int skip, int role,
             tui_role_fn role_at, const void *ctx, bool mark);

/* Sizes of `count` panes sharing `total` cells with `gap` between open ones;
 * a closed pane gets 0. Returns the number open. */
int tui_share(int total, int gap, const tam_tui_pane_t *panes, int count,
              int *size);

#endif
