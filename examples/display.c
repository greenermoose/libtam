/* libtam display example: connector-name formatting and a console fb mapping
 * attempt under roots that do not exist.  It performs no ioctl on a real card
 * and no capture, blank, wake or restore call.
 * Build: cc -std=c17 -D_GNU_SOURCE -D_FILE_OFFSET_BITS=64 \
 *            $(pkg-config --cflags --libs libtam-display) -o display display.c
 */
#include <stdio.h>

#include <tam_display.h>

static const char *result_name(enum tam_display_result rc)
{
    switch (rc) {
    case TAM_DISPLAY_OK: return "OK";
    case TAM_DISPLAY_INVALID: return "INVALID";
    case TAM_DISPLAY_IO: return "IO";
    case TAM_DISPLAY_LIMIT: return "LIMIT";
    case TAM_DISPLAY_STALE: return "STALE";
    case TAM_DISPLAY_UNSUPPORTED: return "UNSUPPORTED";
    case TAM_DISPLAY_NOT_FOUND: return "NOT_FOUND";
    case TAM_DISPLAY_AMBIGUOUS: return "AMBIGUOUS";
    case TAM_DISPLAY_PERMISSION: return "PERMISSION";
    case TAM_DISPLAY_INACTIVE: return "INACTIVE";
    case TAM_DISPLAY_BUSY: return "BUSY";
    case TAM_DISPLAY_RESTORE_FAILED: return "RESTORE_FAILED";
    default: return "UNKNOWN";
    }
}

int main(void)
{
    char name[64];
    struct tam_console_fb fb;
    struct tam_display_error error;
    enum tam_display_result rc;

    /* DRM connector type numbers: 11 is HDMI-A, 12 is DisplayPort. */
    tam_display_connector_name(11, 1, name, sizeof(name));
    printf("connector 11/1: %s\n", name);
    tam_display_connector_name(12, 2, name, sizeof(name));
    printf("connector 12/2: %s\n", name);

    rc = tam_display_map_console_fb_root(1,
        "/nonexistent/libtam-demo/sys", "/nonexistent/libtam-demo/dev",
        &fb, &error);
    printf("map_console_fb_root: %s (%d)\n", result_name(rc), (int)rc);
    printf("detail: %s\n", error.message);
    puts("No card ioctl, capture, blank, wake or restore was performed.");
    return 0;
}
