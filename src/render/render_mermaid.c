#include "render_internal.h"
#include "tam_uni.h"

#include <ctype.h>
#include <limits.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

enum node_shape {
    SHAPE_RECT = 0,
    SHAPE_ROUND,
    SHAPE_DIAMOND,
    SHAPE_CIRCLE
};

#define MMD_MAX_SUBGRAPH_DEPTH 64

struct mnode {
    char *id;
    char *label;
    enum node_shape shape;
    int layer;
    int order;
    int box_w;
    int lines;      /* label lines, split at Mermaid's <br> */
    bool has_label; /* true when label came from explicit node syntax */
    bool is_group;  /* true when this node stands for a subgraph id */
};

struct medge {
    int from;
    int to;
    char *label;
    bool dotted;
    bool thick;
    char head;      /* end at `to`: '>' arrow, 'o' circle, 'x' cross, 0 none */
    char tail;      /* end at `from`, as head; '<' is an arrow */
};

struct mgroup {
    char *id;
    char *title;    /* decoded label, split at <br> */
    int *members;   /* node indices in first-seen order */
    size_t n_members;
    size_t cap_members;
};

struct mgraph {
    struct mnode *nodes;
    size_t n_nodes;
    size_t cap_nodes;
    struct medge *edges;
    size_t n_edges;
    size_t cap_edges;
    struct mgroup *groups;
    size_t n_groups;
    size_t cap_groups;
    tam_map_t *ids;       /* node id -> index + 1, so lookups stay O(1) (B4) */
    tam_map_t *group_ids; /* group id -> index + 1 */
    size_t group_stack[MMD_MAX_SUBGRAPH_DEPTH];
    size_t group_depth;
    size_t group_overflow; /* nesting past MMD_MAX_SUBGRAPH_DEPTH or bare subgraph */
    /* Nodes and edges grouped by layer in input order, so drawing visits
     * each once (B4): layer l holds by_layer[layer_first[l] ..
     * layer_first[l + 1]) and edges leaving it edges_by_layer[edge_first[l]
     * .. edge_first[l + 1]). */
    int max_layer;
    size_t *layer_first, *by_layer, *edge_first, *edges_by_layer;
    bool lr;
    bool reverse;
    bool oom;
};

static void mgraph_free(struct mgraph *g)
{
    for (size_t i = 0; i < g->n_nodes; i++) {
        free(g->nodes[i].id);
        free(g->nodes[i].label);
    }
    for (size_t i = 0; i < g->n_edges; i++)
        free(g->edges[i].label);
    for (size_t i = 0; i < g->n_groups; i++) {
        free(g->groups[i].id);
        free(g->groups[i].title);
        free(g->groups[i].members);
    }
    free(g->nodes);
    free(g->edges);
    free(g->groups);
    tam_map_free(g->ids);
    tam_map_free(g->group_ids);
    free(g->layer_first);
    free(g->by_layer);
    free(g->edge_first);
    free(g->edges_by_layer);
}

/* Counting sort of `n` items by `key`, keeping input order within a key. */
static void bucket(size_t *first, size_t *out, size_t nkeys, size_t n,
                   const struct mgraph *g, bool edges)
{
    for (size_t k = 0; k <= nkeys; k++)
        first[k] = 0;
    for (size_t i = 0; i < n; i++) {
        size_t key = (size_t)(edges ? g->nodes[g->edges[i].from].layer : g->nodes[i].layer);
        first[key + 1]++;
    }
    for (size_t k = 0; k < nkeys; k++)
        first[k + 1] += first[k];
    size_t *fill = first; /* advanced while placing, then restored */
    for (size_t i = 0; i < n; i++) {
        size_t key = (size_t)(edges ? g->nodes[g->edges[i].from].layer : g->nodes[i].layer);
        out[fill[key]++] = i;
    }
    for (size_t k = nkeys; k > 0; k--)
        first[k] = first[k - 1];
    first[0] = 0;
}

static bool mlayers_build(struct mgraph *g)
{
    int max_layer = 0;
    for (size_t i = 0; i < g->n_nodes; i++) {
        if (g->nodes[i].layer > max_layer)
            max_layer = g->nodes[i].layer;
    }
    size_t nkeys = (size_t)max_layer + 1;
    g->max_layer = max_layer;
    g->layer_first = tam_reallocarray(NULL, nkeys + 1, sizeof(size_t));
    g->edge_first = tam_reallocarray(NULL, nkeys + 1, sizeof(size_t));
    g->by_layer = tam_reallocarray(NULL, g->n_nodes ? g->n_nodes : 1, sizeof(size_t));
    g->edges_by_layer = tam_reallocarray(NULL, g->n_edges ? g->n_edges : 1, sizeof(size_t));
    if (!g->layer_first || !g->edge_first || !g->by_layer || !g->edges_by_layer)
        return false;
    bucket(g->layer_first, g->by_layer, nkeys, g->n_nodes, g, false);
    bucket(g->edge_first, g->edges_by_layer, nkeys, g->n_edges, g, true);
    return true;
}

/* Length of a Mermaid line-break tag at s (<br>, <br/>, <br />, any
 * case), or 0. Mermaid uses it for a new line inside a label. */
static size_t br_tag_len(const char *s, size_t n)
{
    if (n < 4 || s[0] != '<' || strncasecmp(s + 1, "br", 2) != 0)
        return 0;
    size_t i = 3;
    while (i < n && (s[i] == ' ' || s[i] == '\t'))
        i++;
    if (i < n && s[i] == '/')
        i++;
    return i < n && s[i] == '>' ? i + 1 : 0;
}

/* Length of a Mermaid entity code at s (#quot;, #35;), or 0; its
 * UTF-8 text goes to out. Each code is longer than the text it makes. */
static size_t entity_len(const char *s, size_t n, char out[4], size_t *out_len)
{
    static const struct { const char *name; const char *text; } named[] = {
        { "quot", "\"" }, { "amp", "&" }, { "lt", "<" }, { "gt", ">" },
        { "apos", "'" }, { "nbsp", "\xc2\xa0" }, { "num", "#" },
    };
    if (n < 3 || s[0] != '#')
        return 0;
    const char *semi = memchr(s + 1, ';', n - 1 < 10 ? n - 1 : 10);
    if (!semi || semi == s + 1)
        return 0;
    size_t len = (size_t)(semi - s) + 1;
    if (isdigit((unsigned char)s[1])) {
        uint32_t cp = 0;
        for (const char *d = s + 1; d < semi; d++) {
            if (!isdigit((unsigned char)*d) || cp > 0x10FFFF)
                return 0;
            cp = cp * 10 + (uint32_t)(*d - '0');
        }
        if (cp == 0 || cp == '\n' || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF))
            return 0;
        *out_len = tam_utf8_encode(cp, out);
        return *out_len ? len : 0;
    }
    for (size_t i = 0; i < sizeof(named) / sizeof(named[0]); i++) {
        size_t nl = strlen(named[i].name);
        if (nl == len - 2 && memcmp(s + 1, named[i].name, nl) == 0) {
            *out_len = strlen(named[i].text);
            memcpy(out, named[i].text, *out_len);
            return len;
        }
    }
    return 0;
}

/* Copy a label, turning each line-break tag into '\n' and decoding
 * entity codes. A decoded "<br>" stays text. */
static char *label_dup(const char *s)
{
    size_t n = strlen(s);
    char *out = malloc(n + 1);
    if (!out)
        return NULL;
    size_t o = 0;
    for (size_t i = 0; i < n;) {
        size_t m = br_tag_len(s + i, n - i);
        char text[4];
        size_t tlen = 0;
        if (m) {
            out[o++] = '\n';
            i += m;
        } else if ((m = entity_len(s + i, n - i, text, &tlen))) {
            memcpy(out + o, text, tlen);
            o += tlen;
            i += m;
        } else {
            out[o++] = s[i++];
        }
    }
    out[o] = '\0';
    return out;
}

/* Line k of a label (0-based), or NULL past the last line. */
static const char *label_line(const char *s, int k, size_t *len)
{
    for (; k > 0; k--) {
        s = strchr(s, '\n');
        if (!s)
            return NULL;
        s++;
    }
    const char *nl = strchr(s, '\n');
    *len = nl ? (size_t)(nl - s) : strlen(s);
    return s;
}

/* Width of the widest label line, and the number of lines. */
static int label_size(const char *s, int *lines)
{
    int w = 0, k = 0;
    size_t len;
    const char *line;
    while ((line = label_line(s, k, &len))) {
        int lw = tam__render_str_width(line, len);
        if (lw > w)
            w = lw;
        k++;
    }
    *lines = k;
    return w;
}

/* Line glyph for an edge: dotted, thick, or plain horizontal rule. */
static const char *edge_line(const struct medge *e,
                             const struct tam_render_box *box, bool ascii)
{
    if (e->dotted)
        return ascii ? "." : "\xe2\x94\x84";
    if (e->thick)
        return ascii ? "=" : "\xe2\x94\x81";
    return box->h;
}

static bool edge_is_plain(const struct medge *e)
{
    return e->head == '>' && !e->tail && !e->dotted && !e->thick;
}

/* Draw an edge's ends between its two boxes: "▶", "┄▶", "━▶", "◀─▶", "o─o". */
static void put_edge_ends(struct tam_render_buf *b, const struct medge *e,
                          const struct tam_render_box *box, bool ascii)
{
    const char *line = edge_line(e, box, ascii);
    size_t start = b->len;
    if (e->tail) {
        if (e->tail == '<')
            tam__rbuf_puts(b, box->arrow_l);
        else
            tam__rbuf_putc(b, e->tail);
        tam__rbuf_puts(b, line);
    } else if ((e->dotted || e->thick) && e->head) {
        tam__rbuf_puts(b, line);
    }
    if (e->head == '>')
        tam__rbuf_puts(b, box->arrow_r);
    else if (e->head)
        tam__rbuf_putc(b, e->head);
    else
        tam__rbuf_puts(b, line);
    tam__rbuf_push_span(b, start, b->len, TAM_RENDER_STYLE_RULE);
}

/* Print a node's name, the first line of its label, styled. */
static void put_node_name(struct tam_render_buf *b, const char *s)
{
    size_t start = b->len;
    size_t len = 0;
    const char *line = label_line(s, 0, &len);
    tam__rbuf_putn(b, line, len);
    tam__rbuf_push_span(b, start, b->len, TAM_RENDER_STYLE_NODE);
}

/* Print a label on one line, its line breaks shown as spaces, styled. */
static void put_label_flat(struct tam_render_buf *b, const char *s,
                           unsigned char style)
{
    size_t start = b->len;
    for (; *s; s++)
        tam__rbuf_putc(b, *s == '\n' ? ' ' : *s);
    tam__rbuf_push_span(b, start, b->len, style);
}

static void size_nodes(struct mgraph *g)
{
    for (size_t i = 0; i < g->n_nodes; i++)
        g->nodes[i].box_w = label_size(g->nodes[i].label, &g->nodes[i].lines) + 4;
}

static void mgroup_add_member(struct mgraph *g, size_t gi, int node)
{
    struct mgroup *gr = &g->groups[gi];
    if (gr->n_members == gr->cap_members) {
        size_t ncap = gr->cap_members ? gr->cap_members * 2 : 8;
        int *grown = tam_reallocarray(gr->members, ncap, sizeof(*grown));
        if (!grown) {
            g->oom = true;
            return;
        }
        gr->members = grown;
        gr->cap_members = ncap;
    }
    gr->members[gr->n_members++] = node;
}

static int mgraph_find_or_add(struct mgraph *g, const char *id,
                              const char *label, enum node_shape shape)
{
    void *found = NULL;
    if (g->ids && tam_map_get_cstr(g->ids, id, &found)) {
        size_t i = (size_t)(uintptr_t)found - 1;
        if (label && *label) {
            char *copy = label_dup(label);
            if (!copy) {
                g->oom = true;
                return (int)i;
            }
            free(g->nodes[i].label);
            g->nodes[i].label = copy;
            g->nodes[i].shape = shape;
            g->nodes[i].has_label = true;
        }
        return (int)i;
    }
    if (g->n_nodes >= INT_MAX - 1 || (!g->ids && !(g->ids = tam_map_new(0)))) {
        g->oom = true;
        return -1;
    }
    if (g->n_nodes == g->cap_nodes) {
        size_t ncap = g->cap_nodes ? g->cap_nodes * 2 : 16;
        struct mnode *grown = tam_reallocarray(g->nodes, ncap, sizeof(*grown));
        if (!grown) {
            g->oom = true;
            return -1;
        }
        g->nodes = grown;
        g->cap_nodes = ncap;
    }
    struct mnode *n = &g->nodes[g->n_nodes];
    bool has_lbl = label && *label;
    *n = (struct mnode){
        .id = strdup(id),
        .label = label_dup(has_lbl ? label : id),
        .shape = shape,
        .has_label = has_lbl
    };
    if (!n->id || !n->label ||
        tam_map_put_cstr(g->ids, id, (void *)(uintptr_t)(g->n_nodes + 1), NULL) < 0) {
        free(n->id);
        free(n->label);
        g->oom = true;
        return -1;
    }
    int idx = (int)(g->n_nodes++);
    for (size_t d = 0; d < g->group_depth; d++)
        mgroup_add_member(g, g->group_stack[d], idx);
    return idx;
}

static bool mgraph_add_edge(struct mgraph *g, int from, int to,
                            const char *label, bool dotted, bool thick,
                            char head, char tail)
{
    if (from < 0 || to < 0)
        return false;
    if (g->n_edges == g->cap_edges) {
        size_t ncap = g->cap_edges ? g->cap_edges * 2 : 16;
        struct medge *grown = tam_reallocarray(g->edges, ncap, sizeof(*grown));
        if (!grown) {
            g->oom = true;
            return false;
        }
        g->edges = grown;
        g->cap_edges = ncap;
    }
    g->edges[g->n_edges++] = (struct medge){
        .from = from,
        .to = to,
        .label = label && *label ? label_dup(label) : NULL,
        .dotted = dotted,
        .thick = thick,
        .head = head,
        .tail = tail
    };
    return true;
}

static const char *skip_ws(const char *p, const char *end)
{
    while (p < end && (*p == ' ' || *p == '\t'))
        p++;
    return p;
}

static const char *parse_node_ref(const char *p, const char *end,
                                  struct mgraph *g, int *node_out)
{
    p = skip_ws(p, end);
    const char *id_start = p;
    while (p < end && (isalnum((unsigned char)*p) || *p == '_' || *p == '-')) {
        // Stop before edge operators like --> or ---
        if (*p == '-' && p + 1 < end &&
            (p[1] == '-' || p[1] == '>' || p[1] == '.'))
            break;
        p++;
    }
    if (p == id_start)
        return NULL;
    size_t id_len = (size_t)(p - id_start);
    char *id = malloc(id_len + 1);
    if (!id)
        return NULL;
    memcpy(id, id_start, id_len);
    id[id_len] = '\0';

    enum node_shape shape = SHAPE_RECT;
    const char *lbl_start = NULL;
    const char *lbl_end = NULL;
    const char *close_tok = NULL;

    if (p + 1 < end && p[0] == '(' && p[1] == '[') {
        shape = SHAPE_ROUND;
        lbl_start = p + 2;
        close_tok = "])";
    } else if (p + 1 < end && p[0] == '(' && p[1] == '(') {
        shape = SHAPE_CIRCLE;
        lbl_start = p + 2;
        close_tok = "))";
    } else if (p + 1 < end && p[0] == '[' && p[1] == '[') {
        shape = SHAPE_RECT;
        lbl_start = p + 2;
        close_tok = "]]";
    } else if (p < end && p[0] == '[') {
        shape = SHAPE_RECT;
        lbl_start = p + 1;
        close_tok = "]";
    } else if (p < end && p[0] == '(') {
        shape = SHAPE_ROUND;
        lbl_start = p + 1;
        close_tok = ")";
    } else if (p < end && p[0] == '{') {
        shape = SHAPE_DIAMOND;
        lbl_start = p + 1;
        close_tok = "}";
    }

    char *label = NULL;
    if (lbl_start && close_tok) {
        size_t clen = strlen(close_tok);
        const char *q = skip_ws(lbl_start, end);
        /* A quoted label may hold the closing token, as in A["x [1]"]. */
        if (q < end && (*q == '"' || *q == '\'')) {
            const char *qe = memchr(q + 1, *q, (size_t)(end - q - 1));
            if (qe)
                q = qe + 1;
        }
        while (q + clen <= end && memcmp(q, close_tok, clen) != 0)
            q++;
        if (q + clen <= end) {
            lbl_end = q;
            p = q + clen;
            while (lbl_start < lbl_end && isspace((unsigned char)*lbl_start))
                lbl_start++;
            while (lbl_end > lbl_start && isspace((unsigned char)lbl_end[-1]))
                lbl_end--;
            if (lbl_end - lbl_start >= 2 &&
                ((lbl_start[0] == '"' && lbl_end[-1] == '"') ||
                 (lbl_start[0] == '\'' && lbl_end[-1] == '\''))) {
                lbl_start++;
                lbl_end--;
            }
            size_t llen = (size_t)(lbl_end - lbl_start);
            label = malloc(llen + 1);
            if (label) {
                memcpy(label, lbl_start, llen);
                label[llen] = '\0';
            }
        }
    }

    *node_out = mgraph_find_or_add(g, id, label, shape);
    free(id);
    free(label);
    return *node_out >= 0 ? p : NULL;
}

static bool is_id_char(char c)
{
    return isalnum((unsigned char)c) || c == '_';
}

/* An edge end mark at p: '>' or '<', or o or x when no name follows. */
static char end_mark(const char *p, const char *end, bool tail)
{
    if (p >= end)
        return 0;
    if (*p == (tail ? '<' : '>'))
        return *p;
    if ((*p == 'o' || *p == 'x') &&
        (tail ? p + 1 < end && (p[1] == '-' || p[1] == '=')
              : p + 1 == end || !is_id_char(p[1])))
        return *p;
    return 0;
}

/* Edge operators: a run of -, = and . with optional end marks on either
 * side: -->, ---, -.->, ==>, --o, --x, <-->, o--o, x--x, and longer runs.
 * Also -- text --> and a |label| after the operator. */
static const char *parse_edge_op(const char *p, const char *end,
                                 char **label_out, bool *dotted_out,
                                 bool *thick_out, char *head_out, char *tail_out)
{
    *label_out = NULL;
    *dotted_out = false;
    *thick_out = false;
    *head_out = 0;
    *tail_out = 0;

    p = skip_ws(p, end);
    if (p >= end)
        return NULL;

    const char *start = p;
    char tail = end_mark(p, end, true);
    if (tail)
        p++;
    const char *run = p;
    bool dotted = false, thick = false;
    while (p < end && (*p == '-' || *p == '=' || *p == '.')) {
        dotted |= *p == '.';
        thick |= *p == '=';
        p++;
    }
    size_t run_len = (size_t)(p - run);
    char head = end_mark(p, end, false);
    if (run_len >= 2 && run[0] != '.' && run[run_len - 1] != '.' &&
        (head || run_len >= 3)) {
        *dotted_out = dotted;
        *thick_out = thick && !dotted;
        *head_out = head;
        *tail_out = tail;
        if (head)
            p++;
        goto label;
    }
    p = start;
    *head_out = '>';

    // -- text --> and -- text ---
    if (p + 2 < end && p[0] == '-' && p[1] == '-' && p[2] == ' ') {
        const char *lstart = p + 3;
        const char *q = lstart;
        while (q + 3 <= end && memcmp(q, "-->", 3) != 0 && memcmp(q, "---", 3) != 0)
            q++;
        if (q + 3 > end)
            return NULL;
        *head_out = q[2] == '>' ? '>' : 0;
        const char *lend = q;
        while (lend > lstart && isspace((unsigned char)lend[-1]))
            lend--;
        size_t llen = (size_t)(lend - lstart);
        *label_out = malloc(llen + 1);
        if (*label_out) {
            memcpy(*label_out, lstart, llen);
            (*label_out)[llen] = '\0';
        }
        p = q + 3;
    } else {
        return NULL;
    }

label:
    p = skip_ws(p, end);
    if (p < end && *p == '|') {
        const char *ls = p + 1;
        const char *le = ls;
        while (le < end && *le != '|')
            le++;
        if (le < end) {
            while (ls < le && isspace((unsigned char)*ls))
                ls++;
            while (le > ls && isspace((unsigned char)le[-1]))
                le--;
            size_t llen = (size_t)(le - ls);
            free(*label_out);
            *label_out = malloc(llen + 1);
            if (*label_out) {
                memcpy(*label_out, ls, llen);
                (*label_out)[llen] = '\0';
            }
            p = le + 1;
        }
    }
    return p;
}

/* Longest-path layers in O(nodes + edges) and bounded stack (B4, B5):
 * an iterative depth-first search, visiting roots and each node's edges in
 * input order, marks back edges; the remaining edges form a DAG, which is
 * relaxed once in reverse finishing order. Returns false when memory runs
 * out. */
static bool assign_layers(struct mgraph *g)
{
    size_t n = g->n_nodes, m = g->n_edges;
    if (n == 0)
        return true;
    size_t *first = calloc(n + 1, sizeof(*first)); /* edges leaving u: by_from[first[u]..first[u+1]) */
    size_t *by_from = tam_reallocarray(NULL, m ? m : 1, sizeof(*by_from));
    size_t *next = tam_reallocarray(NULL, n, sizeof(*next)); /* DFS: next edge slot per node */
    size_t *stack = tam_reallocarray(NULL, n, sizeof(*stack));
    size_t *order = tam_reallocarray(NULL, n, sizeof(*order)); /* finishing order */
    unsigned char *state = calloc(n, 1);
    bool *is_back = calloc(m ? m : 1, sizeof(*is_back));
    bool ok = first && by_from && next && stack && order && state && is_back;
    if (ok) {
        for (size_t e = 0; e < m; e++)
            first[g->edges[e].from + 1]++;
        for (size_t u = 0; u < n; u++)
            first[u + 1] += first[u];
        for (size_t u = 0; u < n; u++)
            next[u] = first[u];
        for (size_t e = 0; e < m; e++)
            by_from[next[g->edges[e].from]++] = e;

        /* state 3 marks "has an incoming edge" until the search starts. */
        for (size_t e = 0; e < m; e++)
            state[g->edges[e].to] = 3;
        size_t done = 0;
        for (int pass = 0; pass < 2; pass++) {
            for (size_t root = 0; root < n; root++) {
                /* Roots first: nodes nothing points at, then the rest. */
                if (state[root] == 1 || state[root] == 2 ||
                    (pass == 0 && state[root] == 3))
                    continue;
                size_t sp = 0;
                stack[sp++] = root;
                state[root] = 1;
                next[root] = first[root];
                while (sp > 0) {
                    size_t u = stack[sp - 1];
                    if (next[u] == first[u + 1]) {
                        state[u] = 2;
                        order[done++] = u;
                        sp--;
                        continue;
                    }
                    size_t e = by_from[next[u]++];
                    size_t v = (size_t)g->edges[e].to;
                    if (u == v || state[v] == 1) {
                        is_back[e] = true;
                    } else if (state[v] == 0 || state[v] == 3) {
                        state[v] = 1;
                        next[v] = first[v];
                        stack[sp++] = v;
                    }
                }
            }
        }
        for (size_t k = n; k-- > 0;) {
            size_t u = order[k];
            for (size_t x = first[u]; x < first[u + 1]; x++) {
                size_t e = by_from[x];
                if (is_back[e])
                    continue;
                size_t v = (size_t)g->edges[e].to;
                if (g->nodes[v].layer <= g->nodes[u].layer)
                    g->nodes[v].layer = g->nodes[u].layer + 1;
            }
        }
    }
    free(first);
    free(by_from);
    free(next);
    free(stack);
    free(order);
    free(state);
    free(is_back);
    if (!ok)
        return false;

    if (g->reverse) {
        int max_l = 0;
        for (size_t i = 0; i < n; i++) {
            if (g->nodes[i].layer > max_l)
                max_l = g->nodes[i].layer;
        }
        for (size_t i = 0; i < n; i++)
            g->nodes[i].layer = max_l - g->nodes[i].layer;
    }
    return true;
}

/* Row `row` of a box `height` rows tall: a border, label lines padded to
 * the box width, then a border. */
static void draw_box_row(struct tam_render_buf *b, const struct mnode *n, int row,
                         int height, const struct tam_render_box *box)
{
    size_t len = 0;
    const char *line = row > 0 && row < height - 1
                           ? label_line(n->label, row - 1, &len) : NULL;
    int pad = n->box_w - 4 - (line ? tam__render_str_width(line, len) : 0);
    const char *tl = n->shape == SHAPE_ROUND ? box->r_tl : box->tl;
    const char *tr = n->shape == SHAPE_ROUND ? box->r_tr : box->tr;
    const char *bl = n->shape == SHAPE_ROUND ? box->r_bl : box->bl;
    const char *br = n->shape == SHAPE_ROUND ? box->r_br : box->br;
    int inner = n->box_w - 2;

    if (n->shape == SHAPE_DIAMOND) {
        if (row == 0 || row == height - 1) {
            tam__rbuf_putc(b, ' ');
            size_t rs = b->len;
            tam__rbuf_repeat(b, box->h, inner);
            tam__rbuf_push_span(b, rs, b->len, TAM_RENDER_STYLE_RULE);
            tam__rbuf_putc(b, ' ');
        } else {
            size_t ls = b->len;
            tam__rbuf_puts(b, "< ");
            tam__rbuf_push_span(b, ls, b->len, TAM_RENDER_STYLE_RULE);
            size_t ns = b->len;
            if (line)
                tam__rbuf_putn(b, line, len);
            tam__rbuf_push_span(b, ns, b->len, TAM_RENDER_STYLE_NODE);
            tam__rbuf_repeat(b, " ", pad);
            size_t rs = b->len;
            tam__rbuf_puts(b, " >");
            tam__rbuf_push_span(b, rs, b->len, TAM_RENDER_STYLE_RULE);
        }
        return;
    }

    if (row == 0) {
        size_t rs = b->len;
        tam__rbuf_puts(b, tl);
        tam__rbuf_repeat(b, box->h, inner);
        tam__rbuf_puts(b, tr);
        tam__rbuf_push_span(b, rs, b->len, TAM_RENDER_STYLE_RULE);
    } else if (row < height - 1) {
        size_t ls = b->len;
        tam__rbuf_puts(b, box->v);
        tam__rbuf_push_span(b, ls, b->len, TAM_RENDER_STYLE_RULE);
        tam__rbuf_putc(b, ' ');
        size_t ns = b->len;
        if (line)
            tam__rbuf_putn(b, line, len);
        tam__rbuf_push_span(b, ns, b->len, TAM_RENDER_STYLE_NODE);
        tam__rbuf_repeat(b, " ", pad);
        tam__rbuf_putc(b, ' ');
        size_t rs = b->len;
        tam__rbuf_puts(b, box->v);
        tam__rbuf_push_span(b, rs, b->len, TAM_RENDER_STYLE_RULE);
    } else {
        size_t rs = b->len;
        tam__rbuf_puts(b, bl);
        tam__rbuf_repeat(b, box->h, inner);
        tam__rbuf_puts(b, br);
        tam__rbuf_push_span(b, rs, b->len, TAM_RENDER_STYLE_RULE);
    }
}

static void render_td(struct tam_render_buf *b, struct mgraph *g, int width,
                      const struct tam_render_box *box, bool ascii)
{
    int max_layer = g->max_layer;
    size_nodes(g);

    for (int l = 0; l <= max_layer; l++) {
        size_t lo = g->layer_first[l], hi = g->layer_first[l + 1];
        if (lo == hi)
            continue;

        // Pack nodes in this layer into rows fitting within width.
        size_t idx = lo;
        while (idx < hi) {
            size_t row_nodes[64];
            size_t rcount = 0;
            int used_w = 0;
            while (idx < hi && rcount < 64) {
                size_t node = g->by_layer[idx];
                int w = g->nodes[node].box_w;
                int add = rcount > 0 ? w + 2 : w;
                if (rcount > 0 && used_w + add > width)
                    break;
                row_nodes[rcount++] = node;
                used_w += add;
                idx++;
            }

            int height = 3;
            for (size_t k = 0; k < rcount; k++)
                if (g->nodes[row_nodes[k]].lines + 2 > height)
                    height = g->nodes[row_nodes[k]].lines + 2;
            for (int r = 0; r < height; r++) {
                for (size_t k = 0; k < rcount; k++) {
                    if (k > 0)
                        tam__rbuf_puts(b, "  ");
                    draw_box_row(b, &g->nodes[row_nodes[k]], r, height, box);
                }
                tam__rbuf_putc(b, '\n');
            }
        }

        // Render outgoing edges from this layer.
        size_t elo = g->edge_first[l], ehi = g->edge_first[l + 1];
        size_t out_from_layer = ehi - elo;
        /* With several boxes in the layer, say which one an edge leaves. */
        bool show_src = hi - lo > 1;
        for (size_t x = elo; x < ehi; x++) {
            size_t e = g->edges_by_layer[x];
            int v = g->edges[e].to;
            tam__rbuf_puts(b, "  ");
            size_t vs = b->len;
            tam__rbuf_puts(b, box->v);
            tam__rbuf_push_span(b, vs, b->len, TAM_RENDER_STYLE_RULE);
            if (show_src) {
                tam__rbuf_puts(b, " [");
                put_node_name(b, g->nodes[g->edges[e].from].label);
                tam__rbuf_putc(b, ']');
            }
            if (g->edges[e].label) {
                tam__rbuf_putc(b, ' ');
                size_t es = b->len;
                tam__rbuf_putc(b, '(');
                put_label_flat(b, g->edges[e].label, TAM_RENDER_STYLE_NONE);
                tam__rbuf_putc(b, ')');
                tam__rbuf_push_span(b, es, b->len, TAM_RENDER_STYLE_EDGE);
            }
            /* Show the far end unless it is the plain arrow to the box below. */
            bool plain = edge_is_plain(&g->edges[e]);
            if (g->nodes[v].layer != l + 1 || out_from_layer > 1 || show_src || !plain) {
                tam__rbuf_putc(b, ' ');
                put_edge_ends(b, &g->edges[e], box, ascii);
                tam__rbuf_puts(b, " [");
                put_node_name(b, g->nodes[v].label);
                tam__rbuf_putc(b, ']');
            }
            tam__rbuf_putc(b, '\n');
        }
        if (l < max_layer) {
            tam__rbuf_puts(b, "  ");
            size_t as = b->len;
            tam__rbuf_puts(b, box->arrow_d);
            tam__rbuf_push_span(b, as, b->len, TAM_RENDER_STYLE_RULE);
            tam__rbuf_putc(b, '\n');
        }
    }
}

static bool try_render_lr(struct tam_render_buf *b, struct mgraph *g, int width,
                          const struct tam_render_box *box, bool ascii)
{
    int max_layer = g->max_layer;
    size_nodes(g);
    /* Each layer is at least one cell wide, so only a narrow graph fits. */
    if (max_layer >= width) {
        return false;
    }

    int *layer_w = calloc((size_t)(max_layer + 1), sizeof(*layer_w));
    int *layer_count = calloc((size_t)(max_layer + 1), sizeof(*layer_count));
    if (!layer_w || !layer_count) {
        free(layer_w);
        free(layer_count);
        return false;
    }

    int max_rows = 0;
    for (size_t i = 0; i < g->n_nodes; i++) {
        int l = g->nodes[i].layer;
        if (g->nodes[i].box_w > layer_w[l])
            layer_w[l] = g->nodes[i].box_w;
        layer_count[l]++;
        if (layer_count[l] > max_rows)
            max_rows = layer_count[l];
    }

    int total_w = 0;
    for (int l = 0; l <= max_layer; l++) {
        total_w += layer_w[l];
        if (l < max_layer)
            total_w += 5;
    }
    if (total_w > width) {
        free(layer_w);
        free(layer_count);
        return false;
    }

    for (int row_idx = 0; row_idx < max_rows; row_idx++) {
        int height = 3;
        for (int l = 0; l <= max_layer; l++) {
            size_t at = g->layer_first[l] + (size_t)row_idx;
            if (at < g->layer_first[l + 1] &&
                g->nodes[g->by_layer[at]].lines + 2 > height)
                height = g->nodes[g->by_layer[at]].lines + 2;
        }
        for (int sub = 0; sub < height; sub++) {
            for (int l = 0; l <= max_layer; l++) {
                size_t at = g->layer_first[l] + (size_t)row_idx;
                const struct mnode *found = at < g->layer_first[l + 1]
                                                ? &g->nodes[g->by_layer[at]] : NULL;
                if (found) {
                    draw_box_row(b, found, sub, height, box);
                    tam__rbuf_repeat(b, " ", layer_w[l] - found->box_w);
                } else {
                    tam__rbuf_repeat(b, " ", layer_w[l]);
                }
                if (l < max_layer) {
                    if (sub == 1 && found) {
                        tam__rbuf_puts(b, " ");
                        size_t as = b->len;
                        tam__rbuf_repeat(b, box->h, 2);
                        tam__rbuf_puts(b, box->arrow_r);
                        tam__rbuf_push_span(b, as, b->len, TAM_RENDER_STYLE_RULE);
                        tam__rbuf_puts(b, " ");
                    } else {
                        tam__rbuf_puts(b, "     ");
                    }
                }
            }
            tam__rbuf_putc(b, '\n');
        }
    }

    // List labeled or non-plain edges below LR diagram for clarity.
    bool any_edge = false;
    for (size_t e = 0; e < g->n_edges; e++) {
        if (g->edges[e].label || !edge_is_plain(&g->edges[e])) {
            if (!any_edge) {
                tam__rbuf_putc(b, '\n');
                any_edge = true;
            }
            tam__rbuf_puts(b, "  ");
            put_node_name(b, g->nodes[g->edges[e].from].label);
            tam__rbuf_putc(b, ' ');
            if (g->edges[e].label) {
                size_t es = b->len;
                tam__rbuf_putc(b, '(');
                put_label_flat(b, g->edges[e].label, TAM_RENDER_STYLE_NONE);
                tam__rbuf_putc(b, ')');
                tam__rbuf_push_span(b, es, b->len, TAM_RENDER_STYLE_EDGE);
                tam__rbuf_putc(b, ' ');
            }
            put_edge_ends(b, &g->edges[e], box, ascii);
            tam__rbuf_putc(b, ' ');
            put_node_name(b, g->nodes[g->edges[e].to].label);
            tam__rbuf_putc(b, '\n');
        }
    }

    free(layer_w);
    free(layer_count);
    return true;
}

static const char *parse_state_ref(const char *p, const char *end,
                                   struct mgraph *g, bool is_target,
                                   int *node_out)
{
    p = skip_ws(p, end);
    if (p + 3 <= end && memcmp(p, "[*]", 3) == 0) {
        const char *id = is_target ? "__state_end__" : "__state_start__";
        *node_out = mgraph_find_or_add(g, id, "[*]", SHAPE_ROUND);
        return *node_out >= 0 ? p + 3 : NULL;
    }
    const char *id_start = p;
    while (p < end && (isalnum((unsigned char)*p) || *p == '_' || *p == '-')) {
        if (*p == '-' && p + 1 < end &&
            (p[1] == '-' || p[1] == '>' || p[1] == '.'))
            break;
        p++;
    }
    if (p == id_start)
        return NULL;
    size_t id_len = (size_t)(p - id_start);
    char *id = malloc(id_len + 1);
    if (!id)
        return NULL;
    memcpy(id, id_start, id_len);
    id[id_len] = '\0';
    *node_out = mgraph_find_or_add(g, id, NULL, SHAPE_ROUND);
    free(id);
    return *node_out >= 0 ? p : NULL;
}

static void parse_state_line(const char *p, const char *end,
                             struct mgraph *g, bool *in_note)
{
    if (*in_note) {
        if (strncasecmp(p, "end note", 8) == 0 &&
            (p + 8 == end || isspace((unsigned char)p[8])))
            *in_note = false;
        return;
    }

    if (strncasecmp(p, "note ", 5) == 0) {
        // Single-line note has ':'; multi-line note runs until 'end note'.
        if (!memchr(p, ':', (size_t)(end - p)))
            *in_note = true;
        return;
    }

    if (strncasecmp(p, "direction ", 10) == 0) {
        const char *d = skip_ws(p + 10, end);
        if (d + 2 <= end) {
            if (strncasecmp(d, "LR", 2) == 0) {
                g->lr = true;
                g->reverse = false;
            } else if (strncasecmp(d, "RL", 2) == 0) {
                g->lr = true;
                g->reverse = true;
            } else if (strncasecmp(d, "BT", 2) == 0) {
                g->lr = false;
                g->reverse = true;
            } else if (strncasecmp(d, "TB", 2) == 0 ||
                       strncasecmp(d, "TD", 2) == 0) {
                g->lr = false;
                g->reverse = false;
            }
        }
        return;
    }

    // state "Display Label" as StateId
    if (strncasecmp(p, "state ", 6) == 0) {
        const char *q = skip_ws(p + 6, end);
        if (q < end && *q == '"') {
            const char *ls = q + 1;
            const char *le = ls;
            while (le < end && *le != '"')
                le++;
            if (le < end) {
                const char *after = skip_ws(le + 1, end);
                if (after + 3 <= end && strncasecmp(after, "as", 2) == 0 &&
                    isspace((unsigned char)after[2])) {
                    const char *ids = skip_ws(after + 2, end);
                    const char *ide = ids;
                    while (ide < end &&
                           (isalnum((unsigned char)*ide) || *ide == '_' || *ide == '-'))
                        ide++;
                    if (ide > ids) {
                        size_t idl = (size_t)(ide - ids);
                        size_t ll = (size_t)(le - ls);
                        char *id = malloc(idl + 1);
                        char *lbl = malloc(ll + 1);
                        if (id && lbl) {
                            memcpy(id, ids, idl);
                            id[idl] = '\0';
                            memcpy(lbl, ls, ll);
                            lbl[ll] = '\0';
                            (void)mgraph_find_or_add(g, id, lbl, SHAPE_ROUND);
                        }
                        free(id);
                        free(lbl);
                    }
                }
            }
        }
        return;
    }

    if (strncasecmp(p, "classDef ", 9) == 0 ||
        strncasecmp(p, "class ", 6) == 0 ||
        strncasecmp(p, "style ", 6) == 0 ||
        (p < end && *p == '}'))
        return;

    // Transition: <src> --> <dst> [: <label>]
    int src_node = -1;
    const char *after_src = parse_state_ref(p, end, g, false, &src_node);
    if (!after_src)
        return;

    const char *op = skip_ws(after_src, end);
    if (op + 3 <= end && memcmp(op, "-->", 3) == 0) {
        int dst_node = -1;
        const char *after_dst = parse_state_ref(op + 3, end, g, true, &dst_node);
        if (!after_dst)
            return;
        const char *rest = skip_ws(after_dst, end);
        char *elbl = NULL;
        if (rest < end && *rest == ':') {
            const char *ls = skip_ws(rest + 1, end);
            const char *le = end;
            while (le > ls && isspace((unsigned char)le[-1]))
                le--;
            if (le > ls) {
                size_t ll = (size_t)(le - ls);
                elbl = malloc(ll + 1);
                if (elbl) {
                    memcpy(elbl, ls, ll);
                    elbl[ll] = '\0';
                }
            }
        }
        mgraph_add_edge(g, src_node, dst_node, elbl, false, false, '>', 0);
        free(elbl);
    }
}

/* Parse `subgraph id["Title"]`, `subgraph id [Title]`, or `subgraph Title`,
 * recording the group and pushing it onto the open-group stack. */
static void parse_subgraph_line(const char *p, const char *end, struct mgraph *g)
{
    p = skip_ws(p + 8, end);
    while (end > p && (isspace((unsigned char)end[-1]) || end[-1] == ';'))
        end--;
    if (p == end) {
        g->group_overflow++;
        return;
    }

    const char *id_start = p;
    while (p < end && (isalnum((unsigned char)*p) || *p == '_' || *p == '-'))
        p++;
    const char *q = skip_ws(p, end);

    const char *raw_id = id_start;
    size_t raw_id_len = (size_t)(end - id_start);
    const char *raw_title = id_start;
    size_t raw_title_len = (size_t)(end - id_start);

    if (p > id_start && q < end && *q == '[') {
        raw_id = id_start;
        raw_id_len = (size_t)(p - id_start);
        const char *ts = q + 1;
        const char *r = skip_ws(ts, end);
        if (r < end && (*r == '"' || *r == '\'')) {
            const char *qe = memchr(r + 1, *r, (size_t)(end - r - 1));
            if (qe)
                r = qe + 1;
        }
        while (r < end && *r != ']')
            r++;
        if (r < end) {
            const char *te = r;
            while (ts < te && isspace((unsigned char)*ts))
                ts++;
            while (te > ts && isspace((unsigned char)te[-1]))
                te--;
            if (te - ts >= 2 &&
                ((ts[0] == '"' && te[-1] == '"') ||
                 (ts[0] == '\'' && te[-1] == '\''))) {
                ts++;
                te--;
            }
            if (te > ts) {
                raw_title = ts;
                raw_title_len = (size_t)(te - ts);
            } else {
                raw_title = raw_id;
                raw_title_len = raw_id_len;
            }
        } else {
            raw_title = raw_id;
            raw_title_len = raw_id_len;
        }
    } else {
        const char *ts = id_start;
        const char *te = end;
        if (te - ts >= 2 &&
            ((ts[0] == '"' && te[-1] == '"') ||
             (ts[0] == '\'' && te[-1] == '\''))) {
            ts++;
            te--;
        }
        raw_id = ts;
        raw_id_len = (size_t)(te - ts);
        raw_title = ts;
        raw_title_len = (size_t)(te - ts);
    }

    if (raw_id_len == 0) {
        g->group_overflow++;
        return;
    }

    char *id = malloc(raw_id_len + 1);
    char *tcopy = malloc(raw_title_len + 1);
    if (!id || !tcopy) {
        free(id);
        free(tcopy);
        g->oom = true;
        return;
    }
    memcpy(id, raw_id, raw_id_len);
    id[raw_id_len] = '\0';
    memcpy(tcopy, raw_title, raw_title_len);
    tcopy[raw_title_len] = '\0';
    char *title = label_dup(tcopy);
    free(tcopy);
    if (!title) {
        free(id);
        g->oom = true;
        return;
    }

    if (!g->group_ids && !(g->group_ids = tam_map_new(0))) {
        free(id);
        free(title);
        g->oom = true;
        return;
    }
    if (g->n_groups == g->cap_groups) {
        size_t ncap = g->cap_groups ? g->cap_groups * 2 : 8;
        struct mgroup *grown = tam_reallocarray(g->groups, ncap, sizeof(*grown));
        if (!grown) {
            free(id);
            free(title);
            g->oom = true;
            return;
        }
        g->groups = grown;
        g->cap_groups = ncap;
    }

    size_t gi = g->n_groups;
    g->groups[gi] = (struct mgroup){
        .id = id,
        .title = title,
    };
    void *existing = NULL;
    if (!tam_map_get_cstr(g->group_ids, id, &existing)) {
        if (tam_map_put_cstr(g->group_ids, id, (void *)(uintptr_t)(gi + 1), NULL) < 0) {
            free(id);
            free(title);
            g->oom = true;
            return;
        }
    }
    g->n_groups++;

    if (g->group_depth < MMD_MAX_SUBGRAPH_DEPTH)
        g->group_stack[g->group_depth++] = gi;
    else
        g->group_overflow++;
}

/* If a subgraph id was used as an edge end, label its box with the group's
 * title and mark it as a group node so member lists do not echo group boxes. */
static void apply_group_titles(struct mgraph *g)
{
    if (!g->ids)
        return;
    for (size_t i = 0; i < g->n_groups; i++) {
        void *found = NULL;
        if (!tam_map_get_cstr(g->ids, g->groups[i].id, &found))
            continue;
        size_t ni = (size_t)(uintptr_t)found - 1;
        g->nodes[ni].is_group = true;
        if (!g->nodes[ni].has_label) {
            char *copy = strdup(g->groups[i].title);
            if (!copy) {
                g->oom = true;
                return;
            }
            free(g->nodes[ni].label);
            g->nodes[ni].label = copy;
        }
    }
}

/* List each subgraph and its members below the diagram, wrapped to width. */
static void render_groups(struct tam_render_buf *b, const struct mgraph *g, int width)
{
    if (g->n_groups == 0)
        return;
    tam__rbuf_putc(b, '\n');
    for (size_t i = 0; i < g->n_groups; i++) {
        const struct mgroup *gr = &g->groups[i];
        struct tam_render_buf line = {0};
        put_label_flat(&line, gr->title, TAM_RENDER_STYLE_BOLD);
        tam__rbuf_puts(&line, ": ");
        size_t shown = 0;
        for (size_t m = 0; m < gr->n_members; m++) {
            int ni = gr->members[m];
            if (g->nodes[ni].is_group)
                continue;
            if (shown > 0)
                tam__rbuf_puts(&line, ", ");
            put_node_name(&line, g->nodes[ni].label);
            shown++;
        }
        if (shown == 0) {
            size_t ns = line.len;
            tam__rbuf_puts(&line, "(none)");
            tam__rbuf_push_span(&line, ns, line.len, TAM_RENDER_STYLE_EDGE);
        }
        if (line.oom)
            b->oom = true;
        else
            tam__rbuf_wrap_styled(b, &line, width, "", "  ", TAM_RENDER_STYLE_NONE);
        tam_render_buf_free(&line);
    }
}

/* True when the line at p starts with keyword `kw` as a whole word, so a
 * node named endpoint is not taken for `end`. */
static bool is_keyword(const char *p, const char *end, const char *kw)
{
    size_t n = strlen(kw);
    return (size_t)(end - p) >= n && strncasecmp(p, kw, n) == 0 &&
           (p + n == end || isspace((unsigned char)p[n]) || p[n] == ';');
}

/* Nodes joined by `&` on one side of an edge: A & B --> C. */
struct node_list {
    int *v;
    size_t n, cap;
};

static bool node_list_push(struct node_list *l, int node)
{
    if (l->n == l->cap) {
        size_t ncap = l->cap ? l->cap * 2 : 8;
        int *grown = tam_reallocarray(l->v, ncap, sizeof(*grown));
        if (!grown)
            return false;
        l->v = grown;
        l->cap = ncap;
    }
    l->v[l->n++] = node;
    return true;
}

static const char *parse_node_group(const char *p, const char *end,
                                    struct mgraph *g, struct node_list *out)
{
    out->n = 0;
    for (;;) {
        int node = -1;
        const char *after = parse_node_ref(p, end, g, &node);
        if (!after)
            return out->n ? p : NULL;
        if (!node_list_push(out, node)) {
            g->oom = true;
            return NULL;
        }
        p = after;
        const char *q = skip_ws(p, end);
        if (q >= end || *q != '&')
            return p;
        p = q + 1;
    }
}

void tam_render_mermaid(struct tam_render_buf *b, const char *src, size_t len,
                    int width, bool ascii)
{
    const struct tam_render_box *box = tam_render_box_chars(ascii);
    if (width < 20)
        width = 20;

    struct mgraph g = {0};
    bool header_ok = false;
    bool is_state = false;
    bool in_note = false;
    struct node_list cur = {0}, dst = {0};

    size_t pos = 0;
    while (pos < len) {
        const char *line = src + pos;
        size_t i = pos;
        while (i < len && src[i] != '\n')
            i++;
        size_t llen = i - pos;
        if (llen > 0 && line[llen - 1] == '\r')
            llen--;
        pos = (i < len) ? i + 1 : len;

        const char *p = skip_ws(line, line + llen);
        const char *end = line + llen;
        if (p == end || (p + 1 < end && p[0] == '%' && p[1] == '%'))
            continue;

        if (!header_ok) {
            if (strncasecmp(p, "flowchart", 9) == 0 &&
                (p + 9 == end || isspace((unsigned char)p[9]))) {
                p = skip_ws(p + 9, end);
                header_ok = true;
            } else if (strncasecmp(p, "graph", 5) == 0 &&
                       (p + 5 == end || isspace((unsigned char)p[5]))) {
                p = skip_ws(p + 5, end);
                header_ok = true;
            } else if (strncasecmp(p, "stateDiagram-v2", 15) == 0 &&
                       (p + 15 == end || isspace((unsigned char)p[15]))) {
                header_ok = true;
                is_state = true;
                continue;
            } else if (strncasecmp(p, "stateDiagram", 12) == 0 &&
                       (p + 12 == end || isspace((unsigned char)p[12]))) {
                header_ok = true;
                is_state = true;
                continue;
            } else {
                size_t ds = b->len;
                tam__rbuf_puts(b, "[mermaid: unsupported or invalid diagram]");
                tam__rbuf_push_span(b, ds, b->len, TAM_RENDER_STYLE_EDGE);
                tam__rbuf_putc(b, '\n');
                tam__rbuf_putn(b, src, len);
                if (len == 0 || src[len - 1] != '\n')
                    tam__rbuf_putc(b, '\n');
                return;
            }
            if (p + 2 <= end) {
                if (strncasecmp(p, "LR", 2) == 0)
                    g.lr = true;
                else if (strncasecmp(p, "RL", 2) == 0) {
                    g.lr = true;
                    g.reverse = true;
                } else if (strncasecmp(p, "BT", 2) == 0) {
                    g.reverse = true;
                }
            }
            continue;
        }

        if (is_state) {
            parse_state_line(p, end, &g, &in_note);
            continue;
        }

        if (is_keyword(p, end, "subgraph")) {
            parse_subgraph_line(p, end, &g);
            continue;
        }
        if (is_keyword(p, end, "end")) {
            if (g.group_overflow > 0)
                g.group_overflow--;
            else if (g.group_depth > 0)
                g.group_depth--;
            continue;
        }
        if (strncasecmp(p, "style ", 6) == 0 ||
            strncasecmp(p, "classDef ", 9) == 0 ||
            strncasecmp(p, "class ", 6) == 0 ||
            strncasecmp(p, "click ", 6) == 0 ||
            strncasecmp(p, "direction ", 10) == 0) {
            continue;
        }

        const char *next_p = parse_node_group(p, end, &g, &cur);
        if (!next_p)
            continue;
        p = next_p;

        for (;;) {
            char *elbl = NULL;
            bool dotted = false, thick = false;
            char head = 0, tail = 0;
            const char *after_edge = parse_edge_op(p, end, &elbl, &dotted,
                                                   &thick, &head, &tail);
            if (!after_edge)
                break;
            const char *after_dst = parse_node_group(after_edge, end, &g, &dst);
            if (!after_dst) {
                free(elbl);
                break;
            }
            for (size_t s = 0; s < cur.n; s++)
                for (size_t d = 0; d < dst.n; d++)
                    mgraph_add_edge(&g, cur.v[s], dst.v[d], elbl, dotted, thick,
                                    head, tail);
            free(elbl);
            struct node_list t = cur;
            cur = dst;
            dst = t;
            p = after_dst;
        }
    }

    free(cur.v);
    free(dst.v);

    if (!header_ok || g.n_nodes == 0) {
        size_t ds = b->len;
        tam__rbuf_puts(b, "[mermaid: empty or invalid flowchart]");
        tam__rbuf_push_span(b, ds, b->len, TAM_RENDER_STYLE_EDGE);
        tam__rbuf_putc(b, '\n');
        tam__rbuf_putn(b, src, len);
        if (len == 0 || src[len - 1] != '\n')
            tam__rbuf_putc(b, '\n');
        mgraph_free(&g);
        return;
    }

    apply_group_titles(&g);

    if (!assign_layers(&g) || g.oom || !mlayers_build(&g)) {
        b->oom = true;
        mgraph_free(&g);
        return;
    }
    if (!g.lr || !try_render_lr(b, &g, width, box, ascii))
        render_td(b, &g, width, box, ascii);
    render_groups(b, &g, width);

    mgraph_free(&g);
}
