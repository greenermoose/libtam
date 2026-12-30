/* Whether a program that can do both draws text or opens a window. */
#include "tam_ui.h"

#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#define SETTINGS_MAX (64 * 1024)

static const char *from_process(void *ctx, const char *name)
{
    (void)ctx;
    return getenv(name);
}

/* A variable's value, or "" when it is unset. */
static const char *var(const tam_ui_where_t *w, const char *name)
{
    const char *v = w->env != NULL ? w->env(w->ctx, name)
                                   : from_process(NULL, name);
    return v != NULL ? v : "";
}

static bool starts(const char *s, const char *with)
{
    return strncmp(s, with, strlen(with)) == 0;
}

/* tui, gui, or TAM_UI_AUTO for any other word. */
static tam_ui_t word(const char *s)
{
    if (strcmp(s, "tui") == 0) return TAM_UI_TUI;
    if (strcmp(s, "gui") == 0) return TAM_UI_GUI;
    return TAM_UI_AUTO;
}

/* A socket is there. Opening the window finds out whether it answers. */
static bool have_desktop(const tam_ui_where_t *w)
{
    const char *display = var(w, "WAYLAND_DISPLAY");
    const char *dir = var(w, "XDG_RUNTIME_DIR");
    if (display[0] == '\0') return false;
    char path[PATH_MAX];
    int n = display[0] == '/'
        ? snprintf(path, sizeof(path), "%s", display)
        : snprintf(path, sizeof(path), "%s/%s", dir, display);
    struct stat st;
    return n > 0 && (size_t)n < sizeof(path) && path[0] == '/' &&
           stat(path, &st) == 0 && S_ISSOCK(st.st_mode);
}

/* tmux and screen can leave the outer terminal's TERM_PROGRAM in place. */
static bool in_tam_last(const tam_ui_where_t *w)
{
    const char *term = var(w, "TERM");
    return strcmp(var(w, "TERM_PROGRAM"), "tam-last") == 0 &&
           var(w, "SSH_CONNECTION")[0] == '\0' &&
           strcmp(term, "linux") != 0 && strcmp(term, "dumb") != 0 &&
           !starts(term, "tmux") && !starts(term, "screen");
}

struct settings {
    const char *program;
    tam_ui_t    own, fallback;
    const char *bad; /* the entry with a value that is neither */
};

static int on_pair(void *user, const char *section, const char *name,
                   const char *value)
{
    struct settings *s = user;
    if (section[0] != '\0') return 0;
    bool own = strcmp(name, s->program) == 0;
    if (!own && strcmp(name, "default") != 0) return 0;
    tam_ui_t ui = word(value);
    if (ui == TAM_UI_AUTO) s->bad = own ? s->program : "default";
    else if (own) s->own = ui;
    else s->fallback = ui;
    return 0;
}

static tam_ui_t read_settings(const tam_ui_where_t *w, char *problem,
                              size_t cap)
{
    char *found = NULL;
    const char *path = w->settings;
    if (path == NULL) {
        char *base = tam_xdg_base(TAM_XDG_CONFIG);
        if (base != NULL) found = tam_path_join(base, "tamlinux/interface.ini");
        free(base);
        path = found;
        if (path == NULL) return TAM_UI_AUTO;
    }
    struct settings s = { .program = w->program != NULL ? w->program : "" };
    char *text = tam_fs_read(path, SETTINGS_MAX, NULL);
    if (text == NULL) {
        if (errno != ENOENT && errno != ENOTDIR && cap > 0)
            snprintf(problem, cap, "cannot read interface.ini: %s",
                     strerror(errno));
    } else {
        int line = tam_ini_parse_string(text, on_pair, &s);
        if (cap == 0) {
            /* No one to tell. */
        } else if (s.bad != NULL) {
            snprintf(problem, cap, "interface.ini: %s must be tui or gui",
                     s.bad);
        } else if (line > 0) {
            snprintf(problem, cap, "interface.ini: cannot read line %d", line);
        }
        free(text);
    }
    free(found);
    return s.own != TAM_UI_AUTO ? s.own : s.fallback;
}

static tam_ui_t decide(const tam_ui_where_t *w, tam_ui_reason_t *why,
                       char *problem, size_t cap)
{
    *why = TAM_UI_BY_OPTION;
    if (w->ask == TAM_UI_GUI) return TAM_UI_GUI;
    if (w->ask == TAM_UI_TUI && w->out_tty) return TAM_UI_TUI;

    *why = TAM_UI_BY_REDIRECT;
    if (!w->out_tty) return TAM_UI_PLAIN;
    if (!w->in_tty) return TAM_UI_TUI;

    *why = TAM_UI_BY_PARENT;
    tam_ui_t parent = word(var(w, "TAM_UI"));
    if (parent == TAM_UI_TUI) return TAM_UI_TUI;
    if (parent == TAM_UI_AUTO && !in_tam_last(w)) {
        *why = TAM_UI_BY_TERMINAL;
        return TAM_UI_TUI;
    }
    if (!have_desktop(w)) {
        *why = TAM_UI_BY_NO_DESKTOP;
        return TAM_UI_TUI;
    }
    if (parent == TAM_UI_GUI) return TAM_UI_GUI;

    *why = TAM_UI_BY_SETTING;
    tam_ui_t set = read_settings(w, problem, cap);
    if (set != TAM_UI_AUTO) return set;
    *why = TAM_UI_BY_DEFAULT;
    return TAM_UI_GUI;
}

tam_ui_t tam_ui_choose(const tam_ui_where_t *where, tam_ui_reason_t *reason,
                       char *problem, size_t cap)
{
    if (problem == NULL) cap = 0;
    if (cap > 0) problem[0] = '\0';
    tam_ui_reason_t why = TAM_UI_BY_REDIRECT;
    tam_ui_t ui = where != NULL ? decide(where, &why, problem, cap)
                                : TAM_UI_PLAIN;
    if (reason != NULL) *reason = why;
    return ui;
}

bool tam_ui_option(const char *arg, tam_ui_t *ask)
{
    if (arg == NULL || ask == NULL || !starts(arg, "--")) return false;
    tam_ui_t ui = word(arg + 2);
    if (ui == TAM_UI_AUTO) return false;
    *ask = ui;
    return true;
}

int tam_ui_pass_on(tam_ui_t ui)
{
    if (ui != TAM_UI_TUI && ui != TAM_UI_GUI) {
        errno = EINVAL;
        return -1;
    }
    return setenv("TAM_UI", ui == TAM_UI_GUI ? "gui" : "tui", 1);
}
