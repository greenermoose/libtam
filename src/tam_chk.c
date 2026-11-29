/* Overflow-checked reallocation, memory hygiene, constant-time comparison,
 * and Linux getrandom(2) bytes (tam_chk). */
#include "tam_chk.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/random.h>

void *tam_reallocarray(void *ptr, size_t nmemb, size_t size) {
    size_t total;
    if (tam_chk_mul_size(nmemb, size, &total)) {
        errno = ENOMEM;
        return NULL;
    }
    /* Avoid realloc(ptr, 0): glibc frees and returns NULL, musl returns a
     * minimum allocation, and C23 makes it undefined behavior. */
    if (total == 0) {
        total = 1;
    }
    void *p = realloc(ptr, total);
    if (!p) {
        errno = ENOMEM;
        return NULL;
    }
    return p;
}

void tam_memzero(void *ptr, size_t len) {
    if (!ptr || len == 0) return;
#if !defined(TAM_CHK_FORCE_FALLBACK)
    explicit_bzero(ptr, len);
#else
    volatile unsigned char *p = (volatile unsigned char *)ptr;
    while (len--) {
        *p++ = 0;
    }
#if defined(__GNUC__) || defined(__clang__)
    __asm__ __volatile__("" : : "r"(ptr) : "memory");
#endif
#endif
}

bool tam_timingsafe_eq(const void *a, const void *b, size_t len) {
    if (len == 0) return true;
    if (!a || !b) return false;
    const volatile unsigned char *pa = (const volatile unsigned char *)a;
    const volatile unsigned char *pb = (const volatile unsigned char *)b;
    unsigned char diff = 0;
    for (size_t i = 0; i < len; i++) {
        diff |= (unsigned char)(pa[i] ^ pb[i]);
    }
    return diff == 0;
}

int tam_random_bytes(void *buf, size_t len) {
    if (len == 0) return 0;
    if (!buf) {
        errno = EINVAL;
        return -1;
    }
    unsigned char *p = (unsigned char *)buf;
    size_t done = 0;
    while (done < len) {
        ssize_t n = getrandom(p + done, len - done, 0);
        if (n < 0) {
            if (errno == EINTR) continue;
            int saved = errno;
            tam_memzero(buf, done);
            errno = saved;
            return -1;
        }
        if (n == 0) {
            tam_memzero(buf, done);
            errno = EIO;
            return -1;
        }
        done += (size_t)n;
    }
    return 0;
}
