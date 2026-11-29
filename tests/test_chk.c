/* Unit tests for tam_chk.h / tam_chk.c: checked and saturating arithmetic,
 * TAM_ARRAY_LEN, tam_reallocarray, tam_memzero, tam_timingsafe_eq, and
 * tam_random_bytes. Also compiled with -DTAM_CHK_FORCE_FALLBACK to test
 * the portable fallback paths. */
#include "tam_chk.h"

#include <assert.h>
#include <errno.h>
#include <limits.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void test_checked_unsigned(void) {
    size_t sz = 0;
    assert(!tam_chk_add_size(10, 20, &sz) && sz == 30);
    assert(!tam_chk_add_size(SIZE_MAX, 0, &sz) && sz == SIZE_MAX);
    assert(tam_chk_add_size(SIZE_MAX, 1, &sz) && sz == 0);
    assert(tam_chk_add_size(SIZE_MAX, SIZE_MAX, &sz) && sz == SIZE_MAX - 1);

    assert(!tam_chk_sub_size(20, 10, &sz) && sz == 10);
    assert(!tam_chk_sub_size(0, 0, &sz) && sz == 0);
    assert(tam_chk_sub_size(0, 1, &sz) && sz == SIZE_MAX);
    assert(tam_chk_sub_size(5, 6, &sz) && sz == SIZE_MAX);

    assert(!tam_chk_mul_size(0, SIZE_MAX, &sz) && sz == 0);
    assert(!tam_chk_mul_size(SIZE_MAX, 0, &sz) && sz == 0);
    assert(!tam_chk_mul_size(SIZE_MAX, 1, &sz) && sz == SIZE_MAX);
    assert(tam_chk_mul_size(SIZE_MAX, 2, &sz));
    assert(tam_chk_mul_size(SIZE_MAX / 2 + 1, 2, &sz));

    uint32_t u32 = 0;
    assert(!tam_chk_add_u32(UINT32_MAX - 1, 1, &u32) && u32 == UINT32_MAX);
    assert(tam_chk_add_u32(UINT32_MAX, 1, &u32) && u32 == 0);
    assert(!tam_chk_sub_u32(100, 100, &u32) && u32 == 0);
    assert(tam_chk_sub_u32(99, 100, &u32) && u32 == UINT32_MAX);
    assert(!tam_chk_mul_u32(65535u, 65535u, &u32) && u32 == 4294836225u);
    assert(tam_chk_mul_u32(65536u, 65536u, &u32) && u32 == 0);

    uint64_t u64 = 0;
    assert(!tam_chk_add_u64(UINT64_MAX - 5, 5, &u64) && u64 == UINT64_MAX);
    assert(tam_chk_add_u64(UINT64_MAX, 1, &u64) && u64 == 0);
    assert(tam_chk_sub_u64(0, 1, &u64) && u64 == UINT64_MAX);
    assert(!tam_chk_mul_u64(1ULL << 32, (1ULL << 32) - 1, &u64));
    assert(tam_chk_mul_u64(1ULL << 32, 1ULL << 32, &u64) && u64 == 0);
}

static void test_checked_signed(void) {
    int32_t i32 = 0;
    assert(!tam_chk_add_i32(INT32_MAX, 0, &i32) && i32 == INT32_MAX);
    assert(tam_chk_add_i32(INT32_MAX, 1, &i32) && i32 == INT32_MIN);
    assert(tam_chk_add_i32(INT32_MIN, -1, &i32) && i32 == INT32_MAX);
    assert(!tam_chk_add_i32(INT32_MIN, INT32_MAX, &i32) && i32 == -1);

    assert(!tam_chk_sub_i32(INT32_MIN, 0, &i32) && i32 == INT32_MIN);
    assert(tam_chk_sub_i32(INT32_MIN, 1, &i32) && i32 == INT32_MAX);
    assert(tam_chk_sub_i32(INT32_MAX, -1, &i32) && i32 == INT32_MIN);
    assert(tam_chk_sub_i32(0, INT32_MIN, &i32) && i32 == INT32_MIN);
    assert(!tam_chk_sub_i32(-1, INT32_MIN, &i32) && i32 == INT32_MAX);

    assert(!tam_chk_mul_i32(0, INT32_MIN, &i32) && i32 == 0);
    assert(!tam_chk_mul_i32(INT32_MIN, 0, &i32) && i32 == 0);
    assert(!tam_chk_mul_i32(INT32_MIN, 1, &i32) && i32 == INT32_MIN);
    assert(!tam_chk_mul_i32(1, INT32_MIN, &i32) && i32 == INT32_MIN);
    assert(tam_chk_mul_i32(INT32_MIN, -1, &i32) && i32 == INT32_MIN);
    assert(tam_chk_mul_i32(-1, INT32_MIN, &i32) && i32 == INT32_MIN);
    assert(!tam_chk_mul_i32(-1, INT32_MAX, &i32) && i32 == -INT32_MAX);
    assert(!tam_chk_mul_i32(INT32_MAX, -1, &i32) && i32 == -INT32_MAX);
    assert(tam_chk_mul_i32(-2, INT32_MAX, &i32));
    assert(tam_chk_mul_i32(INT32_MAX, 2, &i32));
    assert(tam_chk_mul_i32(INT32_MIN, 2, &i32));
    assert(!tam_chk_mul_i32(-46340, 46340, &i32) && i32 == -2147395600);
    assert(tam_chk_mul_i32(46341, 46341, &i32));

    int64_t i64 = 0;
    assert(!tam_chk_add_i64(INT64_MAX - 10, 10, &i64) && i64 == INT64_MAX);
    assert(tam_chk_add_i64(INT64_MAX, 1, &i64) && i64 == INT64_MIN);
    assert(tam_chk_add_i64(INT64_MIN, -1, &i64) && i64 == INT64_MAX);
    assert(tam_chk_sub_i64(0, INT64_MIN, &i64) && i64 == INT64_MIN);
    assert(!tam_chk_sub_i64(-1, INT64_MIN, &i64) && i64 == INT64_MAX);
    assert(tam_chk_mul_i64(INT64_MIN, -1, &i64) && i64 == INT64_MIN);
    assert(tam_chk_mul_i64(-1, INT64_MIN, &i64) && i64 == INT64_MIN);
    assert(!tam_chk_mul_i64(-1, INT64_MAX, &i64) && i64 == -INT64_MAX);
    assert(tam_chk_mul_i64(INT64_MAX, 2, &i64));
    assert(tam_chk_mul_i64(-2, INT64_MAX, &i64));
}

static void test_generic_macros(void) {
    int si = 0;
    assert(!tam_add_overflow(100, 200, &si) && si == 300);
    assert(tam_add_overflow(INT_MAX, 1, &si));
    assert(tam_sub_overflow(INT_MIN, 1, &si));
    assert(tam_mul_overflow(INT_MIN, -1, &si));

    unsigned int ui = 0;
    assert(tam_add_overflow(UINT_MAX, 1u, &ui) && ui == 0);
    assert(tam_sub_overflow(0u, 1u, &ui) && ui == UINT_MAX);
    assert(tam_mul_overflow(UINT_MAX, 2u, &ui));

    size_t sz = 0;
    assert(!tam_add_overflow((size_t)40, (size_t)2, &sz) && sz == 42);
    assert(tam_add_overflow(SIZE_MAX, (size_t)1, &sz) && sz == 0);
    assert(tam_sub_overflow((size_t)0, (size_t)1, &sz) && sz == SIZE_MAX);
    assert(tam_mul_overflow(SIZE_MAX, (size_t)2, &sz));

    long long ll = 0;
    assert(tam_add_overflow(LLONG_MAX, 1LL, &ll));
    assert(tam_sub_overflow(LLONG_MIN, 1LL, &ll));
    assert(tam_mul_overflow(LLONG_MIN, -1LL, &ll));

    unsigned long long ull = 0;
    assert(tam_add_overflow(ULLONG_MAX, 1ULL, &ull) && ull == 0);
    assert(tam_sub_overflow(0ULL, 1ULL, &ull) && ull == ULLONG_MAX);
    assert(tam_mul_overflow(ULLONG_MAX, 2ULL, &ull));
}

struct flex_sample {
    uint64_t hdr;
    uint32_t items[];
};

static void test_saturating_and_array_len(void) {
    assert(tam_size_add(10, 20) == 30);
    assert(tam_size_add(SIZE_MAX, 0) == SIZE_MAX);
    assert(tam_size_add(SIZE_MAX, 1) == SIZE_MAX);
    assert(tam_size_add(SIZE_MAX - 5, 10) == SIZE_MAX);

    assert(tam_size_mul(0, SIZE_MAX) == 0);
    assert(tam_size_mul(SIZE_MAX, 0) == 0);
    assert(tam_size_mul(6, 7) == 42);
    assert(tam_size_mul(SIZE_MAX, 2) == SIZE_MAX);
    assert(tam_size_mul(SIZE_MAX / 2 + 1, 2) == SIZE_MAX);

    struct flex_sample *p = NULL;
    assert(tam_struct_size(p, items, 0) == sizeof(struct flex_sample));
    assert(tam_struct_size(p, items, 4) == sizeof(struct flex_sample) + 4 * sizeof(uint32_t));
    assert(tam_struct_size(p, items, SIZE_MAX) == SIZE_MAX);
    assert(tam_struct_size(p, items, SIZE_MAX / sizeof(uint32_t)) == SIZE_MAX);

    int a1[5] = { 1, 2, 3, 4, 5 };
    char a2[3][7];
    struct { int x; } a3[1];
    (void)a1; (void)a2; (void)a3;
    _Static_assert(TAM_ARRAY_LEN(a1) == 5, "1D array length");
    _Static_assert(TAM_ARRAY_LEN(a2) == 3, "2D array outer length");
    _Static_assert(TAM_ARRAY_LEN(a2[0]) == 7, "2D array inner length");
    _Static_assert(TAM_ARRAY_LEN(a3) == 1, "struct array length");
    assert(TAM_ARRAY_LEN(a1) == 5);
}

static void test_reallocarray(void) {
    uint32_t *arr = tam_reallocarray(NULL, 4, sizeof *arr);
    assert(arr != NULL);
    for (uint32_t i = 0; i < 4; i++) arr[i] = i + 100;

    uint32_t *grown = tam_reallocarray(arr, 16, sizeof *arr);
    assert(grown != NULL);
    arr = grown;
    for (uint32_t i = 0; i < 4; i++) assert(arr[i] == i + 100);

    /* Overflow leaves the original allocation untouched and sets ENOMEM. */
    errno = 0;
    void *bad = tam_reallocarray(arr, SIZE_MAX / sizeof(*arr) + 1, sizeof *arr);
    assert(bad == NULL && errno == ENOMEM);
    for (uint32_t i = 0; i < 4; i++) assert(arr[i] == i + 100);

    /* Zero count or zero element size returns a valid free()-able pointer. */
    void *z1 = tam_reallocarray(NULL, 0, sizeof *arr);
    assert(z1 != NULL);
    free(z1);

    void *z2 = tam_reallocarray(arr, 0, sizeof *arr);
    assert(z2 != NULL);
    free(z2);
}

static void test_memzero_and_timingsafe(void) {
    unsigned char buf[64];
    memset(buf, 0xA5, sizeof buf);
    tam_memzero(buf, sizeof buf);
    for (size_t i = 0; i < sizeof buf; i++) assert(buf[i] == 0);

    /* Safe on NULL / zero length. */
    tam_memzero(NULL, 0);
    tam_memzero(buf, 0);

    unsigned char a[32], b[32];
    for (size_t i = 0; i < sizeof a; i++) a[i] = b[i] = (unsigned char)(i * 7 + 3);
    assert(tam_timingsafe_eq(a, b, sizeof a));
    assert(tam_timingsafe_eq(NULL, NULL, 0));
    assert(tam_timingsafe_eq(a, NULL, 0));
    assert(!tam_timingsafe_eq(a, NULL, 1));
    assert(!tam_timingsafe_eq(NULL, b, 1));

    /* Single-bit difference at start, middle, and end. */
    b[0] ^= 0x01;
    assert(!tam_timingsafe_eq(a, b, sizeof a));
    b[0] ^= 0x01;

    b[15] ^= 0x80;
    assert(!tam_timingsafe_eq(a, b, sizeof a));
    b[15] ^= 0x80;

    b[31] ^= 0x01;
    assert(!tam_timingsafe_eq(a, b, sizeof a));
    b[31] ^= 0x01;
    assert(tam_timingsafe_eq(a, b, sizeof a));
}

static void test_random_bytes(void) {
    assert(tam_random_bytes(NULL, 0) == 0);
    errno = 0;
    assert(tam_random_bytes(NULL, 16) == -1 && errno == EINVAL);

    unsigned char r1[32] = {0};
    unsigned char r2[32] = {0};
    unsigned char zeros[32] = {0};
    assert(tam_random_bytes(r1, sizeof r1) == 0);
    assert(tam_random_bytes(r2, sizeof r2) == 0);
    assert(!tam_timingsafe_eq(r1, zeros, sizeof r1));
    assert(!tam_timingsafe_eq(r2, zeros, sizeof r2));
    assert(!tam_timingsafe_eq(r1, r2, sizeof r1));

    unsigned char big[1024];
    memset(big, 0, sizeof big);
    assert(tam_random_bytes(big, sizeof big) == 0);
    unsigned char acc = 0;
    for (size_t i = 0; i < sizeof big; i++) acc |= big[i];
    assert(acc != 0);
}

int main(void) {
    test_checked_unsigned();
    test_checked_signed();
    test_generic_macros();
    test_saturating_and_array_len();
    test_reallocarray();
    test_memzero_and_timingsafe();
    test_random_bytes();
    printf("test_chk: passed (%s)\n",
           TAM_CHK__HAS_BUILTIN ? "builtins" : "portable fallback");
    return 0;
}
