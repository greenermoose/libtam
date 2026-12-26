/* SPDX-License-Identifier: GPL-3.0-or-later */
/* libtam-tui: a list with actions and a question, drawn into memory and
 * printed, so it runs anywhere. A program on a terminal puts a tam_tty_t in
 * the options instead, and feeds what it reads from tam_tty_read. */
#include <stdio.h>
#include <string.h>

#include "tam_tui.h"

static const char *const names[] = {"drafts/", "notes.md", "report.pdf"};

static size_t count(void *ctx)
{
    (void)ctx;
    return 3;
}

static void row(void *ctx, size_t i, tam_tui_row_t *out)
{
    (void)ctx;
    out->cells[0] = names[i];
}

static const tam_tui_action_t own[] = {
    {"delete", "Delete", {"Delete"}, TAM_TUI_MENU},
};

static void show(tam_tui_t *t, tam_tui_list_t *list,
                 const tam_tui_list_model_t *model)
{
    const tam_tui_status_t status = {.left = "3 rows",
                                     .hints = tam_tui_hints(t)};
    tam_tui_frame_begin(t);
    tam_tui_title(t, "demo", "/home/sam");
    tam_tui_list_draw(t, tam_tui_body(t), list, model, true);
    tam_tui_status(t, &status);
    if (tam_tui_frame_end(t) < 0) return;
    tam_tui_rect_t screen = tam_tui_screen(t);
    for (int y = 0; y < screen.rows; y++) {
        tam_tui_cell_t cell;
        for (int x = 0; tam_tui_cell(t, y, x, &cell); x++)
            fputs(cell.text, stdout);
        putchar('\n');
    }
}

/* What a program's loop does with each thing it reads. */
static void input(tam_tui_t *t, const char *bytes, tam_tui_list_t *list)
{
    size_t len = strlen(bytes);
    while (len > 0) {
        int took = tam_tui_feed(t, bytes, len);
        if (took <= 0) return;
        bytes += took;
        len -= (size_t)took;
        tam_tui_event_t ev;
        while (tam_tui_next(t, &ev) == 1) {
            if (ev.type == TAM_TUI_EVENT_ACTION &&
                !tam_tui_list_action(list, 3, ev.action) &&
                strcmp(ev.action, "delete") == 0)
                tam_tui_confirm(t, "Delete this file?", false);
            if (ev.type == TAM_TUI_EVENT_ANSWER)
                printf("answered %s\n", ev.yes ? "yes" : "no");
        }
    }
}

int main(void)
{
    const tam_tui_options_t options = {.rows = 6, .cols = 60,
                                       .chars = TAM_TUI_CHARS_ASCII};
    tam_tui_t *t = tam_tui_open(&options);
    tam_tui_actions_t *actions = tam_tui_actions_new("demo");
    char error[256];
    if (t == NULL || actions == NULL ||
        tam_tui_actions_add_app(actions, "default") < 0 ||
        tam_tui_actions_add_list(actions, "default") < 0 ||
        tam_tui_actions_add(actions, "default", own, 1) < 0 ||
        tam_tui_actions_load(actions, false, NULL, error,
                             sizeof(error)) < 0) {
        perror("demo");
        tam_tui_actions_free(actions);
        tam_tui_close(t);
        return 1;
    }
    tam_tui_use(t, actions, "default");
    tam_tui_list_t list = {0};
    const tam_tui_list_model_t model = {.count = count, .row = row};

    show(t, &list, &model);
    input(t, "j\x1b[3~", &list); /* down, Delete */
    show(t, &list, &model);
    input(t, "n", &list);
    tam_tui_close(t);
    tam_tui_actions_free(actions);
    return 0;
}
