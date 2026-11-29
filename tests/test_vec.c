#include "tam_vec.h"

#include <assert.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef struct {
    int64_t a;
    double  b;
    char    tag[12];
} item_t;

static void test_null_and_invalid(void) {
    tam_vec_init(NULL, sizeof(int));
    tam_vec_free(NULL);
    tam_vec_clear(NULL);

    errno = 0;
    assert(tam_vec_reserve(NULL, 4) == -1 && errno == EINVAL);
    errno = 0;
    assert(tam_vec_shrink(NULL) == -1 && errno == EINVAL);
    errno = 0;
    assert(tam_vec_resize(NULL, 4) == -1 && errno == EINVAL);
    errno = 0;
    assert(tam_vec_push(NULL, &(int){1}) == -1 && errno == EINVAL);
    errno = 0;
    assert(tam_vec_push_uninit(NULL) == NULL && errno == EINVAL);
    errno = 0;
    assert(tam_vec_extend(NULL, &(int){1}, 1) == -1 && errno == EINVAL);
    errno = 0;
    assert(tam_vec_insert(NULL, 0, &(int){1}) == -1 && errno == EINVAL);
    assert(tam_vec_pop(NULL, NULL) == false);
    errno = 0;
    assert(tam_vec_remove(NULL, 0, NULL) == -1 && errno == EINVAL);
    errno = 0;
    assert(tam_vec_swap_remove(NULL, 0, NULL) == -1 && errno == EINVAL);
    errno = 0;
    assert(tam_vec_at(NULL, 0) == NULL && errno == EINVAL);
    errno = 0;
    assert(tam_vec_back(NULL) == NULL && errno == EINVAL);

    /* Zero elem_size is invalid for all mutating/accessing ops. */
    tam_vec_t bad;
    tam_vec_init(&bad, 0);
    errno = 0;
    assert(tam_vec_reserve(&bad, 1) == -1 && errno == EINVAL);
    errno = 0;
    assert(tam_vec_push(&bad, &(int){1}) == -1 && errno == EINVAL);
    errno = 0;
    assert(tam_vec_at(&bad, 0) == NULL && errno == EINVAL);
}

static void test_basic_push_pop_and_macros(void) {
    tam_vec_t v = TAM_VEC_INIT(int);
    assert(v.data == NULL && v.len == 0 && v.cap == 0 && v.elem_size == sizeof(int));

    for (int i = 0; i < 64; i++) {
        assert(TAM_VEC_PUSH(&v, int, i * 10) == 0);
    }
    assert(v.len == 64 && v.cap >= 64);

    /* Mismatched element size rejected by tam_vec_push_sized. */
    errno = 0;
    assert(TAM_VEC_PUSH(&v, double, 3.14) == -1 && errno == EINVAL);
    assert(v.len == 64);

    int *arr = TAM_VEC_DATA(&v, int);
    for (int i = 0; i < 64; i++) {
        assert(arr[i] == i * 10);
        assert(*TAM_VEC_GET(&v, int, (size_t)i) == i * 10);
    }
    assert(*(int *)tam_vec_back(&v) == 630);
    errno = 0;
    assert(tam_vec_at(&v, 64) == NULL && errno == EINVAL);

    /* push_uninit */
    int *slot = tam_vec_push_uninit(&v);
    assert(slot != NULL);
    *slot = 999;
    assert(v.len == 65 && *(int *)tam_vec_back(&v) == 999);

    /* pop */
    int out = 0;
    assert(tam_vec_pop(&v, &out) == true && out == 999);
    assert(tam_vec_pop(&v, NULL) == true);
    assert(v.len == 63);

    /* clear retains capacity */
    size_t cap_before = v.cap;
    tam_vec_clear(&v);
    assert(v.len == 0 && v.cap == cap_before);
    assert(tam_vec_pop(&v, &out) == false);
    errno = 0;
    assert(tam_vec_back(&v) == NULL && errno == EINVAL);

    /* shrink when len == 0 frees buffer */
    assert(tam_vec_shrink(&v) == 0);
    assert(v.data == NULL && v.cap == 0 && v.len == 0);

    /* reuse after free */
    tam_vec_free(&v);
    assert(TAM_VEC_PUSH(&v, int, 42) == 0);
    assert(v.len == 1 && *TAM_VEC_GET(&v, int, 0) == 42);
    tam_vec_free(&v);
}

static void test_insert_remove_swap_extend(void) {
    tam_vec_t v = TAM_VEC_INIT(int);
    int seed[4] = { 10, 20, 30, 40 };
    assert(tam_vec_extend(&v, seed, 4) == 0);
    assert(tam_vec_extend(&v, NULL, 0) == 0);
    errno = 0;
    assert(tam_vec_extend(&v, NULL, 2) == -1 && errno == EINVAL);
    assert(v.len == 4);

    /* insert head, middle, tail */
    int x = 5;
    assert(tam_vec_insert(&v, 0, &x) == 0);
    x = 25;
    assert(tam_vec_insert(&v, 3, &x) == 0);
    x = 50;
    assert(tam_vec_insert(&v, v.len, &x) == 0);
    errno = 0;
    assert(tam_vec_insert(&v, v.len + 1, &x) == -1 && errno == EINVAL);

    int expected1[] = { 5, 10, 20, 25, 30, 40, 50 };
    assert(v.len == 7);
    assert(memcmp(v.data, expected1, sizeof(expected1)) == 0);

    /* ordered remove */
    int removed = 0;
    assert(tam_vec_remove(&v, 3, &removed) == 0 && removed == 25);
    assert(tam_vec_remove(&v, 0, &removed) == 0 && removed == 5);
    assert(tam_vec_remove(&v, v.len - 1, &removed) == 0 && removed == 50);
    errno = 0;
    assert(tam_vec_remove(&v, v.len, NULL) == -1 && errno == EINVAL);

    int expected2[] = { 10, 20, 30, 40 };
    assert(v.len == 4);
    assert(memcmp(v.data, expected2, sizeof(expected2)) == 0);

    /* swap_remove */
    assert(tam_vec_swap_remove(&v, 1, &removed) == 0 && removed == 20);
    assert(v.len == 3);
    assert(*TAM_VEC_GET(&v, int, 0) == 10);
    assert(*TAM_VEC_GET(&v, int, 1) == 40);
    assert(*TAM_VEC_GET(&v, int, 2) == 30);

    /* swap_remove last element */
    assert(tam_vec_swap_remove(&v, 2, &removed) == 0 && removed == 30);
    assert(v.len == 2);
    errno = 0;
    assert(tam_vec_swap_remove(&v, 2, NULL) == -1 && errno == EINVAL);

    /* shrink to exact len */
    assert(tam_vec_shrink(&v) == 0);
    assert(v.cap == 2 && v.len == 2);
    assert(*TAM_VEC_GET(&v, int, 0) == 10 && *TAM_VEC_GET(&v, int, 1) == 40);

    tam_vec_free(&v);
}

static void test_self_aliasing_across_realloc(void) {
    tam_vec_t v = TAM_VEC_INIT(int);
    for (int i = 0; i < 8; i++) {
        assert(TAM_VEC_PUSH(&v, int, i + 1) == 0);
    }
    assert(v.cap == 8 && v.len == 8);

    /* Pushing element 0 forces a realloc; source pointer aliases v.data. */
    assert(tam_vec_push(&v, tam_vec_at(&v, 0)) == 0);
    assert(v.len == 9 && *TAM_VEC_GET(&v, int, 8) == 1);

    /* Extending with v.data itself forces realloc and copies all 9 items. */
    assert(tam_vec_extend(&v, v.data, v.len) == 0);
    assert(v.len == 18);
    for (size_t i = 0; i < 9; i++) {
        assert(*TAM_VEC_GET(&v, int, i) == *TAM_VEC_GET(&v, int, i + 9));
    }

    /* Inserting an element from the shifted tail (index 2 >= insert index 1). */
    int orig = *TAM_VEC_GET(&v, int, 2);
    assert(tam_vec_insert(&v, 1, tam_vec_at(&v, 2)) == 0);
    assert(*TAM_VEC_GET(&v, int, 1) == orig);
    assert(*TAM_VEC_GET(&v, int, 3) == orig);

    tam_vec_free(&v);
}

static void test_resize_structs_and_overflow(void) {
    tam_vec_t v = TAM_VEC_INIT(item_t);
    item_t first = { .a = -42, .b = 2.5, .tag = "alpha" };
    assert(tam_vec_push(&v, &first) == 0);

    /* Grow via resize: new slots must be zero-initialized. */
    assert(tam_vec_resize(&v, 12) == 0);
    assert(v.len == 12);
    item_t *items = TAM_VEC_DATA(&v, item_t);
    assert(items[0].a == -42 && items[0].b == 2.5 && strcmp(items[0].tag, "alpha") == 0);
    for (size_t i = 1; i < 12; i++) {
        assert(items[i].a == 0 && items[i].b == 0.0 && items[i].tag[0] == '\0');
    }

    /* Shrink via resize: preserves first element and capacity. */
    size_t cap_before = v.cap;
    assert(tam_vec_resize(&v, 1) == 0);
    assert(v.len == 1 && v.cap == cap_before);

    /* Overflow checks leave vector completely intact. */
    errno = 0;
    assert(tam_vec_reserve(&v, SIZE_MAX) == -1 && errno == ENOMEM);
    errno = 0;
    assert(tam_vec_resize(&v, SIZE_MAX) == -1 && errno == ENOMEM);
    errno = 0;
    assert(tam_vec_extend(&v, &first, SIZE_MAX) == -1 && errno == ENOMEM);
    assert(v.len == 1 && v.cap == cap_before);
    assert(TAM_VEC_GET(&v, item_t, 0)->a == -42);

    tam_vec_free(&v);
}

int main(void) {
    test_null_and_invalid();
    test_basic_push_pop_and_macros();
    test_insert_remove_swap_extend();
    test_self_aliasing_across_realloc();
    test_resize_structs_and_overflow();
    printf("test_vec: passed\n");
    return 0;
}
