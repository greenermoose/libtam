#include "tam_arena.h"

#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdalign.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#if defined(__SANITIZE_ADDRESS__)
#define TAM_TEST_HAVE_ASAN 1
#elif defined(__has_feature)
#if __has_feature(address_sanitizer)
#define TAM_TEST_HAVE_ASAN 1
#endif
#endif

#ifdef TAM_TEST_HAVE_ASAN
#include <sanitizer/asan_interface.h>
#endif

static void test_invalid_and_overflow(void) {
    /* NULL safety */
    tam_arena_free(NULL);
    tam_arena_reset(NULL);
    tam_arena_mark_t m0 = tam_arena_mark(NULL);
    assert(m0.block_ == NULL && m0.used_ == 0u);
    tam_arena_rewind(NULL, m0);

    errno = 0;
    assert(tam_arena_alloc(NULL, 16) == NULL);
    assert(errno == EINVAL);

    errno = 0;
    assert(tam_arena_alloc_zero(NULL, 16) == NULL);
    assert(errno == EINVAL);

    errno = 0;
    assert(tam_arena_dup(NULL, "a", 1) == NULL);
    assert(errno == EINVAL);

    errno = 0;
    assert(tam_arena_strdup(NULL, "a") == NULL);
    assert(errno == EINVAL);

    errno = 0;
    assert(tam_arena_strndup(NULL, "a", 1) == NULL);
    assert(errno == EINVAL);

    /* Overflow block_size in tam_arena_new */
    errno = 0;
    assert(tam_arena_new(SIZE_MAX) == NULL);
    assert(errno == ENOMEM);

    errno = 0;
    assert(tam_arena_new(SIZE_MAX - 8u) == NULL);
    assert(errno == ENOMEM);

    tam_arena_t *a = tam_arena_new(64);
    assert(a != NULL);

    /* Keep a valid allocation alive while triggering errors */
    char *keep = tam_arena_strdup(a, "intact");
    assert(keep != NULL);

    errno = 0;
    assert(tam_arena_dup(a, NULL, 1) == NULL);
    assert(errno == EINVAL);

    errno = 0;
    assert(tam_arena_strdup(a, NULL) == NULL);
    assert(errno == EINVAL);

    errno = 0;
    assert(tam_arena_strndup(a, NULL, 4) == NULL);
    assert(errno == EINVAL);

    errno = 0;
    assert(tam_arena_alloc(a, SIZE_MAX) == NULL);
    assert(errno == ENOMEM);

    errno = 0;
    assert(tam_arena_alloc(a, SIZE_MAX - 3u) == NULL);
    assert(errno == ENOMEM);

    /* Existing allocation must remain intact */
    assert(strcmp(keep, "intact") == 0);

    /* Zero-length allocations return unique non-NULL aligned pointers */
    void *z1 = tam_arena_alloc(a, 0);
    void *z2 = tam_arena_dup(a, NULL, 0);
    assert(z1 != NULL && z2 != NULL && z1 != z2);
    assert(((uintptr_t)z1 % _Alignof(max_align_t)) == 0u);
    assert(((uintptr_t)z2 % _Alignof(max_align_t)) == 0u);

    tam_arena_free(a);
}

static void test_alignment_and_zero_and_dup(void) {
    tam_arena_t *a = tam_arena_new(0);
    assert(a != NULL);

    const size_t align = _Alignof(max_align_t);
    const size_t sizes[] = {
        0, 1, 2, 3, 5, 7, 8, 9, 15, 16, 17, 31, 32, 33, 64, 65, 127, 255
    };
    unsigned char *ptrs[sizeof(sizes) / sizeof(sizes[0])];

    for (size_t i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++) {
        ptrs[i] = tam_arena_alloc(a, sizes[i]);
        assert(ptrs[i] != NULL);
        assert(((uintptr_t)ptrs[i] % align) == 0u);
        if (sizes[i] > 0) {
            memset(ptrs[i], (int)(0xA0u + i), sizes[i]);
        }
    }
    for (size_t i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++) {
        for (size_t j = 0; j < sizes[i]; j++) {
            assert(ptrs[i][j] == (unsigned char)(0xA0u + i));
        }
    }

    /* dup, strdup, strndup */
    const unsigned char raw[] = { 0x00, 0x01, 0x7f, 0x80, 0xff };
    unsigned char *d = tam_arena_dup(a, raw, sizeof(raw));
    assert(d != NULL && memcmp(d, raw, sizeof(raw)) == 0);

    char *s1 = tam_arena_strdup(a, "hello, tamlinux");
    assert(s1 != NULL && strcmp(s1, "hello, tamlinux") == 0);

    char *s2 = tam_arena_strndup(a, "abcdef", 3);
    assert(s2 != NULL && strcmp(s2, "abc") == 0);

    char *s3 = tam_arena_strndup(a, "hi", 100);
    assert(s3 != NULL && strcmp(s3, "hi") == 0);

    char *s4 = tam_arena_strndup(a, "hi", 0);
    assert(s4 != NULL && strcmp(s4, "") == 0);

    /* Rewind over dirty memory and verify alloc_zero zeroes it */
    tam_arena_mark_t m = tam_arena_mark(a);
    unsigned char *dirty = tam_arena_alloc(a, 128);
    assert(dirty != NULL);
    memset(dirty, 0x5A, 128);
    tam_arena_rewind(a, m);

    unsigned char *clean = tam_arena_alloc_zero(a, 128);
    assert(clean == dirty);
    for (size_t i = 0; i < 128; i++) {
        assert(clean[i] == 0u);
    }

    tam_arena_free(a);
}

static void test_multiblock_mark_rewind_reset(void) {
    tam_arena_t *a = tam_arena_new(64);
    assert(a != NULL);

    /* Mark before any block exists */
    tam_arena_mark_t m_empty = tam_arena_mark(a);
    assert(m_empty.block_ == NULL && m_empty.used_ == 0u);

    char *base = tam_arena_strdup(a, "base-block-data");
    assert(base != NULL);

    tam_arena_mark_t m1 = tam_arena_mark(a);
    /* Force multiple blocks + an oversized allocation (> block_size) */
    void *b1 = tam_arena_alloc_zero(a, 48);
    void *b2 = tam_arena_alloc_zero(a, 48);
    unsigned char *huge = tam_arena_alloc(a, 512);
    assert(b1 != NULL && b2 != NULL && huge != NULL);
    memset(huge, 0xCC, 512);

    tam_arena_mark_t m2 = tam_arena_mark(a);
    char *after_m2 = tam_arena_strdup(a, "ephemeral");
    assert(after_m2 != NULL);

    /* Nested rewind to m2 keeps huge and base alive */
    tam_arena_rewind(a, m2);
    assert(huge[0] == 0xCC && huge[511] == 0xCC);
    assert(strcmp(base, "base-block-data") == 0);

    /* Rewind to m1 frees overflow blocks and keeps base alive */
    tam_arena_rewind(a, m1);
    assert(strcmp(base, "base-block-data") == 0);

    /* Stale mark m2 (its block was freed) is a safe no-op */
    tam_arena_rewind(a, m2);
    assert(strcmp(base, "base-block-data") == 0);

    /* Foreign mark from another arena is a safe no-op */
    tam_arena_t *other = tam_arena_new(64);
    assert(other != NULL);
    assert(tam_arena_alloc(other, 16) != NULL);
    tam_arena_mark_t m_foreign = tam_arena_mark(other);
    tam_arena_rewind(a, m_foreign);
    assert(strcmp(base, "base-block-data") == 0);
    tam_arena_free(other);

    /* Reset retains oldest base block at offset 0 */
    assert(tam_arena_alloc(a, 200) != NULL);
    tam_arena_reset(a);
    char *reused = tam_arena_strdup(a, "reused-base");
    assert(reused == base);
    assert(strcmp(reused, "reused-base") == 0);

    /* Rewind to m_empty frees even the base block */
    tam_arena_rewind(a, m_empty);
    assert(tam_arena_mark(a).block_ == NULL);

    /* Can still allocate cleanly afterwards */
    char *fresh = tam_arena_strdup(a, "after-empty-rewind");
    assert(fresh != NULL && strcmp(fresh, "after-empty-rewind") == 0);

    tam_arena_free(a);
}

static void test_asan_use_after_rewind(void) {
#ifdef TAM_TEST_HAVE_ASAN
    tam_arena_t *a = tam_arena_new(256);
    assert(a != NULL);

    unsigned char *keep = tam_arena_alloc(a, 32);
    assert(keep != NULL);
    memset(keep, 0x11, 32);

    tam_arena_mark_t m = tam_arena_mark(a);
    unsigned char *temp = tam_arena_alloc(a, 32);
    assert(temp != NULL);
    memset(temp, 0x22, 32);
    assert(__asan_region_is_poisoned(temp, 32) == NULL);

    tam_arena_rewind(a, m);
    assert(__asan_region_is_poisoned(keep, 32) == NULL);
    assert(__asan_region_is_poisoned(temp, 32) != NULL);

    /* Fork a child that actually dereferences the rewound pointer and verify
     * ASan terminates it with use-after-poison. */
    pid_t pid = fork();
    assert(pid >= 0);
    if (pid == 0) {
        int devnull = open("/dev/null", O_WRONLY);
        if (devnull >= 0) {
            dup2(devnull, STDERR_FILENO);
            close(devnull);
        }
        volatile unsigned char *vp = temp;
        unsigned char byte = vp[0];
        (void)byte;
        _exit(0);
    }

    int status = 0;
    assert(waitpid(pid, &status, 0) == pid);
    assert((WIFEXITED(status) && WEXITSTATUS(status) != 0) ||
           WIFSIGNALED(status));

    /* Verify reset also poisons */
    tam_arena_reset(a);
    assert(__asan_region_is_poisoned(keep, 32) != NULL);

    tam_arena_free(a);
#endif
}

int main(void) {
    test_invalid_and_overflow();
    test_alignment_and_zero_and_dup();
    test_multiblock_mark_rewind_reset();
    test_asan_use_after_rewind();
    printf("test_arena: passed\n");
    return 0;
}
