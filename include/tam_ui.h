#ifndef TAM_UI_H
#define TAM_UI_H

/* Text or a window: one answer for every program that can do both.
 *
 *     tam_ui_t ask = TAM_UI_AUTO;           from --tui or --gui
 *     tam_ui_where_t at = { .program = "tam-view", .ask = ask,
 *         .in_tty = isatty(0), .out_tty = isatty(1) };
 *     switch (tam_ui_choose(&at, NULL, note, sizeof(note))) { ... }
 *
 * The answer is a decision, not a promise: a window can still fail to open.
 * The program then uses text if it has a terminal. */

#include "tam.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    TAM_UI_AUTO = 0, /* asking only: decide from where the program runs */
    TAM_UI_PLAIN,    /* answer only: the output is redirected, so write
                      * plain output and take no terminal or window */
    TAM_UI_TUI,      /* text in the terminal */
    TAM_UI_GUI       /* a window of its own */
} tam_ui_t;

/* Why, for tests and for --help style messages. */
typedef enum {
    TAM_UI_BY_OPTION = 0, /* --tui or --gui */
    TAM_UI_BY_REDIRECT,   /* input or output is not a terminal */
    TAM_UI_BY_PARENT,     /* the program that started this one */
    TAM_UI_BY_TERMINAL,   /* a terminal other than tam-last, or SSH */
    TAM_UI_BY_NO_DESKTOP, /* no compositor to draw a window */
    TAM_UI_BY_SETTING,    /* interface.ini */
    TAM_UI_BY_DEFAULT     /* tam-last on the desktop: a window */
} tam_ui_reason_t;

typedef struct {
    const char *program; /* "tam-view": its name in interface.ini */
    tam_ui_t    ask;     /* TAM_UI_AUTO, TAM_UI_TUI or TAM_UI_GUI */
    bool        in_tty;  /* standard input is a terminal */
    bool        out_tty; /* standard output is a terminal */
    /* Where variables come from; NULL for getenv. */
    const char *(*env)(void *ctx, const char *name);
    void       *ctx;
    /* The settings file; NULL for ~/.config/tamlinux/interface.ini. */
    const char *settings;
} tam_ui_where_t;

/* The first of these that applies decides:
 *   1. ask is TAM_UI_GUI: a window. ask is TAM_UI_TUI: text, or plain when
 *      the output is redirected.
 *   2. Redirected output: plain. Redirected input: text.
 *   3. TAM_UI in the environment, from the program that started this one.
 *   4. Over SSH, or in a terminal other than tam-last (tam-balm, the kernel
 *      console, tmux): text.
 *   5. No compositor socket: text.
 *   6. The settings file: a line for the program ("tam-view = tui"), else
 *      its "default" line.
 *   7. A window.
 * `reason` may be NULL. `problem` (may be NULL with cap 0) gets a line to
 * show when the settings file cannot be used, and "" otherwise; the file is
 * then ignored. The file is read only when it can matter. */
tam_ui_t tam_ui_choose(const tam_ui_where_t *where, tam_ui_reason_t *reason,
                       char *problem, size_t cap);

/* "--tui" or "--gui": sets *ask and returns true. False for anything else. */
bool tam_ui_option(const char *arg, tam_ui_t *ask);

/* Set TAM_UI so that programs started from here appear the same way. Call it
 * once the interface is open. A terminal removes TAM_UI for what runs inside
 * it. 0, or -1 with errno (EINVAL unless TAM_UI_TUI or TAM_UI_GUI). */
int tam_ui_pass_on(tam_ui_t ui);

#ifdef __cplusplus
}
#endif

#endif
