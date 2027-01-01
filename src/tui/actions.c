/* SPDX-License-Identifier: GPL-3.0-or-later */
/* One table of actions for keys, hints, menus, help and --binds. The table is
 * turned into an action file, so user files rebind it with the shared rules. */
#include "internal.h"
#include "tam_guide.h"

#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../tam_actions_internal.h"

#define NAME_MAX_LEN 32
#define VIEWS_MAX 16

typedef struct {
    char             view[NAME_MAX_LEN];
    tam_tui_action_t action;
} entry_t;

struct tam_tui_actions {
    char           program[NAME_MAX_LEN];
    entry_t       *entries;
    size_t         len, cap;
    tam_actions_t *set; /* the keys in effect; NULL before load */
    bool           user; /* as last loaded, for reload */
    char          *prefix;
    char          *legacy, *legacy_source;
    bool           text_input;
};

/* ---- The shared keys -------------------------------------------------- */

static const tam_tui_action_t app_keys[] = {
    {"help", "Guide", {"g", "Ctrl+G"}, TAM_TUI_HINT},
    {"quit", "Quit", {"q", "Ctrl+Q"}, TAM_TUI_HINT},
    {"commands", "Commands", {"Ctrl+E"}, TAM_TUI_HINT},
    {"cancel", "Cancel", {"Escape"}, 0},
    {"pause", "Pause", {"Ctrl+P"}, 0},
};

static const tam_tui_action_t list_keys[] = {
    {"up", "Up", {"Up", "k"}, 0},
    {"down", "Down", {"Down", "j"}, 0},
    {"page-up", "Page up", {"PageUp", "b"}, 0},
    {"page-down", "Page down", {"PageDown", "Space"}, 0},
    {"first", "First", {"Home"}, 0},
    {"last", "Last", {"End"}, 0},
    {"open", "Open", {"Enter"}, TAM_TUI_MENU},
    {"right", "Open branch or next column", {"Right"}, 0},
    {"left", "Close branch or previous column", {"Left"}, 0},
    {"mark", "Mark", {"v"}, TAM_TUI_MENU},
    {"find", "Find", {"Ctrl+F", "/"}, 0},
    {"find-next", "Find next", {"n"}, 0},
    {"find-previous", "Find previous", {"N"}, 0},
    {"next-pane", "Next pane", {"Tab"}, 0},
    {"previous-pane", "Previous pane", {"Shift+Tab", "Alt+i"}, 0},
    {"next-tab", "Next tab", {"Alt+n"}, 0},
    {"previous-tab", "Previous tab", {"Alt+p"}, 0},
    {"tab-1", "Tab 1", {"Alt+1"}, 0},
    {"tab-2", "Tab 2", {"Alt+2"}, 0},
    {"tab-3", "Tab 3", {"Alt+3"}, 0},
    {"tab-4", "Tab 4", {"Alt+4"}, 0},
    {"tab-5", "Tab 5", {"Alt+5"}, 0},
    {"tab-6", "Tab 6", {"Alt+6"}, 0},
    {"tab-7", "Tab 7", {"Alt+7"}, 0},
    {"tab-8", "Tab 8", {"Alt+8"}, 0},
    {"tab-9", "Tab 9", {"Alt+9"}, 0},
    {"tab-10", "Tab 10", {"Alt+0"}, 0},
};

#define COUNT(a) (sizeof(a) / sizeof((a)[0]))

/* ---- Building the table ----------------------------------------------- */

/* A program or view name, as an action context allows it. */
static bool valid_name(const char *s)
{
    if (s == NULL || *s == '\0' || strlen(s) >= NAME_MAX_LEN) return false;
    for (; *s != '\0'; s++)
        if (!((*s >= 'a' && *s <= 'z') || (*s >= '0' && *s <= '9') ||
              *s == '-' || *s == '_'))
            return false;
    return true;
}

tam_tui_actions_t *tam_tui_actions_new(const char *program)
{
    if (!valid_name(program)) {
        errno = EINVAL;
        return NULL;
    }
    tam_tui_actions_t *a = calloc(1, sizeof(*a));
    if (a != NULL) strcpy(a->program, program);
    return a;
}

void tam_tui_actions_free(tam_tui_actions_t *a)
{
    if (a == NULL) return;
    tam_actions_free(a->set);
    free(a->prefix);
    free(a->legacy);
    free(a->legacy_source);
    free(a->entries);
    free(a);
}

int tam_tui_actions_key_layer(tam_tui_actions_t *a, bool text_input,
                              const char *legacy, const char *source)
{
    if (a == NULL) {
        errno = EINVAL;
        return -1;
    }
    char *data = legacy != NULL ? strdup(legacy) : NULL;
    char *path = source != NULL ? strdup(source) : NULL;
    if ((legacy != NULL && data == NULL) || (source != NULL && path == NULL)) {
        free(data);
        free(path);
        return -1;
    }
    free(a->legacy);
    free(a->legacy_source);
    a->legacy = data;
    a->legacy_source = path;
    a->text_input = text_input;
    return 0;
}

int tam_tui_actions_add(tam_tui_actions_t *a, const char *view,
                        const tam_tui_action_t *table, size_t count)
{
    if (view == NULL) view = "default";
    if (a == NULL || (table == NULL && count > 0) || !valid_name(view)) {
        errno = EINVAL;
        return -1;
    }
    for (size_t i = 0; i < count; i++) {
        if (!valid_name(table[i].id) || table[i].title == NULL) {
            errno = EINVAL;
            return -1;
        }
        size_t at = 0;
        while (at < a->len && (strcmp(a->entries[at].view, view) != 0 ||
                               strcmp(a->entries[at].action.id,
                                      table[i].id) != 0))
            at++;
        if (at == a->cap) {
            size_t cap = a->cap != 0 ? a->cap * 2 : 32;
            entry_t *entries = realloc(a->entries, cap * sizeof(*entries));
            if (entries == NULL) return -1;
            a->entries = entries;
            a->cap = cap;
        }
        strcpy(a->entries[at].view, view);
        a->entries[at].action = table[i];
        if (at == a->len) a->len++;
    }
    return 0;
}

int tam_tui_actions_add_app(tam_tui_actions_t *a, const char *view)
{
    return tam_tui_actions_add(a, view, app_keys, COUNT(app_keys));
}

int tam_tui_actions_add_list(tam_tui_actions_t *a, const char *view)
{
    return tam_tui_actions_add(a, view, list_keys, COUNT(list_keys));
}

/* ---- Key names -------------------------------------------------------- */

bool tui_key_spec(const tam_key_event_t *key, char *out, size_t cap)
{
    static const char *const names[] = {
        [TAM_KEY_ENTER] = "Enter",     [TAM_KEY_TAB] = "Tab",
        [TAM_KEY_BACKSPACE] = "Backspace", [TAM_KEY_ESC] = "Escape",
        [TAM_KEY_UP] = "Up",           [TAM_KEY_DOWN] = "Down",
        [TAM_KEY_LEFT] = "Left",       [TAM_KEY_RIGHT] = "Right",
        [TAM_KEY_HOME] = "Home",       [TAM_KEY_END] = "End",
        [TAM_KEY_PAGE_UP] = "PageUp",  [TAM_KEY_PAGE_DOWN] = "PageDown",
        [TAM_KEY_INSERT] = "Insert",   [TAM_KEY_DELETE] = "Delete",
    };
    unsigned mods = key->mods;
    char name[16] = "";
    if (key->type == TAM_KEY_CHAR) {
        uint32_t cp = key->codepoint;
        if (cp >= 'A' && cp <= 'Z') {
            mods |= TAM_MOD_SHIFT;
            cp += 'a' - 'A';
        }
        if (cp == ' ') strcpy(name, "space");
        else if (cp > 0x20 && cp < 0x7F) {
            name[0] = (char)cp;
            name[1] = '\0';
        } else {
            if (cp < 0xa0 || cp > 0x10ffff) return false;
            snprintf(name, sizeof(name), "U%04X", (unsigned)cp);
        }
    } else if (key->type >= TAM_KEY_F1 && key->type <= TAM_KEY_F12) {
        snprintf(name, sizeof(name), "F%d", (int)(key->type - TAM_KEY_F1 + 1));
    } else if ((size_t)key->type < COUNT(names) && names[key->type] != NULL) {
        strcpy(name, names[key->type]);
    } else {
        return false;
    }
    int n = snprintf(out, cap, "%s%s%s%s",
                     (mods & TAM_MOD_CTRL) ? "Ctrl+" : "",
                     (mods & TAM_MOD_ALT) ? "Alt+" : "",
                     (mods & TAM_MOD_SHIFT) ? "Shift+" : "", name);
    return n > 0 && (size_t)n < cap;
}

/* A name from a table ("N", "g") in the form action files use. */
static bool table_spec(const char *name, size_t len, char *out, size_t cap)
{
    char one[TUI_PENDING];
    tam_key_event_t ev;
    if (len >= sizeof(one)) return false;
    memcpy(one, name, len);
    one[len] = '\0';
    return tam_key_name_parse(one, &ev) && tui_key_spec(&ev, out, cap);
}

/* ---- Loading ---------------------------------------------------------- */

typedef struct {
    char  *data;
    size_t len, cap;
    bool   failed;
} text_t;

#if defined(__GNUC__)
__attribute__((format(printf, 2, 3)))
#endif
static void append(text_t *b, const char *format, ...)
{
    if (b->failed) return;
    for (;;) {
        va_list args;
        va_start(args, format);
        int n = vsnprintf(b->data + b->len, b->cap - b->len, format, args);
        va_end(args);
        if (n >= 0 && (size_t)n < b->cap - b->len) {
            b->len += (size_t)n;
            return;
        }
        size_t cap = b->cap * 2;
        char *data = n < 0 ? NULL : realloc(b->data, cap);
        if (data == NULL) {
            b->failed = true;
            return;
        }
        b->data = data;
        b->cap = cap;
    }
}

static bool bound_in_default(const tam_tui_actions_t *a, const char *spec)
{
    for (size_t i = 0; i < a->len; i++) {
        if (strcmp(a->entries[i].view, "default") != 0) continue;
        for (int k = 0; k < TAM_TUI_KEYS_MAX; k++) {
            const char *name = a->entries[i].action.keys[k];
            char other[TUI_PENDING];
            if (name == NULL) break;
            if (table_spec(name, strlen(name), other, sizeof(other)) &&
                strcmp(other, spec) == 0)
                return true;
        }
    }
    return false;
}

/* The table as an action file. -1 with the bad name in err. */
static int write_builtin(const tam_tui_actions_t *a, text_t *b, char *err,
                         size_t cap)
{
    append(b, "version 1\n");
    for (size_t i = 0; i < a->len; i++) {
        const entry_t *e = &a->entries[i];
        bool sub = strcmp(e->view, "default") != 0;
        int sequences = 0;
        for (int k = 0; k < TAM_TUI_KEYS_MAX; k++) {
            const char *name = e->action.keys[k];
            if (name == NULL) break;
            const char *space = strchr(name, ' ');
            char first[TUI_PENDING], second[TUI_PENDING];
            bool ok = table_spec(name, space ? (size_t)(space - name)
                                             : strlen(name),
                                 first, sizeof(first)) &&
                      (!space || table_spec(space + 1, strlen(space + 1),
                                            second, sizeof(second)));
            if (!ok) {
                if (cap > 0)
                    snprintf(err, cap, "%s: unknown key \"%s\"",
                             e->action.id, name);
                return -1;
            }
            if (!space) {
                /* A view's key wins over the same key in "default". */
                append(b, "bind %s.%s %s %s%s\n", a->program, e->view, first,
                       e->action.id,
                       sub && bound_in_default(a, first) ? " replace" : "");
            } else {
                append(b,
                       "action %s.%s.%s.sequence-%d\n  context %s.%s\n"
                       "  sequence %s %s\n  command %s\nend\n",
                       a->program, e->view, e->action.id, ++sequences,
                       a->program, e->view, first, second, e->action.id);
            }
        }
    }
    return 0;
}

static void report(const struct tam_action_diag_list *diags, char *err,
                   size_t cap)
{
    if (cap == 0) return;
    for (size_t i = 0; i < diags->count; i++) {
        const struct tam_action_diag *d = &diags->items[i];
        if (d->level != TAM_ACTION_DIAG_ERROR) continue;
        snprintf(err, cap, "%s:%u: %s", d->file, (unsigned)d->line,
                 d->message);
        return;
    }
    snprintf(err, cap, "the key files could not be loaded");
}

int tam_tui_actions_load(tam_tui_actions_t *a, bool user, const char *prefix,
                         char *err, size_t cap)
{
    if (err != NULL && cap > 0) err[0] = '\0';
    if (a == NULL) {
        errno = EINVAL;
        return -1;
    }
    if (err == NULL) cap = 0;
    text_t b = {malloc(4096), 0, 4096, false};
    if (b.data == NULL) return -1;
    if (write_builtin(a, &b, err, cap) < 0) {
        free(b.data);
        errno = EINVAL;
        return -1;
    }
    if (b.failed) {
        free(b.data);
        errno = ENOMEM;
        return -1;
    }

    char path[NAME_MAX_LEN + 32];
    snprintf(path, sizeof(path), "00-builtin-%s.actions", a->program);
    struct tam_action_source base = {TAM_ACTION_LAYER_SYSTEM, path, b.data,
                                     b.len};
    struct tam_action_diag_list diags = {0};
    tam_actions_t *set = NULL;
    int rc = tam_actions_load_sources(&base, 1, &set, &diags);
    if (rc < 0) {
        report(&diags, err, cap);
    } else if (user || a->legacy != NULL) {
        tam_actions_t *merged = NULL;
        struct tam_action_diag_list more = {0};
        const char **commands = malloc((a->len + 1) * sizeof(*commands));
        for (size_t i = 0; commands != NULL && i < a->len; i++)
            commands[i] = a->entries[i].action.id;
        if (commands == NULL ||
            tam_act_load_program_keys(a->program, &base, prefix, commands,
                 a->len, a->text_input, a->legacy, a->legacy_source, user,
                 &merged, &more) < 0) {
            report(&more, err, cap);
            rc = -1; /* the built-in keys, or those already loaded, stay */
            if (a->set != NULL) {
                tam_actions_free(set);
                set = NULL;
            } else if (user && a->legacy != NULL && commands != NULL) {
                tam_actions_t *compat = NULL;
                if (tam_act_load_program_keys(a->program, &base, prefix,
                     commands, a->len, a->text_input, a->legacy,
                     a->legacy_source, false, &compat, NULL) == 0) {
                    tam_actions_free(set);
                    set = compat;
                }
            }
        } else {
            tam_actions_free(set);
            set = merged;
        }
        free(commands);
        tam_action_diag_list_free(&more);
    }
    tam_action_diag_list_free(&diags);
    free(b.data);
    a->user = user;
    if (prefix != a->prefix) {
        free(a->prefix);
        a->prefix = prefix != NULL ? strdup(prefix) : NULL;
    }
    if (set != NULL) {
        tam_actions_free(a->set);
        a->set = set;
    }
    return rc;
}

int tam_tui_actions_reload(tam_tui_actions_t *a, char *err, size_t cap)
{
    if (a == NULL || a->set == NULL) {
        errno = EINVAL;
        return -1;
    }
    return tam_tui_actions_load(a, a->user, a->prefix, err, cap);
}

const char *tui_actions_program(const tam_tui_actions_t *a)
{
    return a != NULL ? a->program : NULL;
}

/* ---- Looking up ------------------------------------------------------- */

static void context_of(const tam_tui_actions_t *a, const char *view,
                       char *out, size_t cap)
{
    snprintf(out, cap, "%s.%s", a->program, view != NULL ? view : "default");
}

/* The table entry an action-file entry names, in the view or "default". */
static const tam_tui_action_t *entry_of(const tam_tui_actions_t *a,
                                        const char *view,
                                        const struct tam_action_entry *found)
{
    if (found == NULL || found->kind != TAM_ACTION_COMMAND || found->argc < 1)
        return NULL;
    const tam_tui_action_t *fallback = NULL;
    for (size_t i = 0; i < a->len; i++) {
        if (strcmp(a->entries[i].action.id, found->argv[0]) != 0) continue;
        if (view != NULL && strcmp(a->entries[i].view, view) == 0)
            return &a->entries[i].action;
        if (strcmp(a->entries[i].view, "default") == 0)
            fallback = &a->entries[i].action;
    }
    return fallback;
}

const char *tui_actions_match(const tam_tui_actions_t *a, const char *view,
                              const char *pending, const tam_key_event_t *key,
                              bool *prefix)
{
    char spec[TUI_PENDING], context[2 * NAME_MAX_LEN + 1];
    struct tam_action_key steps[2];
    *prefix = false;
    if (a == NULL || a->set == NULL || !tui_key_spec(key, spec, sizeof(spec)))
        return NULL;
    context_of(a, view, context, sizeof(context));

    size_t n = 0;
    if (pending != NULL && pending[0] != '\0') {
        if (tam_actions_parse_key(pending, &steps[n]) < 0) return NULL;
        n++;
    }
    if (tam_actions_parse_key(spec, &steps[n]) < 0) return NULL;
    n++;

    const tam_tui_action_t *e = NULL;
    if (n == 1) {
        e = entry_of(a, view,
                     tam_actions_lookup_chord(a->set, context, &steps[0]));
        if (e != NULL) return e->id;
    }
    const struct tam_action_entry *exact = NULL;
    size_t next = 0;
    enum tam_action_seq_match m = tam_actions_lookup_sequence(
        a->set, context, steps, n, &exact, NULL, 0, &next);
    if (m == TAM_ACTION_SEQ_PREFIX) *prefix = true;
    if (m == TAM_ACTION_SEQ_EXACT) e = entry_of(a, view, exact);
    return e != NULL ? e->id : NULL;
}

const char *tam_tui_actions_lookup(const tam_tui_actions_t *a,
                                   const char *view,
                                   const tam_key_event_t *key)
{
    bool prefix;
    if (key == NULL) return NULL;
    return tui_actions_match(a, view, NULL, key, &prefix);
}

const char *tam_tui_actions_press(const tam_tui_actions_t *a, const char *view,
                                  tam_tui_press_t *s,
                                  const tam_key_event_t *key)
{
    _Static_assert(sizeof(s->first) >= TUI_PENDING, "room for a key name");
    if (key == NULL || s == NULL) return NULL;
    bool prefix = false;
    const char *id = tui_actions_match(a, view, s->first, key, &prefix);
    if (id == NULL && !prefix && s->first[0] != '\0') {
        /* The key ends the sequence and counts by itself. */
        s->first[0] = '\0';
        id = tui_actions_match(a, view, NULL, key, &prefix);
    }
    if (id != NULL || !prefix || !tui_key_spec(key, s->first, sizeof(s->first)))
        s->first[0] = '\0';
    return id;
}

size_t tam_tui_actions_list(const tam_tui_actions_t *a, const char *view,
                            const tam_tui_action_t **out, size_t max)
{
    if (a == NULL) return 0;
    if (view == NULL) view = "default";
    size_t n = 0;
    for (int pass = 0; pass < 2; pass++) {
        const char *want = pass == 0 ? view : "default";
        if (pass == 1 && strcmp(view, "default") == 0) break;
        for (size_t i = 0; i < a->len && n < max; i++) {
            if (strcmp(a->entries[i].view, want) != 0) continue;
            size_t k = 0;
            while (k < n && strcmp(out[k]->id, a->entries[i].action.id) != 0)
                k++;
            if (k == n) out[n++] = &a->entries[i].action;
        }
    }
    return n;
}

/* One key in effect: a trigger of an entry that names an action. */
typedef struct {
    const tam_tui_action_t *action;
    char                    key[2 * TUI_PENDING];
    bool                    own; /* bound in the view, not "default" */
} bound_t;

/* A key as people read it: "Ctrl+G", "Up", "g g". */
static bool show_step(const struct tam_action_key *step, char *out, size_t cap)
{
    char spec[TUI_PENDING];
    if (tam_actions_format_key(step, spec, sizeof(spec)) < 0) return false;
    tam_key_event_t ev;
    if (tam_key_name_parse(spec, &ev))
        return tam_key_name_format(&ev, out, cap) < cap;
    /* Keysym names that tam_key does not read, such as "slash" or "Prior". */
    static const struct { const char *keysym, *shown; } names[] = {
        {"Return", "Enter"},   {"BackSpace", "Backspace"},
        {"Prior", "PageUp"},   {"Next", "PageDown"},
        {"space", "Space"},    {"slash", "/"},
        {"question", "?"},     {"period", "."},
        {"comma", ","},        {"less", "<"},
        {"greater", ">"},      {"minus", "-"},
        {"plus", "+"},         {"equal", "="},
        {"asciitilde", "~"},   {"colon", ":"},
        {"semicolon", ";"},    {"apostrophe", "'"},
        {"backslash", "\\"},   {"asterisk", "*"},
    };
    const char *last = strrchr(spec, '+');
    last = last != NULL ? last + 1 : spec;
    const char *name = last;
    for (size_t i = 0; i < COUNT(names); i++)
        if (strcmp(last, names[i].keysym) == 0) name = names[i].shown;
    int n = snprintf(out, cap, "%.*s%s", (int)(last - spec), spec, name);
    return n > 0 && (size_t)n < cap;
}

/* Call `each` for every key in effect in a view (its own and "default"),
 * until it returns false. */
static void each_key(const tam_tui_actions_t *a, const char *view,
                     bool (*each)(void *ctx, const bound_t *b), void *ctx)
{
    if (a == NULL || a->set == NULL) return;
    char context[2 * NAME_MAX_LEN + 1];
    context_of(a, view, context, sizeof(context));
    size_t count = tam_actions_count(a->set);
    for (size_t i = 0; i < count; i++) {
        const struct tam_action_entry *e = tam_actions_get(a->set, i);
        const tam_tui_action_t *action;
        char fallback[2 * NAME_MAX_LEN + 1];
        context_of(a, "default", fallback, sizeof(fallback));
        if (e->disabled || (strcmp(e->context, context) != 0 &&
                            strcmp(e->context, fallback) != 0))
            continue;
        action = entry_of(a, view, e);
        if (action == NULL) continue;
        for (size_t k = 0; k < e->trigger_count; k++) {
            const struct tam_action_trigger *t = &e->triggers[k];
            bound_t b;
            b.action = action;
            b.own = strcmp(e->context, context) == 0;
            if (t->kind == TAM_ACTION_TRIGGER_CHORD) {
                /* Skip a key that another entry or an unbind took over. */
                if (tam_actions_lookup_chord(a->set, context, &t->chord) != e ||
                    !show_step(&t->chord, b.key, sizeof(b.key)))
                    continue;
            } else if (t->kind == TAM_ACTION_TRIGGER_SEQUENCE &&
                       t->sequence.count == 2) {
                const struct tam_action_entry *exact = NULL;
                size_t next = 0;
                char one[TUI_PENDING], two[TUI_PENDING];
                if (tam_actions_lookup_sequence(a->set, context,
                                                t->sequence.steps, 2, &exact,
                                                NULL, 0, &next) !=
                        TAM_ACTION_SEQ_EXACT ||
                    exact != e ||
                    !show_step(&t->sequence.steps[0], one, sizeof(one)) ||
                    !show_step(&t->sequence.steps[1], two, sizeof(two)))
                    continue;
                snprintf(b.key, sizeof(b.key), "%s %s", one, two);
            } else {
                continue;
            }
            if (!each(ctx, &b)) return;
        }
    }
}

typedef struct {
    const char *id;
    char       *buf;
    size_t      cap;
    bool        found;
} want_t;

static bool take_key(void *ctx, const bound_t *b)
{
    want_t *w = ctx;
    if (strcmp(b->action->id, w->id) != 0) return true;
    snprintf(w->buf, w->cap, "%s", b->key);
    w->found = true;
    return false;
}

bool tam_tui_actions_key(const tam_tui_actions_t *a, const char *view,
                         const char *id, char *buf, size_t cap)
{
    if (buf == NULL || cap == 0) return false;
    buf[0] = '\0';
    if (id == NULL) return false;
    want_t w = {id, buf, cap, false};
    each_key(a, view, take_key, &w);
    return w.found;
}

typedef struct {
    tam_tui_write_fn write;
    void            *ctx;
    const char      *view;
    int              rc;
    bool             no_default;
} binds_t;

static bool print_key(void *ctx, const bound_t *b)
{
    binds_t *p = ctx;
    if (!b->own && !p->no_default) return true;
    char line[512];
    int n = snprintf(line, sizeof(line), "%s\t%s\t%s\t%s\n", p->view, b->key,
                     b->action->id, b->action->title);
    if (n <= 0 || (size_t)n >= sizeof(line)) return true;
    if (p->write(p->ctx, line, (size_t)n) < 0) p->rc = -1;
    return p->rc == 0;
}

int tam_tui_actions_binds(const tam_tui_actions_t *a, tam_tui_write_fn write,
                          void *ctx)
{
    if (a == NULL || write == NULL) {
        errno = EINVAL;
        return -1;
    }
    binds_t p = {write, ctx, NULL, 0, true};
    for (size_t i = 0; i < a->len; i++)
        if (strcmp(a->entries[i].view, "default") == 0) p.no_default = false;
    const char *seen[VIEWS_MAX];
    size_t nseen = 0;
    for (size_t i = 0; i < a->len && p.rc == 0; i++) {
        size_t k = 0;
        while (k < nseen && strcmp(seen[k], a->entries[i].view) != 0) k++;
        if (k < nseen || nseen == VIEWS_MAX) continue;
        seen[nseen++] = p.view = a->entries[i].view;
        each_key(a, p.view, print_key, &p);
    }
    return p.rc;
}

struct visitor {
    void (*visit)(void *, const tam_tui_action_t *, const char *);
    void *data;
    bool own;
};

static bool visit_binding(void *ctx, const bound_t *b)
{
    struct visitor *v = ctx;
    if (b->own || !v->own) v->visit(v->data, b->action, b->key);
    return true;
}

void tam_tui_actions_each(const tam_tui_actions_t *a, const char *view, bool own,
    void (*visit)(void *, const tam_tui_action_t *, const char *), void *data)
{
    struct visitor v = {visit, data, own};
    if (visit) each_key(a, view ? view : "default", visit_binding, &v);
}
