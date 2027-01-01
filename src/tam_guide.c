#include "tam_guide.h"
#include "tam.h"
#include "tam_proc.h"
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <stdio.h>
#include <unistd.h>

/* The action table lives in libtam-tui. A program that has one links it; one
 * that only lists its own rows, such as a window, needs only the core. */
extern __typeof__(tam_tui_actions_each) tam_tui_actions_each
    __attribute__((weak));

bool tam_guide_matches(const char *text, const char *query)
{
    if (!query || !*query) return true;
    size_t n = strlen(query);
    for (; text && *text; text++)
        if (!strncasecmp(text, query, n)) return true;
    return false;
}

struct visit {
    const char *query;
    tam_guide_row_fn row;
    void *data;
    size_t count;
};

static void emit(void *ctx, const tam_tui_action_t *action, const char *key)
{
    struct visit *v = ctx;
    if (!tam_guide_matches(action->title, v->query) &&
        !tam_guide_matches(action->id, v->query) &&
        !tam_guide_matches(key, v->query)) return;
    v->row(v->data, key, action->title);
    v->count++;
}

size_t tam_guide_rows(const tam_guide_t *g, const char *query,
                      tam_guide_row_fn row, void *data)
{
    if (!g || !row) return 0;
    struct visit v = {query, row, data, 0};
    for (size_t i = 0; i < g->count; i++) {
        const tam_tui_action_t *a = &g->extra[i];
        for (size_t j = 0; j < TAM_TUI_KEYS_MAX && a->keys[j]; j++)
            emit(&v, a, a->keys[j]);
    }
    if (g->actions && tam_tui_actions_each) {
        tam_tui_actions_each(g->actions, g->view, false, emit, &v);
        if (g->window_view)
            tam_tui_actions_each(g->actions, g->window_view, true, emit, &v);
    }
    return v.count;
}

char *tam_guide_article(const char *program)
{
    if (!program || !*program || strlen(program) > 64 ||
        strspn(program, "abcdefghijklmnopqrstuvwxyz0123456789-") != strlen(program) ||
        geteuid() == 0 || geteuid() != getuid() || getegid() != getgid()) return NULL;
    char path[100];
    snprintf(path, sizeof(path), "help/programs/%s.html", program);
    const char *override = getenv("TAM_GUIDE_BIN");
    char *bin = override && *override ? strdup(override) : tam_command("tam");
    if (!bin) return NULL;
    const char *argv[] = {bin, "show", "--pipe", path, NULL};
    tam_exec_opts_t opts = {.timeout_ms = 1000, .max_output = 128 * 1024};
    tam_exec_result_t r = tam_exec_opts(argv, &opts);
    free(bin);
    char *page = NULL;
    if (!r.error && !r.exit_code && !r.timed_out && !r.truncated && r.stdout_len) {
        page = r.stdout_buf;
        r.stdout_buf = NULL;
        for (char *s = page; *s; s++)
            if ((unsigned char)*s < 32 && *s != '\n' && *s != '\t') *s = ' ';
    }
    tam_exec_result_free(&r);
    return page;
}
