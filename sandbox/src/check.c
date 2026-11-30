/* check: try one libtam function on text you type.
 *
 *   check b64 TEXT      decode base64 (tam_b64_decode)
 *   check num TEXT      parse a number (tam_parse_f64)
 *   check footer TEXT   use TEXT as a pager footer label (tam_pager_format_footer)
 *   check walk          walk a folder while a file in it disappears (tam_fs_walk)
 *
 * In TEXT, \xHH stands for the byte HH and \\ for a backslash, so control
 * bytes can be typed: check footer 'evil\xc2\x9b2Jname'. */
#include "tam.h"
#include "tam_pager.h"
#include "tam_parse.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int hexval(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

/* Turn \xHH and \\ into bytes, in place. Returns the new length. */
static size_t unescape(char *s)
{
    size_t o = 0;
    for (size_t i = 0; s[i]; i++) {
        if (s[i] == '\\' && s[i + 1] == '\\') {
            s[o++] = '\\';
            i++;
        } else if (s[i] == '\\' && s[i + 1] == 'x' && hexval(s[i + 2]) >= 0 &&
                   hexval(s[i + 3]) >= 0) {
            s[o++] = (char)(hexval(s[i + 2]) * 16 + hexval(s[i + 3]));
            i += 3;
        } else {
            s[o++] = s[i];
        }
    }
    s[o] = '\0';
    return o;
}

/* Show bytes so that none of them can act on the terminal. */
static void show_bytes(const char *label, const unsigned char *b, size_t n)
{
    printf("%s", label);
    for (size_t i = 0; i < n; i++) {
        if (b[i] >= 0x20 && b[i] < 0x7F && b[i] != '\\') putchar(b[i]);
        else printf("\\x%02x", b[i]);
    }
    printf("\n");
}

static int do_b64(char *text)
{
    size_t len = unescape(text), out = 0;
    unsigned char *d = tam_b64_decode(text, len, &out);
    if (!d) {
        printf("refused: %s\n", strerror(errno));
        return 1;
    }
    show_bytes("decoded: ", d, out);
    free(d);
    return 0;
}

static int do_num(char *text)
{
    size_t len = unescape(text);
    double v = 0;
    if (tam_parse_f64(text, len, TAM_PARSE_NONE, &v) != 0) {
        printf("refused: %s\n", errno == ERANGE ? "out of range (ERANGE)"
                                                : errno == EINVAL ? "not a number (EINVAL)"
                                                                  : strerror(errno));
        return 1;
    }
    printf("parsed: %.17g\n", v);
    return 0;
}

static int do_footer(char *text)
{
    size_t len = unescape(text);
    show_bytes("label bytes:  ", (const unsigned char *)text, len);
    tam_pager_footer_t f = {.label = text, .top_line = 1, .bot_line = 24,
                            .total_lines = 85, .total_known = true,
                            .version = tam_version()};
    char buf[1024];
    size_t n = tam_pager_format_footer(buf, sizeof buf, 72, &f);
    show_bytes("footer bytes: ", (const unsigned char *)buf, n);
    printf("footer:       %s\n", buf);
    return 0;
}

static char walk_dir[4096];

static int walk_cb(const tam_walk_entry_t *e, void *user)
{
    (void)user;
    printf("  visited %s\n", e->path);
    if (strcmp(e->path, "a") == 0) {
        char victim[4200];
        snprintf(victim, sizeof victim, "%s/b", walk_dir);
        if (unlink(victim) == 0) printf("  (deleted b behind the walk's back)\n");
    }
    return TAM_WALK_CONTINUE;
}

static int do_walk(void)
{
    const char *tmp = getenv("TMPDIR");
    snprintf(walk_dir, sizeof walk_dir, "%s/libtam-sandbox-walk-XXXXXX",
             tmp && tmp[0] == '/' ? tmp : "/tmp");
    if (!mkdtemp(walk_dir)) {
        perror("check walk");
        return 1;
    }
    static const char *const names[] = {"a", "b", "c"};
    for (size_t i = 0; i < 3; i++) {
        char p[4200];
        snprintf(p, sizeof p, "%s/%s", walk_dir, names[i]);
        int fd = open(p, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
        if (fd >= 0) close(fd);
    }
    printf("walking a folder holding a, b and c:\n");
    int r = tam_fs_walk(walk_dir, 0, walk_cb, NULL);
    if (r == 0) printf("walk finished (0)\n");
    else printf("walk stopped: %d (%s)\n", r, strerror(errno));
    char *slash = strrchr(walk_dir, '/');
    *slash = '\0';
    int parent = open(walk_dir[0] ? walk_dir : "/", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (parent >= 0) {
        (void)tam_fs_remove_tree(parent, slash + 1);
        close(parent);
    }
    return r == 0 ? 0 : 1;
}

int main(int argc, char **argv)
{
    if (argc == 3 && strcmp(argv[1], "b64") == 0) return do_b64(argv[2]);
    if (argc == 3 && strcmp(argv[1], "num") == 0) return do_num(argv[2]);
    if (argc == 3 && strcmp(argv[1], "footer") == 0) return do_footer(argv[2]);
    if (argc == 2 && strcmp(argv[1], "walk") == 0) return do_walk();
    fprintf(stderr, "usage: check b64 TEXT | check num TEXT | check footer TEXT | check walk\n");
    return 2;
}
