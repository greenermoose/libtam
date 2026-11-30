/* libtam render example: render Markdown and HTML into memory and show a few
 * lines.  No files are written and no terminal control sequences are sent.
 * Build: cc -std=c17 -D_GNU_SOURCE -D_FILE_OFFSET_BITS=64 \
 *            $(pkg-config --cflags --libs libtam-render) -o render render.c
 */
#include <stdio.h>
#include <string.h>

#include <tam_render.h>

#define PREVIEW_LINES 5

static void print_preview(const char *label, const struct tam_render_buf *b)
{
    size_t pos = 0;
    unsigned lines = 0;

    printf("%s (%zu bytes):\n", label, b->len);
    while (pos < b->len && lines < PREVIEW_LINES) {
        size_t end = pos;

        while (end < b->len && b->data[end] != '\n')
            ++end;
        printf("  %.*s\n", (int)(end - pos), b->data + pos);
        ++lines;
        if (end == b->len)
            break;
        pos = end + 1;
    }
}

int main(void)
{
    static const char markdown[] =
        "# Heading\n\nHello *world*.\n\n- one\n- two\n";
    static const char html[] =
        "<h1>Heading</h1><p>Hello <b>world</b>.</p>\n";
    struct tam_render_buf md;
    struct tam_render_buf htm;

    tam_render_buf_init(&md);
    tam_render_buf_init(&htm);
    tam_render_markdown(&md, markdown, strlen(markdown), 72, false);
    tam_render_html(&htm, html, strlen(html), 72, false);

    if (md.oom || htm.oom) {
        fputs("render example: out of memory\n", stderr);
    } else {
        print_preview("Markdown", &md);
        print_preview("HTML", &htm);
    }

    tam_render_buf_free(&md);
    tam_render_buf_free(&htm);
    return 0;
}
