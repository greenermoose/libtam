#include "render_internal.h"
#include "tam_render.h"

#include <assert.h>
#include <errno.h>
#include <locale.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <fcntl.h>
#include <unistd.h>

static char *render_str_all(enum tam_render_format fmt, const char *input,
                            int width, bool ascii,
                            struct tam_render_styles *styles_out,
                            struct tam_render_links *links_out)
{
    struct tam_render_buf b;
    tam_render_buf_init(&b);
    size_t len = strlen(input);
    if (fmt == TAM_RENDER_FORMAT_MARKDOWN)
        tam_render_markdown(&b, input, len, width, ascii);
    else if (fmt == TAM_RENDER_FORMAT_HTML)
        tam_render_html(&b, input, len, width, ascii);
    else
        tam_render_mermaid(&b, input, len, width, ascii);
    assert(!b.oom);
    // Rendered text must never contain raw ESC bytes.
    if (b.data)
        assert(memchr(b.data, '\033', b.len) == NULL);
    // Verify style spans are sorted and non-overlapping.
    for (size_t i = 0; i < b.styles.count; i++) {
        assert(b.styles.spans[i].start < b.styles.spans[i].end);
        assert((size_t)b.styles.spans[i].end <= b.len);
        if (i > 0)
            assert(b.styles.spans[i - 1].end <= b.styles.spans[i].start);
    }
    // Verify link spans are sorted, non-overlapping, and in bounds.
    for (size_t i = 0; i < b.links.span_count; i++) {
        assert(b.links.spans[i].start < b.links.spans[i].end);
        assert((size_t)b.links.spans[i].end <= b.len);
        assert(b.links.spans[i].link_index < b.links.count);
        if (i > 0)
            assert(b.links.spans[i - 1].end <= b.links.spans[i].start);
    }
    if (styles_out) {
        *styles_out = b.styles;
        b.styles = (struct tam_render_styles){0};
    } else {
        tam_render_styles_free(&b.styles);
    }
    if (links_out) {
        *links_out = b.links;
        b.links = (struct tam_render_links){0};
    } else {
        tam_render_links_free(&b.links);
    }
    char *result = b.data ? b.data : strdup("");
    b.data = NULL;
    tam_render_buf_free(&b);
    return result;
}

static char *render_str_styles(enum tam_render_format fmt, const char *input,
                               int width, bool ascii,
                               struct tam_render_styles *styles_out)
{
    return render_str_all(fmt, input, width, ascii, styles_out, NULL);
}

static char *render_str(enum tam_render_format fmt, const char *input, int width, bool ascii)
{
    return render_str_styles(fmt, input, width, ascii, NULL);
}

static bool has_style(const struct tam_render_styles *st, unsigned char style)
{
    for (size_t i = 0; i < st->count; i++) {
        if (st->spans[i].style == style)
            return true;
    }
    return false;
}

static void test_detect(void)
{
    assert(tam_render_detect_format("doc.md", NULL, false) == TAM_RENDER_FORMAT_MARKDOWN);
    assert(tam_render_detect_format("page.HTML", NULL, false) == TAM_RENDER_FORMAT_HTML);
    assert(tam_render_detect_format("flow.mmd", NULL, false) == TAM_RENDER_FORMAT_MERMAID);
    assert(tam_render_detect_format("notes.txt", NULL, false) == TAM_RENDER_FORMAT_RAW);
    assert(tam_render_detect_format("notes.txt", NULL, true) == TAM_RENDER_FORMAT_MARKDOWN);

    FILE *fp = tmpfile();
    assert(fp);
    const char *html = "<!DOCTYPE html><html><body><p>Hi</p></body></html>";
    assert(fwrite(html, 1, strlen(html), fp) == strlen(html));
    assert(fflush(fp) == 0);
    rewind(fp);
    struct tam_source s;
    assert(tam_source_open(&s, fileno(fp)) == 0);
    assert(tam_render_detect_format("-", &s, false) == TAM_RENDER_FORMAT_HTML);
    tam_source_close(&s);
    fclose(fp);
}

/* A file for a program that wraps lines itself. */
static void test_source_reader(void)
{
    static const struct {
        const char *path, *text, *want;
        enum tam_render_format format;
        size_t blocks;
        enum tam_render_block_kind kind;
    } cases[] = {
        {"a.md", "one\ntwo [x](y)\n\n```\ncode\n```\n", "one two x\n\ncode\n",
         TAM_RENDER_FORMAT_MARKDOWN, 2, TAM_RENDER_BLOCK_PARAGRAPH},
        {"a.html", "<h1>Head</h1><p>one\ntwo", "Head\n\none two\n",
         TAM_RENDER_FORMAT_HTML, 2, TAM_RENDER_BLOCK_HEADING},
        {"a.mmd", "graph TD\nA-->B\n", NULL, TAM_RENDER_FORMAT_MERMAID, 1,
         TAM_RENDER_BLOCK_TABLE},
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        FILE *fp = tmpfile();
        assert(fp && fputs(cases[i].text, fp) >= 0 && fflush(fp) == 0);
        rewind(fp);
        struct tam_source raw, out;
        assert(tam_source_open(&raw, fileno(fp)) == 0);
        struct tam_render_styles styles;
        struct tam_render_links links;
        struct tam_render_blocks blocks;
        enum tam_render_format format;
        assert(tam_render_source_reader(&raw, cases[i].path, 40, false, &out,
                                        &styles, &links, &blocks, &format) == 0);
        assert(format == cases[i].format && blocks.count == cases[i].blocks);
        assert(blocks.items[0].kind == cases[i].kind && blocks.items[0].start == 0);
        off_t size = tam_source_size(&out);
        assert(blocks.items[blocks.count - 1].end <= size);
        if (cases[i].want) {
            assert(size == (off_t)strlen(cases[i].want));
            for (off_t at = 0; at < size; at++)
                assert(tam_source_byte(&out, at) == (unsigned char)cases[i].want[at]);
        }
        tam_source_close(&out);
        tam_render_styles_free(&styles);
        tam_render_links_free(&links);
        tam_render_blocks_free(&blocks);
        assert(blocks.items == NULL && blocks.count == 0);
        errno = 0;
        assert(tam_render_source_reader(&raw, cases[i].path, 40, false, &out,
                                        NULL, NULL, NULL, NULL) == -1 && errno == EINVAL);
        assert(i != 0 || (tam_render_source_reader(&raw, "a.txt", 40, false, &out,
                                        NULL, NULL, &blocks, NULL) == -1 && errno == EINVAL));
        tam_source_close(&raw);
        fclose(fp);
    }
}

static void test_short_source(void)
{
    FILE *fp = tmpfile();
    assert(fp);
    assert(fputs("# short\n", fp) >= 0 && fflush(fp) == 0);
    struct tam_source source = {.fd = fileno(fp), .spool = fp, .eof = true,
                            .size = 32, .block = -1};
    struct tam_source out;
    assert(tam_render_source(&source, "test.md", 80, true, true,
                              &out, NULL, NULL, NULL) == 0);
    /* The rendered spool is close-on-exec from the start. */
    assert(fcntl(out.fd, F_GETFD) & FD_CLOEXEC);
    tam_source_close(&out);
    tam_source_close(&source);

    /* So is the spool for a pipe. */
    int pfd[2];
    assert(pipe(pfd) == 0);
    struct tam_source piped;
    assert(tam_source_open(&piped, pfd[0]) == 0);
    assert(piped.spool != NULL && (fcntl(piped.fd, F_GETFD) & FD_CLOEXEC));
    tam_source_close(&piped);
    close(pfd[0]);
    close(pfd[1]);

    // Regular file that caches block 0 and then shrinks on disk before re-render.
    FILE *reg = tmpfile();
    assert(reg);
    assert(fputs("# Heading\n\nFirst paragraph.\n\nSecond paragraph.\n", reg) >= 0 &&
           fflush(reg) == 0);
    rewind(reg);
    struct tam_source reg_src;
    assert(tam_source_open(&reg_src, fileno(reg)) == 0);
    assert(reg_src.spool == NULL);
    assert(tam_render_source(&reg_src, "doc.md", 80, true, true,
                              &out, NULL, NULL, NULL) == 0);
    tam_source_close(&out);
    assert(ftruncate(fileno(reg), 9) == 0);
    assert(tam_render_source(&reg_src, "doc.md", 80, true, true,
                              &out, NULL, NULL, NULL) == 0);
    char row[128];
    struct tam_position pos = {0}, next;
    assert(tam_render_row(&out, pos, 80, row, &next) == TAM_RENDER_ROW);
    assert(strcmp(row, "Heading") == 0);
    pos = next;
    assert(tam_render_row(&out, pos, 80, row, &next) == TAM_RENDER_ROW);
    pos = next;
    assert(tam_render_row(&out, pos, 80, row, &next) == TAM_RENDER_EOF);
    tam_source_close(&out);
    tam_source_close(&reg_src);
    fclose(reg);
}

static void test_invalid_entities_and_duplicate_headings(void)
{
    char *html = render_str(TAM_RENDER_FORMAT_HTML,
        "<p>&#4294967361; &#0; &#x110000; &#xD800; &#99999999999999999; &#0000000000000065; &#xZZ;</p>",
        80, true);
    assert(strstr(html, "? ? ? ? ? A &#xZZ;"));
    free(html);

    char *html_utf8 = render_str(TAM_RENDER_FORMAT_HTML,
        "<p>&#4294967361; &#0; &#x110000; &#xD800; &#99999999999999999; &#0000000000000065; &#xZZ;</p>",
        80, false);
    assert(strstr(html_utf8,
        "\xef\xbf\xbd \xef\xbf\xbd \xef\xbf\xbd \xef\xbf\xbd \xef\xbf\xbd A &#xZZ;"));
    free(html_utf8);

    struct tam_render_buf b;
    tam_render_buf_init(&b);
    for (size_t i = 0; i < 3000; i++)
        tam__rbuf_add_heading_anchor(&b, "Same", 4, i);
    assert(!b.oom && b.links.anchor_count == 3000);
    assert(strcmp(b.links.anchors[2999].id, "same-2999") == 0);
    tam_render_buf_free(&b);
}

static void test_markdown(void)
{
    const char *md =
        "# Title\n\n"
        "A **bold** and `code` [link](https://example.com) paragraph that wraps nicely.\n\n"
        "- item one\n"
        "- item two\n\n"
        "> quoted line\n\n"
        "| Col1 | Col2 |\n"
        "| --- | --- |\n"
        "| a | b |\n\n"
        "```mermaid\n"
        "flowchart TD\n"
        "  A[Start] --> B[End]\n"
        "```\n";

    struct tam_render_styles st = {0};
    char *uni = render_str_styles(TAM_RENDER_FORMAT_MARKDOWN, md, 60, false, &st);
    assert(strstr(uni, "Title\n"));
    assert(strstr(uni, "\xe2\x95\x90\xe2\x95\x90\xe2\x95\x90"));
    assert(strstr(uni, "bold and code link (https://example.com)"));
    assert(strstr(uni, "\xe2\x80\xa2 item one"));
    assert(strstr(uni, "\xe2\x94\x82 quoted line"));
    assert(strstr(uni, "\xe2\x94\x8c"));
    assert(strstr(uni, "Start"));
    assert(strstr(uni, "End"));
    assert(has_style(&st, TAM_RENDER_STYLE_H1));
    assert(has_style(&st, TAM_RENDER_STYLE_BOLD));
    assert(has_style(&st, TAM_RENDER_STYLE_CODE));
    assert(has_style(&st, TAM_RENDER_STYLE_LINK));
    assert(has_style(&st, TAM_RENDER_STYLE_LINK_URL));
    assert(has_style(&st, TAM_RENDER_STYLE_QUOTE));
    assert(has_style(&st, TAM_RENDER_STYLE_RULE));
    assert(has_style(&st, TAM_RENDER_STYLE_TABLE_HDR));
    assert(has_style(&st, TAM_RENDER_STYLE_NODE));
    tam_render_styles_free(&st);
    free(uni);

    char *asc = render_str(TAM_RENDER_FORMAT_MARKDOWN, md, 60, true);
    assert(strstr(asc, "====="));
    assert(strstr(asc, "* item one"));
    assert(strstr(asc, "| quoted line"));
    assert(strstr(asc, "+------"));
    free(asc);
}

static void test_html(void)
{
    const char *html =
        "<html><head><title>Ignored</title><style>body{}</style></head>"
        "<body><h1>Hello &amp; Welcome</h1>"
        "<script>alert(1)</script>"
        "<p>Visit <a href=\"https://tamlinux.org\">Tamlinux</a> &mdash; &ldquo;ok&rdquo; &lsquo;y&rsquo;.</p>"
        "<ul><li>One</li><li>Two</li></ul>"
        "<table><tr><th>K</th><th>V</th></tr><tr><td>x</td><td>1</td></tr></table>"
        "</body></html>";

    struct tam_render_styles st = {0};
    char *out = render_str_styles(TAM_RENDER_FORMAT_HTML, html, 72, true, &st);
    assert(!strstr(out, "Ignored"));
    assert(!strstr(out, "alert(1)"));
    assert(strstr(out, "Hello & Welcome"));
    assert(strstr(out, "Tamlinux (https://tamlinux.org) -- \"ok\" 'y'."));
    assert(strstr(out, "* One"));
    assert(strstr(out, "* Two"));
    assert(strstr(out, "+---+---+"));
    assert(has_style(&st, TAM_RENDER_STYLE_H1));
    assert(has_style(&st, TAM_RENDER_STYLE_LINK));
    assert(has_style(&st, TAM_RENDER_STYLE_LINK_URL));
    assert(has_style(&st, TAM_RENDER_STYLE_TABLE_HDR));
    assert(has_style(&st, TAM_RENDER_STYLE_RULE));
    tam_render_styles_free(&st);
    free(out);

    char *out_u = render_str(TAM_RENDER_FORMAT_HTML, "<p>&ldquo;hi&rdquo;</p>", 72, false);
    assert(strstr(out_u, "\xe2\x80\x9c" "hi" "\xe2\x80\x9d"));
    free(out_u);
}

static void test_mermaid(void)
{
    const char *td =
        "flowchart TD\n"
        "  A[Input] -->|ok| B(Process)\n"
        "  B --> C{Valid?}\n"
        "  C -->|yes| D[Done]\n"
        "  C -->|no| A\n";

    struct tam_render_styles st = {0};
    char *out_td = render_str_styles(TAM_RENDER_FORMAT_MERMAID, td, 72, true, &st);
    assert(strstr(out_td, "+-------+"));
    assert(strstr(out_td, "| Input |"));
    assert(strstr(out_td, "< Valid? >"));
    assert(strstr(out_td, "(ok)"));
    assert(strstr(out_td, "(yes) > [Done]"));
    assert(strstr(out_td, "(no) > [Input]"));
    // Cycle back-edge A <- C must not push Input below Valid?.
    assert(strstr(out_td, "| Input |") < strstr(out_td, "< Valid? >"));
    assert(strstr(out_td, "< Valid? >") < strstr(out_td, "| Done |"));
    assert(has_style(&st, TAM_RENDER_STYLE_RULE));
    assert(has_style(&st, TAM_RENDER_STYLE_NODE));
    assert(has_style(&st, TAM_RENDER_STYLE_EDGE));
    tam_render_styles_free(&st);
    free(out_td);

    const char *lr =
        "graph LR\n"
        "  S([Begin]) --> M[Middle] --> E[Finish]\n";
    char *out_lr = render_str(TAM_RENDER_FORMAT_MERMAID, lr, 80, false);
    assert(strstr(out_lr, "\xe2\x95\xad"));
    assert(strstr(out_lr, "\xe2\x96\xb6"));
    free(out_lr);

    // Narrow width triggers TD fallback for LR without overflowing.
    char *out_narrow = render_str(TAM_RENDER_FORMAT_MERMAID, lr, 24, true);
    assert(strstr(out_narrow, "Begin"));
    assert(strstr(out_narrow, "Finish"));
    free(out_narrow);

    // stateDiagram-v2 support (start/end pseudostates, labeled transitions, cycles).
    const char *sd =
        "stateDiagram-v2\n"
        "  [*] --> IDLE\n"
        "  state \"Chord Builder\" as BUILDING\n"
        "  IDLE --> BUILDING : Right Alt tap\n"
        "  BUILDING --> IDLE : Escape\n"
        "  IDLE --> [*]\n";
    char *out_sd = render_str(TAM_RENDER_FORMAT_MERMAID, sd, 80, true);
    assert(!strstr(out_sd, "unsupported or invalid"));
    assert(strstr(out_sd, "| [*] |"));
    assert(strstr(out_sd, "| IDLE |"));
    assert(strstr(out_sd, "| Chord Builder |"));
    assert(strstr(out_sd, "(Right Alt tap)"));
    assert(strstr(out_sd, "(Escape) > [IDLE]"));
    free(out_sd);

    // Mermaid's <br>, <br/> and <br /> break a label onto a new line.
    const char *br =
        "flowchart BT\n"
        "  lib[\"libtam<br/>C foundation\"]\n"
        "  atom[\"tam-atom<BR>widget toolkit\"] -->|builds<br />on| lib\n"
        "  q{ok<br/>?} --> lib\n";
    char *out_br = render_str(TAM_RENDER_FORMAT_MERMAID, br, 80, true);
    assert(!strstr(out_br, "<br") && !strstr(out_br, "<BR"));
    assert(strstr(out_br, "| libtam       |\n| C foundation |"));
    assert(strstr(out_br, "+--------------+"));
    assert(strstr(out_br, "| tam-atom       |"));
    assert(strstr(out_br, "| widget toolkit |"));
    assert(strstr(out_br, "< ok >"));
    assert(strstr(out_br, "< ?  >"));
    // References name a box by its first line, and say which box an edge
    // leaves when its layer holds several.
    assert(strstr(out_br, "| [tam-atom] (builds on) > [libtam]"));
    assert(strstr(out_br, "| [ok] > [libtam]"));
    free(out_br);

    char *out_br_lr = render_str(TAM_RENDER_FORMAT_MERMAID,
                                 "graph LR\n  A[one<br>two] --> B[three]\n", 80, true);
    assert(strstr(out_br_lr, "| one | --> | three |"));
    assert(strstr(out_br_lr, "| two |"));
    free(out_br_lr);

    // A tag that only starts like <br> stays as written.
    char *out_brx = render_str(TAM_RENDER_FORMAT_MERMAID,
                               "graph TD\n  A[a<brx>b]\n", 80, true);
    assert(strstr(out_brx, "| a<brx>b |"));
    free(out_brx);

    // A node whose name starts with "end" is a node, not a subgraph end.
    char *out_end = render_str(TAM_RENDER_FORMAT_MERMAID,
                               "graph TD\n  endpoint[Endpoint] --> db[DB]\n"
                               "  subgraph s\n  x --> y\n  end\n", 80, true);
    assert(strstr(out_end, "| Endpoint |"));
    assert(strstr(out_end, "| DB |"));
    assert(strstr(out_end, "| x |"));
    assert(!strstr(out_end, "| end |") && !strstr(out_end, "invalid"));
    free(out_end);

    // A quoted label may hold the closing bracket.
    char *out_q = render_str(TAM_RENDER_FORMAT_MERMAID,
                             "graph TD\n  A[\"list [1]\"] --> B(\"f(x)\")\n", 80, true);
    assert(strstr(out_q, "| list [1] |"));
    assert(strstr(out_q, "| f(x) |"));
    free(out_q);

    // & joins nodes on either side of an edge.
    char *out_amp = render_str(TAM_RENDER_FORMAT_MERMAID,
                               "graph TD\n  A & B -->|uses| C & D\n", 80, true);
    assert(strstr(out_amp, "| C |") && strstr(out_amp, "| D |"));
    assert(strstr(out_amp, "[A] (uses) > [C]"));
    assert(strstr(out_amp, "[A] (uses) > [D]"));
    assert(strstr(out_amp, "[B] (uses) > [C]"));
    assert(strstr(out_amp, "[B] (uses) > [D]"));
    free(out_amp);

    // Mermaid entity codes decode; a decoded <br> stays text.
    char *out_ent = render_str(TAM_RENDER_FORMAT_MERMAID,
                               "graph TD\n"
                               "  A[\"say #quot;hi#quot; #35;1 #9829;\"] --> B[\"#lt;br#gt;\"]\n"
                               "  B --> C[\"#foo; #0; #12\"]\n", 80, false);
    assert(strstr(out_ent, " say \"hi\" #1 \xe2\x99\xa5 "));
    assert(strstr(out_ent, " <br> "));
    assert(strstr(out_ent, " #foo; #0; #12 "));
    free(out_ent);

    // Circle, cross and two-way edge ends.
    char *out_ends = render_str(TAM_RENDER_FORMAT_MERMAID,
                                "graph TD\n"
                                "  A --o B\n  A --x C\n  A <--> D\n"
                                "  A o--o E\n  A x--x F\n  A ---> G\n"
                                "  A -.-x H\n  A --- order\n", 80, true);
    assert(strstr(out_ends, "| o [B]"));
    assert(strstr(out_ends, "| x [C]"));
    assert(strstr(out_ends, "| <-> [D]"));
    assert(strstr(out_ends, "| o-o [E]"));
    assert(strstr(out_ends, "| x-x [F]"));
    assert(strstr(out_ends, "| > [G]"));
    assert(strstr(out_ends, "| .x [H]"));
    assert(strstr(out_ends, "| - [order]"));
    free(out_ends);

    // Dotted and thick edges in TD and LR, Unicode and ASCII.
    const char *td_dot = "flowchart TD\n  A -.-> B\n";
    char *out_td_dot_u = render_str(TAM_RENDER_FORMAT_MERMAID, td_dot, 80, false);
    assert(strstr(out_td_dot_u, "\xe2\x94\x84\xe2\x96\xb6 [B]"));
    free(out_td_dot_u);
    char *out_td_dot_a = render_str(TAM_RENDER_FORMAT_MERMAID, td_dot, 80, true);
    assert(strstr(out_td_dot_a, "| .> [B]"));
    free(out_td_dot_a);

    const char *td_thick = "flowchart TD\n  A ==> B\n";
    char *out_td_thick_u = render_str(TAM_RENDER_FORMAT_MERMAID, td_thick, 80, false);
    assert(strstr(out_td_thick_u, "\xe2\x94\x81\xe2\x96\xb6 [B]"));
    free(out_td_thick_u);
    char *out_td_thick_a = render_str(TAM_RENDER_FORMAT_MERMAID, td_thick, 80, true);
    assert(strstr(out_td_thick_a, "| => [B]"));
    free(out_td_thick_a);

    const char *td_dot_plain = "flowchart TD\n  A -.- B\n";
    char *out_td_dp_u = render_str(TAM_RENDER_FORMAT_MERMAID, td_dot_plain, 80, false);
    assert(strstr(out_td_dp_u, "\xe2\x94\x84 [B]"));
    free(out_td_dp_u);
    char *out_td_dp_a = render_str(TAM_RENDER_FORMAT_MERMAID, td_dot_plain, 80, true);
    assert(strstr(out_td_dp_a, "| . [B]"));
    free(out_td_dp_a);

    const char *lr_styles =
        "graph LR\n"
        "  A -.-> B\n"
        "  B ==> C\n"
        "  C -.- D\n"
        "  A -.->|opt| D\n";
    char *out_lr_u = render_str(TAM_RENDER_FORMAT_MERMAID, lr_styles, 80, false);
    assert(strstr(out_lr_u, "  A \xe2\x94\x84\xe2\x96\xb6 B\n"));
    assert(strstr(out_lr_u, "  B \xe2\x94\x81\xe2\x96\xb6 C\n"));
    assert(strstr(out_lr_u, "  C \xe2\x94\x84 D\n"));
    assert(strstr(out_lr_u, "  A (opt) \xe2\x94\x84\xe2\x96\xb6 D\n"));
    free(out_lr_u);

    char *out_lr_a = render_str(TAM_RENDER_FORMAT_MERMAID, lr_styles, 80, true);
    assert(strstr(out_lr_a, "  A .> B\n"));
    assert(strstr(out_lr_a, "  B => C\n"));
    assert(strstr(out_lr_a, "  C . D\n"));
    assert(strstr(out_lr_a, "  A (opt) .> D\n"));
    free(out_lr_a);

    // Subgraphs: three syntaxes, membership, nested groups, edge source/target,
    // empty group, and line wrapping.
    const char *sg =
        "flowchart BT\n"
        "  lock[\"tamlinux: components.lock<br/>21 pinned commits\"]\n"
        "  subgraph tui[\"Terminal programs\"]\n"
        "    clam[\"tam-clam<br/>shell\"]\n"
        "    edit[\"tam-edit<br/>editor\"]\n"
        "  end\n"
        "  subgraph lib [Foundation libraries]\n"
        "    libtam[\"libtam<br/>C foundation\"]\n"
        "  end\n"
        "  subgraph Plain Title\n"
        "    p1[One]\n"
        "  end\n"
        "  subgraph empty[\"Empty group\"]\n"
        "  end\n"
        "  lock -->|pins| edit\n"
        "  edit -->|builds on| libtam\n"
        "  tui -->|each builds on| libtam\n"
        "  lock -->|pins every repo in| tui\n";
    char *out_sg = render_str(TAM_RENDER_FORMAT_MERMAID, sg, 80, false);
    assert(strstr(out_sg, " Terminal programs "));
    assert(!strstr(out_sg, "| tui |"));
    assert(strstr(out_sg, "[tamlinux: components.lock] (pins every repo in) \xe2\x96\xb6 [Terminal programs]"));
    assert(strstr(out_sg, "[Terminal programs] (each builds on) \xe2\x96\xb6 [libtam]"));
    assert(strstr(out_sg, "Terminal programs: tam-clam, tam-edit\n"));
    assert(strstr(out_sg, "Foundation libraries: libtam\n"));
    assert(strstr(out_sg, "Plain Title: One\n"));
    assert(strstr(out_sg, "Empty group: (none)\n"));
    // Subgraphs not used as edge ends must not become orphan boxes.
    assert(!strstr(out_sg, "\xe2\x94\x82 Foundation libraries \xe2\x94\x82"));
    assert(!strstr(out_sg, "\xe2\x94\x82 Plain Title \xe2\x94\x82"));
    assert(!strstr(out_sg, "\xe2\x94\x82 Empty group \xe2\x94\x82"));
    free(out_sg);

    // Nested subgraphs: inner members belong to parent too; edge before subgraph
    // declaration still resolves the group title; empty group as edge target.
    const char *sg_nest =
        "flowchart TD\n"
        "  top[Top] --> outer\n"
        "  top --> empty\n"
        "  outer --> empty\n"
        "  subgraph outer[\"Outer [1]\"]\n"
        "    a[Alpha]\n"
        "    subgraph inner[\"Inner #quot;B#quot;\"]\n"
        "      b[Beta]\n"
        "    end\n"
        "  end\n"
        "  subgraph empty[\"No members\"]\n"
        "  end\n";
    char *out_nest = render_str(TAM_RENDER_FORMAT_MERMAID, sg_nest, 80, true);
    assert(strstr(out_nest, "| Outer [1] |"));
    assert(strstr(out_nest, "| No members |"));
    assert(strstr(out_nest, "> [Outer [1]]"));
    assert(strstr(out_nest, "> [No members]"));
    assert(strstr(out_nest, "Outer [1]: Alpha, Beta\n"));
    assert(strstr(out_nest, "Inner \"B\": Beta\n"));
    assert(strstr(out_nest, "No members: (none)\n"));
    free(out_nest);

    // Long group member list wraps within pane width.
    const char *sg_wrap =
        "flowchart LR\n"
        "  subgraph g[\"Terminal programs\"]\n"
        "    n1[tam-clam] --> n2[tam-edit]\n"
        "    n2 --> n3[tam-view]\n"
        "    n3 --> n4[tam-file]\n"
        "    n4 --> n5[tam-grid]\n"
        "    n5 --> n6[tam-knox]\n"
        "  end\n";
    char *out_wrap = render_str(TAM_RENDER_FORMAT_MERMAID, sg_wrap, 40, true);
    assert(strstr(out_wrap, "Terminal programs: tam-clam, tam-edit,\n  tam-view,"));
    free(out_wrap);

    // Unsupported diagram emits diagnostic + raw fallback.
    char *bad = render_str(TAM_RENDER_FORMAT_MERMAID, "sequenceDiagram\nA->>B: Hi\n", 80, true);
    assert(strstr(bad, "[mermaid: unsupported or invalid diagram]"));
    assert(strstr(bad, "A->>B: Hi"));
    free(bad);
}

static void test_links_and_anchors(void)
{
    const char *md =
        "# Intro Section\n\n"
        "See [Tamlinux home page](https://tamlinux.org \"Title\") and <https://example.org>.\n\n"
        "## Intro Section\n\n"
        "| Name | Link |\n"
        "| --- | --- |\n"
        "| Local | [page](page.html#top) |\n";

    struct tam_render_links lk = {0};
    char *out = render_str_all(TAM_RENDER_FORMAT_MARKDOWN, md, 30, true, NULL, &lk);
    assert(lk.count == 3);
    assert(strcmp(lk.items[0].url, "https://tamlinux.org") == 0);
    assert(strcmp(lk.items[1].url, "https://example.org") == 0);
    assert(strcmp(lk.items[2].url, "page.html#top") == 0);
    // Wrapped multi-word link still produces one logical link item.
    assert(lk.span_count >= 3);
    // Duplicate heading slugs get deduplicated.
    assert(lk.anchor_count == 2);
    assert(strcmp(lk.anchors[0].id, "intro-section") == 0);
    assert(strcmp(lk.anchors[1].id, "intro-section-1") == 0);
    tam_render_links_free(&lk);
    free(out);

    const char *html =
        "<html><body>"
        "<h1 id=\"custom\">Top</h1>"
        "<p><a name=\"mark\"></a>Go to <a href=\"https://ex.com/?a=1&amp;b=2\">Query</a>.</p>"
        "<h2>Checklist</h2>"
        "</body></html>";
    out = render_str_all(TAM_RENDER_FORMAT_HTML, html, 60, true, NULL, &lk);
    assert(lk.count == 1);
    assert(strcmp(lk.items[0].url, "https://ex.com/?a=1&b=2") == 0);
    assert(lk.anchor_count >= 3);
    assert(strcmp(lk.anchors[0].id, "custom") == 0);
    tam_render_links_free(&lk);
    free(out);
}

static void test_markdown_lists_and_headings(void)
{
    const char *md =
        "### Adopt\n"
        "- **Strict one-owner-per-layer modifier separation** (`a.md`,\n"
        "  `b.md`, `c.md`):\n"
        "  - `Meta` = compositor exclusively. Never bound by apps;\n"
        "    compositor never steals non-`Meta` chords.\n"
        "  - **Multi-line\n"
        "    bold** item.\n"
        "\n"
        "#### Level Four ###\n"
        "##### C# Notes\n"
        "###### Deepest\n"
        "\n"
        "3. **Physical-ergonomics breakdown.**\n"
        "   Squeezing modifier richness onto a keyboard\n"
        "   produces contortions.\n"
        "4. **Next item.**\n";

    struct tam_render_styles st = {0};
    struct tam_render_links lk = {0};
    char *out = render_str_all(TAM_RENDER_FORMAT_MARKDOWN, md, 60, false, &st, &lk);

    // H3..H6 render without literal '#' prefixes and carry TAM_RENDER_STYLE_H3.
    assert(!strstr(out, "### Adopt"));
    assert(!strstr(out, "#### Level Four"));
    assert(!strstr(out, "##### C# Notes"));
    assert(!strstr(out, "###### Deepest"));
    assert(strstr(out, "Adopt\n"));
    assert(strstr(out, "Level Four\n"));
    assert(strstr(out, "C# Notes\n"));
    assert(strstr(out, "Deepest\n"));
    assert(has_style(&st, TAM_RENDER_STYLE_H3));
    assert(lk.anchor_count == 4);
    assert(strcmp(lk.anchors[0].id, "adopt") == 0);
    assert(strcmp(lk.anchors[1].id, "level-four") == 0);
    assert(strcmp(lk.anchors[3].id, "deepest") == 0);

    // Wrapped list items join continuation lines without stray blank lines
    // and wrap with hanging indentation.
    assert(!strstr(out, "(a.md,\n\nb.md"));
    assert(strstr(out, "\xe2\x80\xa2 Strict one-owner-per-layer modifier separation (a.md,\n  b.md, c.md):\n"));
    assert(strstr(out, "  \xe2\x80\xa2 Meta = compositor exclusively. Never bound by apps;\n    compositor never steals non-Meta chords.\n"));
    assert(strstr(out, "  \xe2\x80\xa2 Multi-line bold item.\n"));
    assert(!strstr(out, "breakdown.\n\nSqueezing"));
    assert(strstr(out, "3. Physical-ergonomics breakdown. Squeezing modifier\n   richness onto a keyboard produces contortions.\n4. Next item.\n"));

    tam_render_styles_free(&st);
    tam_render_links_free(&lk);
    free(out);
}

static void test_table_wrapping(void)
{
    const char *md =
        "| Version | Milestone | Status |\n"
        "| --- | --- | --- |\n"
        "| **0.3.1** | Daily-use polish: procedural Powerline/git-branch/Legacy Computing symbols, OSC `9;4` progress strip, scrollback save-to-file (`Ctrl+Shift+S`), and `/proc` close guard | Done (2026-11-28) |\n"
        "| **0.3.2** | See [docs](https://example.com/header) for `header = yes`/`no` config and SuperLongUnbreakableTokenThatMustStillWrapCleanly | Done (2026-11-28) |\n";

    struct tam_render_styles st = {0};
    struct tam_render_links lk = {0};
    char *out = render_str_all(TAM_RENDER_FORMAT_MARKDOWN, md, 64, false, &st, &lk);

    /* Never truncate with ellipsis; all words and tail text remain present. */
    assert(!strstr(out, "\xe2\x80\xa6"));
    assert(strstr(out, "Daily-use polish:"));
    assert(strstr(out, "progress strip,"));
    assert(strstr(out, "Ctrl+Shift+S"));
    assert(strstr(out, "/proc"));
    assert(strstr(out, "close guard"));
    assert(strstr(out, "header = yes/no"));
    assert(strstr(out, "Cleanly"));
    assert(has_style(&st, TAM_RENDER_STYLE_TABLE_HDR));
    assert(has_style(&st, TAM_RENDER_STYLE_CODE));
    assert(has_style(&st, TAM_RENDER_STYLE_LINK));
    assert(lk.count == 1);
    assert(strcmp(lk.items[0].url, "https://example.com/header") == 0);

    /* Every rendered line fits within the requested 64-column width. */
    const char *p = out;
    while (*p) {
        const char *nl = strchr(p, '\n');
        size_t llen = nl ? (size_t)(nl - p) : strlen(p);
        assert(tam__render_str_width(p, llen) <= 64);
        if (!nl)
            break;
        p = nl + 1;
    }

    tam_render_styles_free(&st);
    tam_render_links_free(&lk);
    free(out);

    /* ASCII mode also wraps without '~' truncation. */
    char *asc = render_str(TAM_RENDER_FORMAT_MARKDOWN, md, 64, true);
    assert(!strstr(asc, "~"));
    assert(strstr(asc, "close guard"));
    free(asc);

    /* Grapheme clusters in narrow Markdown and HTML table cells never split. */
    const char *gmd =
        "| K | Value |\n"
        "| --- | --- |\n"
        "| f | \xf0\x9f\x87\xba\xf0\x9f\x87\xb8\xf0\x9f\x91\xa8\xe2\x80\x8d\xf0\x9f\x91\xa9\xe2\x80\x8d\xf0\x9f\x91\xa7\xe2\x9d\xa4\xef\xb8\x8f\xe0\xa4\x95\xe0\xa5\x8d\xe0\xa4\xb7 |\n";
    char *gout = render_str(TAM_RENDER_FORMAT_MARKDOWN, gmd, 14, true);
    assert(strstr(gout, "\xf0\x9f\x87\xba\xf0\x9f\x87\xb8"));
    assert(strstr(gout, "\xf0\x9f\x91\xa8\xe2\x80\x8d\xf0\x9f\x91\xa9\xe2\x80\x8d\xf0\x9f\x91\xa7"));
    assert(strstr(gout, "\xe2\x9d\xa4\xef\xb8\x8f"));
    assert(strstr(gout, "\xe0\xa4\x95\xe0\xa5\x8d\xe0\xa4\xb7"));
    const char *gp = gout;
    int first_w = -1;
    while (*gp) {
        const char *nl = strchr(gp, '\n');
        size_t llen = nl ? (size_t)(nl - gp) : strlen(gp);
        int lw = tam__render_str_width(gp, llen);
        if (first_w < 0)
            first_w = lw;
        else
            assert(lw == first_w);
        if (!nl)
            break;
        gp = nl + 1;
    }
    free(gout);

    const char *ghtml =
        "<table><tr><th>K</th><th>Value</th></tr>"
        "<tr><td>f</td><td>\xf0\x9f\x87\xba\xf0\x9f\x87\xb8\xf0\x9f\x91\xa8\xe2\x80\x8d\xf0\x9f\x91\xa9\xe2\x80\x8d\xf0\x9f\x91\xa7</td></tr></table>";
    char *ghout = render_str(TAM_RENDER_FORMAT_HTML, ghtml, 14, true);
    assert(strstr(ghout, "\xf0\x9f\x87\xba\xf0\x9f\x87\xb8"));
    assert(strstr(ghout, "\xf0\x9f\x91\xa8\xe2\x80\x8d\xf0\x9f\x91\xa9\xe2\x80\x8d\xf0\x9f\x91\xa7"));
    free(ghout);
}

/* Build `unit` repeated to about `total` bytes. */
static char *repeat(const char *unit, size_t total, size_t *len)
{
    size_t ul = strlen(unit), n = total / ul;
    char *s = malloc(n * ul + 1);
    assert(s != NULL);
    for (size_t i = 0; i < n; i++)
        memcpy(s + i * ul, unit, ul);
    s[n * ul] = '\0';
    *len = n * ul;
    return s;
}

struct render_job {
    enum tam_render_format fmt;
    const char *src;
    size_t len;
    bool ok;
};

static void *render_job_run(void *arg)
{
    struct render_job *job = arg;
    struct tam_render_buf b;
    tam_render_buf_init(&b);
    if (job->fmt == TAM_RENDER_FORMAT_MARKDOWN)
        tam_render_markdown(&b, job->src, job->len, 80, false);
    else if (job->fmt == TAM_RENDER_FORMAT_HTML)
        tam_render_html(&b, job->src, job->len, 80, false);
    else
        tam_render_mermaid(&b, job->src, job->len, 80, false);
    job->ok = !b.oom && b.len > 0;
    tam_render_buf_free(&b);
    return NULL;
}

/* Render on a thread with a small stack, as on musl (128 KiB by default;
 * 256 KiB here leaves room for sanitizer frames). */
static bool render_on_small_stack(enum tam_render_format fmt, const char *src, size_t len)
{
    struct render_job job = {fmt, src, len, false};
    pthread_attr_t attr;
    pthread_t thread;
    assert(pthread_attr_init(&attr) == 0);
    assert(pthread_attr_setstacksize(&attr, 256 * 1024) == 0);
    assert(pthread_create(&thread, &attr, render_job_run, &job) == 0);
    assert(pthread_join(thread, NULL) == 0);
    pthread_attr_destroy(&attr);
    return job.ok;
}

/* B5: nesting depth is bounded, so deep documents render in a small stack. */
static void test_deep_nesting(void)
{
    enum { DEPTH = 100000 };
    char *s = malloc(DEPTH * 6 + 64);
    assert(s != NULL);
    size_t p = 0;
    for (size_t i = 0; i < DEPTH; i++)
        s[p++] = '[';
    s[p++] = 'x';
    for (size_t i = 0; i < DEPTH; i++) {
        memcpy(s + p, "](u)", 4);
        p += 4;
    }
    assert(render_on_small_stack(TAM_RENDER_FORMAT_MARKDOWN, s, p));

    p = 0;
    for (size_t i = 0; i < DEPTH; i++, p += 2)
        memcpy(s + p, i % 2 ? "**" : "~~", 2);
    s[p++] = 'x';
    for (size_t i = DEPTH; i-- > 0; p += 2)
        memcpy(s + p, i % 2 ? "**" : "~~", 2);
    assert(render_on_small_stack(TAM_RENDER_FORMAT_MARKDOWN, s, p));
    free(s);

    /* A long Mermaid chain: the depth-first search is iterative. */
    enum { NODES = 50000 };
    char *g = malloc((size_t)NODES * 24 + 64);
    assert(g != NULL);
    p = (size_t)sprintf(g, "graph TD\n");
    for (int i = 0; i < NODES; i++)
        p += (size_t)sprintf(g + p, "N%d-->N%d\n", i, i + 1);
    assert(render_on_small_stack(TAM_RENDER_FORMAT_MERMAID, g, p));
    free(g);
}

static double seconds_now(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

/* B4: hostile input renders in time proportional to its size. Each case
 * took about 90 s at 512 KiB before 0.20.3 and takes milliseconds now; the
 * bound leaves room for sanitizers and slow machines. */
static void test_linear_time(void)
{
    static const struct {
        enum tam_render_format fmt;
        const char *unit;
    } cases[] = {
        {TAM_RENDER_FORMAT_HTML, "<"},
        {TAM_RENDER_FORMAT_HTML, "<a \""},
        {TAM_RENDER_FORMAT_MARKDOWN, "["},
        {TAM_RENDER_FORMAT_MARKDOWN, "[a]"},
        {TAM_RENDER_FORMAT_MARKDOWN, "[a]("},
        {TAM_RENDER_FORMAT_MARKDOWN, "*a "},
        {TAM_RENDER_FORMAT_MARKDOWN, "<x<a>"},
    };
    for (size_t c = 0; c < sizeof(cases) / sizeof(cases[0]); c++) {
        size_t len = 0;
        char *s = repeat(cases[c].unit, 512 * 1024, &len);
        struct render_job job = {cases[c].fmt, s, len, false};
        double t0 = seconds_now();
        render_job_run(&job);
        double dt = seconds_now() - t0;
        assert(job.ok);
        if (dt > 5.0) {
            fprintf(stderr, "render: %zu bytes of \"%s\" took %.1f s\n", len,
                    cases[c].unit, dt);
            abort();
        }
        free(s);
    }
}

/* B6: nested tables and omitted end tags keep every cell and leak nothing. */
static void test_html_table_structure(void)
{
    char *out = render_str(TAM_RENDER_FORMAT_HTML,
                           "<table><tr><td>outer</td><table><tr><td>inner</td></tr></table>"
                           "</table>", 72, true);
    assert(strstr(out, "outer") && strstr(out, "inner"));
    free(out);

    struct tam_render_styles st = {0};
    out = render_str_styles(TAM_RENDER_FORMAT_HTML,
                            "<table><tr><th>K<th>V<tr><td>x<td>1</table>", 72, true, &st);
    assert(strstr(out, "+---+---+"));
    assert(strstr(out, "K") && strstr(out, "V") && strstr(out, "x") && strstr(out, "1"));
    assert(has_style(&st, TAM_RENDER_STYLE_TABLE_HDR));
    tam_render_styles_free(&st);
    free(out);

    /* '<' before a space is text, as in HTML. */
    out = render_str(TAM_RENDER_FORMAT_HTML, "<p>a < b and c > d</p>", 72, true);
    assert(strstr(out, "a < b and c > d"));
    free(out);
}

/* These fixtures come from tam-bud 87b3b98. Keep local copies so libtam's
 * test suite can run on its own. */
static struct tam_html_document *open_html_fixture(const char *path)
{
    size_t len;
    char *html = tam_fs_read(path, TAM_RENDER_MAX_INPUT, &len);
    assert(html);
    struct tam_html_document *doc = tam_html_document_open(html, len, 100, true);
    free(html);
    assert(doc);
    return doc;
}

static size_t html_row_at(const struct tam_html_document *doc, off_t byte)
{
    size_t row;
    assert(tam_html_document_position_row(doc, (struct tam_position){.byte = byte},
                                           &row));
    return row;
}

static off_t html_anchor_byte(const struct tam_render_links *links, const char *id)
{
    for (size_t i = 0; i < links->anchor_count; i++)
        if (strcmp(links->anchors[i].id, id) == 0)
            return links->anchors[i].byte;
    abort();
}

static void test_html_document_links(void)
{
    static const char *const hrefs[] = {
        "blocks.html", "https://example.org/", "man:ls(1)",
        "info:coreutils", "tam:welcome"
    };
    static const char *const labels[] = {
        "internal page", "external site", "manual page", "Info node", "tam topic"
    };
    const char *path = "tests/fixtures/html-layout/links.html";
    struct tam_html_document *doc = open_html_fixture(path);
    const struct tam_render_links *links = tam_html_document_links(doc);
    char row[4096];
    assert(links->count == 5);
    size_t link_row = html_row_at(doc, links->items[0].first_byte);
    assert(tam_html_document_row(doc, link_row, NULL, row) == TAM_RENDER_ROW);
    for (size_t i = 0; i < links->count; i++) {
        assert(!strcmp(links->items[i].url, hrefs[i]));
        assert(strstr(row, labels[i]));
        assert(!strstr(row, hrefs[i]));
    }
    tam_html_document_free(doc);

    char *html = tam_fs_read(path, TAM_RENDER_MAX_INPUT, NULL);
    assert(html);
    char *legacy = render_str(TAM_RENDER_FORMAT_HTML, html, 100, true);
    for (size_t i = 0; i < sizeof(hrefs) / sizeof(hrefs[0]); i++)
        assert(strstr(legacy, hrefs[i]));
    free(legacy);
    free(html);

    doc = open_html_fixture("tests/fixtures/html-layout/b4-same-href.html");
    links = tam_html_document_links(doc);
    assert(links->count == 3);
    assert(links->span_count == 3);
    off_t first = links->items[1].first_byte;
    off_t second = links->items[2].first_byte;
    const int widths[] = {100, 56, 20, 100};
    for (size_t i = 0; i < sizeof(widths) / sizeof(widths[0]); i++) {
        assert(tam_html_document_reflow(doc, widths[i]) == 0);
        assert(tam_html_document_links(doc) == links);
        assert(!strcmp(links->items[1].url, "welcome.html"));
        assert(!strcmp(links->items[2].url, "welcome.html"));
        assert(first < second);
        assert(links->items[1].first_byte == first && links->items[2].first_byte == second);
        assert(links->spans[1].link_index == 1 && links->spans[1].start == first);
        assert(links->spans[2].link_index == 2 && links->spans[2].start == second);
        size_t first_row = html_row_at(doc, first);
        size_t second_row = html_row_at(doc, second);
        assert(tam_html_document_row(doc, first_row, NULL, row) == TAM_RENDER_ROW);
        assert(strstr(row, "First label"));
        assert(tam_html_document_row(doc, second_row, NULL, row) == TAM_RENDER_ROW);
        assert(strstr(row, widths[i] == 20 ? "Second" : "Second label"));
        if (widths[i] == 20)
            assert(html_row_at(doc, links->spans[2].end - 1) == second_row + 1);
    }
    tam_html_document_free(doc);
}

static void test_html_document_positions(void)
{
    struct tam_html_document *doc =
        open_html_fixture("tests/fixtures/html-layout/pager-anchors.html");
    const struct tam_render_links *links = tam_html_document_links(doc);
    off_t named = html_anchor_byte(links, "Second part");
    off_t explicit_id = html_anchor_byte(links, "third");
    size_t wide_third_row = html_row_at(doc, explicit_id);
    const int widths[] = {100, 56, 20, 100};
    for (size_t i = 0; i < sizeof(widths) / sizeof(widths[0]); i++) {
        assert(tam_html_document_reflow(doc, widths[i]) == 0);
        assert(named == html_anchor_byte(links, "Second part"));
        assert(explicit_id == html_anchor_byte(links, "third"));
        char row[4096];
        assert(tam_html_document_row(doc, html_row_at(doc, named), NULL, row) == TAM_RENDER_ROW);
        assert(!strcmp(row, "Second part"));
        size_t third_row = html_row_at(doc, explicit_id);
        assert(tam_html_document_row(doc, third_row, NULL, row) == TAM_RENDER_ROW);
        assert(!strcmp(row, "Third part"));
        if (widths[i] == 20)
            assert(third_row > wide_third_row);
        else if (widths[i] == 100)
            assert(third_row == wide_third_row);

        for (size_t n = 0; n < tam_html_document_row_count(doc); n++) {
            struct tam_position position;
            size_t restored;
            assert(tam_html_document_row_position(doc, n, &position));
            assert(tam_html_document_position_row(doc, position, &restored));
            assert(n == restored);
        }
    }
    assert(tam_html_document_reflow(doc, 0) == -1 && errno == EINVAL);
    assert(html_row_at(doc, explicit_id) == wide_third_row);
    tam_html_document_free(doc);

    const char pre[] = "<pre>ab\tcd</pre>";
    doc = tam_html_document_open(pre, sizeof(pre) - 1, 3, true);
    assert(doc);
    struct tam_position start;
    assert(tam_html_document_row_position(doc, 2, &start));
    assert(start.tab_left > 0);
    char text[128];
    off_t bytes[128];
    assert(tam_render_row_capacity(3) <= sizeof(text));
    assert(tam_html_document_row_bytes(doc, 2, text, bytes) == TAM_RENDER_ROW);
    assert(!strcmp(text, "  c"));
    assert(bytes[0] == 2 && bytes[1] == 2 && bytes[2] == 3);
    size_t row;
    assert(tam_html_document_position_row(doc, start, &row) && row == 2);
    assert(tam_html_document_reflow(doc, 20) == 0);
    assert(tam_html_document_position_row(doc, start, &row) && row == 0);
    tam_html_document_free(doc);
}

static void test_reader_word_wrap(void)
{
    const char html[] = "<p>12345678901234 <a href='#end'>remarkable</a></p>"
                        "<h2 id='end'>Done &UnderBar;</h2>";
    struct tam_render_buf buf = {0};
    tam_render_html_reader(&buf, html, sizeof(html) - 1, 19);
    struct tam_html_document *doc = tam_html_document_from_text(&buf, 19);
    assert(doc);
    tam_render_buf_free(&buf);

    char text[1024];
    off_t bytes[1024];
    assert(tam_html_document_row_bytes(doc, 0, text, bytes) == TAM_RENDER_ROW);
    assert(!strcmp(text, "12345678901234"));
    assert(tam_html_document_row_bytes(doc, 1, text, bytes) == TAM_RENDER_ROW);
    assert(!strcmp(text, "remarkable"));
    const struct tam_render_links *links = tam_html_document_links(doc);
    assert(links->count == 1 && bytes[0] == links->items[0].first_byte);
    assert(tam_html_document_reflow(doc, 80) == 0);
    assert(html_row_at(doc, links->items[0].first_byte) == 0);
    size_t target = html_row_at(doc, html_anchor_byte(links, "end"));
    assert(tam_html_document_row(doc, target, NULL, text) == TAM_RENDER_ROW);
    assert(!strcmp(text, "Done _"));
    tam_html_document_free(doc);

    /* Retained tam_html_document_open also keeps grapheme clusters intact. */
    const char ghtml[] = "<p>a\xf0\x9f\x87\xba\xf0\x9f\x87\xb8"
                         "\xf0\x9f\x91\xa8\xe2\x80\x8d\xf0\x9f\x91\xa9\xe2\x80\x8d\xf0\x9f\x91\xa7"
                         "b</p>";
    doc = tam_html_document_open(ghtml, sizeof(ghtml) - 1, 2, true);
    assert(doc);
    assert(tam_html_document_row_count(doc) == 4);
    assert(tam_html_document_row(doc, 0, NULL, text) == TAM_RENDER_ROW && !strcmp(text, "a"));
    assert(tam_html_document_row(doc, 1, NULL, text) == TAM_RENDER_ROW &&
           !strcmp(text, "\xf0\x9f\x87\xba\xf0\x9f\x87\xb8"));
    assert(tam_html_document_row(doc, 2, NULL, text) == TAM_RENDER_ROW &&
           !strcmp(text, "\xf0\x9f\x91\xa8\xe2\x80\x8d\xf0\x9f\x91\xa9\xe2\x80\x8d\xf0\x9f\x91\xa7"));
    assert(tam_html_document_row(doc, 3, NULL, text) == TAM_RENDER_ROW && !strcmp(text, "b"));
    tam_html_document_free(doc);
}

/* The reader forms: one line for each piece of prose, and a block for every
 * line that is not blank. */
static void check_blocks(const struct tam_render_buf *b)
{
    off_t at = 0;
    for (size_t i = 0; i <= b->blocks.count; i++) {
        off_t end = i < b->blocks.count ? b->blocks.items[i].start : (off_t)b->len;
        assert(at <= end);
        for (; at < end; at++)
            assert(b->data[at] == '\n');
        if (i == b->blocks.count)
            break;
        const struct tam_render_block *k = &b->blocks.items[i];
        assert(k->end > k->start && k->end <= (off_t)b->len);
        assert(b->data[k->end - 1] == '\n');
        bool lines = k->kind == TAM_RENDER_BLOCK_CODE || k->kind == TAM_RENDER_BLOCK_TABLE;
        const char *nl = memchr(b->data + k->start, '\n', (size_t)(k->end - k->start));
        assert(lines || nl == b->data + k->end - 1);
        at = k->end;
    }
}

static void check_kinds(const struct tam_render_buf *b, const char *kinds)
{
    static const char names[] = "phiqctr";
    check_blocks(b);
    assert(b->blocks.count == strlen(kinds));
    for (size_t i = 0; i < b->blocks.count; i++)
        assert(names[b->blocks.items[i].kind] == kinds[i]);
}

static void test_reader_blocks(void)
{
    const char md[] =
        "# Title with **bold**\n\nFirst line\nsecond line with [a link](https://example.org/x)"
        " and [](https://example.org/y), all on one line however long it is and no matter"
        " how narrow the width.\n\n---\n\n#### Four\n"
        "- one\n  goes on\n  - two\n3. three\n\n> **quoted** text\n> goes on\n\n"
        "```\n  int x;\n\ny\n```\n\n| A | [B](u) |\n|---|---|\n| 1 | 2 |\n\n"
        "```mermaid\ngraph TD\nA-->B\n```\n\nSetext\n======\nend";
    struct tam_render_buf b = {0};
    tam_render_markdown_reader(&b, md, sizeof(md) - 1, 20);
    assert(!b.oom);
    check_kinds(&b, "hprhiiiqctthp");
    const struct tam_render_block *k = b.blocks.items;
    assert(k[0].level == 1 && k[3].level == 4 && k[4].level == 0 && k[5].level == 1);
    assert(strstr(b.data, "First line second line with a link and "
                          "https://example.org/y, all on one line however") != NULL);
    assert(!memcmp(b.data + k[5].start, "  \xe2\x80\xa2 two\n", 10));
    assert(!memcmp(b.data + k[6].start, "3. three\n", 9));
    assert(!memcmp(b.data + k[7].start, "quoted text goes on\n", 20));
    assert(!memcmp(b.data + k[8].start, "  int x;\n\ny\n", 12));
    assert(k[8].end - k[8].start == 12);
    assert(b.links.count == 3 && !strcmp(b.links.items[0].url, "https://example.org/x"));
    assert(!strcmp(b.links.items[1].url, "https://example.org/y"));
    assert(html_anchor_byte(&b.links, "title-with-bold") == 0);
    tam_render_buf_clear(&b);
    assert(b.blocks.count == 0);
    tam_render_markdown_reader(&b, "", 0, 20);
    check_kinds(&b, "");
    tam_render_buf_free(&b);

    /* Text for a terminal has no blocks. */
    tam_render_markdown(&b, md, sizeof(md) - 1, 20, false);
    assert(b.blocks.count == 0 && strstr(b.data, "(https://example.org/x)") != NULL);
    tam_render_buf_free(&b);

    const char html[] =
        "<h3>Head</h3><p>One <b>two</b><hr><ul><li>a<ul><li>b</ul></ul>"
        "<blockquote>quote</blockquote><pre>x\n y</pre>"
        "<table><tr><td>1</td></tr></table><dl><dt>term<dd>meaning</dl>last";
    tam_render_html_reader(&b, html, sizeof(html) - 1, 40);
    check_kinds(&b, "hpriiqctpip");
    assert(b.blocks.items[0].level == 3 && b.blocks.items[4].level == 1);
    tam_render_buf_free(&b);
    const char pairs[] =
        "<table><tr><th>Name</th><th>Meaning</th></tr>"
        "<tr><td><a href=\"x.html\">one</a></td><td>first</td></tr></table>"
        "<table><tr><td>a</td><td>b</td><td>c</td></tr></table>";
    struct tam_render_buf p;
    tam_render_buf_init(&p);
    tam_render_html_reader_lists(&p, pairs, sizeof(pairs) - 1, 40);
    check_kinds(&p, "hpit");
    assert(p.blocks.items[0].level == 0 && strstr(p.data, "Name / Meaning"));
    assert(p.links.count == 1 && p.links.span_count == 1);
    tam_render_buf_free(&p);
    tam_render_html_reader(&p, pairs, sizeof(pairs) - 1, 40);
    check_kinds(&p, "tt");
    tam_render_buf_free(&p);
    const char odd[] = "<pre>a<table><tr><td>1</table>b<pre>c";
    tam_render_html_reader(&b, odd, sizeof(odd) - 1, 40);
    assert(b.blocks.count > 0);
    for (size_t i = 0; i < b.blocks.count; i++)
        assert(b.blocks.items[i].kind == TAM_RENDER_BLOCK_CODE);
    tam_render_buf_free(&b);

    const char aligned[] =
        "<p align=\"center\">Centered<br>Line two</p>"
        "<p align=\"right\">Right</p>"
        "<p>Left</p>"
        "<h2 align=\"center\">Heading</h2>"
        "<div align=\"center\"><p>Inside div</p><p align=\"left\">Override</p></div>";
    tam_render_html_reader(&b, aligned, sizeof(aligned) - 1, 40);
    check_kinds(&b, "pppphpp");
    assert(b.blocks.items[0].align == TAM_RENDER_ALIGN_CENTER);
    assert(b.blocks.items[1].align == TAM_RENDER_ALIGN_CENTER);
    assert(b.blocks.items[2].align == TAM_RENDER_ALIGN_RIGHT);
    assert(b.blocks.items[3].align == TAM_RENDER_ALIGN_LEFT);
    assert(b.blocks.items[4].align == TAM_RENDER_ALIGN_CENTER);
    assert(b.blocks.items[5].align == TAM_RENDER_ALIGN_CENTER);
    assert(b.blocks.items[6].align == TAM_RENDER_ALIGN_LEFT);
    tam_render_buf_free(&b);
}

int main(void)
{
    test_source_reader();
    test_short_source();
    test_invalid_entities_and_duplicate_headings();
    assert(setlocale(LC_CTYPE, "C.UTF-8") || setlocale(LC_CTYPE, ""));
    test_detect();
    test_markdown();
    test_markdown_lists_and_headings();
    test_table_wrapping();
    test_html();
    test_mermaid();
    test_links_and_anchors();
    test_html_table_structure();
    test_html_document_links();
    test_html_document_positions();
    test_reader_word_wrap();
    test_reader_blocks();
    test_deep_nesting();
    test_linear_time();
    puts("render: ok");
    return 0;
}
