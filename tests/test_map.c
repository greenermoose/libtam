#include "tam_map.h"

#include <assert.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Reference SipHash-1-3 test vectors for key 00 01 02 ... 0f
 * (k0 = 0x0706050403020100, k1 = 0x0f0e0d0c0b0a0908) and input 00 01 ... len-1,
 * from Aumasson & Bernstein's reference siphash implementation. */
static void test_siphash13_vectors(void) {
    const uint64_t k0 = 0x0706050403020100ULL;
    const uint64_t k1 = 0x0f0e0d0c0b0a0908ULL;
    static const uint64_t expected[16] = {
        0xabac0158050fc4dcULL, /* len 0  */
        0xc9f49bf37d57ca93ULL, /* len 1  */
        0x82cb9b024dc7d44dULL, /* len 2  */
        0x8bf80ab8e7ddf7fbULL, /* len 3  */
        0xcf75576088d38328ULL, /* len 4  */
        0xdef9d52f49533b67ULL, /* len 5  */
        0xc50d2b50c59f22a7ULL, /* len 6  */
        0xd3927d989bb11140ULL, /* len 7  */
        0x369095118d299a8eULL, /* len 8  */
        0x25a48eb36c063de4ULL, /* len 9  */
        0x79de85ee92ff097fULL, /* len 10 */
        0x70c118c1f94dc352ULL, /* len 11 */
        0x78a384b157b4d9a2ULL, /* len 12 */
        0x306f760c1229ffa7ULL, /* len 13 */
        0x605aa111c0f95d34ULL, /* len 14 */
        0xd320d86d2a519956ULL, /* len 15 */
    };

    unsigned char msg[16];
    for (size_t i = 0; i < 16; i++) msg[i] = (unsigned char)i;

    for (size_t len = 0; len < 16; len++) {
        uint64_t h = tam_siphash13(msg, len, k0, k1);
        assert(h == expected[len]);
    }
    /* NULL with len 0 matches empty input. */
    assert(tam_siphash13(NULL, 0, k0, k1) == expected[0]);
}

static void test_null_and_invalid(void) {
    tam_map_free(NULL);
    tam_map_clear(NULL);
    assert(tam_map_len(NULL) == 0);
    assert(tam_map_cap(NULL) == 0);

    errno = 0;
    assert(tam_map_reserve(NULL, 8) == -1 && errno == EINVAL);
    errno = 0;
    assert(tam_map_put(NULL, TAM_SV_LIT("a"), NULL, NULL) == -1 && errno == EINVAL);
    errno = 0;
    assert(tam_map_put_cstr(NULL, "a", NULL, NULL) == -1 && errno == EINVAL);
    assert(tam_map_get(NULL, TAM_SV_LIT("a"), NULL) == false);
    assert(tam_map_get_cstr(NULL, "a", NULL) == false);
    assert(tam_map_del(NULL, TAM_SV_LIT("a"), NULL) == false);
    assert(tam_map_del_cstr(NULL, "a", NULL) == false);

    tam_map_iter_t it = TAM_MAP_ITER_INIT;
    assert(tam_map_next(NULL, &it, NULL, NULL) == false);

    tam_map_t *m = tam_map_new_seeded(0, 1, 2);
    assert(m != NULL);
    assert(tam_map_next(m, NULL, NULL, NULL) == false);
    assert(tam_map_next(m, &it, NULL, NULL) == false);

    /* NULL cstr key rejected cleanly. */
    errno = 0;
    assert(tam_map_put_cstr(m, NULL, (void *)1, NULL) == -1 && errno == EINVAL);
    assert(tam_map_get_cstr(m, NULL, NULL) == false);
    assert(tam_map_del_cstr(m, NULL, NULL) == false);

    /* Invalid tam_sv_t with NULL ptr and non-zero len rejected. */
    tam_sv_t bad_sv = { NULL, 3 };
    errno = 0;
    assert(tam_map_put(m, bad_sv, (void *)1, NULL) == -1 && errno == EINVAL);
    assert(tam_map_get(m, bad_sv, NULL) == false);
    assert(tam_map_del(m, bad_sv, NULL) == false);

    /* Overflow reserve leaves map intact. */
    errno = 0;
    assert(tam_map_reserve(m, SIZE_MAX) == -1 && errno == ENOMEM);
    assert(tam_map_len(m) == 0 && tam_map_cap(m) == 0);

    tam_map_free(m);
}

static void test_basic_put_get_del_and_edge_keys(void) {
    tam_map_t *m = tam_map_new(0); /* OS-seeded via tam_random_bytes */
    assert(m != NULL);
    assert(tam_map_len(m) == 0 && tam_map_cap(m) == 0);

    int v1 = 100, v2 = 200, v3 = 300;
    void *prev = (void *)0x1;
    void *out = (void *)0x1;

    /* Insert returns 1; update returns 0 with out_prev. */
    assert(tam_map_put_cstr(m, "bg", &v1, &prev) == 1);
    assert(tam_map_len(m) == 1 && tam_map_cap(m) == 8);
    assert(tam_map_get_cstr(m, "bg", &out) == true && out == &v1);

    assert(tam_map_put_cstr(m, "bg", &v2, &prev) == 0 && prev == &v1);
    assert(tam_map_len(m) == 1);
    assert(tam_map_get_cstr(m, "bg", &out) == true && out == &v2);

    /* NULL is a valid stored value, distinct from missing key. */
    assert(tam_map_put_cstr(m, "nullable", NULL, NULL) == 1);
    out = &v1;
    assert(tam_map_get_cstr(m, "nullable", &out) == true && out == NULL);
    assert(tam_map_get_cstr(m, "missing", &out) == false);

    /* Empty string key "" works and is distinct from other keys. */
    assert(tam_map_put_cstr(m, "", &v3, NULL) == 1);
    assert(tam_map_get_cstr(m, "", &out) == true && out == &v3);

    /* Binary-safe embedded NUL keys are distinct. */
    const char bin1[] = { 'a', '\0', '1' };
    const char bin2[] = { 'a', '\0', '2' };
    assert(tam_map_put(m, tam_sv_from_parts(bin1, 3), &v1, NULL) == 1);
    assert(tam_map_put(m, tam_sv_from_parts(bin2, 3), &v2, NULL) == 1);
    assert(tam_map_get(m, tam_sv_from_parts(bin1, 3), &out) == true && out == &v1);
    assert(tam_map_get(m, tam_sv_from_parts(bin2, 3), &out) == true && out == &v2);

    /* Key copy independence: mutating caller buffer after put does not affect map. */
    char stack_key[] = "theme.accent";
    assert(tam_map_put_cstr(m, stack_key, &v3, NULL) == 1);
    memcpy(stack_key, "XXXXXXXXXXXX", 12);
    assert(tam_map_get_cstr(m, "theme.accent", &out) == true && out == &v3);

    /* Delete returns true + out_val; second delete returns false. */
    out = NULL;
    assert(tam_map_del_cstr(m, "bg", &out) == true && out == &v2);
    assert(tam_map_del_cstr(m, "bg", &out) == false);
    assert(tam_map_get_cstr(m, "bg", NULL) == false);

    tam_map_free(m);
}

/* Deterministic fixed-seed collision & backward-shift deletion test, including
 * wraparound across bucket (cap - 1) -> 0. */
static void test_collisions_and_backward_shift(void) {
    const uint64_t k0 = 0x1122334455667788ULL;
    const uint64_t k1 = 0x99aabbccddeeff00ULL;

    /* Find 4 keys that all map to bucket 7 (cap = 8, mask = 7) so their
     * probe chain wraps around 7 -> 0 -> 1 -> 2, plus 1 key at bucket 0. */
    char bucket7[4][16];
    char bucket0[16] = { 0 };
    int found7 = 0, found0 = 0;

    for (int i = 0; i < 10000 && (found7 < 4 || !found0); i++) {
        char buf[16];
        int n = snprintf(buf, sizeof(buf), "k%d", i);
        uint64_t h = tam_siphash13(buf, (size_t)n, k0, k1);
        size_t b = (size_t)(h & 7u);
        if (b == 7u && found7 < 4) {
            memcpy(bucket7[found7++], buf, (size_t)n + 1u);
        } else if (b == 0u && !found0) {
            memcpy(bucket0, buf, (size_t)n + 1u);
            found0 = 1;
        }
    }
    assert(found7 == 4 && found0 == 1);

    tam_map_t *m = tam_map_new_seeded(5, k0, k1);
    assert(m != NULL && tam_map_cap(m) == 8);

    /* Insert: b7[0] -> slot 7, b7[1] -> slot 0, b0 -> slot 1, b7[2] -> slot 2, b7[3] -> slot 3. */
    assert(tam_map_put_cstr(m, bucket7[0], (void *)(uintptr_t)10, NULL) == 1);
    assert(tam_map_put_cstr(m, bucket7[1], (void *)(uintptr_t)11, NULL) == 1);
    assert(tam_map_put_cstr(m, bucket0,    (void *)(uintptr_t)20, NULL) == 1);
    assert(tam_map_put_cstr(m, bucket7[2], (void *)(uintptr_t)12, NULL) == 1);
    assert(tam_map_put_cstr(m, bucket7[3], (void *)(uintptr_t)13, NULL) == 1);
    assert(tam_map_len(m) == 5 && tam_map_cap(m) == 8);

    /* Delete head at wraparound boundary (slot 7). b7[1] must shift to 7,
     * b0 must shift to 0 (its home!), b7[2] to 1, b7[3] to 2. */
    void *val = NULL;
    assert(tam_map_del_cstr(m, bucket7[0], &val) == true && val == (void *)(uintptr_t)10);
    assert(tam_map_len(m) == 4);

    assert(tam_map_get_cstr(m, bucket7[0], NULL) == false);
    assert(tam_map_get_cstr(m, bucket7[1], &val) == true && val == (void *)(uintptr_t)11);
    assert(tam_map_get_cstr(m, bucket0,    &val) == true && val == (void *)(uintptr_t)20);
    assert(tam_map_get_cstr(m, bucket7[2], &val) == true && val == (void *)(uintptr_t)12);
    assert(tam_map_get_cstr(m, bucket7[3], &val) == true && val == (void *)(uintptr_t)13);

    /* Delete middle (b0 at slot 0): b7[2] and b7[3] wrap around and must still be reachable. */
    assert(tam_map_del_cstr(m, bucket0, &val) == true && val == (void *)(uintptr_t)20);
    assert(tam_map_get_cstr(m, bucket7[1], &val) == true && val == (void *)(uintptr_t)11);
    assert(tam_map_get_cstr(m, bucket7[2], &val) == true && val == (void *)(uintptr_t)12);
    assert(tam_map_get_cstr(m, bucket7[3], &val) == true && val == (void *)(uintptr_t)13);

    /* Delete tail and remaining entries. */
    assert(tam_map_del_cstr(m, bucket7[3], NULL) == true);
    assert(tam_map_del_cstr(m, bucket7[1], NULL) == true);
    assert(tam_map_get_cstr(m, bucket7[2], &val) == true && val == (void *)(uintptr_t)12);
    assert(tam_map_del_cstr(m, bucket7[2], NULL) == true);
    assert(tam_map_len(m) == 0);

    tam_map_free(m);
}

static void test_resizes_churn_and_iteration(void) {
    tam_map_t *m = tam_map_new_seeded(0, 0xdeadbeefULL, 0xcafebabeULL);
    assert(m != NULL);

    enum { N = 600 };
    char key[32];

    for (uintptr_t i = 0; i < N; i++) {
        snprintf(key, sizeof(key), "entry-%04zu", (size_t)i);
        assert(tam_map_put_cstr(m, key, (void *)(i + 1u), NULL) == 1);
    }
    assert(tam_map_len(m) == N);
    assert(tam_map_cap(m) >= 1024);

    /* Delete all even keys, verify odd keys remain intact. */
    for (uintptr_t i = 0; i < N; i += 2) {
        snprintf(key, sizeof(key), "entry-%04zu", (size_t)i);
        void *v = NULL;
        assert(tam_map_del_cstr(m, key, &v) == true && v == (void *)(i + 1u));
    }
    assert(tam_map_len(m) == N / 2);

    /* Iterate and verify every odd entry is visited exactly once. */
    unsigned char seen[N] = { 0 };
    tam_map_iter_t it = TAM_MAP_ITER_INIT;
    tam_sv_t k;
    void *v = NULL;
    size_t count = 0;
    while (tam_map_next(m, &it, &k, &v)) {
        uintptr_t idx = (uintptr_t)v - 1u;
        assert(idx < N && (idx % 2u) == 1u);
        assert(seen[idx] == 0);
        seen[idx] = 1;
        /* Verify exposed key is NUL-terminated and matches. */
        snprintf(key, sizeof(key), "entry-%04zu", (size_t)idx);
        assert(k.len == strlen(key) && strcmp(k.ptr, key) == 0);
        count++;
    }
    assert(count == N / 2);

    /* Reinsert even keys with new values, then clear and reuse. */
    for (uintptr_t i = 0; i < N; i += 2) {
        snprintf(key, sizeof(key), "entry-%04zu", (size_t)i);
        assert(tam_map_put_cstr(m, key, (void *)(i + 1000u), NULL) == 1);
    }
    assert(tam_map_len(m) == N);

    size_t cap_before = tam_map_cap(m);
    tam_map_clear(m);
    assert(tam_map_len(m) == 0 && tam_map_cap(m) == cap_before);
    assert(tam_map_put_cstr(m, "fresh", (void *)7, NULL) == 1);
    assert(tam_map_get_cstr(m, "fresh", &v) == true && v == (void *)7);

    /* Reserve larger capacity preserves existing entry. */
    assert(tam_map_reserve(m, 2000) == 0);
    assert(tam_map_cap(m) >= 4096);
    assert(tam_map_get_cstr(m, "fresh", &v) == true && v == (void *)7);

    tam_map_free(m);
}

int main(void) {
    test_siphash13_vectors();
    test_null_and_invalid();
    test_basic_put_get_del_and_edge_keys();
    test_collisions_and_backward_shift();
    test_resizes_churn_and_iteration();
    printf("test_map: passed\n");
    return 0;
}
