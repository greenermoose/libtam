#include "render_internal.h"

#include <tam_vec.h>
#include <tam_uni.h>

#include <errno.h>
#include <stdlib.h>
#include <string.h>

struct html_row {
    struct tam_position start;
    struct tam_position end;
    int indent;
};

struct tam_html_document {
    char *text;
    off_t len;
    struct tam_render_styles styles;
    struct tam_render_links links;
    tam_vec_t rows;
    int width;
    bool wrap_words;
};

void tam_html_document_free(struct tam_html_document *doc)
{
    if (!doc)
        return;
    free(doc->text);
    tam_render_styles_free(&doc->styles);
    tam_render_links_free(&doc->links);
    tam_vec_free(&doc->rows);
    free(doc);
}

static struct tam_position wrap_position(const struct tam_html_document *doc,
                                         struct html_row *row,
                                         struct tam_position next)
{
    if (row->start.tab_left || next.tab_left || next.byte <= row->start.byte)
        return next;
    if (next.byte >= doc->len) return next;
    int after = (unsigned char)doc->text[next.byte];
    int before = (unsigned char)doc->text[next.byte - 1];
    if (before == '\n' || after == '\n' || after == '\r')
        return next;

    off_t gap = next.byte;
    while (gap > row->start.byte && doc->text[gap] != ' ')
        gap--;
    if (gap == row->start.byte)
        return next;

    off_t first = gap;
    while (first > row->start.byte && doc->text[first - 1] == ' ')
        first--;
    if (first == row->start.byte)
        return next;
    /* A break in the leading indentation would produce an empty line. */
    off_t indent = row->start.byte;
    while (indent < first && doc->text[indent] == ' ')
        indent++;
    if (indent == first)
        return next;

    row->end = (struct tam_position){.byte = first};
    do {
        gap++;
    } while (gap < doc->len && doc->text[gap] == ' ');
    return (struct tam_position){.byte = gap};
}

int tam_html_document_reflow(struct tam_html_document *doc, int width)
{
    if (!doc || width <= 0) {
        errno = EINVAL;
        return -1;
    }
    if (width == doc->width)
        return 0;

    tam_vec_t rows = TAM_VEC_INIT(struct html_row);
    struct tam_position start = {0}, next;
    size_t style = 0;
    int result, hanging = 0;
    bool hard_line = true, literal = false;
    for (;;) {
        if (doc->wrap_words && hard_line) {
            while (style < doc->styles.count && doc->styles.spans[style].end <= start.byte)
                style++;
            const struct tam_render_span *span = style < doc->styles.count
                ? &doc->styles.spans[style] : NULL;
            literal = span && span->start <= start.byte &&
                      span->style == TAM_RENDER_STYLE_PREFORMATTED;
            hanging = 0;
            if (literal && doc->len - start.byte >= 2 &&
                !memcmp(doc->text + start.byte, "  ", 2)) {
                hanging = 2;
            } else if (span && span->start == start.byte && span->end <= doc->len &&
                       span->style == TAM_RENDER_STYLE_HANGING_PREFIX) {
                hanging = tam_uni_str_width(doc->text + start.byte,
                                            (size_t)(span->end - start.byte));
            }
            int max_indent = width > 2 ? width - 2 : 0;
            if (hanging > max_indent) hanging = max_indent;
        }
        struct html_row row = {.start = start, .indent = hard_line ? 0 : hanging};
        result = tam__render_text_row(doc->text, doc->len, doc->wrap_words, start,
                                      NULL, width, row.indent, NULL, NULL, NULL, &next);
        if (result != TAM_RENDER_ROW) break;
        row.end = next;
        if (doc->wrap_words && !literal) next = wrap_position(doc, &row, next);
        if (tam_vec_push(&rows, &row) < 0)
            goto fail;
        hard_line = !next.tab_left && next.byte > 0 && doc->text[next.byte - 1] == '\n';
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

static struct tam_html_document *open_buffer(struct tam_render_buf *b, int width,
                                              bool wrap_words)
{
    if (!b || (!b->data && b->len) || width <= 0) {
        errno = EINVAL;
        return NULL;
    }
    if (b->len > INT64_MAX) {
        errno = EFBIG;
        return NULL;
    }
    if (b->oom) {
        errno = ENOMEM;
        return NULL;
    }
    struct tam_html_document *doc = calloc(1, sizeof(*doc));
    if (!doc)
        return NULL;

    doc->len = (off_t)b->len;
    if (b->len) {
        doc->text = malloc(b->len);
        if (!doc->text) goto fail;
        memcpy(doc->text, b->data, b->len);
    }

    doc->wrap_words = wrap_words;
    doc->styles = b->styles;
    doc->links = b->links;
    if (tam_html_document_reflow(doc, width) < 0) {
        doc->styles = (struct tam_render_styles){0};
        doc->links = (struct tam_render_links){0};
        goto fail;
    }

    /* Anchors emitted before a separator belong to the next content row.
     * They arrive in byte order, so each separator is scanned only once. */
    off_t next_content = 0;
    for (size_t i = 0; i < b->links.anchor_count; i++) {
        struct tam_render_anchor *anchor = &b->links.anchors[i];
        if (next_content < anchor->byte)
            next_content = anchor->byte;
        while (next_content < (off_t)b->len && b->data[next_content] == '\n')
            next_content++;
        anchor->byte = next_content == (off_t)b->len && b->len > 0
                     ? next_content - 1 : next_content;
    }
    b->styles = (struct tam_render_styles){0};
    b->links = (struct tam_render_links){0};
    return doc;

fail:;
    int error = errno;
    tam_html_document_free(doc);
    errno = error;
    return NULL;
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
    struct tam_render_buf b = {0};
    tam__render_html_document(&b, src, len, ascii);
    struct tam_html_document *doc = open_buffer(&b, width, false);
    int error = errno;
    tam_render_buf_free(&b);
    errno = error;
    return doc;
}

struct tam_html_document *tam_html_document_from_text(struct tam_render_buf *buf,
                                                       int width)
{
    return open_buffer(buf, width, true);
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
    const struct html_row *rows = doc->rows.data;
    *position = rows[row].start;
    return true;
}

bool tam_html_document_position_row(const struct tam_html_document *doc,
                                    struct tam_position position, size_t *row)
{
    if (!doc->rows.len || position.byte < 0 ||
        position.byte > doc->len ||
        (position.byte == doc->len && !position.tab_left))
        return false;
    size_t lo = 0, hi = doc->rows.len;
    const struct html_row *rows = doc->rows.data;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        const struct tam_position *start = &rows[mid].start;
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
    if (row >= doc->rows.len)
        return TAM_RENDER_EOF;
    const struct html_row *rows = doc->rows.data;
    struct tam_position next;
    return tam__render_text_row(doc->text, doc->len, doc->wrap_words,
                                rows[row].start, &rows[row].end,
                                doc->width, rows[row].indent, style, out, NULL, &next);
}

int tam_html_document_row_bytes(struct tam_html_document *doc, size_t row,
                                char *out, off_t *bytes)
{
    if (row >= doc->rows.len)
        return TAM_RENDER_EOF;
    const struct html_row *rows = doc->rows.data;
    struct tam_position next;
    return tam__render_text_row(doc->text, doc->len, doc->wrap_words,
                                rows[row].start, &rows[row].end,
                                doc->width, rows[row].indent, NULL, out, bytes, &next);
}
