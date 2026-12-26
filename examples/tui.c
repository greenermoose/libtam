/* SPDX-License-Identifier: GPL-3.0-or-later */
/* libtam-tui: draw one frame of a list and a status line into memory and
 * print it, so it runs anywhere. A program on a terminal puts a tam_tty_t in
 * the options instead. */
#include <stdio.h>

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

int main(void)
{
    const tam_tui_options_t options = {.rows = 6, .cols = 40,
                                       .chars = TAM_TUI_CHARS_ASCII};
    tam_tui_t *t = tam_tui_open(&options);
    if (t == NULL) {
        perror("tam_tui_open");
        return 1;
    }
    tam_tui_list_t list = {.current = 1};
    const tam_tui_list_model_t model = {.count = count, .row = row};
    const tam_tui_status_t status = {.left = "3 rows", .hints = "Ctrl+G Help"};

    tam_tui_frame_begin(t);
    tam_tui_title(t, "demo", "/home/sam");
    tam_tui_list_draw(t, tam_tui_body(t), &list, &model, true);
    tam_tui_status(t, &status);
    if (tam_tui_frame_end(t) < 0) {
        tam_tui_close(t);
        return 1;
    }
    tam_tui_rect_t screen = tam_tui_screen(t);
    for (int y = 0; y < screen.rows; y++) {
        tam_tui_cell_t cell;
        for (int x = 0; tam_tui_cell(t, y, x, &cell); x++)
            fputs(cell.text, stdout);
        putchar('\n');
    }
    tam_tui_close(t);
    return 0;
}
