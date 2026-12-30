/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef TAM_TUI_INTERNAL_H
#define TAM_TUI_INTERNAL_H

#include <stdio.h>

#include "tam_tty.h"
#include "tam_tui.h"
#include "tam_uni.h"

/* The most bytes of one cluster a cell keeps, with its NUL. */
#define TUI_TEXT 32
#define TUI_SETS 3
#define TUI_MIN_ROWS 5
#define TUI_MIN_COLS 20
#define TUI_MAX_SIDE 2000

typedef struct {
    char    text[TUI_TEXT]; /* "" in the tail of a wide cluster */
    uint8_t role;
    tam_tui_style_t style; /* used for the sentinel TAM_TUI_ROLES */
} tui_cell_t;

#define TUI_PENDING 64

/* One clickable part of a frame. */
typedef struct {
    tam_tui_rect_t     at;
    tam_tui_hit_kind_t kind;
    void              *target;
    size_t             index, count;
    const char        *action;
    bool               focused;
    bool               front; /* part of what is in front */
} tui_region_t;

typedef struct {
    tui_region_t *items;
    size_t        len, cap;
} tui_hits_t;

typedef struct {
    char  *data;
    size_t len;
} tui_text_t;

typedef struct tui_modal tui_modal_t;

#define TUI_UNDO 32

typedef struct {
    char  *text;
    size_t len, cur;
} tui_snap_t;

/* A prompt's line. anchor differs from cur while text is selected. */
typedef struct {
    char       text[TAM_TUI_PROMPT_MAX + 1];
    size_t     len, cur, anchor, limit;
    bool       typing; /* the last key typed: no new undo step */
    tui_snap_t undo[TUI_UNDO], redo[TUI_UNDO];
    int        nundo, nredo;
} tui_field_t;

enum tui_field_did {
    TUI_FIELD_SAME = 0,
    TUI_FIELD_MOVED,
    TUI_FIELD_TYPED,
    TUI_FIELD_CHANGED,
    TUI_FIELD_COPIED,
    TUI_FIELD_CUT
};

struct tam_tui {
    struct tam_tty  *tty;
    tam_tui_write_fn write;
    void            *ctx;
    int              rows, cols;
    int              set; /* 0: 256 colors, 1: eight, 2: none */
    bool             ascii;
    bool             full; /* write every cell next frame */
    bool             suspended;
    bool             truecolor, editor_input, ctrl_backspace, capture_key;
    tui_cell_t      *back, *front;
    tam_tui_style_t  styles[TUI_SETS][TAM_TUI_ROLES];
    bool             cursor_wanted, cursor_shown;
    int              cursor_row, cursor_col;
    int              shown_row, shown_col;

    /* What can be clicked: the frame being drawn, and the last finished. */
    tui_hits_t       drawing, shown;
    bool             drawing_front;
    /* Input. */
    tam_key_parser_t keys;
    const tam_tui_actions_t *actions;
    const char      *view;
    char             pending[TUI_PENDING]; /* the first key of a sequence */
    char             hints[256];
    tui_modal_t     *modal; /* what is in front, or NULL */
    bool             hover;
    const void      *over;  /* the list or view under the pointer, or NULL */
    size_t           over_index;
    char             menu_title[128];
    tui_text_t       clipboard;
    char *(*clipboard_get)(void *, size_t *);
    void (*clipboard_set)(void *, const char *, size_t);
    void *clipboard_ctx;
    char             result[TAM_TUI_PROMPT_MAX + 1]; /* a submitted line */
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

void tui_field_set(tui_field_t *f, const char *s);
void tui_field_free(tui_field_t *f);
void tui_field_insert(tui_field_t *f, const char *s, size_t len);
void tui_field_mark_undo(tui_field_t *f);
int tui_field_paste(tui_field_t *f, const tui_text_t *clipboard);
/* Returns enum tui_field_did. */
int tui_field_key(tui_field_t *f, const tam_key_event_t *key,
                  tui_text_t *clipboard);

/* The event for an action; "help" and "commands" open their box. */
int tui_act(tam_tui_t *t, const char *id, bool clicked, tam_tui_event_t *ev);

/* Record a clickable part of the frame being drawn. */
void tui_region(tam_tui_t *t, tui_region_t region);
/* Draw what is in front, and free it. */
void tui_modal_draw(tam_tui_t *t);
void tui_modal_free(tam_tui_t *t);
/* A key, paste or click while something is in front. */
int tui_modal_key(tam_tui_t *t, const tam_key_event_t *key,
                  tam_tui_event_t *ev);
int tui_modal_click(tam_tui_t *t, const tui_region_t *r,
                    const tam_key_event_t *mouse, tam_tui_event_t *ev);

/* The name of a key event in the form action files use; false when it has
 * none. */
const char *tui_actions_program(const tam_tui_actions_t *a);
bool tui_key_spec(const tam_key_event_t *key, char *out, size_t cap);
/* The action for a key, or for the sequence `pending` then the key. Sets
 * `prefix` when the key only starts a sequence. */
const char *tui_actions_match(const tam_tui_actions_t *a, const char *view,
                              const char *pending, const tam_key_event_t *key,
                              bool *prefix);
/* The actions of a view, its own before those of "default", once each. */
size_t tui_actions_list(const tam_tui_actions_t *a, const char *view,
                        const tam_tui_action_t **out, size_t max);

#endif
