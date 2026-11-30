#ifndef TAM_PORTAL_H
#define TAM_PORTAL_H

/* Desktop portals (libtam-portal). A separate library from libtam because it
 * needs D-Bus: link it with `pkg-config --libs libtam-portal`. */

#include <tam.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    const char *title;         /* Dialog title (defaults to "Select file" if NULL) */
    bool multiple;             /* Allow selecting multiple files */
    bool directory;            /* Directory chooser mode */
    const char *extensions;    /* Space-separated file extensions, e.g. "png jpg" */
    int timeout_ms;            /* Timeout in ms; <= 0 for default 600,000 ms (10 min) */
} tam_portal_file_options_t;

typedef struct {
    char **paths;              /* Null-terminated array of file paths */
    size_t count;              /* Number of paths in array */
    int status;                /* 0 = success, 1 = nothing picked / cancelled, 2 = failed */
    char *error_message;       /* Error message if status == 2, else NULL */
} tam_portal_file_result_t;

/* Show the desktop file chooser (org.freedesktop.portal.FileChooser) and
 * wait for the pick. It opens its own private session-bus connection, so a
 * program's own libdbus connection and the messages queued on it are left
 * alone, and it accepts the answer only from the portal that took the
 * request. Status 0 always carries `count` local paths, none NULL; a portal
 * answer with a URI that is not a local file:// URI is status 2. On
 * timeout the dialog is closed (Request.Close) and the status is 2. Free
 * the result with tam_portal_file_result_free. */
tam_portal_file_result_t tam_portal_file_choose(const tam_portal_file_options_t *options);
void tam_portal_file_result_free(tam_portal_file_result_t *res);
/* Turn a file:// URI (empty host or localhost) or a plain path into a
 * percent-decoded path the caller frees. NULL with errno EINVAL for another
 * host or an encoded NUL byte. */
char *tam_portal_uri_to_path(const char *uri);

#ifdef __cplusplus
}
#endif

#endif /* TAM_PORTAL_H */
