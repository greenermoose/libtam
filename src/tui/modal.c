/* SPDX-License-Identifier: GPL-3.0-or-later */
/* What goes in front of the program's frame: a prompt or a question on the
 * bottom row, a menu or the help in a box. */
#include "internal.h"
#include "tam_guide.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#define ITEMS_MAX 128
#define BOX_COLS 46
#define WHEEL_ROWS 3

typedef struct {
    const char *id, *title;
    char        key[64], display[256];
} item_t;

struct tui_modal {
    tam_tui_modal_t kind;
    tui_modal_t    *under; /* what the help covers, or NULL */
    bool            drawn; /* it has been on the screen */
    char            label[256]; /* prompt label, question or menu title */

    /* Prompt. */
    tui_field_t field;
    char        submit[32];
    char        note[64];
    const char *const *history;
    size_t      nhistory, at_history;
    char        draft[TAM_TUI_PROMPT_MAX + 1];
    bool (*complete)(void *ctx, const char *text, char *out, size_t cap);
    bool (*complete_step)(void *ctx, const char *text, int direction,
                           char *out, size_t cap);
    void       *ctx;
    char        completed[TAM_TUI_PROMPT_MAX + 1];
    int         field_col, field_skip; /* as last drawn */

    /* Question. */
    bool default_yes;
    bool allow_all, all_selected;

    /* Menu and help. */
    item_t         items[ITEMS_MAX];
    size_t         nitems;
    size_t         shown[ITEMS_MAX]; /* those the filter leaves */
    size_t         nshown;
    char           filter[TAM_TUI_PROMPT_MAX + 1];
    bool (*accept_text)(const char *line);
    tam_tui_list_t list;
    tam_tui_view_t view;
    bool searching;
    char *page;
    const char **lines;
    size_t nlines, cap;
    tam_tui_view_t prior;
    char           line[256]; /* one line of help */
    char            intro[2304]; /* the first steps, wrapped */
};

tam_tui_modal_t tam_tui_modal(const tam_tui_t *t)
{
    return t != NULL && t->modal != NULL ? t->modal->kind : TAM_TUI_MODAL_NONE;
}

void tui_modal_free(tam_tui_t *t)
{
    while (t->modal != NULL) {
        tui_modal_t *under = t->modal->under;
        tui_field_free(&t->modal->field);
        free(t->modal->page);
        free(t->modal->lines);
        free(t->modal);
        t->modal = under;
    }
}

void tam_tui_dismiss(tam_tui_t *t)
{
    if (t != NULL) tui_modal_free(t);
}

static tui_modal_t *open_modal(tam_tui_t *t, tam_tui_modal_t kind,
                               const char *label)
{
    if (t == NULL) {
        errno = EINVAL;
        return NULL;
    }
    tui_modal_t *m = calloc(1, sizeof(*m));
    if (m == NULL) return NULL;
    m->kind = kind;
    snprintf(m->label, sizeof(m->label), "%s", label != NULL ? label : "");
    tui_modal_free(t);
    t->modal = m;
    t->press.first[0] = '\0';
    return m;
}

int tam_tui_prompt(tam_tui_t *t, const tam_tui_prompt_options_t *options)
{
    if (options == NULL) {
        errno = EINVAL;
        return -1;
    }
    tui_modal_t *m = open_modal(t, TAM_TUI_MODAL_PROMPT, options->label);
    if (m == NULL) return -1;
    snprintf(m->submit, sizeof(m->submit), "%s",
             options->submit != NULL ? options->submit : "OK");
    m->history = options->history;
    m->nhistory = m->at_history = options->history ? options->nhistory : 0;
    m->complete = options->complete;
    m->complete_step = options->complete_step;
    m->ctx = options->ctx;
    if (options->max_bytes <= TAM_TUI_PROMPT_MAX)
        m->field.limit = options->max_bytes;
    tui_field_set(&m->field, options->initial);
    return 0;
}

/* The prompt, also while the help covers it. */
static tui_modal_t *open_prompt(const tam_tui_t *t)
{
    tui_modal_t *m = t != NULL ? t->modal : NULL;
    if (m != NULL && m->under != NULL) m = m->under;
    return m != NULL && m->kind == TAM_TUI_MODAL_PROMPT ? m : NULL;
}

const char *tam_tui_prompt_text(const tam_tui_t *t)
{
    const tui_modal_t *m = open_prompt(t);
    return m != NULL ? m->field.text : "";
}

void tam_tui_prompt_note(tam_tui_t *t, const char *note)
{
    tui_modal_t *m = open_prompt(t);
    if (m != NULL)
        snprintf(m->note, sizeof(m->note), "%s", note != NULL ? note : "");
}

int tam_tui_confirm(tam_tui_t *t, const char *question, bool default_yes)
{
    tui_modal_t *m = open_modal(t, TAM_TUI_MODAL_CONFIRM, question);
    if (m == NULL) return -1;
    m->default_yes = default_yes;
    return 0;
}

int tam_tui_confirm_all(tam_tui_t *t, const char *question)
{
    if (tam_tui_confirm(t, question, false) < 0) return -1;
    t->modal->allow_all = true;
    return 0;
}

void tam_tui_clipboard(tam_tui_t *t, char *(*get)(void *, size_t *),
                        void (*set)(void *, const char *, size_t), void *ctx)
{
    if (t == NULL) return;
    t->clipboard_get = get;
    t->clipboard_set = set;
    t->clipboard_ctx = ctx;
}

/* ---- Menu and help ---------------------------------------------------- */

static char lower(char c)
{
    return c >= 'A' && c <= 'Z' ? (char)(c - 'A' + 'a') : c;
}

static bool contains(const char *text, const char *part)
{
    if (*part == '\0') return true;
    for (; *text != '\0'; text++) {
        size_t i = 0;
        while (part[i] != '\0' && lower(text[i]) == lower(part[i])) i++;
        if (part[i] == '\0') return true;
    }
    return false;
}

static void narrow(tui_modal_t *m)
{
    m->nshown = 0;
    for (size_t i = 0; i < m->nitems; i++)
        if (contains(m->items[i].title, m->filter) ||
            contains(m->items[i].id, m->filter))
            m->shown[m->nshown++] = i;
    m->list.current = m->list.top = 0;
}

static void collect(const tam_tui_t *t, tui_modal_t *m, bool menu,
                    bool all)
{
    const tam_tui_action_t *list[ITEMS_MAX];
    size_t n = tam_tui_actions_list(t->actions, t->view, list, ITEMS_MAX);
    /* Menu entries first, then, for the commands, all the others. */
    for (int pass = 0; pass < 2; pass++) {
        for (size_t i = 0; i < n; i++) {
            bool in_menu = (list[i]->flags & TAM_TUI_MENU) != 0;
            if (menu && (pass == 0) != in_menu) continue;
            if (!menu && pass == 1) continue;
            if (!all && !in_menu) continue;
            if (menu && (strcmp(list[i]->id, "commands") == 0 ||
                         strcmp(list[i]->id, "cancel") == 0))
                continue;
            item_t *item = &m->items[m->nitems++];
            item->id = list[i]->id;
            item->title = list[i]->title;
            char key[TUI_PENDING];
            if (tam_tui_actions_key(t->actions, t->view, list[i]->id, key,
                                    sizeof(key)))
                snprintf(item->key, sizeof(item->key), "%.63s", key);
        }
    }
}

int tam_tui_menu(tam_tui_t *t, bool all)
{
    tui_modal_t *m = open_modal(t, TAM_TUI_MODAL_MENU, "");
    if (m == NULL) return -1;
    snprintf(m->label, sizeof(m->label), "%s",
             all ? "Commands" : t->menu_title[0] ? t->menu_title : "Menu");
    collect(t, m, true, all);
    narrow(m);
    return 0;
}

int tam_tui_command_menu(tam_tui_t *t,
                         bool (*accept_text)(const char *line),
                         const tam_tui_prompt_options_t *editing)
{
    if (tam_tui_menu(t, true) < 0) return -1;
    t->modal->accept_text = accept_text;
    if (editing != NULL) {
        t->modal->complete_step = editing->complete_step;
        t->modal->ctx = editing->ctx;
        if (editing->max_bytes <= TAM_TUI_PROMPT_MAX)
            t->modal->field.limit = editing->max_bytes;
    }
    return 0;
}

void tam_tui_menu_title(tam_tui_t *t, const char *title)
{
    if (t != NULL)
        snprintf(t->menu_title, sizeof(t->menu_title), "%s",
                 title != NULL ? title : "");
}

/* The keys of what the help covers. They are fixed, so not in the table. */
typedef struct {
    const char *key, *title;
} fixed_key_t;

static const fixed_key_t prompt_keys[] = {
    {"Enter", "Accept"},
    {"Escape", "Cancel"},
    {"Up", "Earlier text"},
    {"Down", "Later text"},
    {"Tab", "Complete"},
    {"Ctrl+Left", "Word left"},
    {"Ctrl+Right", "Word right"},
    {"Ctrl+A", "Select all"},
    {"Ctrl+C", "Copy"},
    {"Ctrl+X", "Cut"},
    {"Ctrl+V", "Paste"},
    {"Ctrl+Z", "Undo"},
    {"Ctrl+Y", "Redo"},
    {"Ctrl+K", "Clear the line"},
    {"Ctrl+G", "Guide"},
};

static const fixed_key_t question_keys[] = {
    {"y", "Yes"},
    {"n", "No"},
    {"Tab", "Mark the other answer (arrows too)"},
    {"Enter", "The marked answer"},
    {"Escape", "Cancel"},
    {"g", "Guide"},
};

static const fixed_key_t menu_keys[] = {
    {"Letters", "Narrow the list"},
    {"Up", "Up"},
    {"Down", "Down"},
    {"PageUp", "Page up"},
    {"PageDown", "Page down"},
    {"Enter", "Choose"},
    {"Escape", "Close"},
    {"Ctrl+G", "Guide"},
};

static void collect_fixed(tui_modal_t *m, const fixed_key_t *keys, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        /* Not every prompt has history or completion. */
        if (keys == prompt_keys &&
            ((m->under->nhistory == 0 && (strcmp(keys[i].key, "Up") == 0 ||
                                          strcmp(keys[i].key, "Down") == 0)) ||
             (m->under->complete == NULL && strcmp(keys[i].key, "Tab") == 0)))
            continue;
        item_t *item = &m->items[m->nitems++];
        item->id = "";
        item->title = keys[i].title;
        snprintf(item->key, sizeof(item->key), "%s", keys[i].key);
    }
}

#define FIXED(m, keys) collect_fixed(m, keys, sizeof(keys) / sizeof((keys)[0]))

void tam_tui_guide_set(tam_tui_t *t, const char *page)
{
    if (t == NULL) return;
    t->guide_set = true;
    if (page == NULL || page[0] == '\0')
        t->guide_page[0] = '\0';
    else
        snprintf(t->guide_page, sizeof(t->guide_page), "%s", page);
}

void tam_tui_guide_context(tam_tui_t *t, const char *context,
                           const char *intro)
{
    if (t == NULL) return;
    snprintf(t->guide_context, sizeof(t->guide_context), "%s",
             context ? context : "");
    snprintf(t->guide_intro, sizeof(t->guide_intro), "%s", intro ? intro : "");
}

const char *tam_tui_guide_page(const tam_tui_t *t)
{
    if (t == NULL) return NULL;
    if (t->guide_set)
        return t->guide_page[0] != '\0' ? t->guide_page : NULL;
    const char *prog = tui_actions_program(t->actions);
    return (prog != NULL && prog[0] != '\0') ? prog : NULL;
}

static bool can_open_guide(const tam_tui_t *t)
{
    if (tam_tui_guide_page(t) == NULL) return false;
    if (t != NULL && t->tty != NULL) return true;
    const char *bin = getenv("TAM_GUIDE_BIN");
    return bin != NULL && bin[0] != '\0';
}

int tam_tui_guide_open(tam_tui_t *t, const char *page)
{
    const char *target = (page != NULL && page[0] != '\0')
                             ? page
                             : tam_tui_guide_page(t);
    if (target == NULL || target[0] == '\0') {
        errno = ENOENT;
        return -1;
    }
    const char *bin = getenv("TAM_GUIDE_BIN");
    if (bin == NULL || bin[0] == '\0') {
        if (t != NULL && t->tty == NULL) {
            errno = ENOTTY;
            return -1;
        }
        bin = "tam";
    }

    bool resumed = false;
    if (t != NULL && t->tty != NULL) {
        if (tam_tui_suspend(t) < 0) return -1;
        resumed = true;
    }
    pid_t pid = fork();
    if (pid < 0) {
        int saved = errno;
        if (resumed) (void)tam_tui_resume(t);
        errno = saved;
        return -1;
    }
    if (pid == 0) {
        char *argv[] = {(char *)bin, "show", "--tui", (char *)target, NULL};
        execvp(bin, argv);
        _exit(127);
    }
    int status = 0;
    while (waitpid(pid, &status, 0) < 0) {
        if (errno != EINTR) {
            int saved = errno;
            if (resumed) (void)tam_tui_resume(t);
            errno = saved;
            return -1;
        }
    }
    if (resumed) (void)tam_tui_resume(t);
    if (WIFEXITED(status) && WEXITSTATUS(status) == 0) return 0;
    errno = (WIFEXITED(status) && WEXITSTATUS(status) == 127) ? ENOENT : EIO;
    return -1;
}

int tam_tui_help(tam_tui_t *t)
{
    if (tam_tui_modal(t) == TAM_TUI_MODAL_HELP) return 0;
    /* A prompt, question or menu waits underneath, as it was left. */
    tui_modal_t *under = t != NULL ? t->modal : NULL;
    if (under != NULL) t->modal = NULL;
    tui_modal_t *m = open_modal(t, TAM_TUI_MODAL_HELP, "Guide");
    if (m == NULL) {
        if (under != NULL) t->modal = under;
        return -1;
    }
    m->under = under;
    switch (under != NULL ? under->kind : TAM_TUI_MODAL_NONE) {
    case TAM_TUI_MODAL_PROMPT:
        FIXED(m, prompt_keys);
        break;
    case TAM_TUI_MODAL_CONFIRM:
        FIXED(m, question_keys);
        break;
    case TAM_TUI_MODAL_MENU:
        FIXED(m, menu_keys);
        break;
    default:
        collect(t, m, false, true);
        break;
    }
    return 0;
}

/* ---- Buttons ---------------------------------------------------------- */

/* One button from `col`; returns the columns used. */
static int button(tam_tui_t *t, tam_tui_rect_t area, int row, int col,
                  const char *label, bool current, int role,
                  tui_region_t region)
{
    int x = col;
    x += tam_tui_put(t, area, row, x, current ? "[>" : "[ ", TAM_TUI_NUL, role);
    x += tam_tui_put(t, area, row, x, label, TAM_TUI_NUL, role);
    x += tam_tui_put(t, area, row, x, current ? "<]" : " ]", TAM_TUI_NUL, role);
    if (x > col) {
        region.at = (tam_tui_rect_t){area.row + row, area.col + col, 1,
                                     x - col};
        tui_region(t, region);
    }
    return x - col;
}

int tam_tui_buttons(tam_tui_t *t, tam_tui_rect_t area, int row,
                    const tam_tui_button_t *buttons, size_t count,
                    size_t current)
{
    if (t == NULL || buttons == NULL) return 0;
    int x = 0;
    for (size_t i = 0; i < count; i++) {
        if (i > 0) x += 2;
        x += button(t, area, row, x, buttons[i].label, i == current,
                    i == current ? TAM_TUI_ROLE_CURRENT : TAM_TUI_ROLE_TEXT,
                    (tui_region_t){.kind = TAM_TUI_HIT_ACTION,
                                   .action = buttons[i].action});
    }
    return x < area.cols ? x : area.cols;
}

/* ---- Drawing ---------------------------------------------------------- */

typedef struct {
    size_t from, to;
} selection_t;

static int selected_role(const void *ctx, size_t offset)
{
    const selection_t *s = ctx;
    return offset >= s->from && offset < s->to ? TAM_TUI_ROLE_CURRENT
                                               : TAM_TUI_ROLE_STATUS;
}

/* A clickable word on the right of the bottom row. */
static void hint(tam_tui_t *t, tam_tui_rect_t row, int col, const char *text,
                 const char *action)
{
    int w = tam_tui_put(t, row, 0, col, text, TAM_TUI_NUL,
                        TAM_TUI_ROLE_STATUS);
    if (w > 0)
        tui_region(t, (tui_region_t){.at = {row.row, row.col + col, 1, w},
                                     .kind = TAM_TUI_HIT_ACTION,
                                     .action = action});
}

static void draw_prompt(tam_tui_t *t, tui_modal_t *m, tam_tui_rect_t row)
{
    char submit[48];
    snprintf(submit, sizeof(submit), "Enter %s", m->submit);
    static const char cancel[] = "Esc Cancel";
    int sw = tui_width(submit, TAM_TUI_NUL, t->ascii);
    int cw = (int)strlen(cancel);
    int nw = tui_width(m->note, TAM_TUI_NUL, t->ascii);

    /* The line comes first: the note and then the hints give way. */
    int hints = sw + 2 + cw + 2, note = nw > 0 ? nw + 3 : 0;
    int label = tui_width(m->label, TAM_TUI_NUL, t->ascii);
    int start = 1 + (label > 0 ? label + 2 : 0);
    if (start > row.cols / 2) start = row.cols / 2;
    if (row.cols - start - note - hints < 12) note = 0;
    if (row.cols - start - hints < 12) hints = 0;
    int width = row.cols - start - note - hints - 1;
    if (width < 1) width = 1;

    if (m->label[0] != '\0') {
        tam_tui_rect_t head = {row.row, row.col, 1, start};
        int w = tam_tui_put(t, head, 0, 1, m->label, TAM_TUI_NUL,
                            TAM_TUI_ROLE_STATUS);
        tam_tui_put(t, head, 0, 1 + w, ":", 1, TAM_TUI_ROLE_STATUS);
    }

    const tui_field_t *f = &m->field;
    int before = tui_width(f->text, f->cur, t->ascii);
    int skip = before < width ? 0 : before - width + 1;
    tam_tui_rect_t line = {row.row, row.col + start, 1, width};
    selection_t sel = {f->cur < f->anchor ? f->cur : f->anchor,
                       f->cur < f->anchor ? f->anchor : f->cur};
    tui_draw(t, line, 0, 0, f->text, f->len, skip, TAM_TUI_ROLE_STATUS,
             selected_role, &sel, false);
    tam_tui_cursor(t, line, 0, before - skip);
    m->field_col = line.col;
    m->field_skip = skip;
    tui_region(t, (tui_region_t){.at = line, .kind = TAM_TUI_HIT_NONE});

    if (note > 0)
        tam_tui_put(t, row, 0, start + width + 2, m->note, TAM_TUI_NUL,
                    TAM_TUI_ROLE_DIM);
    if (hints > 0) {
        hint(t, row, row.cols - hints + 1, submit, "submit");
        hint(t, row, row.cols - cw - 1, cancel, "cancel");
    }
}

static void draw_confirm(tam_tui_t *t, tui_modal_t *m, tam_tui_rect_t row)
{
    /* "[>Yes<]  [ No ]" at the right, the question in what is left. */
    int gap = m->allow_all && row.cols < 25 ? 0 : 2;
    int buttons = 7 + gap + 6 + (m->allow_all ? gap + 7 : 0);
    int at = row.cols - buttons - 1;
    if (at < 0) at = 0;
    tam_tui_rect_t question = {row.row, row.col, 1, at > 1 ? at - 1 : 0};
    tui_draw(t, question, 0, 1, m->label, TAM_TUI_NUL, 0,
             TAM_TUI_ROLE_WARNING, NULL, NULL, true);
    int x = at;
    x += button(t, row, 0, x, "Yes", m->default_yes,
                m->default_yes ? TAM_TUI_ROLE_CURRENT : TAM_TUI_ROLE_STATUS,
                (tui_region_t){.kind = TAM_TUI_HIT_ACTION, .action = "yes"});
    bool no = !m->default_yes && !m->all_selected;
    x += gap;
    x += button(t, row, 0, x, "No", no,
                no ? TAM_TUI_ROLE_CURRENT : TAM_TUI_ROLE_STATUS,
                (tui_region_t){.kind = TAM_TUI_HIT_ACTION, .action = "no"});
    if (m->allow_all)
        button(t, row, 0, x + gap, "All", m->all_selected,
               m->all_selected ? TAM_TUI_ROLE_CURRENT : TAM_TUI_ROLE_STATUS,
               (tui_region_t){.kind = TAM_TUI_HIT_ACTION, .action = "all"});
}

/* A bordered box in the middle of the body; returns its inside. */
static tam_tui_rect_t box(tam_tui_t *t, const char *title, int rows)
{
    tam_tui_rect_t body = tam_tui_body(t);
    int cols = body.cols - 2 < BOX_COLS ? body.cols - 2 : BOX_COLS;
    bool guide = tam_tui_modal(t) == TAM_TUI_MODAL_HELP && title == t->modal->label;
    if (guide) {
        cols = body.cols < 60 ? body.cols : body.cols * 4 / 5;
        if (cols > 92) cols = 92;
    }
    int high = rows + 2 < body.rows ? rows + 2 : body.rows;
    tam_tui_rect_t r = {body.row + (body.rows - high) / 2,
                        body.col + (body.cols - cols) / 2, high, cols};
    tam_tui_fill(t, r, TAM_TUI_ROLE_TEXT);
    const char *across = t->ascii ? "-" : "\xe2\x94\x80";
    const char *down = t->ascii ? "|" : "\xe2\x94\x82";
    for (int x = 1; x < r.cols - 1; x++) {
        tam_tui_put(t, r, 0, x, across, TAM_TUI_NUL, TAM_TUI_ROLE_BORDER);
        tam_tui_put(t, r, r.rows - 1, x, across, TAM_TUI_NUL,
                    TAM_TUI_ROLE_BORDER);
    }
    for (int y = 1; y < r.rows - 1; y++) {
        tam_tui_put(t, r, y, 0, down, TAM_TUI_NUL, TAM_TUI_ROLE_BORDER);
        tam_tui_put(t, r, y, r.cols - 1, down, TAM_TUI_NUL,
                    TAM_TUI_ROLE_BORDER);
    }
    const char *corner[4] = {"\xe2\x94\x8c", "\xe2\x94\x90",
                             "\xe2\x94\x94", "\xe2\x94\x98"};
    for (int i = 0; i < 4; i++)
        tam_tui_put(t, r, i < 2 ? 0 : r.rows - 1, i % 2 ? r.cols - 1 : 0,
                    t->ascii ? "+" : corner[i], TAM_TUI_NUL,
                    TAM_TUI_ROLE_BORDER);
    tam_tui_rect_t head = {r.row, r.col + 2, 1, r.cols > 4 ? r.cols - 4 : 0};
    int w = tam_tui_put(t, head, 0, 0, " ", 1, TAM_TUI_ROLE_TITLE);
    w += tam_tui_put(t, head, 0, w, title, TAM_TUI_NUL, TAM_TUI_ROLE_TITLE);
    tam_tui_put(t, head, 0, w, " ", 1, TAM_TUI_ROLE_TITLE);

    /* A click inside the box but on nothing does not close it. */
    tui_region(t, (tui_region_t){.at = r, .kind = TAM_TUI_HIT_NONE});
    if (guide && r.cols >= 6) {
        tam_tui_put(t, r, 0, r.cols - 5, "[X]", 3, TAM_TUI_ROLE_ACCENT);
        tui_region(t, (tui_region_t){.at = {r.row, r.col + r.cols - 5, 1, 3},
                    .kind = TAM_TUI_HIT_ACTION, .action = "close-guide", .front = true});
    }
    tam_tui_rect_t inside = {r.row + 1, r.col + 1,
                             r.rows > 2 ? r.rows - 2 : 0,
                             r.cols > 2 ? r.cols - 2 : 0};
    return inside;
}

static size_t item_count(void *ctx)
{
    return ((tui_modal_t *)ctx)->nshown;
}

static void item_row(void *ctx, size_t index, tam_tui_row_t *out)
{
    tui_modal_t *m = ctx;
    const item_t *item = &m->items[m->shown[index]];
    out->cells[0] = item->title;
    out->cells[1] = item->key;
}

static void draw_menu(tam_tui_t *t, tui_modal_t *m)
{
    tam_tui_rect_t in = box(t, m->label, (int)m->nitems + 1);
    if (in.rows <= 0 || in.cols <= 0) return;
    const char *label = m->accept_text != NULL ? "Command: " : "Type to narrow: ";
    int w = tam_tui_put(t, in, 0, 0, label, TAM_TUI_NUL,
                        TAM_TUI_ROLE_DIM);
    int cursor = m->accept_text != NULL
        ? tui_width(m->filter, m->field.cur, t->ascii)
        : tui_width(m->filter, TAM_TUI_NUL, t->ascii);
    int skip = cursor >= in.cols - w ? cursor - (in.cols - w) + 1 : 0;
    tam_tui_rect_t input = {in.row, in.col + w, 1, in.cols - w};
    tui_draw(t, input, 0, 0, m->filter, TAM_TUI_NUL, skip,
             TAM_TUI_ROLE_TEXT, NULL, NULL, false);
    tam_tui_cursor(t, in, 0, w + cursor - skip);

    static const tam_tui_column_t columns[2] = {
        {.size = {8, 1, 1}},
        {.size = {14, 0, 0}, .right = true},
    };
    const tam_tui_list_model_t model = {item_count, item_row, m, columns, 2};
    tam_tui_rect_t rows = {in.row + 1, in.col, in.rows - 1, in.cols};
    size_t from = t->drawing.len;
    tam_tui_list_draw(t, rows, &m->list, &model, true);
    for (size_t i = from; i < t->drawing.len; i++) {
        tui_region_t *r = &t->drawing.items[i];
        r->kind = r->kind == TAM_TUI_HIT_ROW ? TAM_TUI_HIT_ITEM
                                             : TAM_TUI_HIT_NONE;
    }
}

static size_t help_count(void *ctx)
{
    return ((tui_modal_t *)ctx)->nlines;
}

static void append_line(tui_modal_t *m, const char *line)
{
    if (m->nlines == m->cap) {
        size_t cap = m->cap ? 2 * m->cap : 64;
        const char **lines = realloc(m->lines, cap * sizeof(*lines));
        if (!lines) return;
        m->lines = lines;
        m->cap = cap;
    }
    m->lines[m->nlines++] = line;
}

static void help_line(void *ctx, size_t index, tam_tui_line_t *out)
{
    tui_modal_t *m = ctx;
    out->text = m->lines[index];
    out->len = strcspn(out->text, "\n");
}

/* Break the first steps at spaces into lines of at most `width` characters,
 * one space in from the border. */
static void append_intro(tui_modal_t *m, const char *s, int width)
{
    size_t n = 0;
    if (width < 8) width = 8;
    while (*s != '\0') {
        size_t end = 0, space = 0;
        int cols = 0;
        while (s[end] != '\0' && s[end] != '\n' && cols < width) {
            if (s[end] == ' ') space = end;
            do end++; while (((unsigned char)s[end] & 0xc0) == 0x80);
            cols++;
        }
        if (s[end] != '\0' && s[end] != ' ' && s[end] != '\n' && space > 0)
            end = space;
        if (n + end + 3 > sizeof(m->intro)) break;
        char *line = m->intro + n;
        m->intro[n++] = ' ';
        memcpy(m->intro + n, s, end);
        n += end;
        m->intro[n++] = '\0';
        append_line(m, line);
        s += end;
        while (*s == ' ') s++;
        if (*s == '\n') s++;
    }
}

static void guide_binding(void *ctx, const tam_tui_action_t *action, const char *key)
{
    tui_modal_t *m = ctx;
    if (m->nitems >= ITEMS_MAX || (!tam_guide_matches(action->title, m->filter) &&
        !tam_guide_matches(action->id, m->filter) && !tam_guide_matches(key, m->filter))) return;
    item_t *item = &m->items[m->nitems++];
    item->title = action->title;
    snprintf(item->key, sizeof(item->key), "%.63s", key);
}

static void draw_help(tam_tui_t *t, tui_modal_t *m)
{
    const char *page = tam_tui_guide_page(t);
    m->nlines = 0;
    if (m->page) {
        for (const char *s = m->page; *s; ) {
            append_line(m, s);
            const char *next = strchr(s, '\n');
            if (!next) break;
            s = next + 1;
        }
    } else {
        if (!m->under) {
            m->nitems = 0;
            tam_tui_actions_each(t->actions, t->view, false, guide_binding, m);
        }
        if (!m->under && t->guide_intro[0] != '\0' && m->filter[0] == '\0') {
            int cols = tam_tui_body(t).cols;
            if (cols >= 60) cols = cols * 4 / 5 > 92 ? 92 : cols * 4 / 5;
            append_intro(m, t->guide_intro, cols - 5);
            append_line(m, "");
        }
        size_t before = m->nlines;
        for (size_t i = 0; i < m->nitems; i++) {
            item_t *it = &m->items[i];
            if (m->under && !tam_guide_matches(it->title, m->filter) &&
                !tam_guide_matches(it->key, m->filter)) continue;
            snprintf(m->line, sizeof(m->line), " %-14s %s", it->key, it->title);
            strcpy(it->display, m->line);
            append_line(m, it->display);
        }
        if (m->nlines == before) append_line(m, "No matching shortcuts");
    }
    const char *context = m->under ? m->under->kind == TAM_TUI_MODAL_CONFIRM ?
        "Confirm" : m->under->kind == TAM_TUI_MODAL_MENU ? "Menu" : "Prompt" :
        t->guide_context[0] != '\0' ? t->guide_context :
        t->view && strcmp(t->view, "default") != 0 ? t->view : "Shortcuts";
    snprintf(m->label, sizeof(m->label), "Guide  %.48s  %.64s %.32s",
        context, tui_actions_program(t->actions) ? tui_actions_program(t->actions) : "",
        t->guide_version);
    tam_tui_rect_t in = box(t, m->label, (int)m->nlines + 1);
    tam_tui_rect_t list_area = in;
    if (page != NULL && in.rows > 1) list_area.rows = in.rows - 1;
    const tam_tui_view_model_t model = {help_count, help_line, m};
    size_t from = t->drawing.len;
    tam_tui_view_draw(t, list_area, &m->view, &model);
    for (size_t i = from; i < t->drawing.len; i++)
        t->drawing.items[i].kind = TAM_TUI_HIT_NONE;
    if (page != NULL && in.rows > 1) {
        tam_tui_rect_t foot = {in.row + in.rows - 1, in.col, 1, in.cols};
        tam_tui_fill(t, foot, TAM_TUI_ROLE_STATUS);
        if (m->searching && !m->page) {
            tam_tui_put(t, foot, 0, 0, "Find: ", 6, TAM_TUI_ROLE_STATUS);
            tam_tui_put(t, foot, 0, 6, m->filter, TAM_TUI_NUL, TAM_TUI_ROLE_TITLE);
        } else if (m->note[0]) {
            tam_tui_put(t, foot, 0, 1, m->note, TAM_TUI_NUL,
                        TAM_TUI_ROLE_WARNING);
        } else {
            char label[64];
            snprintf(label, sizeof(label), "%s", m->page ? "Back" : "Enter User Guide   / Find");
            int w = tam_tui_put(t, foot, 0, 1, label, TAM_TUI_NUL,
                                TAM_TUI_ROLE_ACCENT);
            if (w > 0)
                tui_region(t, (tui_region_t){
                                  .at = {foot.row, foot.col + 1, 1, w},
                                  .kind = TAM_TUI_HIT_ACTION,
                                  .action = "open-guide",
                                  .front = true});
            static const char esc[] = "Esc Close";
            int ew = (int)strlen(esc);
            if (foot.cols - (1 + w + 2) >= ew)
                tam_tui_put(t, foot, 0, foot.cols - ew - 1, esc, TAM_TUI_NUL,
                            TAM_TUI_ROLE_STATUS);
        }
    }
}

static void draw_modal(tam_tui_t *t, tui_modal_t *m)
{
    t->cursor_wanted = false;
    m->drawn = true;
    tam_tui_rect_t bottom = {t->rows - 1, 0, 1, t->cols};
    switch (m->kind) {
    case TAM_TUI_MODAL_PROMPT:
        tam_tui_fill(t, bottom, TAM_TUI_ROLE_STATUS);
        draw_prompt(t, m, bottom);
        break;
    case TAM_TUI_MODAL_CONFIRM:
        tam_tui_fill(t, bottom, TAM_TUI_ROLE_STATUS);
        draw_confirm(t, m, bottom);
        break;
    case TAM_TUI_MODAL_MENU:
        draw_menu(t, m);
        break;
    case TAM_TUI_MODAL_HELP:
        draw_help(t, m);
        break;
    default:
        break;
    }
}

void tui_modal_draw(tam_tui_t *t)
{
    if (t->modal == NULL) return;
    /* What the help covers still shows, but takes no click. */
    if (t->modal->under != NULL) draw_modal(t, t->modal->under);
    t->drawing_front = true;
    draw_modal(t, t->modal);
    t->drawing_front = false;
}

/* ---- Input ------------------------------------------------------------ */

static int finished(tam_tui_t *t, tam_tui_event_t *ev,
                    tam_tui_event_type_t type)
{
    tui_modal_t *under = t->modal->under;
    t->modal->under = NULL;
    tui_modal_free(t);
    t->modal = under;
    /* Closing the help goes back to a prompt; that cancels nothing. */
    ev->type = under != NULL ? TAM_TUI_EVENT_REDRAW : type;
    return 1;
}

static int redraw(tam_tui_event_t *ev)
{
    ev->type = TAM_TUI_EVENT_REDRAW;
    return 1;
}

static int submit(tam_tui_t *t, tam_tui_event_t *ev)
{
    size_t len = t->modal->field.len;
    memcpy(t->result, t->modal->field.text, len + 1);
    ev->text = t->result;
    ev->len = len;
    return finished(t, ev, TAM_TUI_EVENT_SUBMIT);
}

static int answer(tam_tui_t *t, tam_tui_event_t *ev, bool yes)
{
    ev->yes = yes;
    return finished(t, ev, TAM_TUI_EVENT_ANSWER);
}

static int answer_all(tam_tui_t *t, tam_tui_event_t *ev)
{
    ev->action = "all";
    return answer(t, ev, true);
}

static int choose(tam_tui_t *t, size_t shown, bool clicked,
                  tam_tui_event_t *ev)
{
    tui_modal_t *m = t->modal;
    if (shown >= m->nshown) return 0;
    const char *id = m->items[m->shown[shown]].id;
    tui_modal_free(t);
    return tui_act(t, id, clicked, ev);
}

/* What the field did, as an event. */
static int edited(tam_tui_t *t, int did, tam_tui_event_t *ev)
{
    tui_modal_t *m = t->modal;
    m->field.typing = did == TUI_FIELD_TYPED;
    if (did == TUI_FIELD_COPIED || did == TUI_FIELD_CUT) {
        if (t->clipboard_set != NULL)
            t->clipboard_set(t->clipboard_ctx, t->clipboard.data, t->clipboard.len);
        else if (t->tty != NULL && t->clipboard.len > 0 &&
                 t->clipboard.len <= TAM_TTY_OSC52_MAX)
            (void)tam_tty_osc52_copy(t->tty, t->clipboard.data, t->clipboard.len);
    }
    if (did == TUI_FIELD_SAME) return 0;
    if (did == TUI_FIELD_MOVED || did == TUI_FIELD_COPIED) return redraw(ev);
    ev->type = TAM_TUI_EVENT_CHANGE;
    ev->text = m->field.text;
    ev->len = m->field.len;
    return 1;
}

static void read_clipboard(tam_tui_t *t)
{
    if (t->clipboard_get == NULL) return;
    size_t len = 0;
    char *text = t->clipboard_get(t->clipboard_ctx, &len);
    free(t->clipboard.data);
    t->clipboard = (tui_text_t){text, text != NULL ? len : 0};
}

static int field_key(tam_tui_t *t, const tam_key_event_t *key,
                     tam_tui_event_t *ev)
{
    if (key->type == TAM_KEY_CHAR && key->mods == TAM_MOD_CTRL &&
        key->codepoint == 'v')
        read_clipboard(t);
    return edited(t, tui_field_key(&t->modal->field, key, &t->clipboard), ev);
}

static int history(tam_tui_t *t, int step, tam_tui_event_t *ev)
{
    tui_modal_t *m = t->modal;
    if (step < 0 ? m->at_history == 0 : m->at_history == m->nhistory) return 0;
    if (m->at_history == m->nhistory)
        memcpy(m->draft, m->field.text, m->field.len + 1);
    m->at_history = step < 0 ? m->at_history - 1 : m->at_history + 1;
    tui_field_mark_undo(&m->field);
    tui_field_set(&m->field, m->at_history == m->nhistory
                                 ? m->draft
                                 : m->history[m->at_history]);
    return edited(t, TUI_FIELD_CHANGED, ev);
}

static int prompt_key(tam_tui_t *t, const tam_key_event_t *key,
                      tam_tui_event_t *ev)
{
    tui_modal_t *m = t->modal;
    switch (key->type) {
    case TAM_KEY_PASTE_BEGIN:
        tui_field_mark_undo(&m->field);
        return 0;
    case TAM_KEY_PASTE:
        tui_field_insert(&m->field, key->text, key->len);
        return edited(t, TUI_FIELD_CHANGED, ev);
    case TAM_KEY_PASTE_END:
        return 0;
    case TAM_KEY_ENTER:
        return submit(t, ev);
    case TAM_KEY_ESC:
        return finished(t, ev, TAM_TUI_EVENT_CANCEL);
    case TAM_KEY_UP:
        return history(t, -1, ev);
    case TAM_KEY_DOWN:
        return history(t, 1, ev);
    case TAM_KEY_TAB: {
        char *out = m->completed;
        bool completed = m->complete_step != NULL
            ? m->complete_step(m->ctx, m->field.text,
                               key->mods & TAM_MOD_SHIFT ? -1 : 1,
                               out, sizeof(m->completed))
            : m->complete != NULL &&
              m->complete(m->ctx, m->field.text, out, sizeof(m->completed));
        if (!completed)
            return 0;
        out[sizeof(m->completed) - 1] = '\0';
        tui_field_mark_undo(&m->field);
        tui_field_set(&m->field, out);
        return edited(t, TUI_FIELD_CHANGED, ev);
    }
    default:
        return field_key(t, key, ev);
    }
}

static int confirm_key(tam_tui_t *t, const tam_key_event_t *key,
                       tam_tui_event_t *ev)
{
    if (key->type == TAM_KEY_ESC)
        return finished(t, ev, TAM_TUI_EVENT_CANCEL);
    /* Keys typed before the question showed do not answer it. */
    if (!t->modal->drawn) return 0;
    if (key->type == TAM_KEY_ENTER && key->mods == 0)
        return t->modal->all_selected ? answer_all(t, ev) :
                                        answer(t, ev, t->modal->default_yes);
    /* There are two answers, so Tab and any arrow move to the other one. */
    if ((key->type == TAM_KEY_TAB || key->type == TAM_KEY_LEFT ||
         key->type == TAM_KEY_RIGHT || key->type == TAM_KEY_UP ||
         key->type == TAM_KEY_DOWN) &&
        (key->mods & (TAM_MOD_CTRL | TAM_MOD_ALT)) == 0) {
        tui_modal_t *m = t->modal;
        int choice = m->all_selected ? 2 : m->default_yes ? 0 : 1;
        int n = m->allow_all ? 3 : 2;
        int step = (key->type == TAM_KEY_LEFT || key->type == TAM_KEY_UP ||
                    key->mods & TAM_MOD_SHIFT) ? n - 1 : 1;
        choice = (choice + step) % n;
        m->default_yes = choice == 0;
        m->all_selected = choice == 2;
        return redraw(ev);
    }
    if (key->type != TAM_KEY_CHAR ||
        (key->mods & (TAM_MOD_CTRL | TAM_MOD_ALT)) != 0)
        return 0; /* pasted text among them */
    if (key->codepoint == 'y' || key->codepoint == 'Y')
        return answer(t, ev, true);
    if (key->codepoint == 'n' || key->codepoint == 'N')
        return answer(t, ev, false);
    if (t->modal->allow_all && (key->codepoint == 'a' || key->codepoint == 'A'))
        return answer_all(t, ev);
    return 0;
}

static int menu_key(tam_tui_t *t, const tam_key_event_t *key,
                    tam_tui_event_t *ev)
{
    tui_modal_t *m = t->modal;
    size_t n = strlen(m->filter);
    switch (key->type) {
    case TAM_KEY_ESC:
        return finished(t, ev, TAM_TUI_EVENT_CANCEL);
    case TAM_KEY_ENTER:
        if (m->accept_text != NULL && n > 0 &&
            (m->nshown == 0 || m->accept_text(m->filter)))
            return submit(t, ev);
        return choose(t, m->list.current, false, ev);
    case TAM_KEY_UP:
        tam_tui_list_move(&m->list, m->nshown, -1);
        return redraw(ev);
    case TAM_KEY_DOWN:
        tam_tui_list_move(&m->list, m->nshown, 1);
        return redraw(ev);
    case TAM_KEY_PAGE_UP:
        tam_tui_list_page(&m->list, m->nshown, -1);
        return redraw(ev);
    case TAM_KEY_PAGE_DOWN:
        tam_tui_list_page(&m->list, m->nshown, 1);
        return redraw(ev);
    case TAM_KEY_TAB:
        if (m->accept_text == NULL) return 0;
        if (m->nshown == 0 || strchr(m->filter, ' ') != NULL) break;
        tam_tui_list_move(&m->list, m->nshown, key->mods & TAM_MOD_SHIFT ? -1 : 1);
        return redraw(ev);
    case TAM_KEY_BACKSPACE:
        if (m->accept_text != NULL) break;
        if (n == 0) return 0;
        do n--; while (n > 0 && ((unsigned char)m->filter[n] & 0xC0) == 0x80);
        m->filter[n] = '\0';
        narrow(m);
        return redraw(ev);
    case TAM_KEY_CHAR: {
        if (m->accept_text != NULL) break;
        char utf8[4];
        size_t add = tam_utf8_encode(key->codepoint, utf8);
        if (key->mods != 0 || key->codepoint < 0x20 || add == 0 ||
            n + add >= sizeof(m->filter))
            return 0;
        memcpy(m->filter + n, utf8, add);
        m->filter[n + add] = '\0';
        narrow(m);
        return redraw(ev);
    }
    default:
        break;
    }
    if (m->accept_text == NULL) return 0;
    int rc = prompt_key(t, key, ev);
    if (rc == 1 && ev->type == TAM_TUI_EVENT_CHANGE) {
        memcpy(m->filter, m->field.text, m->field.len + 1);
        narrow(m);
    }
    return rc;
}

static int open_help_guide(tam_tui_t *t, tam_tui_event_t *ev)
{
    tui_modal_t *m = t->modal;
    if (m->page) {
        free(m->page);
        m->page = NULL;
        m->view = m->prior;
        return redraw(ev);
    }
    m->page = tam_guide_article(tam_tui_guide_page(t));
    if (m->page) {
        m->prior = m->view;
        m->view = (tam_tui_view_t){0};
        return redraw(ev);
    }
    snprintf(t->modal->note, sizeof(t->modal->note),
             "Guide unavailable (install tam)");
    return redraw(ev);
}

static int help_key(tam_tui_t *t, const tam_key_event_t *key,
                    tam_tui_event_t *ev)
{
    tui_modal_t *m = t->modal;
    tam_tui_view_t *v = &m->view;
    bool plain = (key->mods & (TAM_MOD_CTRL | TAM_MOD_ALT)) == 0;
    if (key->type == TAM_KEY_ESC && m->page) return open_help_guide(t, ev);
    if (!m->page && key->type == TAM_KEY_CHAR &&
        ((!m->searching && plain && key->codepoint == '/') ||
         (key->mods == TAM_MOD_CTRL && key->codepoint == 'f'))) {
        m->searching = true;
        return redraw(ev);
    }
    if (m->searching && !m->page) {
        size_t n = strlen(m->filter);
        if (key->type == TAM_KEY_ESC) {
            m->searching = false;
            m->filter[0] = '\0';
        } else if (key->type == TAM_KEY_BACKSPACE && n) {
            do n--; while (n && ((unsigned char)m->filter[n] & 0xc0) == 0x80);
            m->filter[n] = '\0';
        } else if (plain && key->type == TAM_KEY_CHAR && key->codepoint >= 32) {
            char buf[4];
            size_t len = tam_utf8_encode(key->codepoint, buf);
            if (n + len < sizeof(m->filter)) {
                memcpy(m->filter + n, buf, len);
                m->filter[n + len] = '\0';
            }
        } else goto navigation;
        *v = (tam_tui_view_t){0};
        return redraw(ev);
    }
navigation:
    switch (key->type) {
    case TAM_KEY_ESC:
        return finished(t, ev, TAM_TUI_EVENT_CANCEL);
    case TAM_KEY_ENTER:
        if (can_open_guide(t)) return open_help_guide(t, ev);
        return finished(t, ev, TAM_TUI_EVENT_CANCEL);
    case TAM_KEY_UP:
        tam_tui_view_scroll(v, m->nlines, -1);
        return redraw(ev);
    case TAM_KEY_DOWN:
        tam_tui_view_scroll(v, m->nlines, 1);
        return redraw(ev);
    case TAM_KEY_PAGE_UP:
        tam_tui_view_page(v, m->nlines, -1);
        return redraw(ev);
    case TAM_KEY_PAGE_DOWN:
        tam_tui_view_page(v, m->nlines, 1);
        return redraw(ev);
    case TAM_KEY_HOME:
        tam_tui_view_set(v, m->nlines, 0);
        return redraw(ev);
    case TAM_KEY_END:
        tam_tui_view_set(v, m->nlines, SIZE_MAX);
        return redraw(ev);
    case TAM_KEY_CHAR:
        if ((plain && (key->codepoint == 'q' || key->codepoint == 'g')) ||
            (key->mods == TAM_MOD_CTRL && key->codepoint == 'g'))
            return finished(t, ev, TAM_TUI_EVENT_CANCEL);
        return 0;
    default:
        return 0;
    }
}

/* Ctrl+G opens the help from anywhere, and g where it is not typed text. */
static bool wants_help(const tui_modal_t *m, const tam_key_event_t *key)
{
    if (m->kind == TAM_TUI_MODAL_HELP || key->type != TAM_KEY_CHAR ||
        key->codepoint != 'g')
        return false;
    return key->mods == TAM_MOD_CTRL ||
           (key->mods == 0 && m->kind == TAM_TUI_MODAL_CONFIRM && m->drawn);
}

int tui_modal_key(tam_tui_t *t, const tam_key_event_t *key,
                  tam_tui_event_t *ev)
{
    if (wants_help(t->modal, key))
        return tam_tui_help(t) == 0 ? redraw(ev) : 0;
    switch (t->modal->kind) {
    case TAM_TUI_MODAL_PROMPT:
        return prompt_key(t, key, ev);
    case TAM_TUI_MODAL_CONFIRM:
        return confirm_key(t, key, ev);
    case TAM_TUI_MODAL_MENU:
        return menu_key(t, key, ev);
    case TAM_TUI_MODAL_HELP:
        return help_key(t, key, ev);
    default:
        return 0;
    }
}

/* The offset in the prompt's line at a screen column. */
static size_t offset_at(const tam_tui_t *t, const tui_modal_t *m, int col)
{
    int want = col - m->field_col + m->field_skip;
    size_t at = 0;
    while (at < m->field.len) {
        size_t n = tam_uni_grapheme_next(m->field.text + at, m->field.len - at);
        if (n == 0) n = 1;
        if (tui_width(m->field.text, at + n, t->ascii) > want) break;
        at += n;
    }
    return at;
}

int tui_modal_click(tam_tui_t *t, const tui_region_t *r,
                    const tam_key_event_t *mouse, tam_tui_event_t *ev)
{
    tui_modal_t *m = t->modal;
    bool front = r != NULL && r->front;
    ev->clicked = true;
    if (!m->drawn) return 0;

    if (mouse->button == TAM_MOUSE_WHEEL_UP ||
        mouse->button == TAM_MOUSE_WHEEL_DOWN) {
        long by = mouse->button == TAM_MOUSE_WHEEL_UP ? -WHEEL_ROWS
                                                      : WHEEL_ROWS;
        if (m->kind == TAM_TUI_MODAL_MENU)
            tam_tui_list_scroll(&m->list, m->nshown, by);
        else if (m->kind == TAM_TUI_MODAL_HELP)
            tam_tui_view_scroll(&m->view, m->nlines, by);
        else
            return 0;
        return redraw(ev);
    }

    if (m->kind == TAM_TUI_MODAL_PROMPT) {
        if (mouse->button == TAM_MOUSE_RIGHT) {
            if (!front && !t->editor_input) return 0;
            read_clipboard(t);
            return edited(t, tui_field_paste(&m->field, &t->clipboard), ev);
        }
        if (mouse->button != TAM_MOUSE_LEFT || !front) return 0;
        if (r->kind == TAM_TUI_HIT_ACTION)
            return strcmp(r->action, "submit") == 0
                       ? submit(t, ev)
                       : finished(t, ev, TAM_TUI_EVENT_CANCEL);
        m->field.cur = m->field.anchor = offset_at(t, m, mouse->col - 1);
        m->field.typing = false;
        return redraw(ev);
    }
    if (mouse->button != TAM_MOUSE_LEFT) return 0;
    if (m->kind == TAM_TUI_MODAL_CONFIRM) {
        if (!front || r->kind != TAM_TUI_HIT_ACTION) return 0;
        if (strcmp(r->action, "all") == 0) return answer_all(t, ev);
        return answer(t, ev, strcmp(r->action, "yes") == 0);
    }
    if (m->kind == TAM_TUI_MODAL_HELP && !front) return 0;
    if (m->kind == TAM_TUI_MODAL_HELP && r->action && !strcmp(r->action, "close-guide"))
        return finished(t, ev, TAM_TUI_EVENT_CANCEL);
    if (!front) /* a click outside a box closes it */
        return finished(t, ev, TAM_TUI_EVENT_CANCEL);
    if (m->kind == TAM_TUI_MODAL_HELP && r->kind == TAM_TUI_HIT_ACTION &&
        r->action != NULL && strcmp(r->action, "open-guide") == 0)
        return open_help_guide(t, ev);
    if (r->kind == TAM_TUI_HIT_ITEM) return choose(t, r->index, true, ev);
    return 0;
}
