/* keys: press keys and see what libtam's key decoder (tam_key) makes of
 * them, next to the bytes the terminal sent. Ctrl+Q quits. */
#include "tam.h"
#include "tam_key.h"
#include "tam_tty.h"

#include <stdio.h>
#include <string.h>
#include <unistd.h>

/* One byte as the reader would name it: ESC, ^X for a control byte, the
 * character itself, or hex for a byte of a UTF-8 sequence. */
static void put_byte(unsigned char b)
{
    if (b == 0x1B) printf(" ESC");
    else if (b == 0x7F) printf(" ^?");
    else if (b < 0x20) printf(" ^%c", b + 0x40);
    else if (b < 0x7F) printf(" %c", b);
    else printf(" %02x", b);
}

static bool show(const tam_key_event_t *ev, const char *note)
{
    char name[64];
    if (ev->type == TAM_KEY_PASTE || ev->type == TAM_KEY_MOUSE)
        snprintf(name, sizeof name, "(paste or mouse)");
    else
        tam_key_name_format(ev, name, sizeof name);
    printf("      -> %-20s%s\r\n", name, note);
    return ev->type == TAM_KEY_CHAR && ev->codepoint == 'q' && ev->mods == TAM_MOD_CTRL;
}

int main(void)
{
    tam_tty_t tty;
    if (!isatty(0) || !isatty(1) || tam_tty_open(&tty, 0, 1) != 0) {
        fprintf(stderr, "keys: run me in a terminal\n");
        return 1;
    }
    if (tam_tty_install_restore(&tty) != 0 || tam_tty_raw(&tty, true) != 0) {
        perror("keys");
        return 1;
    }
    printf("libtam %s key decoder. Press keys; Ctrl+Q quits.\r\n\r\n", tam_version());

    tam_key_parser_t kp;
    tam_key_init(&kp);
    bool quit = false;
    while (!quit) {
        unsigned char raw[64];
        /* Wait 50 ms after a byte that may start a longer sequence, as the
         * Tamlinux programs do, then let tam_key_timeout release it. */
        int n = tam_tty_read(&tty, raw, sizeof raw, tam_key_pending(&kp) > 0 ? 50 : -1);
        if (n < 0) break;
        tam_key_event_t ev;
        if (n == 0) {
            while (!quit && tam_key_timeout(&kp, &ev) == 1)
                quit = show(&ev, "  (released: nothing followed for 50 ms)");
            continue;
        }
        printf("  bytes:");
        for (int i = 0; i < n; i++) put_byte(raw[i]);
        printf("\r\n");
        size_t fed = 0;
        while (!quit && fed < (size_t)n) {
            int took = tam_key_feed(&kp, raw + fed, (size_t)n - fed);
            if (took < 0) break;
            fed += (size_t)took;
            while (!quit && tam_key_next(&kp, &ev) == 1) quit = show(&ev, "");
        }
        fflush(stdout);
    }
    tam_tty_close(&tty);
    printf("\n");
    return 0;
}
