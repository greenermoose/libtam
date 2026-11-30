#include "tam.h"
#include <stdio.h>
#include <stdlib.h>
#include <errno.h>
#include <string.h>

/* The ASCII spaces, whatever the locale says. */
static bool is_space(unsigned char c) {
    return c == ' ' || (c >= '\t' && c <= '\r');
}

static char *rskip(char *s) {
    char *end = s + strlen(s);
    while (end > s && is_space((unsigned char)*(end - 1))) {
        end--;
    }
    *end = '\0';
    return s;
}

static char *lskip(const char *s) {
    while (*s && is_space((unsigned char)*s)) {
        s++;
    }
    return (char *)s;
}

int tam_ini_parse_string(const char *string, tam_ini_handler_t handler, void *user) {
    if (!string || !handler) {
        errno = EINVAL;
        return -1;
    }

    char *copy = strdup(string);
    if (!copy) return -1;

    char section[128] = "";
    bool section_ok = true;
    char *line = copy;
    int line_num = 0;
    int first_error = 0;

    while (*line) {
        line_num++;
        char *next = strchr(line, '\n');
        if (next) {
            *next = '\0';
            next++;
        }

        char *start = lskip(line);
        rskip(start);
        if (*start && *start != ';' && *start != '#') {
            if (*start == '[') {
                char *end = strchr(start + 1, ']');
                size_t len = end ? (size_t)(end - start - 1) : 0;
                if (!end || len >= sizeof(section)) {
                    /* A broken or overlong header: its keys are not
                     * passed on under a wrong section name. */
                    section_ok = false;
                    if (!first_error) first_error = line_num;
                } else {
                    memcpy(section, start + 1, len);
                    section[len] = '\0';
                    section_ok = true;
                }
            } else {
                char *eq = strchr(start, '=');
                if (!eq) {
                    eq = strchr(start, ':');
                }
                if (!eq) {
                    if (!first_error) first_error = line_num;
                } else if (section_ok) {
                    *eq = '\0';
                    char *name = rskip(start);
                    char *value = lskip(eq + 1);
                    if (handler(user, section, name, value) != 0) {
                        free(copy);
                        return line_num;
                    }
                }
            }
        }

        line = next ? next : line + strlen(line);
    }

    free(copy);
    return first_error;
}

int tam_ini_parse_file(const char *filename, tam_ini_handler_t handler, void *user) {
    size_t len = 0;
    char *content = tam_fs_read(filename, 0, &len);
    if (!content) return -1;

    int ret = tam_ini_parse_string(content, handler, user);
    free(content);
    return ret;
}
