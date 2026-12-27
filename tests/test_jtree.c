#include "tam_jtree.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

int main(void)
{
    const char document[] = "{\"first\":1,\"nested\":[null,\"a\\u0000b\"],\"first\":2}";
    tam_jtree *root = tam_jtree_parse_n(document, sizeof document - 1, 0);
    assert(root && tam_jtree_object_length(root) == 2);
    assert(tam_jtree_get_int(tam_jtree_object_get(root, "first")) == 2);
    tam_jtree *array = tam_jtree_object_get(root, "nested");
    assert(tam_jtree_array_length(array) == 2);
    assert(tam_jtree_is_type(tam_jtree_array_get_idx(array, 0), TAM_JTREE_NULL));
    tam_jtree *text = tam_jtree_array_get_idx(array, 1);
    assert(tam_jtree_get_string_len(text) == 3);
    assert(!memcmp(tam_jtree_get_string(text), "a\0b", 3));

    tam_jtree *copy = tam_jtree_clone(root);
    assert(copy && tam_jtree_equal(root, copy));
    const char *formatted = tam_jtree_format(copy, TAM_JTREE_COMPACT);
    assert(formatted && !strcmp(formatted, "{\"first\":2,\"nested\":[null,\"a\\u0000b\"]}"));
    assert(tam_jtree_object_add(copy, "last", tam_jtree_new_double(2.0)) == 0);
    tam_jtree_object_del(copy, "first");
    assert(!tam_jtree_object_get(copy, "first"));
    assert(tam_jtree_is_type(tam_jtree_object_get(copy, "last"), TAM_JTREE_DOUBLE));
    assert(tam_jtree_get_double(tam_jtree_object_get(copy, "last")) == 2.0);
    assert(tam_jtree_array_length(tam_jtree_object_get(copy, "nested")) == 2);
    tam_jtree_put(copy);
    tam_jtree_put(root);

    assert(!tam_jtree_parse_n(document, sizeof document - 1, 1));
    assert(!tam_jtree_parse("{} extra"));
    assert(!tam_jtree_parse("{\"key\\u0000suffix\":true}"));
    assert(!tam_jtree_parse("[\"\xff\"]"));
    assert(!tam_jtree_parse("[1,]"));

    tam_jtree *large = tam_jtree_parse("1e999");
    assert(large && isinf(tam_jtree_get_double(large)));
    assert(!strcmp(tam_jtree_format(large, TAM_JTREE_COMPACT), "1e999"));
    tam_jtree_put(large);

    /* Members that have the wrong type give the fallback. */
    tam_jtree *mixed = tam_jtree_parse("{\"s\":\"x\",\"z\":\"a\\u0000b\",\"n\":3,\"big\":1e999}");
    assert(!strcmp(tam_jtree_str(mixed, "s", "no"), "x"));
    assert(!strcmp(tam_jtree_str(mixed, "z", "no"), "no"));
    assert(!strcmp(tam_jtree_str(mixed, "n", "no"), "no"));
    assert(!strcmp(tam_jtree_str(NULL, "s", "no"), "no"));
    assert(tam_jtree_num(mixed, "n", -1) == 3 && tam_jtree_num(mixed, "s", -1) == -1);
    assert(tam_jtree_num(mixed, "big", -1) == -1 && tam_jtree_num(NULL, "n", 5) == 5);
    tam_jtree_put(mixed);

    assert(!tam_jtree_parse_strict("[]", 2, TAM_JTREE_OBJECT));
    assert(!tam_jtree_parse_strict("[]\0", 3, TAM_JTREE_NULL));

    /* A stamp skips a file that has not changed. */
    char path[] = "/tmp/test-jtree-XXXXXX";
    int fd = mkstemp(path);
    assert(fd >= 0 && write(fd, "{\"a\":1}", 7) == 7);
    struct stat stamp = {0};
    tam_jtree *read = tam_jtree_read_file(path, 64, TAM_JTREE_OBJECT, &stamp);
    assert(read && tam_jtree_num(read, "a", 0) == 1);
    tam_jtree_put(read);
    assert(!tam_jtree_read_file(path, 64, TAM_JTREE_OBJECT, &stamp));
    assert(write(fd, " ", 1) == 1);
    read = tam_jtree_read_file(path, 64, TAM_JTREE_OBJECT, &stamp);
    assert(read);
    tam_jtree_put(read);
    assert(!tam_jtree_read_file(path, 4, TAM_JTREE_OBJECT, NULL));
    assert(!tam_jtree_read_file("/dev/null", 64, TAM_JTREE_NULL, NULL));
    close(fd);
    unlink(path);
    puts("test_jtree: ok");
    return 0;
}
