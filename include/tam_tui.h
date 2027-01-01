/* SPDX-License-Identifier: GPL-3.0-or-later */
/* libtam-tui.a: one terminal interface for the Tamlinux programs (screen,
 * color roles, splits, tabs, lists, views and the status line). Experimental,
 * outside the 1.0 freeze. Needs libc and libtam.a. See plans/P12.
 *
 * A program draws a whole frame each time, naming a color role for each thing
 * it draws; only the cells that changed are written. It keeps its own event
 * loop: it reads the terminal, passes the bytes in and takes events out. The
 * library reads no input and starts no timers. Link with -ltam-tui
 * -ltam-actions -ltam-keymap -ltam. All text is made safe
 * as it is drawn, so bytes from a file name or a message never reach the
 * terminal as control codes. */
#ifndef TAM_TUI_H
#define TAM_TUI_H

#include "tam.h"
#include "tam_key.h"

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
    TAM_TUI_REVERSE = 1u << 3,
    TAM_TUI_ITALIC = 1u << 4
};

#define TAM_TUI_RGB(rgb) (0x1000000 | (int)(rgb))

typedef struct {
    int      fg, bg; /* palette number, TAM_TUI_RGB, or -1 for default */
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
    bool             no_mouse; /* leave the terminal's mouse alone */
    bool             truecolor; /* emit RGB in the 256-color set */
    bool             editor_input; /* report unclaimed mouse and paste edges */
    bool             ctrl_backspace; /* bare BS means Ctrl+Backspace */
} tam_tui_options_t;

/* NULL with errno set on failure; the terminal is then left as it was. On
 * success the programs started from here use text too (tam_ui_pass_on). */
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
void tam_tui_invalidate(tam_tui_t *t);
void tam_tui_truecolor(tam_tui_t *t, bool on);

/* Draw text on row `row` of `area`, starting at its column `col`, cut to the
 * area. A tab goes to the next multiple of 8. Returns the columns used. */
int tam_tui_put(tam_tui_t *t, tam_tui_rect_t area, int row, int col,
                const char *text, size_t len, int role);
/* For document text whose theme has more styles than the interface roles.
 * RGB falls back to the palette when truecolor is disabled. */
int tam_tui_put_styled(tam_tui_t *t, tam_tui_rect_t area, int row, int col,
                       const char *text, size_t len, tam_tui_style_t style);
void tam_tui_fill_styled(tam_tui_t *t, tam_tui_rect_t area, tam_tui_style_t style);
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
/* The same geometry without painting, for layout and hit testing. */
int tam_tui_split_layout(tam_tui_rect_t area, tam_tui_direction_t dir,
                         const tam_tui_pane_t *panes, int count,
                         tam_tui_rect_t *out);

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
    tam_tui_pane_t size;        /* as for a split; one blank between columns */
    bool           right;       /* align to the right */
    const char    *header;      /* optional header label; NULL omits header row */
    const char    *action;      /* optional action id when header is clicked */
    int            header_role; /* 0 defaults to TAM_TUI_ROLE_DIM */
    int            cell_role;   /* 0 uses the row's role; non-zero tints column */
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
    size_t top;   /* the first row shown below the fixed ones */
    int    page;  /* rows at the last draw, without the fixed ones */
    size_t fixed; /* the first rows, if any, that stay while others scroll */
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
    const char *hints;     /* "g Help  Ctrl+E Commands": two spaces between */
    const char *version;   /* "0.3.0", shown as v0.3.0 */
    const char *name;      /* shown before the version, or NULL */
} tam_tui_status_t;

/* Draw on the bottom row: the hints, then `left`, and at the right edge the
 * name and version. When it is too narrow, the name goes, then hints from the
 * last one, then the version, then the end of `left`. */
void tam_tui_status(tam_tui_t *t, const tam_tui_status_t *status);

/* The same line as safe plain text of `width` columns, for a pager that draws
 * its own screen. Returns the bytes written, or 0 when `cap` cannot hold the
 * line and its NUL. */
size_t tam_tui_status_format(char *out, size_t cap, int width,
                             const tam_tui_status_t *status,
                             tam_tui_chars_t chars);

/* ---- Actions: one table for keys, hints, menus, help and --binds ----- */

#define TAM_TUI_KEYS_MAX 4

enum tam_tui_action_flags {
    TAM_TUI_HINT = 1u << 0, /* shown on the status line */
    TAM_TUI_MENU = 1u << 1  /* in the menu of a row (right click) */
};

typedef struct {
    const char *id;    /* "open": the command name in action files */
    const char *title; /* "Open" */
    /* Names as tam_key_name_parse reads them; two names with a space between
     * are a sequence ("g g"). NULL ends the list. */
    const char *keys[TAM_TUI_KEYS_MAX];
    unsigned    flags;
} tam_tui_action_t;

typedef struct tam_tui_actions tam_tui_actions_t;

/* The keys of one program. Its contexts in action files are
 * "<program>.<view>"; view "default" applies in every view. */
tam_tui_actions_t *tam_tui_actions_new(const char *program);
void tam_tui_actions_free(tam_tui_actions_t *a);

/* Add a table to a view (NULL: "default"). The strings are not copied and
 * must outlive `a`. An id already in the view takes the new entry. 0, or -1
 * with errno. */
int tam_tui_actions_add(tam_tui_actions_t *a, const char *view,
                        const tam_tui_action_t *table, size_t count);
/* Editable programs skip shipped "any" bindings for bare printable keys.
 * Legacy key-file lines can supply defaults between shipped and user files.
 * The strings are copied. Pass NULL for no compatibility layer. */
int tam_tui_actions_key_layer(tam_tui_actions_t *a, bool text_input,
                              const char *legacy, const char *source);

/* The keys every program shares: help, quit, commands, cancel and pause.
 * Help is g and Ctrl+G, quit q and Ctrl+Q. Give g no other meaning. */
int tam_tui_actions_add_app(tam_tui_actions_t *a, const char *view);
/* The keys every list and view shares: moving, open, mark, find, panes and
 * tabs. */
int tam_tui_actions_add_list(tam_tui_actions_t *a, const char *view);

/* Build the keys in effect. With `user`, merge the shared action files (see
 * tam_actions_load_default; `prefix` as there). Call after the last add.
 * Returns 0; or -1 with the first problem in `err`. When only the files are
 * at fault, the built-in keys are then in effect. */
int tam_tui_actions_load(tam_tui_actions_t *a, bool user, const char *prefix,
                         char *err, size_t cap);

/* Read the key files again, as tam_tui_actions_load last did. On a bad file
 * returns -1 with the problem in `err` and keeps the keys in effect. */
int tam_tui_actions_reload(tam_tui_actions_t *a, char *err, size_t cap);

/* Watch for tam_tui_keys_signal: a descriptor to poll (give it to
 * tam_tty_watch_fd), or -1 with errno, as when XDG_RUNTIME_DIR is unset.
 * The caller closes it. */
int tam_tui_keys_watch(const tam_tui_actions_t *a);
/* Drain the watch. True when this program was told to read its keys again. */
bool tam_tui_keys_signaled(const tam_tui_actions_t *a, int fd);
/* Tell running programs to read their keys again; NULL means all of them.
 * 0, or -1 with errno. */
int tam_tui_keys_signal(const char *program);

/* The id bound to a key in a view, or NULL. */
const char *tam_tui_actions_lookup(const tam_tui_actions_t *a,
                                   const char *view,
                                   const tam_key_event_t *key);

/* For a program that draws a window and so has no tam_tui_t: look up one key
 * press after another, two-key sequences included. Start `s` zeroed. Returns
 * the id or NULL; while the first key of a sequence waits for the second,
 * tam_tui_press_waiting is true and the key must not do anything else. */
typedef struct {
    char first[64];
} tam_tui_press_t;
const char *tam_tui_actions_press(const tam_tui_actions_t *a, const char *view,
                                  tam_tui_press_t *s,
                                  const tam_key_event_t *key);
static inline bool tam_tui_press_waiting(const tam_tui_press_t *s)
{
    return s->first[0] != '\0';
}
/* The actions of a view, its own before those of "default", each id once:
 * for a menu, hints or a guide outside a terminal. Fills at most `max` and
 * returns how many. */
size_t tam_tui_actions_list(const tam_tui_actions_t *a, const char *view,
                            const tam_tui_action_t **out, size_t max);
/* The first key in effect for an id, as shown to people ("Ctrl+E"). Returns
 * false, with "" in buf, when no key is bound. */
bool tam_tui_actions_key(const tam_tui_actions_t *a, const char *view,
                         const char *id, char *buf, size_t cap);

/* The keys in effect as "view<TAB>key<TAB>id<TAB>title" lines, for --binds.
 * 0, or -1 when `write` fails. */
int tam_tui_actions_binds(const tam_tui_actions_t *a, tam_tui_write_fn write,
                          void *ctx);

/* Apply "up", "down", "page-up", "page-down", "first" or "last". False for
 * any other id. */
bool tam_tui_list_action(tam_tui_list_t *list, size_t count, const char *id);
/* The same for a view, with "left" and "right" scrolling sideways. */
bool tam_tui_view_action(tam_tui_view_t *view, size_t count, const char *id);

/* The table and view that input is read against, until the next call. Both
 * must stay valid. */
void tam_tui_use(tam_tui_t *t, const tam_tui_actions_t *a, const char *view);

/* The status line's hints for the view in use, from TAM_TUI_HINT entries.
 * tam_tui_status makes each one clickable. Valid until the next call. */
const char *tam_tui_hints(tam_tui_t *t);

/* ---- Input ----------------------------------------------------------- */

typedef enum {
    TAM_TUI_EVENT_NONE = 0,
    TAM_TUI_EVENT_ACTION, /* `action`: from a key, a click or a menu */
    TAM_TUI_EVENT_TEXT,   /* `codepoint`: a key with no action */
    TAM_TUI_EVENT_PASTE,  /* `text`, `len`: pasted outside a prompt */
    TAM_TUI_EVENT_FOCUS,  /* a click moved to a row of `target` (`index`), or
                           * with index SIZE_MAX fell on no row of it */
    TAM_TUI_EVENT_SCROLL, /* the wheel moved `target` */
    TAM_TUI_EVENT_TAB,    /* a click chose tab `index` */
    TAM_TUI_EVENT_CHANGE, /* the prompt's line (`text`) changed */
    TAM_TUI_EVENT_SUBMIT, /* the prompt closed with `text` */
    TAM_TUI_EVENT_ANSWER, /* the question was answered `yes` or not */
    TAM_TUI_EVENT_CANCEL, /* the prompt, question, menu or help closed */
    TAM_TUI_EVENT_REDRAW, /* something of the library's own changed */
    TAM_TUI_EVENT_HOVER,  /* the pointer moved onto a row or view */
    TAM_TUI_EVENT_MOUSE,  /* editor_input: unclaimed pointer event in key */
    TAM_TUI_EVENT_PASTE_BEGIN, /* editor_input: start of document paste */
    TAM_TUI_EVENT_PASTE_END,   /* editor_input: end of document paste */
    TAM_TUI_EVENT_KEY          /* captured by tam_tui_capture_key */
} tam_tui_event_type_t;

typedef struct {
    tam_tui_event_type_t type;
    const char          *action;
    bool                 clicked; /* from the mouse */
    uint32_t             codepoint;
    const char          *text; /* valid until the next call that takes `t` */
    size_t               len;
    size_t               index;
    const void          *target; /* the tam_tui_list_t or tam_tui_view_t */
    bool                 yes;
    tam_key_event_t      key; /* for ACTION from a key, and TEXT */
} tam_tui_event_t;

/* Follow the pointer while no button is held. A row the pointer moves onto
 * becomes its list's current row, with one HOVER event; so does a view. There
 * is none while the pointer stays on that row, or while something is in front.
 * Off at first, for each movement wakes the program. 0, or -1 with errno. */
int tam_tui_hover(tam_tui_t *t, bool on);
/* Terminal bytes in, as tam_key_feed: returns how many were taken (0 when
 * full), so loop with tam_tui_next until all are in. -1 on error. */
int tam_tui_feed(tam_tui_t *t, const void *data, size_t len);
/* The next event. 1 with an event, 0 when more bytes are needed. */
int tam_tui_next(tam_tui_t *t, tam_tui_event_t *ev);
/* True when bytes of a key are held. Wait about 50 ms for more, then call
 * tam_tui_timeout, which releases a lone Escape (see tam_key_timeout). */
bool tam_tui_waiting(const tam_tui_t *t);
int tam_tui_timeout(tam_tui_t *t, tam_tui_event_t *ev);
/* Deliver the next keyboard key without dispatching it. */
void tam_tui_capture_key(tam_tui_t *t);

/* ---- Prompts, questions, menus and help ------------------------------ */

typedef enum {
    TAM_TUI_MODAL_NONE = 0,
    TAM_TUI_MODAL_PROMPT,
    TAM_TUI_MODAL_CONFIRM,
    TAM_TUI_MODAL_MENU,
    TAM_TUI_MODAL_HELP
} tam_tui_modal_t;

/* What is in front. frame_end draws it over the program's frame. */
tam_tui_modal_t tam_tui_modal(const tam_tui_t *t);
/* Close it without an event. */
void tam_tui_dismiss(tam_tui_t *t);

/* The most bytes a prompt holds. */
#define TAM_TUI_PROMPT_MAX 4095

typedef struct {
    const char *label;   /* "Find" */
    const char *initial; /* or NULL */
    const char *submit;  /* the word for Enter: "Keep"; NULL for "OK" */
    const char *const *history; /* oldest first; must outlive the prompt */
    size_t             nhistory;
    /* Tab: write the completed line for `text` into out. False for none. */
    bool (*complete)(void *ctx, const char *text, char *out, size_t cap);
    void *ctx;
    bool (*complete_step)(void *ctx, const char *text, int direction,
                           char *out, size_t cap);
    size_t max_bytes; /* zero uses TAM_TUI_PROMPT_MAX */
} tam_tui_prompt_options_t;

/* A line editor on the bottom row. It replaces whatever was in front. */
int tam_tui_prompt(tam_tui_t *t, const tam_tui_prompt_options_t *options);
/* The line, and "" when there is no prompt. */
const char *tam_tui_prompt_text(const tam_tui_t *t);
/* Text beside the line, such as "1 of 5". */
void tam_tui_prompt_note(tam_tui_t *t, const char *note);

/* A question on the bottom row. Tab and the arrows move the mark between Yes
 * and No. It takes y, n, Enter for the marked answer
 * or Escape; pasted text never answers it. Mark No (default_yes false) where
 * data can be lost or mail sent. */
int tam_tui_confirm(tam_tui_t *t, const char *question, bool default_yes);
/* Adds an explicit All choice for repeated operations. */
int tam_tui_confirm_all(tam_tui_t *t, const char *question);
/* Prompts use the application's clipboard when these hooks are set.
 * get returns a heap-owned buffer, or NULL. */
void tam_tui_clipboard(tam_tui_t *t, char *(*get)(void *, size_t *),
                        void (*set)(void *, const char *, size_t), void *ctx);

/* The menu of the view in use: its TAM_TUI_MENU entries, or with `all` every
 * action. Typing narrows it. Choosing gives TAM_TUI_EVENT_ACTION. The
 * "commands" action and a right click on a row open it without a call. */
int tam_tui_menu(tam_tui_t *t, bool all);
/* Command palette with a text submission when accept_text says the line
 * is a command with arguments, or when no action matches. */
int tam_tui_command_menu(tam_tui_t *t,
                         bool (*accept_text)(const char *line),
                         const tam_tui_prompt_options_t *editing);
/* The title of menus opened from now on, such as the current row's name. */
void tam_tui_menu_title(tam_tui_t *t, const char *title);

/* The keys of the view in use. The "help" action opens it without a call, and
 * so does Ctrl+G over a prompt, question or menu, with the keys that work
 * there. Closing it goes back to them with TAM_TUI_EVENT_REDRAW. Enter opens
 * the program's offline Guide page when one is available. */
int tam_tui_help(tam_tui_t *t);

/* Set the offline Guide page opened from tam_tui_help() (e.g. "tam-file").
 * When unset, defaults to the program name from tam_tui_actions_new().
 * Pass NULL or "" to disable opening an external Guide page. */
void tam_tui_guide_set(tam_tui_t *t, const char *page);
const char *tam_tui_guide_page(const tam_tui_t *t);

/* What the user is doing now, shown by the Guide: a short heading such as
 * "Browsing files" and a few sentences of first steps, with a newline between paragraphs. Copied. Set it
 * again when the task changes; NULL or "" clears either one. */
void tam_tui_guide_context(tam_tui_t *t, const char *context,
                           const char *intro);

/* Suspend the terminal, run `tam show --tui <page>` offline (honoring
 * TAM_GUIDE_BIN when set), and resume the terminal. Returns 0 on success
 * or -1 with errno set on failure. */
int tam_tui_guide_open(tam_tui_t *t, const char *page);

/* ---- Buttons and hit tests ------------------------------------------- */

typedef struct {
    const char *label;  /* drawn as "[ label ]" */
    const char *action; /* the id a click gives; must outlive the frame */
} tam_tui_button_t;

/* Draw a row of buttons; `current` is marked with > <, SIZE_MAX for none.
 * Returns the columns used. */
int tam_tui_buttons(tam_tui_t *t, tam_tui_rect_t area, int row,
                    const tam_tui_button_t *buttons, size_t count,
                    size_t current);

typedef enum {
    TAM_TUI_HIT_NONE = 0,
    TAM_TUI_HIT_ROW,    /* `target` list, `index` row */
    TAM_TUI_HIT_LIST,   /* a list, not on a row */
    TAM_TUI_HIT_VIEW,   /* `target` view */
    TAM_TUI_HIT_TAB,    /* `index` tab */
    TAM_TUI_HIT_ACTION, /* a hint or button: `action` */
    TAM_TUI_HIT_ITEM    /* an entry of a menu */
} tam_tui_hit_kind_t;

typedef struct {
    tam_tui_hit_kind_t kind;
    const void        *target;
    size_t             index;
    const char        *action;
} tam_tui_hit_t;

/* What is at a cell of the last finished frame. While something is in front,
 * only its own parts are found. */
bool tam_tui_hit(const tam_tui_t *t, int row, int col, tam_tui_hit_t *out);

#ifdef __cplusplus
}
#endif

#endif
