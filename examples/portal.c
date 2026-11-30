/* libtam portal example: convert file:// URIs without opening a dialog.
 * The chooser runs only with TAM_PORTAL_DEMO_CHOOSER=1; there is no prompt by
 * default.  Build: cc -std=c17 -D_GNU_SOURCE -D_FILE_OFFSET_BITS=64 \
 *                      $(pkg-config --cflags --libs libtam-portal) -o portal portal.c
 */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <tam_portal.h>

static void show_uri(const char *uri)
{
    char *path;

    errno = 0;
    path = tam_portal_uri_to_path(uri);
    if (!path) {
        printf("%-38s -> NULL (errno %d: %s)\n", uri, errno, strerror(errno));
        return;
    }
    printf("%-38s -> %s\n", uri, path);
    free(path);
}

int main(void)
{
    const char *demo;

    puts("file:// URI conversion:");
    show_uri("file:///home/fred/notes.txt");
    show_uri("file:///tmp/a%20b.txt");
    show_uri("file://localhost/etc/hosts");
    show_uri("/plain/path");
    show_uri("file://otherhost/notes.txt"); /* rejected with EINVAL */

    demo = getenv("TAM_PORTAL_DEMO_CHOOSER");
    if (demo && strcmp(demo, "1") == 0) {
        tam_portal_file_options_t options = {
            .title = "libtam portal example",
            .multiple = false,
            .directory = false,
            .extensions = NULL,
            .timeout_ms = 0
        };
        tam_portal_file_result_t result = tam_portal_file_choose(&options);
        size_t i;

        printf("chooser status: %d\n", result.status);
        for (i = 0; i < result.count && result.paths && result.paths[i]; ++i)
            printf("  %s\n", result.paths[i]);
        if (result.error_message)
            printf("  error: %s\n", result.error_message);
        tam_portal_file_result_free(&result);
    } else {
        puts("Chooser not run (set TAM_PORTAL_DEMO_CHOOSER=1 to enable).");
    }
    return 0;
}
