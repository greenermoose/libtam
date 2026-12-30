/* Seeded mutation fuzz driver for libtam's parsers.
 *
 * Default mode (run by `make test` under ASan/UBSan): loads the checked-in
 * seed corpus under tests/fuzz-corpus/<target>/ and mutates each target for
 * a bounded number of rounds with a fixed seed.
 *
 * Single-file mode (for manual AFL++ runs):
 *   ./build/fuzz --target=ini|rec|key|b64|parse|uni|json|time|md|html|mmd <input-file>
 *
 * The md, html and mmd targets render a document with libtam-render.a and
 * lay every row out, checking that spans and links stay inside the text and
 * that no document byte reaches the terminal as a control character.
 */
#include "tam.h"
#include "tam_key.h"
#include "tam_pager.h"
#include "tam_render.h"
#include "tam_uni.h"
#include <assert.h>
#include <dirent.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#define DEFAULT_SEED   0x7a31f00d20261128ULL
#define DEFAULT_ROUNDS 2000
#define MAX_INPUT_LEN  4096

static uint64_t rng_state = DEFAULT_SEED;

static uint64_t rng_next(void) {
    uint64_t x = rng_state;
    x ^= x >> 12;
    x ^= x << 25;
    x ^= x >> 27;
    rng_state = x;
    return x * 0x2545f4914f6cdd1dULL;
}

/* --- Targets ------------------------------------------------------------ */

static int ini_sink(void *user, const char *sec, const char *name, const char *val) {
    size_t *n = user;
    assert(sec != NULL && name != NULL && val != NULL);
    (*n)++;
    return (*n > 1000) ? 1 : 0;
}

static void fuzz_ini(const uint8_t *data, size_t len) {
    char *copy = malloc(len + 1);
    assert(copy != NULL);
    memcpy(copy, data, len);
    copy[len] = '\0';
    size_t count = 0;
    (void)tam_ini_parse_string(copy, ini_sink, &count);
    free(copy);
}

static int rec_sink(void *user, size_t line, int format, char **fields, size_t nfields) {
    size_t *n = user;
    (void)line;
    assert(format >= 1 && format <= 4);
    assert(nfields >= 1 && nfields <= 8);
    for (size_t i = 0; i < nfields; i++) assert(fields[i] != NULL);
    (*n)++;
    return (*n > 1000) ? 1 : 0;
}

static void fuzz_rec(const uint8_t *data, size_t len) {
    size_t count = 0;
    tam_rec_error_t err = {0};
    (void)tam_rec_parse((const char *)data, len, 8, 4, rec_sink, &count, &err);
}

static void fuzz_key(const uint8_t *data, size_t len) {
    tam_key_parser_t p;
    tam_key_init(&p);
    size_t pos = 0;
    tam_key_event_t ev;
    while (pos < len) {
        size_t chunk = (len - pos > 16) ? (1 + (size_t)(rng_next() % 16)) : (len - pos);
        int took = tam_key_feed(&p, data + pos, chunk);
        assert(took >= 0);
        pos += (size_t)took;
        int guard = 0;
        while (tam_key_next(&p, &ev) == 1) {
            if (++guard > 256) break;
        }
        if (took == 0) {
            /* Force progress on a full buffer with a timeout. */
            (void)tam_key_timeout(&p, &ev);
            if (tam_key_pending(&p) == TAM_KEY_BUF_SIZE) break;
        }
    }
    while (tam_key_next(&p, &ev) == 1) {}
    /* A short timeout may hold a split sequence (B7). Age it past the
     * sequence timeout, then timeouts release everything pending, outside
     * a paste. */
    assert(tam_key_timeout(&p, &ev) >= 0);
    p.pending_at = tam_monotonic_ms() - TAM_KEY_SEQ_TIMEOUT_MS - 1;
    for (int i = 0; i <= TAM_KEY_BUF_SIZE && tam_key_timeout(&p, &ev) == 1; i++) {}
    assert(tam_key_pending(&p) == 0 || p.in_paste);
}

static void fuzz_b64(const uint8_t *data, size_t len) {
    size_t out_len = 0;
    unsigned char *dec = tam_b64_decode((const char *)data, len, &out_len);
    if (dec) {
        /* Round-trip: encoding decoded bytes must decode back identically. */
        size_t enc_len = tam_b64_encoded_len(out_len);
        char *enc = malloc(enc_len + 1);
        assert(enc != NULL);
        size_t got = tam_b64_encode(dec, out_len, enc);
        assert(got == enc_len);
        size_t rt_len = 0;
        unsigned char *rt = tam_b64_decode(enc, got, &rt_len);
        assert(rt != NULL);
        assert(rt_len == out_len);
        if (out_len > 0) assert(memcmp(rt, dec, out_len) == 0);
        /* Only the canonical encoding decodes: the input, padding aside,
         * is exactly what encoding gives back. */
        size_t in_n = len, enc_n = got;
        while (in_n > 0 && data[in_n - 1] == '=') in_n--;
        while (enc_n > 0 && enc[enc_n - 1] == '=') enc_n--;
        assert(in_n == enc_n && memcmp(enc, data, in_n) == 0);
        free(rt);
        free(enc);
        free(dec);
    }
}

/* tam_uri_resolve_local: "base\nhref"; the first byte picks small output
 * buffers so truncation is exercised. */
static void fuzz_uri(const uint8_t *data, size_t len) {
    if (len == 0) return;
    size_t path_cap = 1 + data[0] % 64, frag_cap = 1 + (data[0] >> 2) % 32;
    if (data[0] & 0x80) path_cap = 4096;
    data++;
    len--;
    char base[512] = "", href[1024] = "";
    const uint8_t *nl = memchr(data, '\n', len);
    size_t blen = nl ? (size_t)(nl - data) : 0;
    if (blen >= sizeof base) blen = sizeof base - 1;
    memcpy(base, data, blen);
    base[strnlen(base, blen)] = '\0';
    const uint8_t *h = nl ? nl + 1 : data;
    size_t hlen = len - (size_t)(h - data);
    if (hlen >= sizeof href) hlen = sizeof href - 1;
    memcpy(href, h, hlen);
    href[strnlen(href, hlen)] = '\0';

    char path[4096], frag[32];
    memset(path, 'P', sizeof path);
    memset(frag, 'F', sizeof frag);
    int r = tam_uri_resolve_local(nl ? base : NULL, href, path, path_cap, frag, frag_cap);
    if (r == 0) {
        assert(strnlen(path, path_cap) < path_cap);
        assert(strnlen(frag, frag_cap) < frag_cap);
    }
    /* Nothing is written past either buffer's stated size. */
    if (path_cap < sizeof path) assert(path[path_cap] == 'P');
    if (frag_cap < sizeof frag) assert(frag[frag_cap] == 'F');
}

static void fuzz_parse(const uint8_t *data, size_t len) {
    const char *s = (const char *)data;
    static const int bases[] = { 2, 8, 10, 16, 36 };
    static const unsigned flag_sets[] = { TAM_PARSE_NONE, TAM_PARSE_NEWLINE };

    for (size_t fi = 0; fi < TAM_ARRAY_LEN(flag_sets); fi++) {
        unsigned flags = flag_sets[fi];
        for (size_t bi = 0; bi < TAM_ARRAY_LEN(bases); bi++) {
            int64_t iv = -12345;
            if (tam_parse_i64(s, len, bases[bi], flags, &iv) == -1) {
                assert(errno == EINVAL || errno == ERANGE);
                assert(iv == -12345);
            }
            uint64_t uv = 12345;
            if (tam_parse_u64(s, len, bases[bi], flags, &uv) == -1) {
                assert(errno == EINVAL || errno == ERANGE);
                assert(uv == 12345);
            }
        }
        double dv = -42.5;
        if (tam_parse_f64(s, len, flags, &dv) == -1) {
            assert(errno == EINVAL || errno == ERANGE || errno == ENOMEM);
            assert(dv == -42.5);
        }
        bool bv = true;
        if (tam_parse_bool(s, len, flags, &bv) == -1) {
            assert(errno == EINVAL);
            assert(bv == true);
        }
    }
}

static void fuzz_uni(const uint8_t *data, size_t len) {
    const char *s = (const char *)data;
    size_t pos = 0;
    int sum = 0;
    while (pos < len) {
        size_t n = tam_uni_grapheme_next(s + pos, len - pos);
        assert(n >= 1 && n <= len - pos);
        int cw = tam_uni_cluster_width(s + pos, n);
        assert(cw >= 0 && cw <= 2);
        if (sum <= 0x3FFFFFFF - cw) sum += cw;
        else sum = 0x3FFFFFFF;
        pos += n;
    }
    assert(tam_uni_str_width(s, len) == sum);

    /* Fit into small buffers and small cell budgets; output must always be
     * NUL-terminated and end on a cluster boundary of the input. */
    char out[32];
    static const int budgets[] = { 0, 1, 2, 3, 7, 16 };
    for (size_t bi = 0; bi < TAM_ARRAY_LEN(budgets); bi++) {
        int used = tam_uni_fit(s, len, budgets[bi], out, sizeof out);
        size_t out_len = strlen(out);
        assert(out_len < sizeof out);
        assert(out_len <= len);
        assert(used >= 0 && used <= budgets[bi]);
        if (out_len > 0) {
            assert(memcmp(out, s, out_len) == 0);
            int w_out = tam_uni_str_width(out, out_len);
            assert(w_out <= used);
            if (memchr(s, '\0', len) == NULL)
                assert(w_out == used);
        }
        /* Verify out_len aligns to a grapheme cluster boundary of s. */
        size_t walk = 0;
        while (walk < out_len) {
            size_t step = tam_uni_grapheme_next(s + walk, len - walk);
            assert(step >= 1 && walk + step <= out_len);
            walk += step;
        }
        assert(walk == out_len);
    }
}

static void fuzz_json_one(const uint8_t *data, size_t len, unsigned flags,
                          bool use_skip) {
    tam_json_t j;
    tam_json_opts_t opts = { .flags = flags, .max_depth = 32u };
    assert(tam_json_init(&j, (const char *)data, len, &opts) == 0);

    size_t steps = 0;
    for (;;) {
        tam_json_type_t ev = tam_json_next(&j);
        steps++;
        assert(steps <= len + 8u);
        if (ev == TAM_JSON_END) {
            assert(tam_json_depth(&j) == 0u);
            assert(tam_json_error(&j).reason == NULL);
            assert(tam_json_next(&j) == TAM_JSON_END);
            break;
        }
        if (ev == TAM_JSON_ERROR) {
            assert(tam_json_error(&j).reason != NULL);
            assert(tam_json_error(&j).line >= 1u);
            assert(tam_json_error(&j).offset <= len);
            assert(tam_json_next(&j) == TAM_JSON_ERROR);
            break;
        }
        if (ev == TAM_JSON_KEY || ev == TAM_JSON_STRING) {
            size_t decoded_len = 0;
            assert(tam_json_string_buf(&j, NULL, 0u, &decoded_len) == 0);
            char small[64];
            int rc = tam_json_string_buf(&j, small, sizeof small, &decoded_len);
            if (rc == 0) {
                assert(decoded_len < sizeof small);
                assert(tam_json_string_eq(&j, tam_sv_from_parts(small, decoded_len)));
            } else {
                assert(errno == ENOBUFS);
            }
            if (use_skip && ev == TAM_JSON_KEY && (steps & 1u)) {
                if (tam_json_skip(&j) < 0) {
                    assert(tam_json_error(&j).reason != NULL);
                    break;
                }
            }
        } else if (ev == TAM_JSON_NUMBER) {
            int64_t iv = 0;
            uint64_t uv = 0;
            double dv = 0.0;
            (void)tam_json_i64(&j, &iv);
            (void)tam_json_u64(&j, &uv);
            (void)tam_json_f64(&j, &dv);
        } else if (use_skip && (ev == TAM_JSON_OBJECT_START || ev == TAM_JSON_ARRAY_START) &&
                   tam_json_depth(&j) >= 3u) {
            if (tam_json_skip(&j) < 0) {
                assert(tam_json_error(&j).reason != NULL);
                break;
            }
        }
    }
}

static void fuzz_json(const uint8_t *data, size_t len) {
    fuzz_json_one(data, len, TAM_JSON_STRICT, false);
    fuzz_json_one(data, len, TAM_JSON_JSONC, true);
}

/* A tree written out and read again is the same tree. */
static void fuzz_jtree(const uint8_t *data, size_t len) {
    tam_jtree *a = tam_jtree_parse_n((const char *)data, len, 0);
    if (a == NULL) return;
    const char *text = tam_jtree_format(a, TAM_JTREE_PRETTY);
    if (text != NULL) {
        tam_jtree *b = tam_jtree_parse(text);
        assert(b != NULL && tam_jtree_equal(a, b));
        tam_jtree_put(b);
    }
    tam_jtree_put(a);
}

static void fuzz_link(const uint8_t *data, size_t len) {
    char *line = malloc(len + 1);
    assert(line != NULL);
    memcpy(line, data, len);
    line[len] = '\0';
    tam_link_msg_t msg;
    if (tam_link_parse(line, len, &msg) == 0) {
        assert(*msg.name != '\0' && msg.count <= TAM_LINK_FIELDS);
        for (size_t i = 0; i < msg.count; i++) {
            assert(tam_link_get(&msg, msg.keys[i]) != NULL);
            assert(tam_utf8_valid(msg.values[i], strlen(msg.values[i])));
        }
    }
    free(line);
}

static void fuzz_time(const uint8_t *data, size_t len) {
    tam_datetime_t dt = { .year = -7777 };
    tam_instant_t inst = { .sec = -7777, .nsec = -1 };
    int rc = tam_rfc3339_parse((const char *)data, len, &dt, &inst);
    if (rc == 0) {
        assert(tam_datetime_valid(dt));
        assert(dt.year >= 0 && dt.year <= 9999);
        assert(inst.nsec == dt.nsec);

        /* Canonical format must succeed and parse back to the exact same value. */
        char buf[TAM_RFC3339_MAX_LEN];
        size_t flen = 0;
        assert(tam_rfc3339_format(dt, TAM_RFC3339_FRAC_AUTO, buf, sizeof buf, &flen) == 0);
        assert(flen < sizeof buf);

        tam_datetime_t dt2 = {0};
        tam_instant_t inst2 = {0};
        assert(tam_rfc3339_parse(buf, flen, &dt2, &inst2) == 0);
        assert(inst2.sec == inst.sec && inst2.nsec == inst.nsec);
        assert(dt2.year == dt.year && dt2.month == dt.month && dt2.day == dt.day);
        assert(dt2.hour == dt.hour && dt2.minute == dt.minute && dt2.second == dt.second);
        assert(dt2.nsec == dt.nsec && dt2.offset_sec == dt.offset_sec);
    } else {
        assert(errno == EINVAL || errno == ERANGE);
        assert(dt.year == -7777 && inst.sec == -7777 && inst.nsec == -1);
    }
}

/* Lay `b` out at `width` with its styles and links, through a memfd. */
static void check_rendered(const struct tam_render_buf *b, int width) {
    for (size_t i = 0; i < b->styles.count; i++) {
        const struct tam_render_span *sp = &b->styles.spans[i];
        assert(sp->start >= 0 && sp->start <= sp->end && (size_t)sp->end <= b->len);
    }
    for (size_t i = 0; i < b->links.span_count; i++) {
        const struct tam_render_link_span *ls = &b->links.spans[i];
        assert(ls->start >= 0 && ls->start <= ls->end && (size_t)ls->end <= b->len);
        assert(ls->link_index < b->links.count);
    }
    int fd = memfd_create("fuzz-render", MFD_CLOEXEC);
    assert(fd >= 0);
    assert(b->len == 0 || write(fd, b->data, b->len) == (ssize_t)b->len);
    assert(lseek(fd, 0, SEEK_SET) == 0);
    struct tam_source src;
    assert(tam_source_open(&src, fd) == 0);
    struct tam_render_row_style rs = {
        .doc_spans = b->styles.spans, .doc_count = b->styles.count,
        .links = &b->links, .focused_link = b->links.span_count ? 0 : -1,
        .osc8 = true,
    };
    char *row = malloc(tam_render_row_styled_capacity(width));
    assert(row != NULL);
    struct tam_position at = {0}, next;
    for (int n = 0; n < 4096; n++) {
        if (tam_render_row_styled(&src, at, width, 0, false, &rs, row, &next) != TAM_RENDER_ROW)
            break;
        /* ESC appears only as the renderer's own SGR or OSC 8 sequence. */
        for (const unsigned char *c = (const unsigned char *)row; *c; c++) {
            assert(*c >= 0x20 || *c == 0x1b);
            if (*c == 0x1b) assert(c[1] == '[' || c[1] == ']' || c[1] == '\\');
        }
        at = next;
    }
    free(row);
    tam_source_close(&src);
    close(fd);
}

static void fuzz_render(const uint8_t *data, size_t len, int fmt) {
    int width = 20 + (int)(len % 61);
    bool ascii = (len & 1) != 0;
    struct tam_render_buf b;
    tam_render_buf_init(&b);
    if (fmt == 0)
        tam_render_markdown(&b, (const char *)data, len, width, ascii);
    else if (fmt == 1)
        tam_render_html(&b, (const char *)data, len, width, ascii);
    else
        tam_render_mermaid(&b, (const char *)data, len, width, ascii);
    if (!b.oom)
        check_rendered(&b, width);
    tam_render_buf_free(&b);
}

/* Blocks are in order and do not overlap. */
static void check_blocks(const struct tam_render_buf *b)
{
    off_t at = 0;
    for (size_t i = 0; i < b->blocks.count; i++) {
        const struct tam_render_block *k = &b->blocks.items[i];
        assert(k->start >= at && k->end > k->start && k->end <= (off_t)b->len);
        assert(k->kind <= TAM_RENDER_BLOCK_RULE);
        at = k->end;
    }
}

static void fuzz_md(const uint8_t *data, size_t len)
{
    fuzz_render(data, len, 0);
    int width = 1 + (int)(len % 80);
    struct tam_render_buf b = {0};
    tam_render_markdown_reader(&b, (const char *)data, len, width);
    if (!b.oom) {
        check_blocks(&b);
        off_t at = 0;
        for (size_t i = 0; i <= b.blocks.count; i++) {
            off_t end = i < b.blocks.count ? b.blocks.items[i].start : (off_t)b.len;
            for (; at < end; at++)
                assert(b.data[at] == '\n');
            if (i < b.blocks.count)
                at = b.blocks.items[i].end;
        }
    }
    tam_render_buf_free(&b);
}
static void fuzz_html(const uint8_t *data, size_t len)
{
    fuzz_render(data, len, 1);
    int width = 1 + (int)(len % 80);
    struct tam_render_buf buf = {0};
    tam_render_html_reader(&buf, (const char *)data, len, width);
    if (!buf.oom) {
        check_blocks(&buf);
        struct tam_html_document *doc = tam_html_document_from_text(&buf, width);
        assert(doc);
        size_t cap = tam_render_row_capacity(width);
        char *text = malloc(cap);
        off_t *bytes = malloc(cap * sizeof(*bytes));
        assert(text && bytes);
        for (size_t row = 0; row < tam_html_document_row_count(doc); row++) {
            struct tam_position pos;
            size_t restored;
            assert(tam_html_document_row_position(doc, row, &pos));
            assert(tam_html_document_position_row(doc, pos, &restored));
            assert(restored == row);
            assert(tam_html_document_row_bytes(doc, row, text, bytes) == TAM_RENDER_ROW);
            for (size_t i = 0; text[i]; i++) {
                assert((unsigned char)text[i] >= 0x20);
                assert(bytes[i] >= 0 && (size_t)bytes[i] < buf.len);
            }
        }
        free(bytes);
        free(text);
        tam_html_document_free(doc);
    }
    tam_render_buf_free(&buf);
}
static void fuzz_mmd(const uint8_t *data, size_t len) { fuzz_render(data, len, 2); }

typedef void (*target_fn)(const uint8_t *data, size_t len);

/* --- Corpus & Mutation -------------------------------------------------- */

typedef struct {
    uint8_t *data;
    size_t   len;
} seed_t;

typedef struct {
    seed_t *items;
    size_t  count;
} corpus_t;

static void corpus_free(corpus_t *c) {
    for (size_t i = 0; i < c->count; i++) free(c->items[i].data);
    free(c->items);
    c->items = NULL;
    c->count = 0;
}

static void corpus_load(corpus_t *c, const char *dir) {
    c->items = NULL;
    c->count = 0;
    DIR *d = opendir(dir);
    if (!d) {
        fprintf(stderr, "fuzz: cannot open corpus dir %s: %s\n", dir, strerror(errno));
        abort();
    }
    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        if (de->d_name[0] == '.') continue;
        char path[512];
        int n = snprintf(path, sizeof path, "%s/%s", dir, de->d_name);
        if (n < 0 || (size_t)n >= sizeof path) continue;
        size_t flen = 0;
        char *buf = tam_fs_read(path, MAX_INPUT_LEN, &flen);
        if (!buf) continue;
        seed_t *grown = realloc(c->items, (c->count + 1) * sizeof *grown);
        assert(grown != NULL);
        c->items = grown;
        c->items[c->count].data = (uint8_t *)buf;
        c->items[c->count].len = flen;
        c->count++;
    }
    closedir(d);
    if (c->count == 0) {
        fprintf(stderr, "fuzz: empty corpus dir %s\n", dir);
        abort();
    }
}

static size_t mutate(uint8_t *buf, size_t len, size_t cap) {
    static const uint8_t interesting[] = {
        0x00, 0x01, 0x09, 0x0a, 0x0d, 0x1b, 0x20, '#', ';', '=', ':', '[', ']',
        '~', 0x7f, 0x80, 0xc0, 0xe0, 0xf0, 0xff
    };
    unsigned ops = 1 + (unsigned)(rng_next() % 4);
    for (unsigned k = 0; k < ops; k++) {
        unsigned kind = (unsigned)(rng_next() % 5);
        if (kind == 0 && len > 0) {
            /* Bit flip */
            size_t i = (size_t)(rng_next() % len);
            buf[i] ^= (uint8_t)(1u << (rng_next() & 7));
        } else if (kind == 1 && len > 0) {
            /* Interesting byte */
            size_t i = (size_t)(rng_next() % len);
            buf[i] = interesting[rng_next() % sizeof interesting];
        } else if (kind == 2 && len < cap) {
            /* Insert byte */
            size_t i = len ? (size_t)(rng_next() % (len + 1)) : 0;
            memmove(buf + i + 1, buf + i, len - i);
            buf[i] = (uint8_t)(rng_next() & 0xff);
            len++;
        } else if (kind == 3 && len > 0) {
            /* Delete slice */
            size_t i = (size_t)(rng_next() % len);
            size_t del = 1 + (size_t)(rng_next() % (len - i));
            if (del > 16) del = 16;
            memmove(buf + i, buf + i + del, len - i - del);
            len -= del;
        } else if (len > 1) {
            /* Truncate */
            len = (size_t)(rng_next() % len);
        }
    }
    return len;
}

static void run_target(const char *name, target_fn fn, size_t rounds) {
    char dir[256];
    snprintf(dir, sizeof dir, "tests/fuzz-corpus/%s", name);
    corpus_t c;
    corpus_load(&c, dir);

    uint8_t *work = malloc(MAX_INPUT_LEN);
    assert(work != NULL);

    /* Always run raw seeds first. */
    for (size_t i = 0; i < c.count; i++) {
        fn(c.items[i].data, c.items[i].len);
    }
    /* Then run deterministic mutations. */
    for (size_t r = 0; r < rounds; r++) {
        const seed_t *s = &c.items[rng_next() % c.count];
        size_t len = s->len;
        memcpy(work, s->data, len);
        len = mutate(work, len, MAX_INPUT_LEN);
        fn(work, len);
    }

    free(work);
    corpus_free(&c);
}

int main(int argc, char **argv) {
    if (argc == 3 && strncmp(argv[1], "--target=", 9) == 0) {
        const char *t = argv[1] + 9;
        size_t len = 0;
        char *buf = tam_fs_read(argv[2], MAX_INPUT_LEN * 16, &len);
        if (!buf) return 1;
        if (strcmp(t, "ini") == 0) fuzz_ini((const uint8_t *)buf, len);
        else if (strcmp(t, "rec") == 0) fuzz_rec((const uint8_t *)buf, len);
        else if (strcmp(t, "key") == 0) fuzz_key((const uint8_t *)buf, len);
        else if (strcmp(t, "b64") == 0) fuzz_b64((const uint8_t *)buf, len);
        else if (strcmp(t, "uri") == 0) fuzz_uri((const uint8_t *)buf, len);
        else if (strcmp(t, "parse") == 0) fuzz_parse((const uint8_t *)buf, len);
        else if (strcmp(t, "uni") == 0) fuzz_uni((const uint8_t *)buf, len);
        else if (strcmp(t, "json") == 0) fuzz_json((const uint8_t *)buf, len);
        else if (strcmp(t, "time") == 0) fuzz_time((const uint8_t *)buf, len);
        else if (strcmp(t, "jtree") == 0) fuzz_jtree((const uint8_t *)buf, len);
        else if (strcmp(t, "link") == 0) fuzz_link((const uint8_t *)buf, len);
        else if (strcmp(t, "md") == 0) fuzz_md((const uint8_t *)buf, len);
        else if (strcmp(t, "html") == 0) fuzz_html((const uint8_t *)buf, len);
        else if (strcmp(t, "mmd") == 0) fuzz_mmd((const uint8_t *)buf, len);
        else {
            fprintf(stderr, "fuzz: unknown target %s\n", t);
            free(buf);
            return 2;
        }
        free(buf);
        return 0;
    }

    size_t rounds = DEFAULT_ROUNDS;
    run_target("ini", fuzz_ini, rounds);
    run_target("rec", fuzz_rec, rounds);
    run_target("key", fuzz_key, rounds);
    run_target("b64", fuzz_b64, rounds);
    run_target("uri", fuzz_uri, rounds);
    run_target("parse", fuzz_parse, rounds);
    run_target("uni", fuzz_uni, rounds);
    run_target("json", fuzz_json, rounds);
    run_target("time", fuzz_time, rounds);
    run_target("jtree", fuzz_jtree, rounds);
    run_target("link", fuzz_link, rounds);
    run_target("md", fuzz_md, rounds);
    run_target("html", fuzz_html, rounds);
    run_target("mmd", fuzz_mmd, rounds);
    printf("fuzz: passed (%zu rounds x 12 targets, seed=0x%llx)\n",
           rounds, (unsigned long long)DEFAULT_SEED);
    return 0;
}
