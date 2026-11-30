/* pick: open the desktop file chooser through libtam's portal
 * (tam_portal_file_choose) and print exactly what came back.
 *
 *   pick [--multiple] [--dir] [--ext "md txt"] [--timeout SECONDS]
 *        [--title TEXT] */
#include "tam_portal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int usage(void)
{
    fprintf(stderr, "usage: pick [--multiple] [--dir] [--ext \"md txt\"] "
                    "[--timeout SECONDS] [--title TEXT]\n");
    return 2;
}

int main(int argc, char **argv)
{
    tam_portal_file_options_t o = {.title = "libtam playpen: pick something"};
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (strcmp(a, "--multiple") == 0) o.multiple = true;
        else if (strcmp(a, "--dir") == 0) o.directory = true;
        else if (strcmp(a, "--ext") == 0 && i + 1 < argc) o.extensions = argv[++i];
        else if (strcmp(a, "--title") == 0 && i + 1 < argc) o.title = argv[++i];
        else if (strcmp(a, "--timeout") == 0 && i + 1 < argc) o.timeout_ms = atoi(argv[++i]) * 1000;
        else return usage();
    }
    if (o.timeout_ms > 0)
        printf("Waiting up to %d s for the chooser...\n", o.timeout_ms / 1000);
    else
        printf("Waiting for the chooser (10 minutes at most)...\n");
    fflush(stdout);

    tam_portal_file_result_t r = tam_portal_file_choose(&o);
    switch (r.status) {
    case 0:
        printf("status 0, picked %zu path%s:\n", r.count, r.count == 1 ? "" : "s");
        for (size_t i = 0; i < r.count; i++) printf("  [%s]\n", r.paths[i]);
        break;
    case 1:
        printf("status 1, nothing picked\n");
        break;
    default:
        printf("status %d, failed: %s\n", r.status,
               r.error_message ? r.error_message : "(no message)");
        break;
    }
    int status = r.status;
    tam_portal_file_result_free(&r);
    return status;
}
