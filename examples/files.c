/* Read-only tour of the file, path, record, hash and I/O primitives.
 *
 * Build from the libtam source tree:
 *   cc -std=c17 -D_GNU_SOURCE -D_FILE_OFFSET_BITS=64 -Iinclude \
 *      examples/files.c build/libtam.a -o /tmp/libtam-files-demo
 *
 * Nothing is written: the hostname and a /proc attribute are read, and
 * stdout receives only the short demonstration messages. Every returned
 * allocation is freed before main returns.
 */
#include <tam.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int show(void *user, const char *section,
                const char *name, const char *value)
{
    (void)user;
    printf("ini: [%s] %s=%s\n", section, name, value);
    return 0;
}

static int show_rec(void *user, size_t line, int format,
                    char **fields, size_t nfields)
{
    (void)user;
    printf("rec: line %zu format %d fields %zu: %s\n",
           line, format, nfields, fields[0]);
    return 0;
}

static int show_dir(const char *dir, void *user)
{
    (void)user;
    printf("xdg search: %s\n", dir);
    return 0;
}

int main(void)
{
    char *buf = NULL;
    char *joined = NULL;
    char *under = NULL;
    char *xdg_base = NULL;
    char *xdg_path = NULL;
    tam_str_t recs = NULL;
    size_t len = 0;
    int rc;

    tam_log_set_level(TAM_LOG_INFO);

    /* tam_fs: read a small regular file; fall back to /proc if needed. */
    buf = tam_fs_read("/etc/hostname", 4096, &len);
    if (!buf)
        buf = tam_fs_read("/proc/sys/kernel/hostname", 4096, &len);
    if (buf) {
        printf("hostname (%zu bytes): %s", len, buf);
        tam_log_info("hostname: %s", buf);

        /* tam_sha256: hash the bytes just read. */
        uint8_t digest[TAM_SHA256_LEN];
        char hex[TAM_SHA256_HEX_LEN + 1];
        tam_sha256_t ctx;
        tam_sha256_init(&ctx);
        tam_sha256_update(&ctx, buf, len);
        tam_sha256_final(&ctx, digest);
        tam_sha256_hex(digest, hex);
        printf("sha256: %s\n", hex);
    } else {
        puts("hostname unavailable; skipping read and hash");
    }
    printf("/etc/passwd exists: %s\n",
           tam_fs_file_exists("/etc/passwd") ? "yes" : "no");

    /* tam_path: only lexical joins here; nothing is created. */
    joined = tam_path_join("/etc", "hostname");
    under = tam_path_join_under("/etc", "hostname");
    if (joined)
        printf("joined: %s\n", joined);
    if (under)
        printf("safe relative: %s\n", under);
    if (tam_path_join_under("/etc", "../shadow") == NULL)
        puts("path escape refused, as expected");
    printf("safe rel: 'a/b'=%d '../a'=%d\n",
           tam_path_is_safe_rel("a/b"), tam_path_is_safe_rel("../a"));

    xdg_base = tam_xdg_base(TAM_XDG_CONFIG);
    printf("xdg config base: %s\n", xdg_base ? xdg_base : "(none)");
    xdg_path = tam_xdg_path(TAM_XDG_CACHE, "libtam-demo", "state", false);
    printf("xdg cache path: %s\n", xdg_path ? xdg_path : "(none)");
    rc = tam_xdg_search(TAM_XDG_CONFIG, show_dir, NULL);
    printf("xdg search result: %d\n", rc);
    /* tam_runtime_dir is deliberately not called: it creates a directory. */

    /* tam_ini: parse a literal string, no file needed. */
    rc = tam_ini_parse_string("[demo]\nname = value\n", show, NULL);
    printf("ini result: %d\n", rc);

    /* tam_rec: parse a record and append one to a dynamic string. */
    const char *rec_text = "format 1\nname demo one\n";
    tam_rec_error_t err = {0};
    rc = tam_rec_parse(rec_text, strlen(rec_text), 4, 1, show_rec, NULL, &err);
    printf("rec result: %d\n", rc);
    if (rc < 0)
        printf("rec error line %zu: %s\n", err.line, err.reason);
    recs = tam_str_new(NULL);
    if (recs) {
        const char *fields[] = { "name", "demo", "one" };
        tam_str_t next = tam_rec_cat(recs, fields, 3);
        if (next) {
            recs = next;
            printf("record written:\n%s", recs);
        } else {
            puts("record append refused");
        }
    }

    /* tam_io: read a /proc attribute and write a line to stdout. */
    char line[256];
    if (tam_read_line("/proc/sys/kernel/ostype", line, sizeof line) == 0)
        printf("ostype: %s\n", line);
    else
        puts("ostype unavailable");
    const char msg[] = "io demo\n";
    if (tam_write_all(STDOUT_FILENO, msg, sizeof msg - 1) != 0)
        puts("stdout write failed");

    tam_str_free(recs);
    free(xdg_path);
    free(xdg_base);
    free(under);
    free(joined);
    free(buf);
    return 0;
}
