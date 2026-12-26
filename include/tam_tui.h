/* SPDX-License-Identifier: GPL-3.0-or-later */
/* libtam-tui.a: one terminal interface for the Tamlinux programs (screen,
 * color roles, splits, tabs, lists, views and the status line). Experimental,
 * outside the 1.0 freeze. Needs libc and libtam.a. See plans/P12.
 *
 * A program draws a whole frame each time, naming a color role for each thing
 * it draws; only the cells that changed are written. It keeps its own event
 * loop: the library reads no input and starts no timers. All text is made safe
 * as it is drawn, so bytes from a file name or a message never reach the
 * terminal as control codes. */
#ifndef TAM_TUI_H
#define TAM_TUI_H

#include "tam.h"

#ifdef __cplusplus
extern "C" {
#endif

struct tam_tty; /* tam_tty_t, in tam_tty.h */

typedef struct tam_tui tam_tui_t;

/* A length that means "up to the terminating NUL". */
#define TAM_TUI_NUL ((size_t)-1)

/* ---- Screen --------------------------------------------------------- */

typedef enum {
    TAM_TUI_ROLE_TEXT = 0,
    TAM_TUI_ROLE_DIM,
    TAM_TUI_ROLE_TITLE,
    TAM_TUI_ROLE_CURRENT,
    TAM_TUI_ROLE_MARKED,
    TAM_TUI_ROLE_ACCENT,
    TAM_TUI_ROLE_WARNING,
    TAM_TUI_ROLE_ERROR,
    TAM_TUI_ROLE_MATCH,
    TAM_TUI_ROLE_BORDER,
    TAM_TUI_ROLE_STATUS,
    TAM_TUI_ROLE_PROGRAM, /* first of the program's own, such as syntax */
    TAM_TUI_ROLES = 32
} tam_tui_role_t;

typedef enum {
    TAM_TUI_COLORS_AUTO = 0, /* from the terminal and NO_COLOR */
    TAM_TUI_COLORS_256,
    TAM_TUI_COLORS_8,        /* the Linux console */
    TAM_TUI_COLORS_NONE      /* reverse, bold and underline only */
} tam_tui_colors_t;

typedef enum {
    TAM_TUI_CHARS_AUTO = 0, /* Unicode when the locale names UTF-8 */
    TAM_TUI_CHARS_UNICODE,
    TAM_TUI_CHARS_ASCII     /* | - + lines, other characters as ? */
} tam_tui_chars_t;

enum tam_tui_attr {
    TAM_TUI_BOLD = 1u << 0,
    TAM_TUI_DIM = 1u << 1,
    TAM_TUI_UNDERLINE = 1u << 2,
    TAM_TUI_REVERSE = 1u << 3
};

typedef struct {
    int16_t  fg, bg; /* a palette number, or -1 for the terminal's own */
    unsigned attrs;  /* TAM_TUI_BOLD and so on */
} tam_tui_style_t;

/* Takes the whole buffer. Returns 0, or -1 when it cannot. */
typedef int (*tam_tui_write_fn)(void *ctx, const char *buf, size_t len);

typedef struct {
    /* With a terminal (from tam_tty_open), open turns on raw input, the
     * alternate screen and bracketed paste, hides the cursor and arranges
     * for a crash to restore them; close calls tam_tty_close. Without one, frames
     * are drawn in memory and passed to `write`, if there is one. */
    struct tam_tty  *tty;
    int              rows, cols; /* used when tty is NULL */
    tam_tui_colors_t colors;
    tam_tui_chars_t  chars;
    tam_tui_write_fn write;      /* used when tty is NULL */
    void            *ctx;
} tam_tui_options_t;

/* NULL with errno set on failure; the terminal is then left as it was. */
tam_tui_t *tam_tui_open(const tam_tui_options_t *options);
void tam_tui_close(tam_tui_t *t);

/* Around running another program or stopping (see tam_tty_suspend). The
 * frame after resume is written in full. */
int tam_tui_suspend(tam_tui_t *t);
int tam_tui_resume(tam_tui_t *t);

/* Take a new window size. On failure (-1, errno) the old size stays and the
 * screen is still usable. */
int tam_tui_resize(tam_tui_t *t, int rows, int cols);

/* Change what a role looks like in one color set, as a theme does. -1 for a
 * role or set that does not exist (TAM_TUI_COLORS_AUTO included). */
int tam_tui_style(tam_tui_t *t, tam_tui_colors_t set, int role,
                  tam_tui_style_t style);

typedef struct {
    int row, col, rows, cols;
} tam_tui_rect_t;

tam_tui_rect_t tam_tui_screen(const tam_tui_t *t);
/* The screen less the title row and the bottom row. */
tam_tui_rect_t tam_tui_body(const tam_tui_t *t);
/* Below 20 by 5. Draw as usual; frame_end shows that the window is too
 * small instead. */
bool tam_tui_too_small(const tam_tui_t *t);

/* Start a blank frame, draw into it, then write what changed. frame_end
 * writes nothing when nothing changed. -1 with errno if the write fails; the
 * next frame is then written in full. */
void tam_tui_frame_begin(tam_tui_t *t);
int tam_tui_frame_end(tam_tui_t *t);

/* Draw text on row `row` of `area`, starting at its column `col`, cut to the
 * area. A tab goes to the next multiple of 8. Returns the columns used. */
int tam_tui_put(tam_tui_t *t, tam_tui_rect_t area, int row, int col,
                const char *text, size_t len, int role);
/* Fill the area with blanks in a role. */
void tam_tui_fill(tam_tui_t *t, tam_tui_rect_t area, int role);
/* Show the cursor in this frame, at a cell of the area. */
void tam_tui_cursor(tam_tui_t *t, tam_tui_rect_t area, int row, int col);

typedef struct {
    const char *text; /* one grapheme cluster; "" in a wide one's tail */
    int         role;
} tam_tui_cell_t;

/* A cell of the last finished frame, for tests and hit checks. false outside
 * the screen. The text is valid until the next frame_end or resize. */
bool tam_tui_cell(const tam_tui_t *t, int row, int col, tam_tui_cell_t *out);

/* ---- Splits, title and tabs ----------------------------------------- */

typedef struct {
    int min;    /* columns (or rows) below which the pane closes */
    int weight; /* share of what is left over */
    int keep;   /* panes with less of this close first */
} tam_tui_pane_t;

typedef enum {
    TAM_TUI_SIDE_BY_SIDE = 0,
    TAM_TUI_STACKED
} tam_tui_direction_t;

#define TAM_TUI_PANES_MAX 8

/* Divide the area into panes with one line between them, and draw the lines.
 * When space runs short, panes close (their rectangle is empty) before any
 * open one gets less than its min; the last pane never closes. Returns the
 * number of open panes, or -1 for a count outside 1..TAM_TUI_PANES_MAX. */
int tam_tui_split(tam_tui_t *t, tam_tui_rect_t area, tam_tui_direction_t dir,
                  const tam_tui_pane_t *panes, int count, tam_tui_rect_t *out);

/* The title row: the program's name, then `location` (cut at its start when
 * long), which may be NULL. Returns the room after the name, for tabs. */
tam_tui_rect_t tam_tui_title(tam_tui_t *t, const char *program,
                             const char *location);

/* Tabs on the first row of the area, scrolled so the active one shows. */
void tam_tui_tabs(tam_tui_t *t, tam_tui_rect_t area, const char *const *names,
                  size_t count, size_t active);

/* ---- Lists ---------------------------------------------------------- */

#define TAM_TUI_COLUMNS_MAX 6

enum tam_tui_branch {
    TAM_TUI_NOT_A_TREE = 0,
    TAM_TUI_BRANCH_CLOSED,
    TAM_TUI_BRANCH_OPEN,
    TAM_TUI_LEAF
};

typedef struct {
    const char *cells[TAM_TUI_COLUMNS_MAX]; /* valid until the next row call */
    int         role;
    bool        marked;
    int         depth;  /* indent in a tree */
    int         branch; /* enum tam_tui_branch */
} tam_tui_row_t;

typedef struct {
    tam_tui_pane_t size;  /* as for a split; one blank between columns */
    bool           right; /* align to the right */
} tam_tui_column_t;

/* The program's data. The list keeps no copy of it: only the rows on screen
 * are asked for. */
typedef struct {
    size_t (*count)(void *ctx);
    void (*row)(void *ctx, size_t index, tam_tui_row_t *out); /* out is zeroed */
    void                   *ctx;
    const tam_tui_column_t *columns; /* NULL: one column */
    int                     ncolumns;
} tam_tui_list_model_t;

typedef struct {
    size_t current;
    size_t top;
    int    page; /* rows at the last draw */
} tam_tui_list_t; /* start zeroed */

/* Each keeps current below count. set takes SIZE_MAX for the last row. */
void tam_tui_list_set(tam_tui_list_t *list, size_t count, size_t index);
void tam_tui_list_move(tam_tui_list_t *list, size_t count, long delta);
void tam_tui_list_page(tam_tui_list_t *list, size_t count, int direction);
/* Scroll without moving the current row further than it must, as a wheel. */
void tam_tui_list_scroll(tam_tui_list_t *list, size_t count, long delta);
/* Draw, scrolling so that the current row shows. The current row has ">"
 * and, in the focused list, the CURRENT role; marked rows have "*". */
void tam_tui_list_draw(tam_tui_t *t, tam_tui_rect_t area, tam_tui_list_t *list,
                       const tam_tui_list_model_t *model, bool focused);

/* ---- Views ---------------------------------------------------------- */

typedef struct {
    size_t start, len; /* bytes of the line */
    int    role;
} tam_tui_span_t;

typedef struct {
    const char           *text; /* valid until the next line call */
    size_t                len;  /* or TAM_TUI_NUL */
    int                   role;
    const tam_tui_span_t *spans;
    size_t                nspans;
} tam_tui_line_t;

typedef struct {
    size_t (*count)(void *ctx); /* lines known so far */
    void (*line)(void *ctx, size_t index, tam_tui_line_t *out); /* out zeroed */
    void *ctx;
} tam_tui_view_model_t;

typedef struct {
    size_t top;
    int    left; /* columns scrolled to the right */
    int    page; /* rows at the last draw */
    bool   has_match, reveal_match;
    size_t match_line, match_start, match_len;
} tam_tui_view_t; /* start zeroed */

/* Scrolling stops when the last line reaches the bottom row. */
void tam_tui_view_set(tam_tui_view_t *view, size_t count, size_t top);
void tam_tui_view_scroll(tam_tui_view_t *view, size_t count, long delta);
void tam_tui_view_page(tam_tui_view_t *view, size_t count, int direction);
void tam_tui_view_sideways(tam_tui_view_t *view, int delta);
/* Highlight bytes of a line and bring them into view; len 0 clears. */
void tam_tui_view_match(tam_tui_view_t *view, size_t count, size_t line,
                        size_t start, size_t len);
void tam_tui_view_draw(tam_tui_t *t, tam_tui_rect_t area, tam_tui_view_t *view,
                       const tam_tui_view_model_t *model);

/* ---- Status line ---------------------------------------------------- */

typedef struct {
    const char *left;      /* state, or an error */
    int         left_role; /* 0 for the status line's own */
    const char *hints;     /* "Ctrl+G Help  Ctrl+E Commands": two spaces between */
    const char *version;   /* "0.3.0", shown as v0.3.0 */
} tam_tui_status_t;

/* Draw on the bottom row. When it is too narrow, hints go from the last one,
 * then the version, then the end of `left`. */
void tam_tui_status(tam_tui_t *t, const tam_tui_status_t *status);

/* The same line as safe plain text of `width` columns, for a pager that draws
 * its own screen. Returns the bytes written, or 0 when `cap` cannot hold the
 * line and its NUL. */
size_t tam_tui_status_format(char *out, size_t cap, int width,
                             const tam_tui_status_t *status,
                             tam_tui_chars_t chars);

#ifdef __cplusplus
}
#endif

#endif
