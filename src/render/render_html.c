#include "render_internal.h"

#include <tam_uni.h>

#include <ctype.h>
#include <limits.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "html_entities.inc"

static int compare_entity(const void *key, const void *entry)
{
    const html_entity_t *entity = entry;
    return strcmp(key, entity->name);
}

static int entity_digit(unsigned char c, unsigned base)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (base == 16 && c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (base == 16 && c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static uint32_t numeric_entity_value(uint32_t cp)
{
    /* Printable assignments from the HTML numeric-reference C1 table.
     * Zero entries are control characters without a printable mapping. */
    static const uint32_t c1[] = {
        0x20ac, 0, 0x201a, 0x0192, 0x201e, 0x2026, 0x2020, 0x2021,
        0x02c6, 0x2030, 0x0160, 0x2039, 0x0152, 0, 0x017d, 0,
        0, 0x2018, 0x2019, 0x201c, 0x201d, 0x2022, 0x2013, 0x2014,
        0x02dc, 0x2122, 0x0161, 0x203a, 0x0153, 0, 0x017e, 0x0178
    };
    if (cp >= 0x80 && cp <= 0x9f) cp = c1[cp - 0x80];
    if ((cp < 0x20 && cp != '\t' && cp != '\n') || cp == 0x7f ||
        cp > 0x10ffff || (cp >= 0xd800 && cp <= 0xdfff) ||
        (cp >= 0xfdd0 && cp <= 0xfdef) || (cp & 0xfffe) == 0xfffe)
        return 0xfffd;
    return cp;
}

static size_t reader_entity(struct tam_render_buf *b, const char *s,
                            size_t n, bool visible)
{
    size_t end = 1;
    uint32_t first = 0, second = 0;
    if (end < n && s[end] == '#') {
        end++;
        unsigned base = 10;
        if (end < n && (s[end] == 'x' || s[end] == 'X')) {
            base = 16;
            end++;
        }
        size_t digits = end;
        uint32_t value = 0;
        int digit;
        while (end < n && (digit = entity_digit((unsigned char)s[end], base)) >= 0) {
            /* Saturate before the next multiplication can overflow. */
            if (value <= 0x10ffff) value = value * base + (unsigned)digit;
            end++;
        }
        if (end > digits && end < n && s[end] == ';')
            first = numeric_entity_value(value);
    } else {
        size_t name_start = end;
        while (end < n && end - name_start < HTML_ENTITY_MAX_NAME) {
            unsigned char c = (unsigned char)s[end];
            if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                  (c >= '0' && c <= '9'))) break;
            end++;
        }
        if (end > name_start && end < n && s[end] == ';') {
            char name[HTML_ENTITY_MAX_NAME + 1];
            size_t len = end - name_start;
            memcpy(name, s + name_start, len);
            name[len] = '\0';
            const html_entity_t *entry = bsearch(name, html_entities,
                sizeof(html_entities) / sizeof(html_entities[0]),
                sizeof(html_entities[0]), compare_entity);
            if (entry != NULL) {
                first = visible && strcmp(name, "bull") == 0 ? '*' : entry->first;
                second = entry->second;
            }
        }
    }
    if (!first) {
        tam__rbuf_putc(b, '&');
        return 1;
    }

    char utf8[8];
    size_t len = tam_utf8_encode(first, utf8);
    if (second != 0) len += tam_utf8_encode(second, utf8 + len);
    tam__rbuf_putn(b, utf8, len);
    return end + 1;
}

char *tam_html_decode_entities(const char *s, size_t len)
{
    struct tam_render_buf b = {0};
    size_t i = 0;
    while (i < len && !b.oom) {
        const char *amp = memchr(s + i, '&', len - i);
        size_t end = amp ? (size_t)(amp - s) : len;
        tam__rbuf_putn(&b, s + i, end - i);
        i = end;
        if (amp)
            i += reader_entity(&b, s + i, len - i, false);
    }
    char *result = b.oom ? NULL : strdup(b.data ? b.data : "");
    tam_render_buf_free(&b);
    return result;
}

static void decode_entity(struct tam_render_buf *b, const char *s, size_t len,
                          size_t *consumed, bool ascii)
{
    size_t max_scan = (len > 1 && s[1] == '#') ? 128 : 16;
    size_t i = 1;
    while (i < len && i < max_scan && s[i] != ';' && !isspace((unsigned char)s[i]))
        i++;
    if (i >= len || s[i] != ';') {
        tam__rbuf_putc(b, '&');
        *consumed = 1;
        return;
    }
    *consumed = i + 1;
    const char *ent = s + 1;
    size_t elen = i - 1;

    if (elen > 0 && ent[0] == '#') {
        uint32_t cp = 0;
        bool valid = true;
        if (elen > 1 && (ent[1] == 'x' || ent[1] == 'X')) {
            for (size_t k = 2; k < elen; k++) {
                char c = ent[k];
                if (!isxdigit((unsigned char)c)) {
                    valid = false;
                    break;
                }
                if (cp <= 0x10ffff)
                    cp = cp * 16 + (uint32_t)(isdigit((unsigned char)c)
                         ? c - '0' : tolower((unsigned char)c) - 'a' + 10);
            }
        } else {
            for (size_t k = 1; k < elen; k++) {
                if (!isdigit((unsigned char)ent[k])) {
                    valid = false;
                    break;
                }
                if (cp <= 0x10ffff)
                    cp = cp * 10 + (uint32_t)(ent[k] - '0');
            }
        }
        if (valid && elen > 1 && (isdigit((unsigned char)ent[1]) ||
            ((ent[1] == 'x' || ent[1] == 'X') && elen > 2 &&
             isxdigit((unsigned char)ent[2])))) {
            if (cp == 0 || cp > 0x10ffff || (cp >= 0xd800 && cp <= 0xdfff))
                cp = 0xfffd;
            if (ascii && cp >= 0x80) {
                tam__rbuf_putc(b, cp == 0xa0 ? ' ' : '?');
            } else {
                char utf8[4];
                size_t n = tam_utf8_encode(cp, utf8);
                tam__rbuf_putn(b, utf8, n);
            }
            return;
        }
    }

    struct {
        const char *name;
        const char *utf8;
        const char *ascii_alt;
    } map[] = {
        {"amp", "&", "&"},
        {"lt", "<", "<"},
        {"gt", ">", ">"},
        {"quot", "\"", "\""},
        {"apos", "'", "'"},
        {"nbsp", " ", " "},
        {"mdash", "\xe2\x80\x94", "--"},
        {"ndash", "\xe2\x80\x93", "-"},
        {"hellip", "\xe2\x80\xa6", "..."},
        {"ldquo", "\xe2\x80\x9c", "\""},
        {"rdquo", "\xe2\x80\x9d", "\""},
        {"lsquo", "\xe2\x80\x98", "'"},
        {"rsquo", "\xe2\x80\x99", "'"},
        {"laquo", "\xc2\xab", "<<"},
        {"raquo", "\xc2\xbb", ">>"},
        {"middot", "\xc2\xb7", "*"},
        {"deg", "\xc2\xb0", " deg"},
        {"plusmn", "\xc2\xb1", "+/-"},
        {"times", "\xc3\x97", "x"},
        {"divide", "\xc3\xb7", "/"},
        {"sect", "\xc2\xa7", "S"},
        {"para", "\xc2\xb6", "P"},
        {"bull", "\xe2\x80\xa2", "*"},
        {"copy", "\xc2\xa9", "(c)"},
        {"reg", "\xc2\xae", "(R)"},
        {"trade", "\xe2\x84\xa2", "(TM)"},
        {"euro", "\xe2\x82\xac", "EUR"},
        {"pound", "\xc2\xa3", "GBP"},
        {"yen", "\xc2\xa5", "JPY"},
        {"cent", "\xc2\xa2", "c"}
    };
    for (size_t m = 0; m < sizeof(map) / sizeof(map[0]); m++) {
        if (strlen(map[m].name) == elen &&
            memcmp(ent, map[m].name, elen) == 0) {
            tam__rbuf_puts(b, ascii ? map[m].ascii_alt : map[m].utf8);
            return;
        }
    }
    tam__rbuf_putn(b, s, *consumed);
}

static void extract_attr(const char *tag, size_t tlen, const char *attr,
                         struct tam_render_buf *out, bool ascii, bool reader)
{
    size_t alen = strlen(attr);
    for (size_t i = 0; i + alen + 1 < tlen; i++) {
        if ((i == 0 || isspace((unsigned char)tag[i - 1])) &&
            strncasecmp(tag + i, attr, alen) == 0) {
            size_t j = i + alen;
            while (j < tlen && isspace((unsigned char)tag[j]))
                j++;
            if (j >= tlen || tag[j] != '=')
                continue;
            j++;
            while (j < tlen && isspace((unsigned char)tag[j]))
                j++;
            if (j >= tlen)
                return;
            char q = (tag[j] == '"' || tag[j] == '\'') ? tag[j++] : 0;
            size_t start = j;
            while (j < tlen && (q ? tag[j] != q : !isspace((unsigned char)tag[j])))
                j++;
            for (size_t p = start; p < j;) {
                if (tag[p] == '&') {
                    size_t used = 1;
                    if (reader)
                        used = reader_entity(out, tag + p, j - p, false);
                    else
                        decode_entity(out, tag + p, j - p, &used, ascii);
                    p += used;
                } else {
                    tam__rbuf_putc(out, tag[p++]);
                }
            }
            return;
        }
    }
}

static enum tam_render_align parse_align_buf(const struct tam_render_buf *buf)
{
    if (buf->len == 6 && strncasecmp(buf->data, "center", 6) == 0)
        return TAM_RENDER_ALIGN_CENTER;
    if (buf->len == 5 && strncasecmp(buf->data, "right", 5) == 0)
        return TAM_RENDER_ALIGN_RIGHT;
    return TAM_RENDER_ALIGN_LEFT;
}

static bool tag_eq(const char *name, const char *target)
{
    return strcasecmp(name, target) == 0;
}

static unsigned char inline_tag_style(const char *name)
{
    if (tag_eq(name, "strong") || tag_eq(name, "b"))
        return TAM_RENDER_STYLE_BOLD;
    if (tag_eq(name, "em") || tag_eq(name, "i"))
        return TAM_RENDER_STYLE_ITALIC;
    if (tag_eq(name, "code") || tag_eq(name, "kbd") || tag_eq(name, "samp"))
        return TAM_RENDER_STYLE_CODE;
    if (tag_eq(name, "s") || tag_eq(name, "del"))
        return TAM_RENDER_STYLE_STRIKE;
    return TAM_RENDER_STYLE_NONE;
}

struct html_istyle {
    struct tam_render_buf *buf;
    size_t start;
    unsigned char style;
};

static void flush_istyles_for(struct html_istyle *stack, int *depth,
                              struct tam_render_buf *buf)
{
    int keep = 0;
    for (int idx = 0; idx < *depth; idx++) {
        if (stack[idx].buf == buf) {
            tam__rbuf_fill_style(buf, stack[idx].start, buf->len, stack[idx].style);
        } else {
            stack[keep++] = stack[idx];
        }
    }
    *depth = keep;
}

/* As in HTML, '<' opens markup only before a letter, '/', '!' or '?';
 * otherwise it is text ("a < b"). */
static bool tag_start(const char *src, size_t i, size_t len)
{
    if (i + 1 >= len)
        return false;
    unsigned char c = (unsigned char)src[i + 1];
    return isalpha(c) || c == '/' || c == '!' || c == '?';
}

/* Store the open cell, trimmed, in the table's last row (B6). */
static void end_cell(struct tam_render_buf *b, struct tam__rtable *table,
                     struct tam_render_buf *cell_buf,
                     struct html_istyle *istyle, int *istyle_depth)
{
    flush_istyles_for(istyle, istyle_depth, cell_buf);
    const char *cs = cell_buf->data ? cell_buf->data : "";
    size_t cstart = 0;
    size_t cl = cell_buf->len;
    while (cl > 0 && isspace((unsigned char)cs[cstart])) {
        cstart++;
        cl--;
    }
    while (cl > 0 && isspace((unsigned char)cs[cstart + cl - 1]))
        cl--;
    struct tam_render_buf trimmed;
    tam_render_buf_init(&trimmed);
    if (cl > 0) {
        tam__rbuf_putn(&trimmed, cs + cstart, cl);
        tam__rbuf_copy_spans(&trimmed, 0, cell_buf, cstart, cl);
        tam__rbuf_copy_links(&trimmed, 0, cell_buf, cstart, cl, NULL, NULL);
    }
    tam__rbuf_copy_block_anchors(&trimmed, cell_buf);
    if (trimmed.oom || cell_buf->oom) {
        b->oom = true;
        tam_render_buf_free(&trimmed);
    } else if (!tam__rtable_add_cell(table, &trimmed)) {
        b->oom = true;
    }
}

/* Two cells in every row read as a name and what it means. */
static bool pairs_only(const struct tam__rtable *t)
{
    for (size_t r = 0; r < t->nrows; r++)
        if (t->rows[r].ncols != 2)
            return false;
    return t->nrows > (t->has_header ? 1 : 0);
}

/* Lay such a table out as a term list: each first cell in bold with its
 * second cell indented below, as for <dt> and <dd>. A header row becomes
 * one section label. */
static void pair_list(struct tam_render_buf *b, const struct tam__rtable *t,
                      int width)
{
    size_t r = 0;
    if (t->has_header) {
        struct tam_render_buf label;
        tam_render_buf_init(&label);
        struct tam_render_buf *cells = t->rows[0].cells;
        tam__rbuf_putn(&label, cells[0].data, cells[0].len);
        tam__rbuf_puts(&label, " / ");
        tam__rbuf_putn(&label, cells[1].data, cells[1].len);
        tam__rbuf_blank_line(b);
        size_t start = b->len;
        tam__rbuf_copy_block_anchors(b, &cells[0]);
        tam__rbuf_copy_block_anchors(b, &cells[1]);
        tam__rbuf_wrap_styled(b, &label, width, "", "", TAM_RENDER_STYLE_NONE);
        tam__rbuf_add_block(b, start, TAM_RENDER_BLOCK_HEADING, 0);
        if (label.oom)
            b->oom = true;
        tam_render_buf_free(&label);
        r = 1;
    }
    for (; r < t->nrows; r++) {
        tam__rbuf_blank_line(b);
        for (size_t c = 0; c < 2; c++) {
            struct tam_render_buf *cell = &t->rows[r].cells[c];
            tam__rbuf_copy_block_anchors(b, cell);
            if (!cell->len)
                continue;
            if (!c)
                tam__rbuf_fill_style(cell, 0, cell->len, TAM_RENDER_STYLE_BOLD);
            size_t start = b->len;
            const char *prefix = c ? "    " : "";
            tam__rbuf_wrap_styled(b, cell, width, prefix, prefix,
                c ? TAM_RENDER_STYLE_HANGING_PREFIX : TAM_RENDER_STYLE_NONE);
            tam__rbuf_add_block(b, start, c ? TAM_RENDER_BLOCK_ITEM
                                            : TAM_RENDER_BLOCK_PARAGRAPH, 0);
        }
    }
}

static void end_table(struct tam_render_buf *b, struct tam__rtable *table,
                      int width, bool ascii, bool reader, bool lists)
{
    if (lists && table->max_cols == 2 && pairs_only(table)) {
        /* Prose in a list is retained unwrapped, like the rest. */
        pair_list(b, table, INT_MAX);
        tam__rtable_free(table);
        return;
    }
    tam__rbuf_blank_line(b);
    size_t start = b->len;
    tam__render_table(b, table, width, ascii);
    if (reader)
        tam__rbuf_add_block(b, start, TAM_RENDER_BLOCK_TABLE, 0);
    tam__rtable_free(table);
}

static void render_html(struct tam_render_buf *b, const char *src, size_t len,
                        int width, bool ascii, bool retained, bool reader,
                        bool lists)
{
    const struct tam_render_box *box = tam_render_box_chars(ascii || reader);
    if (width < 20)
        width = 20;
    int flow_width = retained ? INT_MAX : width;
    int li_level = 0;

    struct tam_render_buf text;
    tam_render_buf_init(&text);
    struct tam_render_buf link_href;
    tam_render_buf_init(&link_href);
    struct tam_render_buf link_text;
    tam_render_buf_init(&link_text);
    struct tam_render_buf attr_id;
    tam_render_buf_init(&attr_id);
    struct tam_render_buf heading_id;
    tam_render_buf_init(&heading_id);

    bool in_pre = false;
    size_t pre_start = 0;
    bool in_link = false;
    bool in_quote = false;
    bool in_li = false;
    bool in_term = false;
    bool in_definition = false;
    bool after_term = false;
    bool after_break = false;
    int prior_list_depth = -1;
    char li_fp[32] = {0};
    char li_cp[32] = {0};
    int heading = 0;
    enum tam_render_align block_align = TAM_RENDER_ALIGN_LEFT;
    enum tam_render_align container_align[8] = {TAM_RENDER_ALIGN_LEFT};
    int container_depth = 0;
    int list_depth = 0;
    bool list_ordered[8] = {false};
    int list_index[8] = {0};

    bool in_table = false;
    bool in_cell = false;
    struct tam__rtable table = {0};
    struct tam_render_buf cell_buf;
    tam_render_buf_init(&cell_buf);

    struct html_istyle istyle[16];
    int istyle_depth = 0;

    /* Tag scanning stays linear (B4): after one quoted scan runs off the
     * end, quotes are no longer trusted and a tag ends at the next '>';
     * once no '>' remains, every later '<' is text. */
    bool loose = false;
    bool no_gt = false;

    for (size_t i = 0; i < len && !b->oom;) {
        if (src[i] == '<' && tag_start(src, i, len)) {
            if (i + 3 < len && memcmp(src + i, "<!--", 4) == 0) {
                size_t cend = i + 4;
                while (cend + 2 < len && memcmp(src + cend, "-->", 3) != 0)
                    cend++;
                i = (cend + 2 < len) ? cend + 3 : len;
                continue;
            }
            size_t j = len;
            if (!loose && !no_gt) {
                char quote = 0;
                for (j = i + 1; j < len; j++) {
                    if (quote) {
                        if (src[j] == quote)
                            quote = 0;
                    } else if (src[j] == '"' || src[j] == '\'') {
                        quote = src[j];
                    } else if (src[j] == '>') {
                        break;
                    }
                }
                loose = j >= len;
            }
            if (loose && !no_gt && j >= len) {
                const char *gt = memchr(src + i + 1, '>', len - i - 1);
                if (gt)
                    j = (size_t)(gt - src);
                else
                    no_gt = true;
            }
            if (j >= len) {
                tam__rbuf_putc(&text, src[i++]);
                continue;
            }

            const char *tag = src + i + 1;
            size_t tlen = j - (i + 1);
            i = j + 1;

            bool closing = false;
            size_t k = 0;
            while (k < tlen && isspace((unsigned char)tag[k]))
                k++;
            if (k < tlen && tag[k] == '/') {
                closing = true;
                k++;
            }
            char name[32];
            size_t nlen = 0;
            while (k < tlen && !isspace((unsigned char)tag[k]) && tag[k] != '/') {
                if (nlen + 1 < sizeof(name))
                    name[nlen++] = tag[k];
                k++;
            }
            name[nlen] = '\0';

            if (!closing && (tag_eq(name, "script") || tag_eq(name, "style") ||
                             tag_eq(name, "head"))) {
                char end_tag[40];
                snprintf(end_tag, sizeof(end_tag), "</%s", name);
                size_t elen = strlen(end_tag);
                while (i < len) {
                    if (src[i] == '<' && i + elen < len &&
                        strncasecmp(src + i, end_tag, elen) == 0) {
                        while (i < len && src[i] != '>')
                            i++;
                        if (i < len)
                            i++;
                        break;
                    }
                    i++;
                }
                continue;
            }

            // Flush accumulated paragraph/heading text on block boundaries.
            bool is_heading = (name[0] == 'h' || name[0] == 'H') &&
                              name[1] >= '1' && name[1] <= '6' && name[2] == '\0';
            bool is_block = is_heading || tag_eq(name, "p") || tag_eq(name, "div") ||
                            tag_eq(name, "section") || tag_eq(name, "article") ||
                            tag_eq(name, "blockquote") || tag_eq(name, "pre") ||
                            tag_eq(name, "ul") || tag_eq(name, "ol") ||
                            tag_eq(name, "li") || tag_eq(name, "hr") ||
                            tag_eq(name, "table") || tag_eq(name, "tr") ||
                            (reader && (tag_eq(name, "dt") || tag_eq(name, "dd") ||
                                        tag_eq(name, "dl") || tag_eq(name, "aside")));

            if (is_block && text.len > 0 && !in_table) {
                flush_istyles_for(istyle, &istyle_depth, &text);
                if (heading > 0) {
                    unsigned char hstyle = heading == 1 ? TAM_RENDER_STYLE_H1
                                         : heading == 2 ? TAM_RENDER_STYLE_H2
                                                        : TAM_RENDER_STYLE_H3;
                    tam__rbuf_blank_line(b);
                    size_t h_anchor = b->len;
                    if (heading_id.len > 0) {
                        tam__rbuf_add_anchor(b, heading_id.data, heading_id.len, h_anchor);
                        tam_render_buf_clear(&heading_id);
                    }
                    if (!retained)
                        tam__rbuf_add_heading_anchor(b, text.data ? text.data : "",
                                                     text.len, h_anchor);
                    tam__rbuf_fill_style(&text, 0, text.len, hstyle);
                    size_t start = b->len;
                    tam__rbuf_wrap_styled(b, &text, flow_width, "", "", TAM_RENDER_STYLE_NONE);
                    if (reader)
                        tam__rbuf_add_aligned_block(b, start, TAM_RENDER_BLOCK_PARAGRAPH,
                                                    0, block_align);
                    if (reader)
                        tam__rbuf_add_aligned_block(b, h_anchor, TAM_RENDER_BLOCK_HEADING,
                                                    heading, block_align);
                    if (!reader && heading <= 2) {
                        int w = tam__render_str_width(text.data, text.len);
                        if (w > width)
                            w = width;
                        if (w < 3)
                            w = 3;
                        size_t rs = b->len;
                        tam__rbuf_repeat(b, heading == 1 ? box->d_h : box->h, w);
                        tam__rbuf_push_span(b, rs, b->len, TAM_RENDER_STYLE_RULE);
                        tam__rbuf_putc(b, '\n');
                    }
                    heading = 0;
                } else if (in_quote) {
                    char pfx[8];
                    if (reader)
                        pfx[0] = '\0';
                    else
                        snprintf(pfx, sizeof(pfx), "%s ", box->v);
                    tam__rbuf_blank_line(b);
                    tam__rbuf_fill_style(&text, 0, text.len, TAM_RENDER_STYLE_QUOTE);
                    size_t start = b->len;
                    tam__rbuf_wrap_styled(b, &text, flow_width, pfx, pfx, TAM_RENDER_STYLE_QUOTE);
                    if (reader)
                        tam__rbuf_add_block(b, start, TAM_RENDER_BLOCK_QUOTE, 0);
                } else if (in_li) {
                    if (reader && prior_list_depth != list_depth)
                        tam__rbuf_blank_line(b);
                    else
                        tam__rbuf_newline(b);
                    size_t start = b->len;
                    tam__rbuf_wrap_styled(b, &text, flow_width, li_fp, li_cp,
                        reader ? TAM_RENDER_STYLE_HANGING_PREFIX : TAM_RENDER_STYLE_BOLD);
                    if (reader)
                        tam__rbuf_add_block(b, start, TAM_RENDER_BLOCK_ITEM, li_level);
                    in_li = false;
                    prior_list_depth = list_depth;
                } else if (reader && (in_term || in_definition)) {
                    if (!in_definition || !after_term)
                        tam__rbuf_blank_line(b);
                    if (in_term)
                        tam__rbuf_fill_style(&text, 0, text.len, TAM_RENDER_STYLE_BOLD);
                    size_t start = b->len;
                    const char *prefix = in_definition ? "    " : "";
                    tam__rbuf_wrap_styled(b, &text, flow_width, prefix, prefix,
                        in_definition ? TAM_RENDER_STYLE_HANGING_PREFIX : TAM_RENDER_STYLE_NONE);
                    tam__rbuf_add_block(b, start, in_definition
                        ? TAM_RENDER_BLOCK_ITEM : TAM_RENDER_BLOCK_PARAGRAPH, 0);
                    after_term = in_term;
                } else {
                    if (reader && after_break)
                        tam__rbuf_newline(b);
                    else
                        tam__rbuf_blank_line(b);
                    size_t start = b->len;
                    tam__rbuf_wrap_styled(b, &text, flow_width, "", "", TAM_RENDER_STYLE_NONE);
                    if (reader)
                        tam__rbuf_add_aligned_block(b, start, TAM_RENDER_BLOCK_PARAGRAPH,
                                                    0, block_align);
                    prior_list_depth = -1;
                }
                tam_render_buf_clear(&text);
                block_align = container_depth > 0
                    ? container_align[container_depth - 1]
                    : TAM_RENDER_ALIGN_LEFT;
            }
            if (is_block) after_break = false;

            if (tag_eq(name, "div") || tag_eq(name, "section") || tag_eq(name, "article")) {
                if (!closing) {
                    enum tam_render_align inherited = container_depth > 0
                        ? container_align[container_depth - 1]
                        : TAM_RENDER_ALIGN_LEFT;
                    tam_render_buf_clear(&attr_id);
                    extract_attr(tag, tlen, "align", &attr_id, false, true);
                    enum tam_render_align a = attr_id.len > 0
                        ? parse_align_buf(&attr_id) : inherited;
                    if (container_depth < 8)
                        container_align[container_depth++] = a;
                    block_align = a;
                } else {
                    if (container_depth > 0)
                        container_depth--;
                    block_align = container_depth > 0
                        ? container_align[container_depth - 1]
                        : TAM_RENDER_ALIGN_LEFT;
                }
            } else if (tag_eq(name, "p") || is_heading) {
                enum tam_render_align inherited = container_depth > 0
                    ? container_align[container_depth - 1]
                    : TAM_RENDER_ALIGN_LEFT;
                if (!closing) {
                    tam_render_buf_clear(&attr_id);
                    extract_attr(tag, tlen, "align", &attr_id, false, true);
                    block_align = attr_id.len > 0
                        ? parse_align_buf(&attr_id) : inherited;
                } else {
                    block_align = inherited;
                }
            }

            if (!closing) {
                tam_render_buf_clear(&attr_id);
                extract_attr(tag, tlen, "id", &attr_id, ascii && !retained, reader);
                if (!retained && attr_id.len == 0 && tag_eq(name, "a"))
                    extract_attr(tag, tlen, "name", &attr_id, ascii, reader);
                bool cell_start = in_table && (tag_eq(name, "th") || tag_eq(name, "td"));
                struct tam_render_buf *anchor_dst = b;
                if (retained && !in_pre && !cell_start) {
                    if (in_cell)
                        anchor_dst = &cell_buf;
                    else if (heading || text.len || is_heading || tag_eq(name, "p") ||
                             tag_eq(name, "li") || tag_eq(name, "blockquote"))
                        anchor_dst = &text;
                }
                if (attr_id.len > 0) {
                    if (is_heading && !retained) {
                        tam_render_buf_clear(&heading_id);
                        tam__rbuf_putn(&heading_id, attr_id.data, attr_id.len);
                    } else if (!retained || !cell_start) {
                        tam__rbuf_add_anchor(anchor_dst, attr_id.data, attr_id.len,
                                             anchor_dst->len);
                    }
                }
                if (retained && tag_eq(name, "a")) {
                    tam_render_buf_clear(&attr_id);
                    extract_attr(tag, tlen, "name", &attr_id, false, reader);
                    tam__rbuf_add_anchor(anchor_dst, attr_id.data, attr_id.len,
                                         anchor_dst->len);
                }
            }

            unsigned char isty = reader && tag_eq(name, "dfn")
                ? TAM_RENDER_STYLE_ITALIC : inline_tag_style(name);
            if (isty != TAM_RENDER_STYLE_NONE && !in_pre) {
                struct tam_render_buf *cur_dst = in_link ? &link_text
                                     : in_cell ? &cell_buf
                                               : &text;
                if (!closing) {
                    if (istyle_depth < 16) {
                        istyle[istyle_depth++] = (struct html_istyle){
                            .buf = cur_dst,
                            .start = cur_dst->len,
                            .style = isty
                        };
                    }
                } else {
                    for (int idx = istyle_depth - 1; idx >= 0; idx--) {
                        if (istyle[idx].style == isty &&
                            istyle[idx].buf == cur_dst) {
                            tam__rbuf_fill_style(cur_dst, istyle[idx].start,
                                            cur_dst->len, isty);
                            memmove(&istyle[idx], &istyle[idx + 1],
                                    (size_t)(istyle_depth - 1 - idx) * sizeof(istyle[0]));
                            istyle_depth--;
                            break;
                        }
                    }
                }
                continue;
            }

            if (is_heading) {
                if (!closing) {
                    heading = name[1] - '0';
                }
            } else if (tag_eq(name, "br")) {
                if (retained && in_link)
                    tam__rbuf_putc(&link_text, in_pre ? '\n' : ' ');
                else if (in_cell)
                    tam__rbuf_putc(&cell_buf, ' ');
                else if (in_pre)
                    tam__rbuf_putc(b, '\n');
                else if (text.len > 0) {
                    flush_istyles_for(istyle, &istyle_depth, &text);
                    if (reader && !after_break)
                        tam__rbuf_blank_line(b);
                    else
                        tam__rbuf_newline(b);
                    size_t start = b->len;
                    tam__rbuf_wrap_styled(b, &text, flow_width, "", "", TAM_RENDER_STYLE_NONE);
                    if (reader)
                        tam__rbuf_add_aligned_block(b, start, TAM_RENDER_BLOCK_PARAGRAPH,
                                                    0, block_align);
                    tam_render_buf_clear(&text);
                    after_break = reader;
                } else if (reader && after_break) {
                    tam__rbuf_putc(b, '\n');
                }
            } else if (tag_eq(name, "hr")) {
                tam__rbuf_blank_line(b);
                size_t rs = b->len;
                tam__rbuf_repeat(b, box->h, width > 72 ? 72 : width);
                tam__rbuf_push_span(b, rs, b->len, TAM_RENDER_STYLE_RULE);
                tam__rbuf_putc(b, '\n');
                if (reader)
                    tam__rbuf_add_block(b, rs, TAM_RENDER_BLOCK_RULE, 0);
            } else if (tag_eq(name, "pre")) {
                if (!closing) {
                    if (reader && in_pre)
                        tam__rbuf_add_block(b, pre_start, TAM_RENDER_BLOCK_CODE, 0);
                    in_pre = true;
                    tam__rbuf_blank_line(b);
                    pre_start = b->len;
                    if (reader) tam__rbuf_puts(b, "  ");
                } else {
                    if (in_pre && b->len > pre_start)
                        tam__rbuf_fill_style(b, pre_start, b->len,
                            reader ? TAM_RENDER_STYLE_PREFORMATTED : TAM_RENDER_STYLE_CODE);
                    tam__rbuf_newline(b);
                    if (reader && in_pre)
                        tam__rbuf_add_block(b, pre_start, TAM_RENDER_BLOCK_CODE, 0);
                    in_pre = false;
                }
            } else if (tag_eq(name, "blockquote")) {
                in_quote = !closing;
            } else if (reader && tag_eq(name, "dt")) {
                in_term = !closing;
            } else if (reader && tag_eq(name, "dd")) {
                in_definition = !closing;
            } else if (tag_eq(name, "ul") || tag_eq(name, "ol")) {
                if (!closing && list_depth < 8) {
                    list_ordered[list_depth] = tag_eq(name, "ol");
                    list_index[list_depth] = 0;
                    list_depth++;
                    if (list_depth == 1)
                        tam__rbuf_blank_line(b);
                } else if (closing && list_depth > 0) {
                    list_depth--;
                }
            } else if (tag_eq(name, "li")) {
                if (!closing) {
                    if (list_depth > 0 && list_ordered[list_depth - 1])
                        list_index[list_depth - 1]++;
                    int lvl = list_depth > 0 ? list_depth - 1 : 0;
                    li_level = lvl;
                    int p = 0;
                    for (int s = 0; s < lvl * 2; s++)
                        li_fp[p++] = ' ';
                    if (list_depth > 0 && list_ordered[list_depth - 1]) {
                        int nw = snprintf(li_fp + p, sizeof(li_fp) - (size_t)p,
                                          "%d. ", list_index[list_depth - 1]);
                        int cw = p + (nw > 0 ? nw : 3);
                        memset(li_cp, ' ', (size_t)cw);
                        li_cp[cw] = '\0';
                    } else {
                        snprintf(li_fp + p, sizeof(li_fp) - (size_t)p, "%s ",
                                 reader ? "-" : box->bullet);
                        int cw = p + 2;
                        memset(li_cp, ' ', (size_t)cw);
                        li_cp[cw] = '\0';
                    }
                    in_li = true;
                } else if (in_li) {
                    if (text.len > 0) {
                        flush_istyles_for(istyle, &istyle_depth, &text);
                        if (reader && prior_list_depth != list_depth)
                            tam__rbuf_blank_line(b);
                        else
                            tam__rbuf_newline(b);
                        size_t start = b->len;
                        tam__rbuf_wrap_styled(b, &text, flow_width, li_fp, li_cp,
                            reader ? TAM_RENDER_STYLE_HANGING_PREFIX : TAM_RENDER_STYLE_BOLD);
                        if (reader)
                            tam__rbuf_add_block(b, start, TAM_RENDER_BLOCK_ITEM, li_level);
                        tam_render_buf_clear(&text);
                        prior_list_depth = list_depth;
                    }
                    in_li = false;
                }
            } else if (tag_eq(name, "a")) {
                if (!closing) {
                    in_link = true;
                    tam_render_buf_clear(&link_href);
                    tam_render_buf_clear(&link_text);
                    extract_attr(tag, tlen, "href", &link_href, ascii && !retained, reader);
                } else if (in_link) {
                    flush_istyles_for(istyle, &istyle_depth, &link_text);
                    in_link = false;
                    struct tam_render_buf *dst = in_cell ? &cell_buf
                                               : retained && in_pre ? b : &text;
                    size_t l0 = dst->len;
                    size_t l1 = l0;
                    if (link_text.len > 0) {
                        tam__rbuf_putn(dst, link_text.data, link_text.len);
                        tam__rbuf_copy_spans(dst, l0, &link_text, 0, link_text.len);
                        tam__rbuf_fill_style(dst, l0, dst->len, TAM_RENDER_STYLE_LINK);
                        l1 = dst->len;
                        if (link_href.len > 0)
                            tam__rbuf_add_link(dst, l0, l1, link_href.data, link_href.len);
                    }
                    if (!retained && link_href.len > 0 &&
                        !(link_href.len == link_text.len &&
                          memcmp(link_href.data, link_text.data, link_href.len) == 0)) {
                        size_t u0 = dst->len;
                        tam__rbuf_puts(dst, " (");
                        tam__rbuf_putn(dst, link_href.data, link_href.len);
                        tam__rbuf_putc(dst, ')');
                        tam__rbuf_push_span(dst, u0, dst->len, TAM_RENDER_STYLE_LINK_URL);
                        if (l1 == l0)
                            tam__rbuf_add_link(dst, u0 + 2, dst->len - 1,
                                          link_href.data, link_href.len);
                    }
                }
            } else if (tag_eq(name, "table")) {
                /* A cell, row or table end tag may be left out; the next
                 * cell, row or table, or the end, closes it (B6). */
                if (in_cell) {
                    end_cell(b, &table, &cell_buf, istyle, &istyle_depth);
                    in_cell = false;
                }
                if (in_table) {
                    /* A nested table: the outer table so far is shown first. */
                    end_table(b, &table, width, ascii, reader, lists);
                    in_table = false;
                }
                if (!closing) {
                    in_table = true;
                    table = (struct tam__rtable){0};
                }
            } else if (tag_eq(name, "tr") && in_table) {
                if (in_cell) {
                    end_cell(b, &table, &cell_buf, istyle, &istyle_depth);
                    in_cell = false;
                }
                if (!closing && !tam__rtable_add_row(&table))
                    b->oom = true;
            } else if ((tag_eq(name, "th") || tag_eq(name, "td")) && in_table) {
                if (!closing) {
                    if (in_cell)
                        end_cell(b, &table, &cell_buf, istyle, &istyle_depth);
                    if (table.nrows == 0 && !tam__rtable_add_row(&table))
                        b->oom = true;
                    in_cell = true;
                    tam_render_buf_clear(&cell_buf);
                    if (retained)
                        tam__rbuf_add_anchor(&cell_buf, attr_id.data, attr_id.len, 0);
                    if (tag_eq(name, "th") && table.nrows == 1)
                        table.has_header = true;
                } else if (in_cell) {
                    end_cell(b, &table, &cell_buf, istyle, &istyle_depth);
                    in_cell = false;
                }
            }
            continue;
        }

        struct tam_render_buf *dst = in_link ? &link_text
                         : in_cell ? &cell_buf
                         : in_pre  ? b
                                   : &text;
        if (src[i] == '&') {
            size_t used = 1;
            if (reader)
                used = reader_entity(dst, src + i, len - i, true);
            else
                decode_entity(dst, src + i, len - i, &used, ascii);
            i += used;
        } else if (!in_pre && isspace((unsigned char)src[i])) {
            if (dst->len > 0 && dst->data[dst->len - 1] != ' ')
                tam__rbuf_putc(dst, ' ');
            i++;
        } else {
            if (in_pre && src[i] == '\n' && dst == b) {
                tam__rbuf_putc(b, '\n');
                if (reader) tam__rbuf_puts(b, "  ");
            } else {
                tam__rbuf_putc(dst, src[i]);
            }
            i++;
        }
    }

    if (text.len > 0) {
        flush_istyles_for(istyle, &istyle_depth, &text);
        if (reader && after_break)
            tam__rbuf_newline(b);
        else
            tam__rbuf_blank_line(b);
        size_t start = b->len;
        tam__rbuf_wrap_styled(b, &text, flow_width, "", "", TAM_RENDER_STYLE_NONE);
        if (reader)
            tam__rbuf_add_aligned_block(b, start, TAM_RENDER_BLOCK_PARAGRAPH,
                                        0, block_align);
    }
    if (reader && in_pre)
        tam__rbuf_add_block(b, pre_start, TAM_RENDER_BLOCK_CODE, 0);
    if (in_cell)
        end_cell(b, &table, &cell_buf, istyle, &istyle_depth);
    if (in_table)
        end_table(b, &table, width, ascii, reader, lists);

    b->oom |= cell_buf.oom || heading_id.oom || attr_id.oom ||
              link_text.oom || link_href.oom || text.oom;
    tam_render_buf_free(&cell_buf);
    tam_render_buf_free(&heading_id);
    tam_render_buf_free(&attr_id);
    tam_render_buf_free(&link_text);
    tam_render_buf_free(&link_href);
    tam_render_buf_free(&text);
}

void tam_render_html(struct tam_render_buf *b, const char *src, size_t len,
                     int width, bool ascii)
{
    render_html(b, src, len, width, ascii, false, false, false);
}

void tam__render_html_document(struct tam_render_buf *b, const char *src,
                               size_t len, bool ascii)
{
    /* Keep structural decoration and table columns independent of reflow. */
    render_html(b, src, len, 72, ascii, true, false, false);
}

void tam_render_html_reader(struct tam_render_buf *b, const char *src,
                            size_t len, int width)
{
    render_html(b, src, len, width, false, true, true, false);
}

void tam_render_html_reader_lists(struct tam_render_buf *b, const char *src,
                                  size_t len, int width)
{
    render_html(b, src, len, width, false, true, true, true);
}
