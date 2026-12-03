#include "render_internal.h"

#include <tam_vec.h>

#include <errno.h>
#include <stdlib.h>

struct tam_html_document {
    struct tam_source source;
    struct tam_render_styles styles;
    struct tam_render_links links;
    tam_vec_t rows;
    int width;
};

void tam_html_document_free(struct tam_html_document *doc)
{
    if (!doc)
        return;
    tam_source_close(&doc->source);
    tam_render_styles_free(&doc->styles);
    tam_render_links_free(&doc->links);
    tam_vec_free(&doc->rows);
    free(doc);
}

int tam_html_document_reflow(struct tam_html_document *doc, int width)
{
    if (!doc || width <= 0) {
        errno = EINVAL;
        return -1;
    }
    if (width == doc->width)
        return 0;

    tam_vec_t rows = TAM_VEC_INIT(struct tam_position);
    struct tam_position start = {0}, next;
    int result;
    while ((result = tam_render_row(&doc->source, start, width, NULL, &next))
           == TAM_RENDER_ROW) {
        if (tam_vec_push(&rows, &start) < 0)
            goto fail;
        start = next;
    }
    if (result != TAM_RENDER_EOF)
        goto fail;

    tam_vec_free(&doc->rows);
    doc->rows = rows;
    doc->width = width;
    return 0;

fail:
    tam_vec_free(&rows);
    return -1;
}

struct tam_html_document *tam_html_document_open(const char *src, size_t len,
                                                 int width, bool ascii)
{
    if ((!src && len) || width <= 0) {
        errno = EINVAL;
        return NULL;
    }
    if (len > TAM_RENDER_MAX_INPUT) {
        errno = EFBIG;
        return NULL;
    }
    struct tam_html_document *doc = calloc(1, sizeof(*doc));
    if (!doc)
        return NULL;

    struct tam_render_buf b;
    tam_render_buf_init(&b);
    tam__render_html_document(&b, src, len, ascii);
    if (b.oom) {
        errno = ENOMEM;
        goto fail;
    }
    if (tam__render_buf_source(&b, &doc->source) < 0)
        goto fail;

    /* Anchors emitted before a separator belong to the next content row.
     * They arrive in byte order, so each separator is scanned only once. */
    off_t next_content = 0;
    for (size_t i = 0; i < b.links.anchor_count; i++) {
        struct tam_render_anchor *anchor = &b.links.anchors[i];
        if (next_content < anchor->byte)
            next_content = anchor->byte;
        while (next_content < (off_t)b.len && b.data[next_content] == '\n')
            next_content++;
        anchor->byte = next_content == (off_t)b.len && b.len > 0
                     ? next_content - 1 : next_content;
    }
    if (tam_html_document_reflow(doc, width) < 0)
        goto fail;

    doc->styles = b.styles;
    doc->links = b.links;
    b.styles = (struct tam_render_styles){0};
    b.links = (struct tam_render_links){0};
    tam_render_buf_free(&b);
    return doc;

fail:;
    int error = errno;
    tam_render_buf_free(&b);
    tam_html_document_free(doc);
    errno = error;
    return NULL;
}

const struct tam_render_styles *tam_html_document_styles(const struct tam_html_document *doc)
{
    return &doc->styles;
}

const struct tam_render_links *tam_html_document_links(const struct tam_html_document *doc)
{
    return &doc->links;
}

size_t tam_html_document_row_count(const struct tam_html_document *doc)
{
    return doc->rows.len;
}

bool tam_html_document_row_position(const struct tam_html_document *doc, size_t row,
                                    struct tam_position *position)
{
    if (row >= doc->rows.len)
        return false;
    const struct tam_position *starts = doc->rows.data;
    *position = starts[row];
    return true;
}

bool tam_html_document_position_row(const struct tam_html_document *doc,
                                    struct tam_position position, size_t *row)
{
    if (!doc->rows.len || position.byte < 0 ||
        position.byte > doc->source.size ||
        (position.byte == doc->source.size && !position.tab_left))
        return false;
    size_t lo = 0, hi = doc->rows.len;
    const struct tam_position *starts = doc->rows.data;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        const struct tam_position *start = &starts[mid];
        /* A tab continuation still has the same byte with fewer cells left. */
        if (start->byte < position.byte ||
            (start->byte == position.byte && start->tab_left >= position.tab_left))
            lo = mid + 1;
        else
            hi = mid;
    }
    if (!lo)
        return false;
    *row = lo - 1;
    return true;
}

int tam_html_document_row(struct tam_html_document *doc, size_t row,
                          const struct tam_render_row_style *style, char *out)
{
    struct tam_position start, next;
    if (!tam_html_document_row_position(doc, row, &start))
        return TAM_RENDER_EOF;
    return tam_render_row_styled(&doc->source, start, doc->width, 0, false,
                                 style, out, &next);
}

int tam_html_document_row_bytes(struct tam_html_document *doc, size_t row,
                                char *out, off_t *bytes)
{
    struct tam_position start;
    if (!tam_html_document_row_position(doc, row, &start))
        return TAM_RENDER_EOF;
    return tam__render_row_bytes(&doc->source, start, doc->width, out, bytes);
}
