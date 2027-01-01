/* SPDX-License-Identifier: GPL-3.0-or-later */
/* libtam-tui input: actions, keys, the mouse, prompts, questions, menus and
 * help, driven with the bytes a terminal sends. */
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>
#include <fcntl.h>

#include "check.h"
#include "tam_tty.h"
#include "tam_tui.h"

/* ---- A small program -------------------------------------------------- */

static const char *const names[] = {"drafts/", "notes.md", "report.pdf",
                                    "budget.csv", "photo.jpg", "zz"};
#define NAMES (sizeof(names) / sizeof(names[0]))

static size_t count(void *ctx)
{
    (void)ctx;
    return NAMES;
}

static void row_of(void *ctx, size_t i, tam_tui_row_t *out)
{
    (void)ctx;
    out->cells[0] = names[i];
}

static const tam_tui_list_model_t model = {.count = count, .row = row_of};

static const tam_tui_action_t own[] = {
    {"copy", "Copy", {"Ctrl+C"}, TAM_TUI_MENU},
    {"delete", "Delete", {"Delete"}, TAM_TUI_MENU},
    {"sort", "Sort", {"s"}, 0},
    {"top", "Top", {"z z"}, 0},
    {"bottom", "Bottom", {"G"}, 0},
};

static tam_tui_t *t;
static tam_tui_actions_t *actions;
static tam_tui_list_t list;
static bool list_focused = true;

static void draw(void)
{
    tam_tui_frame_begin(t);
    tam_tui_title(t, "demo", "/home/sam");
    tam_tui_list_draw(t, tam_tui_body(t), &list, &model, list_focused);
    const tam_tui_status_t status = {.left = "6 rows",
                                     .hints = tam_tui_hints(t),
                                     .version = "1"};
    tam_tui_status(t, &status);
    CHECK(tam_tui_frame_end(t) == 0);
}

static void open_screen(int rows, int cols)
{
    const tam_tui_options_t o = {.rows = rows, .cols = cols,
                                 .chars = TAM_TUI_CHARS_ASCII};
    t = tam_tui_open(&o);
    CHECK(t != NULL);
    tam_tui_use(t, actions, "browse");
    memset(&list, 0, sizeof(list));
    draw();
}

static const char *screen_row(int y)
{
    static char buf[1024];
    size_t n = 0;
    tam_tui_cell_t c;
    for (int x = 0; tam_tui_cell(t, y, x, &c) && n < sizeof(buf) - 32; x++) {
        size_t len = strlen(c.text);
        memcpy(buf + n, c.text, len);
        n += len;
    }
    while (n > 0 && buf[n - 1] == ' ') n--;
    buf[n] = '\0';
    return buf;
}

/* The row and column where `text` shows. */
static bool find(const char *text, int *row, int *col)
{
    tam_tui_rect_t s = tam_tui_screen(t);
    for (int y = 0; y < s.rows; y++) {
        const char *line = screen_row(y), *at = strstr(line, text);
        if (at != NULL) {
            *row = y;
            *col = (int)(at - line);
            return true;
        }
    }
    return false;
}

/* The first event the bytes make; NONE when they make none. */
static tam_tui_event_t send_n(const char *bytes, size_t len)
{
    tam_tui_event_t first, ev;
    memset(&first, 0, sizeof(first));
    while (len > 0) {
        int took = tam_tui_feed(t, bytes, len);
        CHECK(took > 0);
        if (took <= 0) break;
        bytes += took;
        len -= (size_t)took;
        while (tam_tui_next(t, &ev) == 1)
            if (first.type == TAM_TUI_EVENT_NONE) first = ev;
    }
    return first;
}

static tam_tui_event_t send(const char *bytes)
{
    return send_n(bytes, strlen(bytes));
}

static tam_tui_event_t escape(void)
{
    tam_tui_event_t ev;
    send("\x1b");
    CHECK(tam_tui_waiting(t));
    CHECK(tam_tui_timeout(t, &ev) == 1);
    return ev;
}

static tam_tui_event_t mouse(int button, int row, int col)
{
    char seq[48];
    snprintf(seq, sizeof(seq), "\x1b[<%d;%d;%dM", button, col + 1, row + 1);
    return send(seq);
}

static tam_tui_event_t click(const char *text)
{
    int y = 0, x = 0;
    CHECK(find(text, &y, &x));
    return mouse(0, y, x);
}

static bool is_action(tam_tui_event_t ev, const char *id)
{
    return ev.type == TAM_TUI_EVENT_ACTION && strcmp(ev.action, id) == 0;
}

static tam_tui_actions_t *make_actions(bool user, const char *prefix,
                                       int want)
{
    tam_tui_actions_t *a = tam_tui_actions_new("demo");
    CHECK(a != NULL);
    CHECK(tam_tui_actions_add_app(a, "default") == 0);
    CHECK(tam_tui_actions_add_list(a, "browse") == 0);
    CHECK(tam_tui_actions_add(a, "browse", own,
                              sizeof(own) / sizeof(own[0])) == 0);
    char err[512];
    int rc = tam_tui_actions_load(a, user, prefix, err, sizeof(err));
    if (rc != want) fprintf(stderr, "load: %s\n", err);
    CHECK(rc == want);
    return a;
}

/* ---- Actions ---------------------------------------------------------- */

typedef struct {
    char   text[8192];
    size_t len;
} out_t;

static int gather(void *ctx, const char *buf, size_t len)
{
    out_t *o = ctx;
    if (o->len + len >= sizeof(o->text)) return -1;
    memcpy(o->text + o->len, buf, len);
    o->len += len;
    o->text[o->len] = '\0';
    return 0;
}

static void every_action_by_key(void)
{
    open_screen(12, 60);
    static const struct { const char *bytes, *id; } keys[] = {
        {"\x1b[A", "up"},     {"k", "up"},          {"\x1b[B", "down"},
        {"j", "down"},        {"\x1b[5~", "page-up"}, {"b", "page-up"},
        {"\x1b[6~", "page-down"}, {" ", "page-down"}, {"\x1b[H", "first"},
        {"\x1b[F", "last"},   {"\r", "open"},       {"\x1b[C", "right"},
        {"\x1b[D", "left"},   {"v", "mark"},        {"\x06", "find"},
        {"/", "find"},        {"n", "find-next"},   {"N", "find-previous"},
        {"\t", "next-pane"},  {"\x1b[Z", "previous-pane"},
        {"\x1bi", "previous-pane"}, {"\x1bn", "next-tab"},
        {"\x1bp", "previous-tab"}, {"\x1b" "1", "tab-1"},
        {"\x1b" "0", "tab-10"}, {"q", "quit"},      {"\x10", "pause"},
        {"\x03", "copy"},     {"\x1b[3~", "delete"}, {"s", "sort"},
        {"G", "bottom"},
    };
    for (size_t i = 0; i < sizeof(keys) / sizeof(keys[0]); i++) {
        tam_tui_event_t ev = send(keys[i].bytes);
        if (!is_action(ev, keys[i].id))
            fprintf(stderr, "key %zu: wanted %s\n", i, keys[i].id);
        CHECK(is_action(ev, keys[i].id));
        CHECK(!ev.clicked);
    }
    CHECK(is_action(escape(), "cancel"));

    /* A sequence, and a first key that nothing follows. */
    CHECK(send("z").type == TAM_TUI_EVENT_NONE);
    CHECK(is_action(send("z"), "top"));
    CHECK(send("z").type == TAM_TUI_EVENT_NONE);
    CHECK(is_action(send("s"), "sort"));
    CHECK(is_action(send("\x11"), "quit"));

    /* g is the help at once, and closes it too. */
    CHECK(send("g").type == TAM_TUI_EVENT_REDRAW);
    CHECK(tam_tui_modal(t) == TAM_TUI_MODAL_HELP);
    CHECK(send("g").type == TAM_TUI_EVENT_CANCEL);
    CHECK(tam_tui_modal(t) == TAM_TUI_MODAL_NONE);

    /* A key with no action is text; a control key with none is nothing. */
    tam_tui_event_t ev = send("x");
    CHECK(ev.type == TAM_TUI_EVENT_TEXT && ev.codepoint == 'x');
    CHECK(send("\x14").type == TAM_TUI_EVENT_NONE);

    /* Split and cut sequences decode as one key. */
    CHECK(send("\x1b[").type == TAM_TUI_EVENT_NONE);
    CHECK(tam_tui_waiting(t));
    tam_tui_event_t early;
    CHECK(tam_tui_timeout(t, &early) == 0);
    CHECK(is_action(send("6~"), "page-down"));
    CHECK(!tam_tui_waiting(t));

    /* Paste outside a prompt is paste, not keys. */
    ev = send("\x1b[200~qs\x1b[201~");
    CHECK(ev.type == TAM_TUI_EVENT_PASTE && ev.len == 2);

    tam_tui_close(t);
}

static void hints_and_binds(void)
{
    open_screen(12, 60);
    CHECK(strcmp(tam_tui_hints(t),
                 "g Guide  q Quit  Ctrl+E Commands") == 0);
    CHECK(strstr(screen_row(11), "Ctrl+E Commands") != NULL);
    char key[64];
    CHECK(tam_tui_actions_key(actions, "browse", "up", key, sizeof(key)));
    CHECK(strcmp(key, "Up") == 0);
    CHECK(tam_tui_actions_key(actions, "browse", "top", key, sizeof(key)));
    CHECK(strcmp(key, "z z") == 0);
    CHECK(!tam_tui_actions_key(actions, "browse", "none", key, sizeof(key)));

    static out_t o;
    CHECK(tam_tui_actions_binds(actions, gather, &o) == 0);
    CHECK(strstr(o.text, "default\tg\thelp\tGuide\n") != NULL);
    CHECK(strstr(o.text, "default\tCtrl+G\thelp\tGuide\n") != NULL);
    CHECK(strstr(o.text, "browse\tCtrl+C\tcopy\tCopy\n") != NULL);
    CHECK(strstr(o.text, "browse\t/\tfind\tFind\n") != NULL);
    CHECK(strstr(o.text, "browse\tShift+n\tfind-previous\t") != NULL ||
          strstr(o.text, "browse\tShift+N\tfind-previous\t") != NULL);
    CHECK(strstr(o.text, "browse\tz z\ttop\tTop\n") != NULL);
    tam_tui_close(t);
}

static void write_file(const char *path, const char *text)
{
    FILE *f = fopen(path, "w");
    CHECK(f != NULL);
    if (f == NULL) return;
    fputs(text, f);
    CHECK(fclose(f) == 0);
}

static void user_keys(void)
{
    char dir[] = "/tmp/tam-tui-XXXXXX", file[64];
    CHECK(mkdtemp(dir) != NULL);
    snprintf(file, sizeof(file), "%s/actions", dir);
    setenv("XDG_DATA_HOME", dir, 1);
    setenv("TAMLINUX_ACTIONS_FILE", file, 1);
    write_file(file, "version 1\n"
                     "bind demo.browse Ctrl+O open\n"
                     "unbind demo.browse chord k\n"
                     "unbind demo.default chord q\n"
                     "bind demo.browse s delete replace\n"
                     "bind demo.browse z quit\n");
    tam_tui_actions_t *builtin = actions;
    actions = make_actions(true, dir, 0);
    open_screen(12, 60);
    CHECK(is_action(send("\x0f"), "open"));
    CHECK(is_action(send("\r"), "open"));
    CHECK(send("k").type == TAM_TUI_EVENT_TEXT);
    CHECK(send("q").type == TAM_TUI_EVENT_TEXT);
    CHECK(is_action(send("s"), "delete"));
    static out_t o;
    o.len = 0;
    CHECK(tam_tui_actions_binds(actions, gather, &o) == 0);
    CHECK(strstr(o.text, "\tq\tquit\t") == NULL);
    CHECK(strstr(o.text, "\ts\tsort\t") == NULL);
    CHECK(strstr(o.text, "browse\ts\tdelete\t") != NULL);
    CHECK(strstr(o.text, "browse\tz\tquit\t") != NULL);
    tam_tui_close(t);
    tam_tui_actions_free(actions);

    /* A bad file leaves the built-in keys in effect. */
    write_file(file, "version 1\nbind demo.browse Alt+Left open\n");
    actions = make_actions(true, dir, -1);
    open_screen(12, 60);
    CHECK(is_action(send("s"), "sort"));
    tam_tui_close(t);
    tam_tui_actions_free(actions);
    actions = builtin;
    CHECK(unlink(file) == 0);
    CHECK(rmdir(dir) == 0);
    unsetenv("TAMLINUX_ACTIONS_FILE");
    unsetenv("XDG_DATA_HOME");
}

static void blank_line(void *ctx, size_t i, tam_tui_line_t *out)
{
    (void)ctx;
    (void)i;
    out->text = "";
    out->len = 0;
}

/* ---- The mouse -------------------------------------------------------- */

static void clicks(void)
{
    open_screen(12, 60);
    tam_tui_event_t ev = click("report.pdf");
    CHECK(ev.type == TAM_TUI_EVENT_FOCUS && ev.clicked && ev.index == 2);
    CHECK(ev.target == &list && list.current == 2);
    draw();
    ev = click("report.pdf");
    CHECK(is_action(ev, "open") && ev.clicked);

    /* In a list without the focus, the first click only moves it. */
    list_focused = false;
    draw();
    CHECK(click("report.pdf").type == TAM_TUI_EVENT_FOCUS);
    list_focused = true;
    draw();

    /* Below the last row it is the list, but no row of it. */
    ev = mouse(0, 9, 4);
    CHECK(ev.type == TAM_TUI_EVENT_FOCUS && ev.target == &list &&
          ev.index == SIZE_MAX);

    ev = mouse(65, 3, 4);
    CHECK(ev.type == TAM_TUI_EVENT_SCROLL && ev.target == &list);
    CHECK(mouse(1, 2, 4).type == TAM_TUI_EVENT_NONE); /* no middle click */
    char release[] = "\x1b[<0;5;4m";
    CHECK(send(release).type == TAM_TUI_EVENT_NONE);

    /* Hints are clickable. */
    ev = click("g Guide");
    CHECK(ev.type == TAM_TUI_EVENT_REDRAW);
    CHECK(tam_tui_modal(t) == TAM_TUI_MODAL_HELP);
    tam_tui_dismiss(t);
    CHECK(tam_tui_modal(t) == TAM_TUI_MODAL_NONE);

    tam_tui_hit_t hit;
    int y = 0, x = 0;
    CHECK(find("notes.md", &y, &x));
    CHECK(tam_tui_hit(t, y, x, &hit) && hit.kind == TAM_TUI_HIT_ROW &&
          hit.index == 1);
    CHECK(!tam_tui_hit(t, 0, 59, &hit));

    static const char *const tabs[] = {"one", "two"};
    static const tam_tui_button_t buttons[] = {{"Go", "open"},
                                               {"Stop", "cancel"}};
    tam_tui_frame_begin(t);
    tam_tui_tabs(t, tam_tui_title(t, "demo", NULL), tabs, 2, 0);
    tam_tui_buttons(t, tam_tui_body(t), 0, buttons, 2, 0);
    CHECK(tam_tui_frame_end(t) == 0);
    ev = click("two");
    CHECK(ev.type == TAM_TUI_EVENT_TAB && ev.index == 1);
    ev = click("Stop");
    CHECK(is_action(ev, "cancel") && ev.clicked);
    tam_tui_close(t);
}

/* ---- Prompts ---------------------------------------------------------- */

static bool complete(void *ctx, const char *text, char *out, size_t cap)
{
    (void)ctx;
    if (strcmp(text, "rep") != 0) return false;
    snprintf(out, cap, "report.pdf");
    return true;
}

static const char *const past[] = {"alpha", "beta"};

static void prompt(const char *initial)
{
    const tam_tui_prompt_options_t o = {.label = "Find",
                                        .initial = initial,
                                        .submit = "Keep",
                                        .history = past,
                                        .nhistory = 2,
                                        .complete = complete};
    CHECK(tam_tui_prompt(t, &o) == 0);
    draw();
}

#define IS_LINE(want) CHECK(strcmp(tam_tui_prompt_text(t), want) == 0)

/* The help goes over what is in front, and leaves it as it was. */
static void help_over(void)
{
    int y = 0, x = 0;
    open_screen(24, 70);
    prompt(NULL);
    send("bag");
    IS_LINE("bag"); /* g is text here */
    CHECK(send("\x07").type == TAM_TUI_EVENT_REDRAW);
    CHECK(tam_tui_modal(t) == TAM_TUI_MODAL_HELP);
    IS_LINE("bag");
    draw();
    CHECK(find("Clear the line", &y, &x) && !find("Page up", &y, &x));
    CHECK(strstr(screen_row(23), "Find: bag") != NULL);
    CHECK(tam_tui_help(t) == 0); /* already open */
    CHECK(send("g").type == TAM_TUI_EVENT_REDRAW);
    CHECK(tam_tui_modal(t) == TAM_TUI_MODAL_PROMPT);
    IS_LINE("bag");
    send("s\x1a"); /* its undo is kept too */
    IS_LINE("");
    /* Only the X closes the Guide when clicking outside its content. */ 
    send("\x07");
    draw();
    click("Esc Cancel");
    CHECK(tam_tui_modal(t) == TAM_TUI_MODAL_HELP);
    CHECK(click("[X]").type == TAM_TUI_EVENT_REDRAW);
    CHECK(tam_tui_modal(t) == TAM_TUI_MODAL_PROMPT);
    send("\x07");
    tam_tui_dismiss(t);
    CHECK(tam_tui_modal(t) == TAM_TUI_MODAL_NONE);

    CHECK(tam_tui_confirm(t, "Delete it?", false) == 0);
    CHECK(send("g").type == TAM_TUI_EVENT_NONE); /* not shown yet */
    draw();
    CHECK(send("g").type == TAM_TUI_EVENT_REDRAW);
    draw();
    CHECK(find("The marked answer", &y, &x));
    CHECK(send("y").type == TAM_TUI_EVENT_NONE); /* answers nothing */
    CHECK(escape().type == TAM_TUI_EVENT_REDRAW);
    tam_tui_event_t ev = send("y");
    CHECK(ev.type == TAM_TUI_EVENT_ANSWER && ev.yes);

    send("\x05" "sor");
    draw();
    CHECK(send("\x07").type == TAM_TUI_EVENT_REDRAW);
    draw();
    CHECK(find("Narrow the list", &y, &x));
    CHECK(send("q").type == TAM_TUI_EVENT_REDRAW);
    CHECK(tam_tui_modal(t) == TAM_TUI_MODAL_MENU);
    CHECK(is_action(send("\r"), "sort"));
    tam_tui_close(t);
}

static void line_editor(void)
{
    open_screen(12, 70);
    prompt(NULL);
    CHECK(strstr(screen_row(11), " Find: ") != NULL);
    CHECK(strstr(screen_row(11), "Enter Keep  Esc Cancel") != NULL);
    CHECK(send("r").type == TAM_TUI_EVENT_CHANGE);
    send("ep");
    IS_LINE("rep");
    tam_tui_prompt_note(t, "1 of 5");
    draw();
    CHECK(strstr(screen_row(11), "1 of 5") != NULL);
    CHECK(strstr(screen_row(2), "notes.md") != NULL); /* the list stays */
    send("\t");
    IS_LINE("report.pdf");
    send("\x1a"); /* undo the completion, then the typing */
    IS_LINE("rep");
    send("\x1a");
    IS_LINE("");
    send("\x19\x19");
    IS_LINE("report.pdf");

    send("\x0b");
    IS_LINE("");
    send("one two");
    send("\x1b[H\x1b[1;5C!"); /* Home, Ctrl+Right */
    IS_LINE("one! two");
    send("\x1b[F\x1b,?"); /* End, Alt+, */
    IS_LINE("one! ?two");
    send("\x7f\x1b[3~"); /* Backspace, Delete */
    IS_LINE("one! wo");
    send("\x01z"); /* all selected, typed over */
    IS_LINE("z");
    send("\x0b" "ab\x1b[1;2D\x1b[1;2D"); /* select both with Shift+Left */
    send("\x03\x1b[F\x16");             /* copy, End, paste */
    IS_LINE("abab");
    send("\x01\x18"); /* cut all */
    IS_LINE("");
    send("\x16\x16");
    IS_LINE("abababab");

    /* Keys are text in a prompt, and a paste keeps to one line. */
    send("\x0bq s\x1b[200~a\nb\x1b[31m\x1b[201~");
    IS_LINE("q sa b [31m");

    send("\x0b" "draft\x1b[A");
    IS_LINE("beta");
    send("\x1b[A");
    IS_LINE("alpha");
    send("\x1b[A\x1b[B\x1b[B");
    IS_LINE("draft");

    /* Accents move and erase as one character. */
    send("\x0b" "e\xcc\x81x\x7f\x7f");
    IS_LINE("");

    /* Longer than a prompt holds: cut, between characters. */
    for (int i = 0; i < 3000; i++) send("\xc3\xa9");
    CHECK(strlen(tam_tui_prompt_text(t)) == TAM_TUI_PROMPT_MAX - 1);
    draw();
    send("\x0b" "kept");
    draw();

    tam_tui_event_t ev = send("\r");
    CHECK(ev.type == TAM_TUI_EVENT_SUBMIT && strcmp(ev.text, "kept") == 0);
    CHECK(tam_tui_modal(t) == TAM_TUI_MODAL_NONE);

    prompt("seed");
    IS_LINE("seed");
    CHECK(escape().type == TAM_TUI_EVENT_CANCEL);
    CHECK(tam_tui_modal(t) == TAM_TUI_MODAL_NONE);

    /* By mouse: place the cursor, paste, and both hints. */
    prompt("abcd");
    int y = 0, x = 0;
    CHECK(find("abcd", &y, &x));
    mouse(0, y, x + 2);
    send("-");
    IS_LINE("ab-cd");
    mouse(2, y, x); /* right click pastes, here the last copy */
    IS_LINE("ab-ababcd");
    draw();
    ev = click("Enter Keep");
    CHECK(ev.type == TAM_TUI_EVENT_SUBMIT && ev.clicked);
    prompt("x");
    CHECK(click("Esc Cancel").type == TAM_TUI_EVENT_CANCEL);

    /* Narrow: the line keeps its room. */
    tam_tui_close(t);
    open_screen(8, 24);
    prompt("abcdefghijklmnopqrstuvwxyz");
    CHECK(strstr(screen_row(7), "xyz") != NULL);
    tam_tui_close(t);
}

/* ---- Questions -------------------------------------------------------- */

static void ask(bool yes)
{
    CHECK(tam_tui_confirm(t, "Delete 2 marked files?", yes) == 0);
    draw();
}

static void questions(void)
{
    open_screen(12, 60);
    ask(false);
    CHECK(strstr(screen_row(11), "[ Yes ]  [>No<]") != NULL);
    /* Pasted text never answers. */
    CHECK(send("\x1b[200~y\r\x1b[201~").type == TAM_TUI_EVENT_NONE);
    CHECK(send("x q\x19").type == TAM_TUI_EVENT_NONE);
    CHECK(tam_tui_modal(t) == TAM_TUI_MODAL_CONFIRM);
    tam_tui_event_t ev = send("\r");
    CHECK(ev.type == TAM_TUI_EVENT_ANSWER && !ev.yes);
    ask(true);
    ev = send("\r");
    CHECK(ev.type == TAM_TUI_EVENT_ANSWER && ev.yes);
    ask(false);
    ev = send("y");
    CHECK(ev.type == TAM_TUI_EVENT_ANSWER && ev.yes);
    ask(true);
    ev = send("n");
    CHECK(ev.type == TAM_TUI_EVENT_ANSWER && !ev.yes);
    ask(true);
    CHECK(escape().type == TAM_TUI_EVENT_CANCEL);
    ask(false);
    ev = click("Yes");
    CHECK(ev.type == TAM_TUI_EVENT_ANSWER && ev.yes && ev.clicked);
    ask(false);
    ev = click("No<");
    CHECK(ev.type == TAM_TUI_EVENT_ANSWER && !ev.yes);
    ask(false);
    CHECK(mouse(0, 3, 3).type == TAM_TUI_EVENT_NONE);
    tam_tui_dismiss(t);

    /* Keys and clicks before the question shows do not answer it. */
    /* Tab and the arrows move the mark; Enter takes the one marked. */
    static const char *const moves[] = {"\t", "\033[C", "\033[D", "\033[A",
                                        "\033[B", "\033[Z"};
    for (size_t i = 0; i < sizeof(moves) / sizeof(moves[0]); i++) {
        CHECK(tam_tui_confirm(t, "Move it?", false) == 0);
        draw();
        CHECK(send(moves[i]).type == TAM_TUI_EVENT_REDRAW);
        draw();
        tam_tui_event_t moved = send("\r");
        CHECK(moved.type == TAM_TUI_EVENT_ANSWER && moved.yes);
    }
    CHECK(tam_tui_confirm(t, "Send it?", true) == 0);
    CHECK(send("y\r").type == TAM_TUI_EVENT_NONE);
    CHECK(mouse(0, 11, 50).type == TAM_TUI_EVENT_NONE);
    CHECK(tam_tui_modal(t) == TAM_TUI_MODAL_CONFIRM);
    tam_tui_close(t);
}

/* ---- Menus and help --------------------------------------------------- */

static void menus(void)
{
    open_screen(16, 60);
    tam_tui_menu_title(t, "notes.md");
    int y = 0, x = 0;
    CHECK(find("notes.md", &y, &x));
    CHECK(mouse(2, y, x).type == TAM_TUI_EVENT_FOCUS);
    CHECK(tam_tui_modal(t) == TAM_TUI_MODAL_MENU && list.current == 1);
    draw();
    CHECK(find(" notes.md ", &y, &x));
    CHECK(find("Type to narrow:", &y, &x));
    CHECK(find("Copy", &y, &x) && strstr(screen_row(y), "Ctrl+C") != NULL);
    CHECK(!find("Sort", &y, &x)); /* not a row's entry */
    tam_tui_event_t ev = click("Delete");
    CHECK(is_action(ev, "delete") && ev.clicked);
    CHECK(tam_tui_modal(t) == TAM_TUI_MODAL_NONE);

    /* Ctrl+E lists every action; typing narrows. */
    CHECK(send("\x05").type == TAM_TUI_EVENT_REDRAW);
    draw();
    CHECK(find("Commands", &y, &x));
    send("sor");
    draw();
    CHECK(find("Sort", &y, &x) && !find("Delete", &y, &x));
    CHECK(is_action(send("\r"), "sort"));

    send("\x05" "zzzz");
    draw();
    CHECK(send("\r").type == TAM_TUI_EVENT_NONE);
    send("\x7f\x7f\x7f\x7f");
    draw();
    send("\x1b[B");
    CHECK(send("\r").type == TAM_TUI_EVENT_ACTION);

    /* Choosing Help opens it. */
    send("\x05" "help");
    CHECK(send("\r").type == TAM_TUI_EVENT_REDRAW);
    CHECK(tam_tui_modal(t) == TAM_TUI_MODAL_HELP);
    draw();
    CHECK(find("Guide", &y, &x));
    CHECK(send("\x1b[F").type == TAM_TUI_EVENT_REDRAW);
    draw();
    CHECK(find("Bottom", &y, &x));
    CHECK(send("q").type == TAM_TUI_EVENT_CANCEL);

    CHECK(send("\x07").type == TAM_TUI_EVENT_REDRAW);
    draw();
    mouse(65, 5, 30);
    draw();
    CHECK(send("\x07").type == TAM_TUI_EVENT_CANCEL);

    /* A click outside a box closes it; one on its edge does not. */
    send("\x05");
    draw();
    CHECK(find("Type to narrow:", &y, &x));
    CHECK(mouse(0, y, x).type == TAM_TUI_EVENT_NONE);
    CHECK(mouse(0, 1, 0).type == TAM_TUI_EVENT_CANCEL);

    /* The smallest window the library draws in. */
    tam_tui_close(t);
    open_screen(5, 20);
    send("\x05");
    draw();
    send("\x1b[B\x1b[B");
    draw();
    CHECK(escape().type == TAM_TUI_EVENT_CANCEL);
    tam_tui_close(t);
}

/* ---- Anything at all --------------------------------------------------- */

static void random_input(void)
{
    static const char *const pieces[] = {
        "a", " ", "y", "g", "\r", "\t", "\x05", "\x07", "\x06", "\x01",
        "\x0b", "\x16", "\x1a", "\x19", "\x03", "\x18", "\x7f", "\x1b",
        "\x1b[", "A", "B", "C", "D", "~", "5", "\x1b[200~", "\x1b[201~",
        "\x1b[<0;", "\x1b[<2;", "\x1b[<65;", "9;4M", "30;8M", "2;12M",
        "\xc3", "\xa9", "\xe2\x80", "\x00"};
    size_t n = sizeof(pieces) / sizeof(pieces[0]);
    uint32_t seed = 1;
    open_screen(12, 40);
    for (int i = 0; i < 40000; i++) {
        seed = seed * 1103515245u + 12345u;
        const char *p = pieces[(seed >> 16) % n];
        send_n(p, *p != '\0' ? strlen(p) : 1);
        if (i % 7 == 0) draw();
        if (i % 911 == 0) prompt("seed");
        if (i % 1301 == 0) ask(false);
        if (i % 1700 == 0) tam_tui_resize(t, 3 + (int)(seed % 20),
                                          5 + (int)((seed >> 8) % 70));
    }
    CHECK(list.current < NAMES);
    tam_tui_close(t);
}

/* ---- Rows that stay ---------------------------------------------------- */

static void fixed_rows(void)
{
    open_screen(6, 60); /* four rows for six names */
    list.fixed = 1;
    list.current = NAMES - 1;
    draw();
    int y = 0, x = 0;
    CHECK(find("drafts/", &y, &x) && y == 1 && list.page == 3);
    CHECK(find("budget.csv", &y, &x) && y == 2);
    CHECK(find("> zz", &y, &x) && y == 4 && !find("notes.md", &y, &x));
    CHECK(mouse(64, 3, 4).type == TAM_TUI_EVENT_SCROLL);
    draw();
    CHECK(find("drafts/", &y, &x) && y == 1);
    CHECK(find("notes.md", &y, &x) && y == 2 && list.current == 3);
    /* Choosing it leaves the others where they are, and clicks find rows. */
    list.top = 3;
    list.current = 0;
    draw();
    CHECK(find("> drafts/", &y, &x) && find("budget.csv", &y, &x) && y == 2);
    CHECK(click("photo.jpg").index == 4);
    draw();
    CHECK(click("drafts/").index == 0 && list.current == 0);
    /* The wheel does not move the choice off a row that stays. */
    draw();
    mouse(64, 3, 4);
    CHECK(list.current == 0);
    /* More of them than there are rows. */
    list.fixed = NAMES + 5;
    draw();
    list.fixed = 0;
    draw();
    CHECK(list.page == 4);
    tam_tui_close(t);
}

/* ---- The pointer ------------------------------------------------------- */

static void pointer(void)
{
    open_screen(12, 60);
    int y = 0, x = 0;
    CHECK(find("report.pdf", &y, &x));
    /* 35: motion with no button. Nothing until the program asks. */
    CHECK(mouse(35, y, x).type == TAM_TUI_EVENT_NONE && list.current == 0);
    CHECK(tam_tui_hover(NULL, true) == -1);
    CHECK(tam_tui_hover(t, true) == 0);
    tam_tui_event_t ev = mouse(35, y, x);
    CHECK(ev.type == TAM_TUI_EVENT_HOVER && !ev.clicked && ev.index == 2);
    CHECK(ev.target == &list && list.current == 2);
    draw();
    /* Once for a row, however the pointer moves along it. */
    CHECK(mouse(35, y, x + 3).type == TAM_TUI_EVENT_NONE);
    /* A key moves the row away; the resting pointer does not take it back. */
    tam_tui_list_move(&list, NAMES, 1);
    draw();
    CHECK(list.current == 3 && mouse(35, y, x).type == TAM_TUI_EVENT_NONE);
    /* Off the rows and on again counts, and a drag does not. */
    CHECK(mouse(35, 0, 0).type == TAM_TUI_EVENT_NONE);
    CHECK(mouse(32, y, x).type == TAM_TUI_EVENT_NONE);
    CHECK(mouse(35, y, x).type == TAM_TUI_EVENT_HOVER && list.current == 2);
    draw();
    /* So one click opens the row under the pointer. */
    ev = mouse(0, y, x);
    CHECK(is_action(ev, "open") && ev.clicked && ev.target == &list);
    /* Not while something is in front. */
    CHECK(tam_tui_menu(t, true) == 0);
    draw();
    CHECK(mouse(35, 2, 2).type == TAM_TUI_EVENT_NONE && list.current == 2);
    tam_tui_dismiss(t);
    draw();

    /* A view takes it too. */
    static tam_tui_view_t view;
    const tam_tui_view_model_t none = {.count = count, .line = blank_line};
    tam_tui_frame_begin(t);
    tam_tui_view_draw(t, tam_tui_body(t), &view, &none);
    CHECK(tam_tui_frame_end(t) == 0);
    ev = mouse(35, 3, 3);
    CHECK(ev.type == TAM_TUI_EVENT_HOVER && ev.target == &view);
    CHECK(mouse(35, 5, 9).type == TAM_TUI_EVENT_NONE);

    CHECK(tam_tui_hover(t, false) == 0);
    draw();
    CHECK(mouse(35, 1, 1).type == TAM_TUI_EVENT_NONE);
    tam_tui_close(t);
}

/* ---- On a terminal ---------------------------------------------------- */

static size_t drain(int fd, char *buf, size_t cap)
{
    size_t n = 0;
    struct pollfd p = {fd, POLLIN, 0};
    while (n < cap - 1 && poll(&p, 1, 50) > 0) {
        ssize_t got = read(fd, buf + n, cap - 1 - n);
        if (got <= 0) break;
        n += (size_t)got;
    }
    buf[n] = '\0';
    return n;
}

static void on_a_pty(void)
{
    int master = posix_openpt(O_RDWR | O_NOCTTY);
    CHECK(master >= 0 && grantpt(master) == 0 && unlockpt(master) == 0);
    int slave = open(ptsname(master), O_RDWR | O_NOCTTY);
    CHECK(slave >= 0);
    struct winsize size = {.ws_row = 12, .ws_col = 40};
    CHECK(ioctl(slave, TIOCSWINSZ, &size) == 0);
    struct termios before, after;
    CHECK(tcgetattr(slave, &before) == 0);

    tam_tty_t tty;
    CHECK(tam_tty_open(&tty, slave, slave) == 0);
    const tam_tui_options_t o = {.tty = &tty};
    t = tam_tui_open(&o);
    CHECK(t != NULL);
    tam_tui_use(t, actions, "browse");
    static char buf[1 << 16];
    memset(&list, 0, sizeof(list));
    draw();
    drain(master, buf, sizeof(buf));
    CHECK(strstr(buf, "\x1b[?1000h") != NULL && tty.mouse_on);

    size.ws_row = 20;
    size.ws_col = 70;
    CHECK(ioctl(slave, TIOCSWINSZ, &size) == 0);
    int rows = 0, cols = 0;
    CHECK(tam_tty_size(&tty, &rows, &cols) == 0);
    CHECK(tam_tui_resize(t, rows, cols) == 0);
    CHECK(tam_tui_screen(t).rows == 20 && tam_tui_screen(t).cols == 70);
    draw();
    CHECK(drain(master, buf, sizeof(buf)) > 0);

    CHECK(strstr(buf, "\x1b[?1003h") == NULL && tam_tui_hover(t, true) == 0);
    drain(master, buf, sizeof(buf));
    CHECK(strstr(buf, "\x1b[?1003h") != NULL && tty.mouse_motion);
    CHECK(tam_tui_suspend(t) == 0);
    drain(master, buf, sizeof(buf));
    CHECK(strstr(buf, "\x1b[?1000l") != NULL);
    CHECK(strstr(buf, "\x1b[?1003l") != NULL && !tty.mouse_motion);
    CHECK(tam_tui_hover(t, false) == -1);
    CHECK(tcgetattr(slave, &after) == 0);
    CHECK(after.c_lflag == before.c_lflag && after.c_iflag == before.c_iflag);
    CHECK(tam_tui_resume(t) == 0);
    CHECK(tty.raw && tty.mouse_on && tty.paste_on && tty.mouse_motion);
    draw();
    CHECK(drain(master, buf, sizeof(buf)) > 100);

    /* What is copied in a prompt goes to the terminal's clipboard. */
    prompt("hello");
    drain(master, buf, sizeof(buf));
    send("\x03");
    drain(master, buf, sizeof(buf));
    CHECK(strstr(buf, "\x1b]52;c;aGVsbG8=") != NULL);

    tam_tui_close(t);
    drain(master, buf, sizeof(buf));
    CHECK(tcgetattr(slave, &after) == 0);
    CHECK(after.c_lflag == before.c_lflag && after.c_iflag == before.c_iflag &&
          after.c_oflag == before.c_oflag);
    CHECK(strstr(buf, "\x1b[?1003l") != NULL && !tty.mouse_motion);
    CHECK(!tty.raw && !tty.mouse_on && !tty.paste_on && !tty.alt_screen &&
          !tty.cursor_hidden);

    /* A program may leave the mouse alone. */
    CHECK(tam_tty_open(&tty, slave, slave) == 0);
    const tam_tui_options_t quiet = {.tty = &tty, .no_mouse = true};
    t = tam_tui_open(&quiet);
    CHECK(t != NULL && !tty.mouse_on);
    CHECK(tam_tui_hover(t, true) == 0 && !tty.mouse_on && !tty.mouse_motion);
    tam_tui_close(t);
    close(slave);
    close(master);
}

static bool command_text(const char *line)
{
    return strchr(line, ' ') != NULL;
}

static void editor_input(void)
{
    t = tam_tui_open(&(tam_tui_options_t){
        .rows = 16, .cols = 80, .editor_input = true, .ctrl_backspace = true,
    });
    CHECK(t != NULL);
    tam_tui_use(t, actions, "browse");
    draw();
    tam_tui_event_t ev;
    const char *paste = "\x1b[200~gq\x1b[201~";
    CHECK(tam_tui_feed(t, paste, strlen(paste)) == (int)strlen(paste));
    CHECK(tam_tui_next(t, &ev) == 1 && ev.type == TAM_TUI_EVENT_PASTE_BEGIN);
    CHECK(tam_tui_next(t, &ev) == 1 && ev.type == TAM_TUI_EVENT_PASTE &&
          ev.len == 2 && memcmp(ev.text, "gq", 2) == 0);
    CHECK(tam_tui_next(t, &ev) == 1 && ev.type == TAM_TUI_EVENT_PASTE_END);
    ev = mouse(32, 3, 8);
    CHECK(ev.type == TAM_TUI_EVENT_MOUSE && ev.key.motion);
    tam_tui_capture_key(t);
    ev = send("\x08");
    CHECK(ev.type == TAM_TUI_EVENT_KEY && ev.key.type == TAM_KEY_BACKSPACE &&
          ev.key.mods == TAM_MOD_CTRL);

    CHECK(tam_tui_confirm_all(t, "Replace?") == 0);
    CHECK(send("a").type == TAM_TUI_EVENT_NONE);
    draw();
    CHECK(send("\x1b[200~a\x1b[201~").type == TAM_TUI_EVENT_NONE);
    ev = click("All");
    CHECK(ev.type == TAM_TUI_EVENT_ANSWER && ev.yes && strcmp(ev.action, "all") == 0);

    CHECK(tam_tui_command_menu(t, command_text, NULL) == 0);
    send("copy argument");
    ev = send("\r");
    CHECK(ev.type == TAM_TUI_EVENT_SUBMIT && strcmp(ev.text, "copy argument") == 0);
    tam_tui_close(t);
}

static void guide_open_test(void)
{
    char dir[] = "/tmp/libtam-guide-XXXXXX";
    CHECK(mkdtemp(dir) != NULL);
    char stub[256], logf[256];
    snprintf(stub, sizeof(stub), "%s/tam-stub", dir);
    snprintf(logf, sizeof(logf), "%s/args.txt", dir);
    FILE *f = fopen(stub, "w");
    CHECK(f != NULL);
    fprintf(f, "#!/bin/sh\nprintf '%%s\\n' \"$@\" > \"%s\"\necho OfflineArticle\n", logf);
    fclose(f);
    CHECK(chmod(stub, 0755) == 0);

    setenv("TAM_GUIDE_BIN", stub, 1);
    open_screen(24, 80);
    /* Default page derives from the actions table program name. */
    CHECK(tam_tui_guide_page(t) != NULL &&
          strcmp(tam_tui_guide_page(t), "demo") == 0);
    tam_tui_guide_set(t, "tam-file");
    CHECK(strcmp(tam_tui_guide_page(t), "tam-file") == 0);

    tam_tui_guide_context(t, "Browsing files",
                          "Open a folder to look inside it. Mark files to work "
                          "on several at once.");
    CHECK(send("g").type == TAM_TUI_EVENT_REDRAW);
    draw();
    {
        int row, col;
        CHECK(find("Guide  Browsing files", &row, &col));
        CHECK(find("Open a folder to look inside it.", &row, &col));
    }
    /* Read a page inside the modal, preserving the search. */
    CHECK(tam_tui_modal(t) == TAM_TUI_MODAL_HELP);
    draw();
    int y, x;
    send("/g"); draw();
    CHECK(find("Find: g", &y, &x));
    CHECK(send("\r").type == TAM_TUI_EVENT_REDRAW);
    draw();
    CHECK(find("OfflineArticle", &y, &x));
    escape(); draw();
    CHECK(find("Find: g", &y, &x));
    CHECK(click("[X]").type == TAM_TUI_EVENT_CANCEL);

    f = fopen(logf, "r");
    CHECK(f != NULL);
    char got[128] = {0};
    size_t n = fread(got, 1, sizeof(got) - 1, f);
    fclose(f);
    CHECK(n > 0 && strcmp(got, "show\n--pipe\nhelp/programs/tam-file.html\n") == 0);

    /* Missing binary keeps modal open with error notice cleanly. */
    setenv("TAM_GUIDE_BIN", "/nonexistent/tam-missing-bin", 1);
    CHECK(send("g").type == TAM_TUI_EVENT_REDRAW);
    draw();
    CHECK(send("\r").type == TAM_TUI_EVENT_REDRAW);
    CHECK(tam_tui_modal(t) == TAM_TUI_MODAL_HELP);
    CHECK(send("q").type == TAM_TUI_EVENT_CANCEL);
    CHECK(tam_tui_modal(t) == TAM_TUI_MODAL_NONE);

    /* Disabling guide page lets Enter close help immediately. */
    tam_tui_guide_set(t, NULL);
    CHECK(tam_tui_guide_page(t) == NULL);
    CHECK(send("g").type == TAM_TUI_EVENT_REDRAW);
    CHECK(send("\r").type == TAM_TUI_EVENT_CANCEL);
    CHECK(tam_tui_modal(t) == TAM_TUI_MODAL_NONE);

    unsetenv("TAM_GUIDE_BIN");
    unlink(stub);
    unlink(logf);
    rmdir(dir);
    tam_tui_close(t);
}

int main(void)
{
    unsetenv("NO_COLOR");
    actions = make_actions(false, NULL, 0);
    every_action_by_key();
    hints_and_binds();
    user_keys();
    clicks();
    fixed_rows();
    pointer();
    help_over();
    guide_open_test();
    line_editor();
    questions();
    menus();
    random_input();
    editor_input();
    on_a_pty();
    tam_tui_actions_free(actions);
    CHECK_DONE("test_tui_input");
}
