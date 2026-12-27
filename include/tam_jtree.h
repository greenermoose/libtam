#ifndef TAM_JTREE_H
#define TAM_JTREE_H

/* JSON documents as a tree that can be read, changed and written (tam_jtree).
 * Part of libtam.a; included by tam.h. tam_json reads without a tree.
 *
 * Every node counts its references. A NULL node reads as JSON null, so a
 * chain of lookups needs one check at its end. Reading a node as another type
 * gives zero, false or NULL. Parsing takes at most 16 MiB and 64 levels. */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/stat.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct tam_jtree tam_jtree;
enum tam_jtree_kind {
    TAM_JTREE_NULL, TAM_JTREE_BOOL, TAM_JTREE_DOUBLE, TAM_JTREE_INT,
    TAM_JTREE_OBJECT, TAM_JTREE_ARRAY, TAM_JTREE_STRING,
};

tam_jtree *tam_jtree_parse(const char *text);
tam_jtree *tam_jtree_parse_n(const char *text, size_t size, size_t max_depth);
tam_jtree *tam_jtree_from_file(const char *path);
/* NULL unless the text is one document of the expected type without NUL
 * bytes; TAM_JTREE_NULL allows any type. */
tam_jtree *tam_jtree_parse_strict(const char *text, size_t size,
    enum tam_jtree_kind expected);
/* The same from a regular file of at most limit bytes. With a stamp, also
 * NULL when the file is still the one stamp describes; stamp is updated when
 * a new document was read. */
tam_jtree *tam_jtree_read_file(const char *path, size_t limit,
    enum tam_jtree_kind expected, struct stat *stamp);
tam_jtree *tam_jtree_new_null(void);
tam_jtree *tam_jtree_new_boolean(bool value);
tam_jtree *tam_jtree_new_double(double value);
tam_jtree *tam_jtree_new_int(int value);
tam_jtree *tam_jtree_new_int64(int64_t value);
tam_jtree *tam_jtree_new_object(void);
tam_jtree *tam_jtree_new_array(void);
tam_jtree *tam_jtree_new_string(const char *value);

tam_jtree *tam_jtree_get(tam_jtree *node);
void tam_jtree_put(tam_jtree *node);
bool tam_jtree_is_type(const tam_jtree *node, enum tam_jtree_kind kind);
const char *tam_jtree_get_string(const tam_jtree *node);
size_t tam_jtree_get_string_len(const tam_jtree *node);
int tam_jtree_get_int(const tam_jtree *node);
int64_t tam_jtree_get_int64(const tam_jtree *node);
double tam_jtree_get_double(const tam_jtree *node);
bool tam_jtree_get_boolean(const tam_jtree *node);

size_t tam_jtree_object_length(const tam_jtree *node);
bool tam_jtree_object_get_ex(const tam_jtree *node, const char *key, tam_jtree **value);
tam_jtree *tam_jtree_object_get(const tam_jtree *node, const char *key);
/* Successful insertion takes ownership of the supplied reference. */
int tam_jtree_object_add(tam_jtree *node, const char *key, tam_jtree *value);
void tam_jtree_object_del(tam_jtree *node, const char *key);
bool tam_jtree_member_at(const tam_jtree *node, size_t index, const char **key, tam_jtree **value);

#define tam_jtree_object_foreach(node, key, value) \
    for (const char *key = NULL; !key; key = "") \
        for (tam_jtree *value = NULL; !key; key = "") \
            for (size_t tam_jtree_index = 0; \
                 tam_jtree_member_at(node, tam_jtree_index, &key, &value); ++tam_jtree_index)

/* A member's text, or fallback for another type or text with a NUL. */
const char *tam_jtree_str(const tam_jtree *node, const char *key, const char *fallback);
/* A member's number, or fallback for another type or an infinite number. */
double tam_jtree_num(const tam_jtree *node, const char *key, double fallback);

size_t tam_jtree_array_length(const tam_jtree *node);
tam_jtree *tam_jtree_array_get_idx(const tam_jtree *node, size_t index);
int tam_jtree_array_add(tam_jtree *node, tam_jtree *value);
int tam_jtree_array_put_idx(tam_jtree *node, size_t index, tam_jtree *value);
int tam_jtree_array_del_idx(tam_jtree *node, size_t index, size_t count);

bool tam_jtree_equal(const tam_jtree *left, const tam_jtree *right);
tam_jtree *tam_jtree_clone(const tam_jtree *node);
/* Borrowed until the next serialization of this node or its release. */
enum tam_jtree_style { TAM_JTREE_COMPACT, TAM_JTREE_PRETTY, TAM_JTREE_PRETTY_SPACED };
const char *tam_jtree_format(tam_jtree *node, enum tam_jtree_style style);

#ifdef __cplusplus
}
#endif

#endif /* TAM_JTREE_H */
