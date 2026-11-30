/* Tour of the terminal helpers: key decoding, the tty wrapper, Unicode
 * widths and the pager footer.
 *
 * Build from the libtam source tree:
 *   cc -std=c17 -D_GNU_SOURCE -D_FILE_OFFSET_BITS=64 -Iinclude \
 *      examples/terminal.c build/libtam.a -o /tmp/libtam-terminal-demo
 *
 * Every key is fed from a fixed string, so no terminal is read. The tty
 * demo opens /dev/null for both directions: tam_tty_open changes no
 * terminal modes, tam_tty_size falls back to 24x80, and the write goes
 * nowhere. Nothing is left behind when main returns.
 */
#include <tam.h>
#include <tam_key.h>
#include <tam_pager.h>
#include <tam_tty.h>
#include <tam_uni.h>

#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static void print_event(const char *what, const tam_key_event_t *ev)
{
    char name[64];
    /* Paste events are framing, not keys, so they have no key name. */
    if (ev->type == TAM_KEY_PASTE_BEGIN || ev->type == TAM_KEY_PASTE_END) {
        printf("%s: paste %s\n", what,
               ev->type == TAM_KEY_PASTE_BEGIN ? "begins" : "ends");
        return;
    }
    if (ev->type == TAM_KEY_PASTE) {
        printf("%s: paste \"%.*s\"\n", what, (int)ev->len, ev->text);
        return;
    }
    if (tam_key_name_format(ev, name, sizeof name) == 0)
        snprintf(name, sizeof name, "event type %d", (int)ev->type);
    printf("%s: %s\n", what, name);
}

static int keys_demo(void)
{
    tam_key_parser_t p;
    tam_key_event_t ev;

    /* A whole escape sequence decodes at once. */
    tam_key_init(&p);
    const char esc[] = "\033[A";
    (void)tam_key_feed(&p, esc, sizeof esc - 1);
    if (tam_key_next(&p, &ev) == 1)
        print_event("ESC [ A", &ev);

    /* A lone ESC is released by the short escape timeout. */
    tam_key_init(&p);
    (void)tam_key_feed(&p, "\033", 1);
    if (tam_key_next(&p, &ev) == 0 && tam_key_timeout(&p, &ev) == 1)
        print_event("lone ESC after timeout", &ev);

    /* A sequence split across reads is held, not broken up: the short
     * timeout returns 0 and keeps the bytes until the rest arrives. */
    tam_key_init(&p);
    (void)tam_key_feed(&p, "\033[", 2);
    int r = tam_key_timeout(&p, &ev);
    printf("split ESC [: timeout gives %d, %zu bytes held\n",
           r, tam_key_pending(&p));
    (void)tam_key_feed(&p, "B", 1);
    if (tam_key_next(&p, &ev) == 1)
        print_event("after the rest arrives", &ev);

    /* Bracketed paste arrives as begin, text, end. */
    tam_key_init(&p);
    const char paste[] = "\033[200~hi\033[201~";
    (void)tam_key_feed(&p, paste, sizeof paste - 1);
    while (tam_key_next(&p, &ev) == 1)
        print_event("paste stream", &ev);

    /* Configuration names parse into the fields tam_key_next reports. */
    tam_key_event_t named;
    if (!tam_key_name_parse("Ctrl+S", &named)) {
        fprintf(stderr, "terminal: Ctrl+S did not parse\n");
        return -1;
    }
    print_event("parsed \"Ctrl+S\"", &named);
    return tam_key_pending(&p) == 0 ? 0 : -1;
}

static int tty_demo(void)
{
    int in = open("/dev/null", O_RDONLY | O_CLOEXEC);
    int out = open("/dev/null", O_WRONLY | O_CLOEXEC);
    int rc = -1;
    if (in < 0 || out < 0) {
        perror("terminal: /dev/null");
        goto done;
    }

    tam_tty_t tty;
    if (tam_tty_open(&tty, in, out) != 0) {
        perror("terminal: tam_tty_open");
        goto done;
    }
    int rows = 0, cols = 0;
    (void)tam_tty_size(&tty, &rows, &cols);
    printf("tty on /dev/null: %d rows, %d cols\n", rows, cols);
    if (tam_tty_write(&tty, "demo", 4) == 0)
        rc = 0;
    else
        perror("terminal: tam_tty_write");
    tam_tty_close(&tty);

done:
    if (in >= 0) close(in);
    if (out >= 0) close(out);
    return rc;
}

static void unicode_demo(void)
{
    uint32_t cp = 0;
    const char e_acute[] = "\xc3\xa9";
    size_t used = tam_utf8_decode(e_acute, sizeof e_acute - 1, &cp);
    printf("decoded %zu byte(s), U+%04X, width %d\n",
           used, (unsigned)cp, tam_uni_width(cp));
    printf("U+4E2D is %d cells wide\n", tam_uni_width(0x4E2D));

    char out[8];
    int w = tam_uni_fit("hello", 5, 3, out, sizeof out);
    printf("fitted %d cells: %s\n", w, out);
}

static void pager_demo(void)
{
    tam_pager_footer_t f = {0};
    f.label = "notes.md";
    f.has_attn = true;
    f.attn_line = 3;
    f.top_line = 1;
    f.bot_line = 9;
    f.total_lines = 20;
    f.total_known = true;
    f.version = "0.4.0";
    char out[160];
    size_t n = tam_pager_format_footer(out, sizeof out, 60, &f);
    printf("footer (%zu bytes): [%s]\n", n, out);
}

int main(void)
{
    if (keys_demo() != 0)
        return 1;
    if (tty_demo() != 0)
        return 1;
    unicode_demo();
    pager_demo();
    return 0;
}
