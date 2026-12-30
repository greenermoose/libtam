#include "render_internal.h"

#include <ctype.h>
#include <limits.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* Inline Markdown runs in time linear in its input (B4) and in bounded
 * stack (B5): every '[' and '(' finds its partner through a table built
 * once per run, each other scanner remembers where a failed search ended,
 * and spans nested deeper than MD_MAX_NEST render as plain text. */
#define MD_MAX_NEST  32
#define MD_MAX_TICKS 32  /* a longer backtick run never opens a code span */
#define MD_NONE      UINT32_MAX

struct md_inline {
    const char     *base;   /* the run the table describes */
    const uint32_t *match;  /* at '[' or '(': offset of its partner, else MD_NONE */
    bool reader;            /* show a link's label without its address */
};

/* Pair `open` with `close` across s[0..len), as the old forward scans did:
 * brackets skip backslash escapes, parentheses do not. The open's slot
 * holds the previous open while it waits on the stack. */
static void pair_pass(uint32_t *match, const char *s, size_t len,
                      char open, char close, bool escapes)
{
    uint32_t top = MD_NONE;
    for (size_t k = 0; k < len; k++) {
        if (escapes && s[k] == '\\' && k + 1 < len) {
            k++;
        } else if (s[k] == open) {
            match[k] = top;
            top = (uint32_t)k;
        } else if (s[k] == close && top != MD_NONE) {
            uint32_t p = top;
            top = match[p];
            match[p] = (uint32_t)k;
        }
    }
    while (top != MD_NONE) {
        uint32_t p = top;
        top = match[p];
        match[p] = MD_NONE;
    }
}

/* The partner of the opener at s[pos], when it lies inside s[0..len). */
static bool partner(const struct md_inline *c, const char *s, size_t len,
                    size_t pos, size_t *out)
{
    if (!c->match)
        return false;
    size_t off = (size_t)(s - c->base);
    uint32_t m = c->match[off + pos];
    if (m == MD_NONE || (size_t)m <= off + pos || (size_t)m - off >= len)
        return false;
    *out = (size_t)m - off;
    return true;
}

static bool autolink_scheme(const char *u, size_t ulen)
{
    return (ulen > 7 && strncasecmp(u, "http://", 7) == 0) ||
           (ulen > 8 && strncasecmp(u, "https://", 8) == 0) ||
           (ulen > 7 && strncasecmp(u, "mailto:", 7) == 0);
}

static void inline_span(const struct md_inline *c, struct tam_render_buf *out,
                        const char *s, size_t len, int depth)
{
    if (depth > MD_MAX_NEST) {
        tam__rbuf_putn(out, s, len);
        return;
    }
    /* Where failed searches ended, so no later candidate repeats them. */
    size_t tick_none[MD_MAX_TICKS + 1] = {0}; /* no run of this length at or after */
    size_t pair_none[3] = {SIZE_MAX, SIZE_MAX, SIZE_MAX}; /* no "**", "__", "~~" at or after */
    size_t single_none[2] = {SIZE_MAX, SIZE_MAX}; /* no '*' or '_' closer at or after */
    size_t auto_end = 0;    /* a '<' before this ends its scan there */
    bool auto_gt = false;   /* and that end is a '>' */
    for (size_t t = 0; t <= MD_MAX_TICKS; t++)
        tick_none[t] = SIZE_MAX;

    for (size_t i = 0; i < len;) {
        if (s[i] == '\\' && i + 1 < len && ispunct((unsigned char)s[i + 1])) {
            tam__rbuf_putc(out, s[i + 1]);
            i += 2;
            continue;
        }
        if (s[i] == '`') {
            size_t ticks = 0;
            while (i + ticks < len && s[i + ticks] == '`')
                ticks++;
            size_t j = i + ticks;
            bool found = false;
            if (ticks <= MD_MAX_TICKS && j < tick_none[ticks]) {
                while (j < len) {
                    if (s[j] == '`') {
                        size_t close_t = 0;
                        while (j + close_t < len && s[j + close_t] == '`')
                            close_t++;
                        if (close_t == ticks) {
                            size_t s0 = out->len;
                            tam__rbuf_putn(out, s + i + ticks, j - (i + ticks));
                            tam__rbuf_push_span(out, s0, out->len, TAM_RENDER_STYLE_CODE);
                            i = j + close_t;
                            found = true;
                            break;
                        }
                        j += close_t;
                    } else {
                        j++;
                    }
                }
                if (!found)
                    tick_none[ticks] = i + ticks;
            }
            if (!found) {
                tam__rbuf_putn(out, s + i, ticks);
                i += ticks;
            }
            continue;
        }
        if ((s[i] == '!' && i + 1 < len && s[i + 1] == '[') || s[i] == '[') {
            bool is_img = (s[i] == '!');
            size_t start = is_img ? i + 2 : i + 1;
            size_t close_b = 0, url_end = 0;
            if (partner(c, s, len, start - 1, &close_b) &&
                close_b + 1 < len && s[close_b + 1] == '(' &&
                partner(c, s, len, close_b + 1, &url_end)) {
                size_t url_start = close_b + 2;
                size_t lbl_len = close_b - start;
                size_t url_len = url_end - url_start;
                while (url_len > 0 && isspace((unsigned char)s[url_start])) {
                    url_start++;
                    url_len--;
                }
                while (url_len > 0 && isspace((unsigned char)s[url_start + url_len - 1]))
                    url_len--;
                /* Strip optional angle brackets <url> and optional title after whitespace. */
                if (url_len >= 2 && s[url_start] == '<') {
                    const char *gt = memchr(s + url_start + 1, '>', url_len - 1);
                    if (gt) {
                        url_start++;
                        url_len = (size_t)(gt - (s + url_start));
                    }
                } else {
                    for (size_t u = 0; u < url_len; u++) {
                        if (isspace((unsigned char)s[url_start + u])) {
                            url_len = u;
                            break;
                        }
                    }
                }
                if (is_img) {
                    size_t s0 = out->len;
                    tam__rbuf_puts(out, "[image: ");
                    inline_span(c, out, s + start, lbl_len, depth + 1);
                    tam__rbuf_putc(out, ']');
                    tam__rbuf_fill_style(out, s0, out->len, TAM_RENDER_STYLE_LINK_URL);
                } else {
                    size_t s0 = out->len;
                    inline_span(c, out, s + start, lbl_len, depth + 1);
                    size_t s1 = out->len;
                    tam__rbuf_fill_style(out, s0, s1, TAM_RENDER_STYLE_LINK);
                    if (url_len > 0 && s1 > s0)
                        tam__rbuf_add_link(out, s0, s1, s + url_start, url_len);
                    if (c->reader) {
                        if (url_len > 0 && s1 == s0) {
                            tam__rbuf_putn(out, s + url_start, url_len);
                            tam__rbuf_push_span(out, s0, out->len, TAM_RENDER_STYLE_LINK);
                            tam__rbuf_add_link(out, s0, out->len, s + url_start, url_len);
                        }
                    } else if (url_len > 0 &&
                        !(url_len == lbl_len &&
                          memcmp(s + start, s + url_start, url_len) == 0)) {
                        size_t u0 = out->len;
                        tam__rbuf_puts(out, " (");
                        tam__rbuf_putn(out, s + url_start, url_len);
                        tam__rbuf_putc(out, ')');
                        tam__rbuf_push_span(out, u0, out->len, TAM_RENDER_STYLE_LINK_URL);
                        if (s1 == s0)
                            tam__rbuf_add_link(out, u0 + 2, out->len - 1,
                                          s + url_start, url_len);
                    }
                }
                i = url_end + 1;
                continue;
            }
        }
        if (s[i] == '<') {
            /* The scan stops at the first '>' or space, wherever it began,
             * so a '<' inside an earlier scan shares that scan's end. */
            if (i >= auto_end) {
                size_t gt = i + 1;
                while (gt < len && s[gt] != '>' && !isspace((unsigned char)s[gt]))
                    gt++;
                auto_end = gt;
                auto_gt = gt < len && s[gt] == '>';
            }
            if (auto_gt) {
                size_t ulen = auto_end - (i + 1);
                const char *u = s + i + 1;
                if (autolink_scheme(u, ulen)) {
                    size_t s0 = out->len;
                    tam__rbuf_putn(out, u, ulen);
                    tam__rbuf_push_span(out, s0, out->len, TAM_RENDER_STYLE_LINK);
                    tam__rbuf_add_link(out, s0, out->len, u, ulen);
                    i = auto_end + 1;
                    continue;
                }
            }
        }
        int mi = s[i] == '*' ? 0 : s[i] == '_' ? 1 : s[i] == '~' ? 2 : -1;
        if (mi >= 0 && i + 1 < len && s[i + 1] == s[i] && i + 2 < pair_none[mi]) {
            char mark = s[i];
            size_t j = i + 2;
            bool closed = false;
            while (j + 1 < len) {
                if (s[j] == mark && s[j + 1] == mark) {
                    closed = true;
                    break;
                }
                j++;
            }
            if (closed) {
                size_t s0 = out->len;
                inline_span(c, out, s + i + 2, j - (i + 2), depth + 1);
                tam__rbuf_fill_style(out, s0, out->len,
                                mark == '~' ? TAM_RENDER_STYLE_STRIKE : TAM_RENDER_STYLE_BOLD);
                i = j + 2;
                continue;
            }
            pair_none[mi] = i + 2;
        }
        if ((mi == 0 || mi == 1) && i + 1 < len &&
            !isspace((unsigned char)s[i + 1]) &&
            (mi == 0 || i == 0 || !isalnum((unsigned char)s[i - 1])) &&
            i + 1 < single_none[mi]) {
            char mark = s[i];
            size_t j = i + 1;
            bool closed = false;
            while (j < len) {
                if (s[j] == mark && !isspace((unsigned char)s[j - 1])) {
                    closed = true;
                    break;
                }
                j++;
            }
            if (closed) {
                size_t s0 = out->len;
                inline_span(c, out, s + i + 1, j - (i + 1), depth + 1);
                tam__rbuf_fill_style(out, s0, out->len, TAM_RENDER_STYLE_ITALIC);
                i = j + 1;
                continue;
            }
            single_none[mi] = i + 1;
        }
        tam__rbuf_putc(out, s[i++]);
    }
}

static void inline_md(struct tam_render_buf *out, const char *s, size_t len,
                      bool reader)
{
    struct md_inline c = { .base = s, .match = NULL, .reader = reader };
    uint32_t *match = NULL;
    if (len > 0 && memchr(s, '[', len)) {
        if (len >= MD_NONE || !(match = tam_reallocarray(NULL, len, sizeof(*match)))) {
            out->oom = true;
            return;
        }
        memset(match, 0xff, len * sizeof(*match));
        pair_pass(match, s, len, '[', ']', true);
        pair_pass(match, s, len, '(', ')', false);
        c.match = match;
    }
    inline_span(&c, out, s, len, 0);
    free(match);
}

static size_t next_line(const char *src, size_t len, size_t pos,
                        const char **line_out, size_t *line_len)
{
    *line_out = src + pos;
    size_t i = pos;
    while (i < len && src[i] != '\n')
        i++;
    size_t n = i - pos;
    if (n > 0 && src[pos + n - 1] == '\r')
        n--;
    *line_len = n;
    return i < len ? i + 1 : len;
}

static bool is_hrule(const char *line, size_t len)
{
    size_t i = 0;
    while (i < len && line[i] == ' ')
        i++;
    if (i >= len)
        return false;
    char ch = line[i];
    if (ch != '-' && ch != '*' && ch != '_')
        return false;
    int count = 0;
    for (; i < len; i++) {
        if (line[i] == ch)
            count++;
        else if (line[i] != ' ' && line[i] != '\t')
            return false;
    }
    return count >= 3;
}

static bool is_table_sep(const char *line, size_t len)
{
    bool has_dash = false;
    bool has_pipe = false;
    for (size_t i = 0; i < len; i++) {
        char c = line[i];
        if (c == '-')
            has_dash = true;
        else if (c == '|')
            has_pipe = true;
        else if (c != ':' && c != ' ' && c != '\t')
            return false;
    }
    return has_dash && has_pipe;
}

static bool parse_table_row(const char *line, size_t len, struct tam__rtable *t,
                            bool reader)
{
    size_t i = 0;
    while (i < len && isspace((unsigned char)line[i]))
        i++;
    if (i >= len || line[i] != '|')
        return false;

    size_t end = len;
    while (end > i && isspace((unsigned char)line[end - 1]))
        end--;
    if (end > i && line[end - 1] == '|')
        end--;
    i++;

    size_t cap = 4;
    size_t ncols = 0;
    struct tam_render_buf *cells = calloc(cap, sizeof(*cells));
    if (!cells)
        return false;

    struct tam_render_buf cell;
    while (i <= end) {
        size_t start = i;
        while (i < end && !(line[i] == '|' && (i == 0 || line[i - 1] != '\\')))
            i++;
        size_t cs = start;
        size_t ce = i;
        while (cs < ce && isspace((unsigned char)line[cs]))
            cs++;
        while (ce > cs && isspace((unsigned char)line[ce - 1]))
            ce--;
        tam_render_buf_init(&cell);
        inline_md(&cell, line + cs, ce - cs, reader);
        if (ncols == cap) {
            cap *= 2;
            struct tam_render_buf *grown = realloc(cells, cap * sizeof(*cells));
            if (!grown) {
                tam_render_buf_free(&cell);
                for (size_t k = 0; k < ncols; k++)
                    tam_render_buf_free(&cells[k]);
                free(cells);
                return false;
            }
            cells = grown;
        }
        cells[ncols++] = cell;
        if (i >= end)
            break;
        i++;
    }

    struct tam__rtable_row *row = tam__rtable_add_row(t);
    if (!row) {
        for (size_t k = 0; k < ncols; k++)
            tam_render_buf_free(&cells[k]);
        free(cells);
        return false;
    }
    *row = (struct tam__rtable_row){.cells = cells, .ncols = ncols, .cap = cap};
    if (ncols > t->max_cols)
        t->max_cols = ncols;
    return true;
}

static bool parse_list_item(const char *line, size_t len, int *indent_out,
                            bool *ordered_out, char *num_buf, size_t num_cap,
                            size_t *content_offset)
{
    size_t i = 0;
    int indent = 0;
    while (i < len && (line[i] == ' ' || line[i] == '\t')) {
        indent += (line[i] == '\t') ? 4 : 1;
        i++;
    }
    if (i < len && (line[i] == '-' || line[i] == '*' || line[i] == '+') &&
        i + 1 < len && line[i + 1] == ' ') {
        *indent_out = indent;
        *ordered_out = false;
        *content_offset = i + 2;
        return true;
    }
    size_t d = i;
    while (d < len && isdigit((unsigned char)line[d]))
        d++;
    if (d > i && d - i < num_cap - 2 && d + 1 < len &&
        (line[d] == '.' || line[d] == ')') && line[d + 1] == ' ') {
        memcpy(num_buf, line + i, d - i + 1);
        num_buf[d - i + 1] = '\0';
        *indent_out = indent;
        *ordered_out = true;
        *content_offset = d + 2;
        return true;
    }
    return false;
}

static bool is_atx_heading(const char *line, size_t len, int *level_out,
                           size_t *text_start, size_t *text_end)
{
    size_t i = 0;
    while (i < len && i < 3 && line[i] == ' ')
        i++;
    if (i >= len || line[i] != '#')
        return false;
    size_t h = 0;
    while (i + h < len && h < 6 && line[i + h] == '#')
        h++;
    if (i + h >= len || (line[i + h] != ' ' && line[i + h] != '\t'))
        return false;
    size_t ts = i + h;
    while (ts < len && isspace((unsigned char)line[ts]))
        ts++;
    size_t te = len;
    while (te > ts && isspace((unsigned char)line[te - 1]))
        te--;
    size_t hc = te;
    while (hc > ts && line[hc - 1] == '#')
        hc--;
    if (hc < te && (hc == ts || isspace((unsigned char)line[hc - 1]))) {
        te = hc;
        while (te > ts && isspace((unsigned char)line[te - 1]))
            te--;
    }
    if (level_out)
        *level_out = (int)h;
    if (text_start)
        *text_start = ts;
    if (text_end)
        *text_end = te;
    return true;
}

static bool is_list_continuation(const char *src, size_t len, const char *cl,
                                 size_t clen, size_t cnext)
{
    size_t cws = 0;
    while (cws < clen && isspace((unsigned char)cl[cws]))
        cws++;
    if (cws == clen)
        return false;
    if (clen - cws >= 3 &&
        ((cl[cws] == '`' && cl[cws + 1] == '`' && cl[cws + 2] == '`') ||
         (cl[cws] == '~' && cl[cws + 1] == '~' && cl[cws + 2] == '~')))
        return false;
    if (is_atx_heading(cl, clen, NULL, NULL, NULL))
        return false;
    if (is_hrule(cl, clen))
        return false;
    if (cl[cws] == '>')
        return false;
    if (cl[cws] == '|' && cnext < len) {
        const char *l2 = NULL;
        size_t l2_len = 0;
        next_line(src, len, cnext, &l2, &l2_len);
        if (is_table_sep(l2, l2_len))
            return false;
    }
    int dummy_indent = 0;
    bool dummy_ordered = false;
    char dummy_num[16] = {0};
    size_t dummy_off = 0;
    if (parse_list_item(cl, clen, &dummy_indent, &dummy_ordered, dummy_num,
                        sizeof(dummy_num), &dummy_off))
        return false;
    return true;
}

static void emit_heading(struct tam_render_buf *b, int level, const char *text,
                         size_t len, int width, bool ascii, bool reader)
{
    const struct tam_render_box *box = tam_render_box_chars(ascii);
    unsigned char hstyle = level == 1 ? TAM_RENDER_STYLE_H1
                         : level == 2 ? TAM_RENDER_STYLE_H2
                                      : TAM_RENDER_STYLE_H3;
    tam__rbuf_blank_line(b);
    size_t anchor_byte = b->len;
    struct tam_render_buf tmp;
    tam_render_buf_init(&tmp);
    inline_md(&tmp, text, len, reader);
    tam__rbuf_fill_style(&tmp, 0, tmp.len, hstyle);
    const char *s = tmp.data ? tmp.data : "";
    tam__rbuf_add_heading_anchor(b, s, tmp.len, anchor_byte);

    tam__rbuf_wrap_styled(b, &tmp, reader ? INT_MAX : width, "", "", TAM_RENDER_STYLE_NONE);
    if (reader) {
        tam__rbuf_add_block(b, anchor_byte, TAM_RENDER_BLOCK_HEADING, level);
    } else if (level <= 2) {
        int w = tam__render_str_width(s, strlen(s));
        if (w > width)
            w = width;
        if (w < 3)
            w = 3;
        size_t rs = b->len;
        tam__rbuf_repeat(b, level == 1 ? box->d_h : box->h, w);
        tam__rbuf_push_span(b, rs, b->len, TAM_RENDER_STYLE_RULE);
        tam__rbuf_putc(b, '\n');
    }
    tam_render_buf_free(&tmp);
}

/* Write out the paragraph collected so far, if any. */
static void flush_para(struct tam_render_buf *b, struct tam_render_buf *para,
                       int width, bool reader)
{
    if (para->len == 0)
        return;
    tam__rbuf_blank_line(b);
    size_t start = b->len;
    tam__rbuf_wrap_styled(b, para, width, "", "", TAM_RENDER_STYLE_NONE);
    if (reader)
        tam__rbuf_add_block(b, start, TAM_RENDER_BLOCK_PARAGRAPH, 0);
    b->oom |= para->oom;
    tam_render_buf_clear(para);
}

static void render_markdown(struct tam_render_buf *b, const char *src, size_t len,
                            int width, bool ascii, bool reader)
{
    const struct tam_render_box *box = tam_render_box_chars(ascii);
    if (width < 20)
        width = 20;
    int flow_width = reader ? INT_MAX : width;

    struct tam_render_buf para;
    tam_render_buf_init(&para);

    size_t pos = 0;
    while (pos < len) {
        const char *line = NULL;
        size_t llen = 0;
        size_t next = next_line(src, len, pos, &line, &llen);

        // Blank line flushes any pending paragraph.
        size_t ws = 0;
        while (ws < llen && isspace((unsigned char)line[ws]))
            ws++;
        if (ws == llen) {
            flush_para(b, &para, flow_width, reader);
            pos = next;
            continue;
        }

        // Fenced code block (``` or ~~~).
        if (llen >= 3 && ((line[0] == '`' && line[1] == '`' && line[2] == '`') ||
                          (line[0] == '~' && line[1] == '~' && line[2] == '~'))) {
            flush_para(b, &para, flow_width, reader);
            char fence = line[0];
            size_t flen = 0;
            while (flen < llen && line[flen] == fence)
                flen++;
            size_t ls = flen;
            while (ls < llen && isspace((unsigned char)line[ls]))
                ls++;
            size_t le = llen;
            while (le > ls && isspace((unsigned char)line[le - 1]))
                le--;
            bool is_mermaid = (le - ls == 7 &&
                               strncasecmp(line + ls, "mermaid", 7) == 0);

            struct tam_render_buf code;
            tam_render_buf_init(&code);
            pos = next;
            while (pos < len) {
                const char *cl = NULL;
                size_t clen = 0;
                size_t cnext = next_line(src, len, pos, &cl, &clen);
                size_t cf = 0;
                while (cf < clen && cl[cf] == fence)
                    cf++;
                bool only_ws = true;
                for (size_t k = cf; k < clen; k++) {
                    if (!isspace((unsigned char)cl[k])) {
                        only_ws = false;
                        break;
                    }
                }
                pos = cnext;
                if (cf >= flen && only_ws)
                    break;
                tam__rbuf_putn(&code, cl, clen);
                tam__rbuf_putc(&code, '\n');
            }

            tam__rbuf_blank_line(b);
            size_t code_start = b->len;
            if (is_mermaid) {
                tam_render_mermaid(b, code.data ? code.data : "", code.len,
                               width, ascii);
            } else if (code.data) {
                size_t cp = 0;
                while (cp < code.len) {
                    const char *cl = NULL;
                    size_t clen = 0;
                    cp = next_line(code.data, code.len, cp, &cl, &clen);
                    size_t cs = b->len;
                    if (!reader)
                        tam__rbuf_puts(b, "    ");
                    tam__rbuf_putn(b, cl, clen);
                    tam__rbuf_push_span(b, cs, b->len, reader
                        ? TAM_RENDER_STYLE_PREFORMATTED : TAM_RENDER_STYLE_CODE);
                    tam__rbuf_putc(b, '\n');
                }
            }
            if (reader)
                tam__rbuf_add_block(b, code_start, is_mermaid
                    ? TAM_RENDER_BLOCK_TABLE : TAM_RENDER_BLOCK_CODE, 0);
            tam_render_buf_free(&code);
            continue;
        }

        // ATX heading.
        int hlevel = 0;
        size_t ts = 0, te = 0;
        if (is_atx_heading(line, llen, &hlevel, &ts, &te)) {
            flush_para(b, &para, flow_width, reader);
            emit_heading(b, hlevel, line + ts, te - ts, width, ascii, reader);
            pos = next;
            continue;
        }

        // Horizontal rule.
        if (is_hrule(line, llen)) {
            flush_para(b, &para, flow_width, reader);
            tam__rbuf_blank_line(b);
            int rw = width > 72 ? 72 : width;
            size_t rs = b->len;
            tam__rbuf_repeat(b, box->h, rw);
            tam__rbuf_push_span(b, rs, b->len, TAM_RENDER_STYLE_RULE);
            tam__rbuf_putc(b, '\n');
            if (reader)
                tam__rbuf_add_block(b, rs, TAM_RENDER_BLOCK_RULE, 0);
            pos = next;
            continue;
        }

        // GFM Pipe Table.
        if (line[ws] == '|' && next < len) {
            const char *l2 = NULL;
            size_t l2_len = 0;
            size_t n2 = next_line(src, len, next, &l2, &l2_len);
            if (is_table_sep(l2, l2_len)) {
                flush_para(b, &para, flow_width, reader);
                struct tam__rtable t = {.has_header = true};
                parse_table_row(line, llen, &t, reader);
                pos = n2;
                while (pos < len) {
                    const char *rl = NULL;
                    size_t rlen = 0;
                    size_t rnext = next_line(src, len, pos, &rl, &rlen);
                    size_t rws = 0;
                    while (rws < rlen && isspace((unsigned char)rl[rws]))
                        rws++;
                    if (rws >= rlen || rl[rws] != '|')
                        break;
                    if (!parse_table_row(rl, rlen, &t, reader))
                        break;
                    pos = rnext;
                }
                tam__rbuf_blank_line(b);
                size_t table_start = b->len;
                tam__render_table(b, &t, width, ascii);
                if (reader)
                    tam__rbuf_add_block(b, table_start, TAM_RENDER_BLOCK_TABLE, 0);
                tam__rtable_free(&t);
                continue;
            }
        }

        // Blockquote.
        if (line[ws] == '>') {
            flush_para(b, &para, flow_width, reader);
            tam__rbuf_blank_line(b);
            struct tam_render_buf bq;
            tam_render_buf_init(&bq);
            while (pos < len) {
                const char *ql = NULL;
                size_t qlen = 0;
                size_t qnext = next_line(src, len, pos, &ql, &qlen);
                size_t qws = 0;
                while (qws < qlen && isspace((unsigned char)ql[qws]))
                    qws++;
                if (qws >= qlen || ql[qws] != '>')
                    break;
                size_t qs = qws + 1;
                if (qs < qlen && ql[qs] == ' ')
                    qs++;
                if (bq.len > 0)
                    tam__rbuf_putc(&bq, ' ');
                inline_md(&bq, ql + qs, qlen - qs, reader);
                pos = qnext;
            }
            char pfx[8] = "";
            if (!reader)
                snprintf(pfx, sizeof(pfx), "%s ", box->v);
            tam__rbuf_fill_style(&bq, 0, bq.len, TAM_RENDER_STYLE_QUOTE);
            size_t quote_start = b->len;
            tam__rbuf_wrap_styled(b, &bq, flow_width, pfx, pfx, TAM_RENDER_STYLE_QUOTE);
            if (reader)
                tam__rbuf_add_block(b, quote_start, TAM_RENDER_BLOCK_QUOTE, 0);
            tam_render_buf_free(&bq);
            continue;
        }

        // List item.
        int indent = 0;
        bool ordered = false;
        char num_buf[16] = {0};
        size_t off = 0;
        if (parse_list_item(line, llen, &indent, &ordered, num_buf,
                            sizeof(num_buf), &off)) {
            if (para.len > 0) {
                flush_para(b, &para, flow_width, reader);
            } else if (b->len > 0) {
                tam__rbuf_newline(b);
            }
            struct tam_render_buf raw_item;
            tam_render_buf_init(&raw_item);
            size_t fs = off;
            size_t fe = llen;
            while (fs < fe && isspace((unsigned char)line[fs]))
                fs++;
            while (fe > fs && isspace((unsigned char)line[fe - 1]))
                fe--;
            if (fe > fs)
                tam__rbuf_putn(&raw_item, line + fs, fe - fs);
            pos = next;
            while (pos < len) {
                const char *cl = NULL;
                size_t clen = 0;
                size_t cnext = next_line(src, len, pos, &cl, &clen);
                if (!is_list_continuation(src, len, cl, clen, cnext))
                    break;
                size_t cs = 0;
                size_t ce = clen;
                while (cs < ce && isspace((unsigned char)cl[cs]))
                    cs++;
                while (ce > cs && isspace((unsigned char)cl[ce - 1]))
                    ce--;
                if (ce > cs) {
                    if (raw_item.len > 0)
                        tam__rbuf_putc(&raw_item, ' ');
                    tam__rbuf_putn(&raw_item, cl + cs, ce - cs);
                }
                pos = cnext;
            }
            struct tam_render_buf item;
            tam_render_buf_init(&item);
            inline_md(&item, raw_item.data ? raw_item.data : "", raw_item.len, reader);
            tam_render_buf_free(&raw_item);
            int level = indent / 2;
            if (level > 4)
                level = 4;
            char fpfx[64], cpfx[64];
            int p = 0;
            for (int k = 0; k < level * 2; k++)
                fpfx[p++] = ' ';
            if (ordered) {
                int nw = snprintf(fpfx + p, sizeof(fpfx) - (size_t)p, "%s ", num_buf);
                int cw = p + (nw > 0 ? nw : 2);
                memset(cpfx, ' ', (size_t)cw);
                cpfx[cw] = '\0';
            } else {
                int bw = snprintf(fpfx + p, sizeof(fpfx) - (size_t)p, "%s ", box->bullet);
                (void)bw;
                int cw = p + 2;
                memset(cpfx, ' ', (size_t)cw);
                cpfx[cw] = '\0';
            }
            size_t item_start = b->len;
            tam__rbuf_wrap_styled(b, &item, flow_width, fpfx, cpfx, reader
                ? TAM_RENDER_STYLE_HANGING_PREFIX : TAM_RENDER_STYLE_BOLD);
            if (reader)
                tam__rbuf_add_block(b, item_start, TAM_RENDER_BLOCK_ITEM, level);
            tam_render_buf_free(&item);
            continue;
        }

        // Setext heading (=== or --- on next line).
        if (para.len == 0 && next < len) {
            const char *l2 = NULL;
            size_t l2_len = 0;
            size_t n2 = next_line(src, len, next, &l2, &l2_len);
            if (l2_len >= 3) {
                char mark = l2[0];
                if (mark == '=' || mark == '-') {
                    bool all_mark = true;
                    for (size_t k = 0; k < l2_len; k++) {
                        if (l2[k] != mark && l2[k] != ' ') {
                            all_mark = false;
                            break;
                        }
                    }
                    if (all_mark) {
                        emit_heading(b, mark == '=' ? 1 : 2, line, llen,
                                     width, ascii, reader);
                        pos = n2;
                        continue;
                    }
                }
            }
        }

        // Accumulate paragraph text.
        if (para.len > 0)
            tam__rbuf_putc(&para, ' ');
        inline_md(&para, line + ws, llen - ws, reader);
        pos = next;
    }

    flush_para(b, &para, flow_width, reader);
    b->oom |= para.oom;
    tam_render_buf_free(&para);
}

void tam_render_markdown(struct tam_render_buf *b, const char *src, size_t len,
                     int width, bool ascii)
{
    render_markdown(b, src, len, width, ascii, false);
}

void tam_render_markdown_reader(struct tam_render_buf *b, const char *src,
                                size_t len, int width)
{
    render_markdown(b, src, len, width, false, true);
}
