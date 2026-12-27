#include "tam_jtree.h"
#include "tam.h"
#include "tam_parse.h"

#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <limits.h>
#include <locale.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

enum { FILE_LIMIT = 16 * 1024 * 1024, TREE_DEPTH = 64 };

struct member {
    char *key;
    tam_jtree *value;
};

struct tam_jtree {
    enum tam_jtree_kind kind;
    size_t references;
    tam_vec_t children;
    tam_map_t *keys;
    char *text;
    size_t length;
    double real;
    int64_t integer;
    tam_str_t formatted;
};

static tam_jtree *create(enum tam_jtree_kind kind)
{
    tam_jtree *node = calloc(1, sizeof *node);
    if (node) {
        node->kind = kind;
        node->references = 1;
        if (kind == TAM_JTREE_OBJECT) {
            node->keys = tam_map_new(0);
            if (!node->keys) {
                free(node);
                return NULL;
            }
        }
        if (kind == TAM_JTREE_OBJECT || kind == TAM_JTREE_ARRAY)
            tam_vec_init(&node->children, sizeof(struct member));
    }
    return node;
}

tam_jtree *tam_jtree_get(tam_jtree *node)
{
    if (node)
        ++node->references;
    return node;
}

void tam_jtree_put(tam_jtree *node)
{
    if (!node || --node->references)
        return;
    for (size_t i = 0; i < node->children.len; ++i) {
        struct member *child = tam_vec_at(&node->children, i);
        free(child->key);
        tam_jtree_put(child->value);
    }
    tam_vec_free(&node->children);
    tam_map_free(node->keys);
    free(node->text);
    tam_str_free(node->formatted);
    free(node);
}

bool tam_jtree_is_type(const tam_jtree *node, enum tam_jtree_kind kind)
{
    return (node ? node->kind : TAM_JTREE_NULL) == kind;
}

tam_jtree *tam_jtree_new_null(void) { return create(TAM_JTREE_NULL); }
tam_jtree *tam_jtree_new_object(void) { return create(TAM_JTREE_OBJECT); }
tam_jtree *tam_jtree_new_array(void) { return create(TAM_JTREE_ARRAY); }

tam_jtree *tam_jtree_new_int64(int64_t value)
{
    tam_jtree *node = create(TAM_JTREE_INT);
    if (node)
        node->integer = value;
    return node;
}

tam_jtree *tam_jtree_new_int(int value) { return tam_jtree_new_int64(value); }

tam_jtree *tam_jtree_new_boolean(bool value)
{
    tam_jtree *node = create(TAM_JTREE_BOOL);
    if (node)
        node->integer = value;
    return node;
}

tam_jtree *tam_jtree_new_double(double value)
{
    tam_jtree *node = create(TAM_JTREE_DOUBLE);
    if (node)
        node->real = value;
    return node;
}

static tam_jtree *take_text(enum tam_jtree_kind kind, char *text, size_t length)
{
    tam_jtree *node = text ? create(kind) : NULL;
    if (node) {
        node->text = text;
        node->length = length;
    } else {
        free(text);
    }
    return node;
}

tam_jtree *tam_jtree_new_string(const char *value)
{
    return value ? take_text(TAM_JTREE_STRING, strdup(value), strlen(value)) : NULL;
}

const char *tam_jtree_get_string(const tam_jtree *node)
{
    return node && node->kind == TAM_JTREE_STRING ? node->text : NULL;
}

size_t tam_jtree_get_string_len(const tam_jtree *node)
{
    return tam_jtree_get_string(node) ? node->length : 0;
}

double tam_jtree_get_double(const tam_jtree *node)
{
    if (tam_jtree_is_type(node, TAM_JTREE_DOUBLE))
        return node->real;
    if (tam_jtree_is_type(node, TAM_JTREE_STRING)) {
        double value;
        tam_sv_t text = {node->text, node->length};
        return tam_parse_sv_f64(text, 0, &value) == 0 ? value : 0;
    }
    return node ? (double)node->integer : 0;
}

int64_t tam_jtree_get_int64(const tam_jtree *node)
{
    if (tam_jtree_is_type(node, TAM_JTREE_DOUBLE)) {
        if (isnan(node->real))
            return 0;
        if (node->real >= (double)INT64_MAX)
            return INT64_MAX;
        if (node->real <= (double)INT64_MIN)
            return INT64_MIN;
        return (int64_t)node->real;
    }
    if (tam_jtree_is_type(node, TAM_JTREE_STRING)) {
        int64_t value;
        tam_sv_t text = {node->text, node->length};
        return tam_parse_sv_i64(text, 10, 0, &value) == 0 ? value : 0;
    }
    return node ? node->integer : 0;
}

int tam_jtree_get_int(const tam_jtree *node)
{
    int64_t value = tam_jtree_get_int64(node);
    return value > INT_MAX ? INT_MAX : value < INT_MIN ? INT_MIN : (int)value;
}

bool tam_jtree_get_boolean(const tam_jtree *node)
{
    if (tam_jtree_is_type(node, TAM_JTREE_STRING))
        return node->length != 0;
    return tam_jtree_get_double(node) != 0;
}

size_t tam_jtree_object_length(const tam_jtree *node)
{
    return tam_jtree_is_type(node, TAM_JTREE_OBJECT) ? node->children.len : 0;
}

bool tam_jtree_member_at(const tam_jtree *node, size_t index, const char **key, tam_jtree **value)
{
    if (index >= tam_jtree_object_length(node))
        return false;
    struct member *child = tam_vec_at(&node->children, index);
    *key = child->key;
    *value = child->value;
    return true;
}

static size_t key_index(const tam_jtree *node, const char *key)
{
    void *index;
    return node && tam_map_get_cstr(node->keys, key, &index) ?
        (size_t)(uintptr_t)index - 1 : tam_jtree_object_length(node);
}

bool tam_jtree_object_get_ex(const tam_jtree *node, const char *key, tam_jtree **value)
{
    size_t index = key_index(node, key);
    const char *found;
    if (tam_jtree_member_at(node, index, &found, value))
        return true;
    *value = NULL;
    return false;
}

tam_jtree *tam_jtree_object_get(const tam_jtree *node, const char *key)
{
    tam_jtree *value;
    tam_jtree_object_get_ex(node, key, &value);
    return value;
}

static void replace(struct member *child, tam_jtree *value)
{
    tam_jtree_put(child->value);
    child->value = value;
}

int tam_jtree_object_add(tam_jtree *node, const char *key, tam_jtree *value)
{
    if (!tam_jtree_is_type(node, TAM_JTREE_OBJECT) || !key || node == value)
        return -1;
    size_t index = key_index(node, key);
    struct member *existing = tam_vec_at(&node->children, index);
    if (existing) {
        replace(existing, value);
        return 0;
    }
    struct member child = {strdup(key), value};
    if (child.key && tam_vec_push(&node->children, &child) == 0) {
        if (tam_map_put_cstr(node->keys, key, (void *)(uintptr_t)(index + 1), NULL) >= 0)
            return 0;
        tam_vec_pop(&node->children, NULL);
    }
    free(child.key);
    return -1;
}

void tam_jtree_object_del(tam_jtree *node, const char *key)
{
    if (!tam_jtree_is_type(node, TAM_JTREE_OBJECT))
        return;
    size_t index = key_index(node, key);
    struct member child;
    if (tam_vec_remove(&node->children, index, &child) != 0)
        return;
    tam_map_del_cstr(node->keys, key, NULL);
    free(child.key);
    tam_jtree_put(child.value);
    for (size_t i = index; i < node->children.len; ++i) {
        struct member *shifted = tam_vec_at(&node->children, i);
        tam_map_put_cstr(node->keys, shifted->key, (void *)(uintptr_t)(i + 1), NULL);
    }
}

size_t tam_jtree_array_length(const tam_jtree *node)
{
    return tam_jtree_is_type(node, TAM_JTREE_ARRAY) ? node->children.len : 0;
}

tam_jtree *tam_jtree_array_get_idx(const tam_jtree *node, size_t index)
{
    if (index >= tam_jtree_array_length(node))
        return NULL;
    struct member *child = tam_vec_at(&node->children, index);
    return child->value;
}

int tam_jtree_array_add(tam_jtree *node, tam_jtree *value)
{
    if (!tam_jtree_is_type(node, TAM_JTREE_ARRAY) || node == value)
        return -1;
    struct member child = {NULL, value};
    return tam_vec_push(&node->children, &child);
}

int tam_jtree_array_put_idx(tam_jtree *node, size_t index, tam_jtree *value)
{
    if (node == value || index >= tam_jtree_array_length(node))
        return -1;
    replace(tam_vec_at(&node->children, index), value);
    return 0;
}

int tam_jtree_array_del_idx(tam_jtree *node, size_t index, size_t count)
{
    size_t length = tam_jtree_array_length(node);
    if (index > length || count > length - index)
        return -1;
    for (size_t i = 0; i < count; ++i) {
        struct member child;
        tam_vec_remove(&node->children, index, &child);
        tam_jtree_put(child.value);
    }
    return 0;
}

static tam_jtree *read_value(tam_json_t *reader, tam_json_type_t event);

static tam_jtree *read_children(tam_json_t *reader, bool object)
{
    tam_jtree *node = object ? tam_jtree_new_object() : tam_jtree_new_array();
    if (!node)
        return NULL;
    tam_json_type_t end = object ? TAM_JSON_OBJECT_END : TAM_JSON_ARRAY_END;
    tam_json_type_t event;
    while ((event = tam_json_next(reader)) != end) {
        char *key = NULL;
        if (object) {
            size_t length;
            if (event != TAM_JSON_KEY)
                break;
            key = tam_json_string_dup(reader, &length);
            if (!key || memchr(key, 0, length)) {
                free(key);
                break;
            }
            event = tam_json_next(reader);
        }
        tam_jtree *value = read_value(reader, event);
        int status = !value ? -1 : object ? tam_jtree_object_add(node, key, value) :
            tam_jtree_array_add(node, value);
        free(key);
        if (status != 0) {
            tam_jtree_put(value);
            break;
        }
    }
    if (event == end)
        return node;
    tam_jtree_put(node);
    return NULL;
}

static tam_jtree *read_value(tam_json_t *reader, tam_json_type_t event)
{
    switch (event) {
    case TAM_JSON_OBJECT_START: return read_children(reader, true);
    case TAM_JSON_ARRAY_START: return read_children(reader, false);
    case TAM_JSON_NULL: return tam_jtree_new_null();
    case TAM_JSON_TRUE: return tam_jtree_new_boolean(true);
    case TAM_JSON_FALSE: return tam_jtree_new_boolean(false);
    case TAM_JSON_STRING: {
        size_t length = 0;
        char *text = tam_json_string_dup(reader, &length);
        return take_text(TAM_JTREE_STRING, text, length);
    }
    case TAM_JSON_NUMBER: {
        tam_sv_t number = tam_json_raw(reader);
        bool fraction = memchr(number.ptr, '.', number.len) ||
            memchr(number.ptr, 'e', number.len) || memchr(number.ptr, 'E', number.len);
        tam_jtree *node = take_text(fraction ? TAM_JTREE_DOUBLE : TAM_JTREE_INT,
            strndup(number.ptr, number.len), number.len);
        if (node && fraction && tam_json_f64(reader, &node->real) != 0) {
            locale_t locale = newlocale(LC_NUMERIC_MASK, "C", (locale_t)0);
            if (!locale) {
                tam_jtree_put(node);
                return NULL;
            }
            node->real = strtod_l(node->text, NULL, locale);
            freelocale(locale);
        }
        if (node && !fraction && tam_json_i64(reader, &node->integer) != 0)
            node->integer = number.ptr[0] == '-' ? INT64_MIN : INT64_MAX;
        return node;
    }
    default: return NULL;
    }
}

tam_jtree *tam_jtree_parse_n(const char *text, size_t size, size_t max_depth)
{
    tam_json_t reader;
    tam_json_opts_t options = {.max_depth = max_depth && max_depth < TREE_DEPTH ? max_depth : TREE_DEPTH};
    if (!text || size > FILE_LIMIT || tam_json_init(&reader, text, size, &options) != 0)
        return NULL;
    tam_jtree *node = read_value(&reader, tam_json_next(&reader));
    if (node && tam_json_next(&reader) != TAM_JSON_END) {
        tam_jtree_put(node);
        return NULL;
    }
    return node;
}

tam_jtree *tam_jtree_parse(const char *text)
{
    return text ? tam_jtree_parse_n(text, strlen(text), 0) : NULL;
}

tam_jtree *tam_jtree_from_file(const char *path)
{
    size_t size;
    char *text = tam_fs_read(path, FILE_LIMIT, &size);
    if (!text)
        return NULL;
    tam_jtree *node = tam_jtree_parse_n(text, size, 0);
    free(text);
    return node;
}

tam_jtree *tam_jtree_parse_strict(const char *text, size_t size,
    enum tam_jtree_kind expected)
{
    if (!text || memchr(text, 0, size))
        return NULL;
    tam_jtree *node = tam_jtree_parse_n(text, size, 0);
    if (node && expected != TAM_JTREE_NULL && node->kind != expected) {
        tam_jtree_put(node);
        return NULL;
    }
    return node;
}

tam_jtree *tam_jtree_read_file(const char *path, size_t limit,
    enum tam_jtree_kind expected, struct stat *stamp)
{
    if (!path || !*path || limit > FILE_LIMIT)
        return NULL;
    int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0)
        return NULL;
    struct stat info, after;
    char *text = NULL;
    tam_jtree *node = NULL;
    if (fstat(fd, &info) != 0 || !S_ISREG(info.st_mode) || info.st_size > (off_t)limit ||
        (stamp && tam_fs_unchanged(stamp, &info)) || !(text = malloc(limit + 1)))
        goto out;
    size_t length = 0;
    while (length <= limit) {
        ssize_t n = read(fd, text + length, limit + 1 - length);
        if (n < 0 && errno == EINTR)
            continue;
        if (n < 0)
            goto out;
        if (n == 0)
            break;
        length += (size_t)n;
    }
    /* A file written to while it was read is not one document. */
    if (length > limit || (stamp && (fstat(fd, &after) != 0 ||
        !tam_fs_unchanged(&info, &after))))
        goto out;
    if (stamp)
        *stamp = info;
    node = tam_jtree_parse_strict(text, length, expected);
out:
    free(text);
    close(fd);
    return node;
}

const char *tam_jtree_str(const tam_jtree *node, const char *key, const char *fallback)
{
    const tam_jtree *value = tam_jtree_object_get(node, key);
    const char *text = tam_jtree_get_string(value);
    return text && strlen(text) == value->length ? text : fallback;
}

double tam_jtree_num(const tam_jtree *node, const char *key, double fallback)
{
    const tam_jtree *value = tam_jtree_object_get(node, key);
    if (!tam_jtree_is_type(value, TAM_JTREE_DOUBLE) &&
        !tam_jtree_is_type(value, TAM_JTREE_INT))
        return fallback;
    double number = tam_jtree_get_double(value);
    return isfinite(number) ? number : fallback;
}

tam_jtree *tam_jtree_clone(const tam_jtree *node)
{
    if (!node)
        return tam_jtree_new_null();
    tam_jtree *copy = create(node->kind);
    if (!copy)
        return NULL;
    copy->integer = node->integer;
    copy->real = node->real;
    copy->length = node->length;
    if (node->text && !(copy->text = malloc(node->length + 1))) {
        tam_jtree_put(copy);
        return NULL;
    }
    if (copy->text)
        memcpy(copy->text, node->text, node->length + 1);
    for (size_t i = 0; i < node->children.len; ++i) {
        struct member *child = tam_vec_at(&node->children, i);
        tam_jtree *value = tam_jtree_clone(child->value);
        int status = !value ? -1 : child->key ?
            tam_jtree_object_add(copy, child->key, value) :
            tam_jtree_array_add(copy, value);
        if (status != 0) {
            tam_jtree_put(value);
            tam_jtree_put(copy);
            return NULL;
        }
    }
    return copy;
}

bool tam_jtree_equal(const tam_jtree *left, const tam_jtree *right)
{
    if (left == right)
        return true;
    if (!left || !right)
        return tam_jtree_is_type(left, TAM_JTREE_NULL) && tam_jtree_is_type(right, TAM_JTREE_NULL);
    if (left->kind != right->kind || left->children.len != right->children.len)
        return false;
    switch (left->kind) {
    case TAM_JTREE_NULL: return true;
    case TAM_JTREE_BOOL:
    case TAM_JTREE_INT: return left->integer == right->integer;
    case TAM_JTREE_DOUBLE: return left->real == right->real;
    case TAM_JTREE_STRING:
        return left->length == right->length && memcmp(left->text, right->text, left->length) == 0;
    case TAM_JTREE_ARRAY:
    case TAM_JTREE_OBJECT:
        break;
    }
    for (size_t i = 0; i < left->children.len; ++i) {
        struct member *child = tam_vec_at(&left->children, i);
        tam_jtree *match;
        if (child->key && !tam_jtree_object_get_ex(right, child->key, &match))
            return false;
        if (!child->key)
            match = tam_jtree_array_get_idx(right, i);
        if (!tam_jtree_equal(child->value, match))
            return false;
    }
    return true;
}

static bool append(tam_str_t *out, const char *text)
{
    tam_str_t next = tam_str_cat(*out, text);
    if (!next)
        return false;
    *out = next;
    return true;
}

static bool append_json_string(tam_str_t *out, const char *text, size_t size)
{
    if (!append(out, "\""))
        return false;
    size_t offset = 0;
    while (offset < size) {
        tam_str_t next = tam_str_cat_json(*out, text + offset);
        if (!next)
            return false;
        *out = next;
        offset += strlen(text + offset);
        if (offset < size && !append(out, "\\u0000"))
            return false;
        ++offset;
    }
    return append(out, "\"");
}

static bool write_json(tam_str_t *out, const tam_jtree *node, enum tam_jtree_style style, unsigned depth)
{
    if (depth > TREE_DEPTH)
        return false;
    if (tam_jtree_is_type(node, TAM_JTREE_NULL))
        return append(out, "null");

    char number[64];
    switch (node->kind) {
    case TAM_JTREE_BOOL: return append(out, node->integer ? "true" : "false");
    case TAM_JTREE_STRING: return append_json_string(out, node->text, node->length);
    case TAM_JTREE_INT:
        if (node->text)
            return append(out, node->text);
        snprintf(number, sizeof number, "%" PRId64, node->integer);
        return append(out, number);
    case TAM_JTREE_DOUBLE:
        if (node->text)
            return append(out, node->text);
        if (!isfinite(node->real))
            return append(out, "null");
        snprintf(number, sizeof number, "%.17g", node->real);
        return append(out, number) &&
            (strpbrk(number, ".eE") || append(out, ".0"));
    default: break;
    }
    bool object = node->kind == TAM_JTREE_OBJECT;
    if (!append(out, object ? "{" : "["))
        return false;
    for (size_t i = 0; i < node->children.len; ++i) {
        struct member *child = tam_vec_at(&node->children, i);
        if (i && !append(out, ","))
            return false;
        if (style != TAM_JTREE_COMPACT) {
            if (!append(out, "\n"))
                return false;
            for (unsigned j = 0; j <= depth; ++j)
                if (!append(out, "  "))
                    return false;
        }
        if (object && (!append_json_string(out, child->key, strlen(child->key)) ||
            !append(out, style == TAM_JTREE_PRETTY_SPACED ? ": " : ":")))
            return false;
        if (!write_json(out, child->value, style, depth + 1))
            return false;
    }
    if (style != TAM_JTREE_COMPACT && node->children.len) {
        if (!append(out, "\n"))
            return false;
        for (unsigned j = 0; j < depth; ++j)
            if (!append(out, "  "))
                return false;
    }
    return append(out, object ? "}" : "]");
}

const char *tam_jtree_format(tam_jtree *node, enum tam_jtree_style style)
{
    if (!node)
        return "null";
    locale_t locale = newlocale(LC_NUMERIC_MASK, "C", (locale_t)0);
    if (!locale)
        return NULL;
    locale_t previous = uselocale(locale);
    tam_str_t next = tam_str_new("");
    bool written = next && write_json(&next, node, style, 0);
    uselocale(previous);
    freelocale(locale);
    if (!written) {
        tam_str_free(next);
        return NULL;
    }
    tam_str_free(node->formatted);
    node->formatted = next;
    return next;
}
