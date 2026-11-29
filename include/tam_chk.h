#ifndef TAM_CHK_H
#define TAM_CHK_H

/* Checked and saturating integer arithmetic, compile-time array length,
 * overflow-checked reallocation, memory hygiene, and OS randomness
 * (tam_chk). Part of libtam.a; included by tam.h. */

#include <limits.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#if defined(TAM_CHK_FORCE_FALLBACK)
#define TAM_CHK__HAS_BUILTIN 0
#elif defined(__GNUC__) && __GNUC__ >= 5
#define TAM_CHK__HAS_BUILTIN 1
#elif defined(__has_builtin)
#if __has_builtin(__builtin_add_overflow) && \
    __has_builtin(__builtin_sub_overflow) && \
    __has_builtin(__builtin_mul_overflow)
#define TAM_CHK__HAS_BUILTIN 1
#else
#define TAM_CHK__HAS_BUILTIN 0
#endif
#else
#define TAM_CHK__HAS_BUILTIN 0
#endif

/* ========================================================================= */
/* Checked Integer Arithmetic (returns true on overflow, false when exact)   */
/* ========================================================================= */

#define TAM_CHK__DEF_UNSIGNED(suffix, T)                                       \
static inline bool tam_chk_add_##suffix(T a, T b, T *out) {                    \
    if (TAM_CHK__HAS_BUILTIN) {                                                \
        return __builtin_add_overflow(a, b, out);                              \
    }                                                                          \
    T r = (T)(a + b);                                                          \
    *out = r;                                                                  \
    return r < a;                                                              \
}                                                                              \
static inline bool tam_chk_sub_##suffix(T a, T b, T *out) {                    \
    if (TAM_CHK__HAS_BUILTIN) {                                                \
        return __builtin_sub_overflow(a, b, out);                              \
    }                                                                          \
    *out = (T)(a - b);                                                         \
    return a < b;                                                              \
}                                                                              \
static inline bool tam_chk_mul_##suffix(T a, T b, T *out) {                    \
    if (TAM_CHK__HAS_BUILTIN) {                                                \
        return __builtin_mul_overflow(a, b, out);                              \
    }                                                                          \
    T r = (T)(a * b);                                                          \
    *out = r;                                                                  \
    return a != 0 && r / a != b;                                               \
}

#define TAM_CHK__DEF_SIGNED(suffix, T, UT, TMIN, TMAX)                         \
static inline bool tam_chk_add_##suffix(T a, T b, T *out) {                    \
    if (TAM_CHK__HAS_BUILTIN) {                                                \
        return __builtin_add_overflow(a, b, out);                              \
    }                                                                          \
    bool ov = (b > 0 && a > (TMAX) - b) || (b < 0 && a < (TMIN) - b);          \
    *out = ov ? (T)((UT)a + (UT)b) : (T)(a + b);                               \
    return ov;                                                                 \
}                                                                              \
static inline bool tam_chk_sub_##suffix(T a, T b, T *out) {                    \
    if (TAM_CHK__HAS_BUILTIN) {                                                \
        return __builtin_sub_overflow(a, b, out);                              \
    }                                                                          \
    bool ov = (b < 0 && a > (TMAX) + b) || (b > 0 && a < (TMIN) + b);          \
    *out = ov ? (T)((UT)a - (UT)b) : (T)(a - b);                               \
    return ov;                                                                 \
}                                                                              \
static inline bool tam_chk_mul_##suffix(T a, T b, T *out) {                    \
    if (TAM_CHK__HAS_BUILTIN) {                                                \
        return __builtin_mul_overflow(a, b, out);                              \
    }                                                                          \
    bool ov = false;                                                           \
    if (a > 0) {                                                               \
        if (b > 0) ov = a > (TMAX) / b;                                        \
        else if (b < 0) ov = b < (TMIN) / a;                                   \
    } else if (a < 0) {                                                        \
        if (b > 0) ov = a < (TMIN) / b;                                        \
        else if (b < 0) ov = a < (TMAX) / b;                                   \
    }                                                                          \
    *out = ov ? (T)((UT)a * (UT)b) : (T)(a * b);                               \
    return ov;                                                                 \
}

#if TAM_CHK__HAS_BUILTIN
/* Builtins are already active in the branches above; keep the fallback
 * branches compile-clean without referencing __builtin_* when disabled. */
#else
#undef TAM_CHK__DEF_UNSIGNED
#undef TAM_CHK__DEF_SIGNED

#define TAM_CHK__DEF_UNSIGNED(suffix, T)                                       \
static inline bool tam_chk_add_##suffix(T a, T b, T *out) {                    \
    T r = (T)(a + b);                                                          \
    *out = r;                                                                  \
    return r < a;                                                              \
}                                                                              \
static inline bool tam_chk_sub_##suffix(T a, T b, T *out) {                    \
    *out = (T)(a - b);                                                         \
    return a < b;                                                              \
}                                                                              \
static inline bool tam_chk_mul_##suffix(T a, T b, T *out) {                    \
    T r = (T)(a * b);                                                          \
    *out = r;                                                                  \
    return a != 0 && r / a != b;                                               \
}

#define TAM_CHK__DEF_SIGNED(suffix, T, UT, TMIN, TMAX)                         \
static inline bool tam_chk_add_##suffix(T a, T b, T *out) {                    \
    bool ov = (b > 0 && a > (TMAX) - b) || (b < 0 && a < (TMIN) - b);          \
    *out = ov ? (T)((UT)a + (UT)b) : (T)(a + b);                               \
    return ov;                                                                 \
}                                                                              \
static inline bool tam_chk_sub_##suffix(T a, T b, T *out) {                    \
    bool ov = (b < 0 && a > (TMAX) + b) || (b > 0 && a < (TMIN) + b);          \
    *out = ov ? (T)((UT)a - (UT)b) : (T)(a - b);                               \
    return ov;                                                                 \
}                                                                              \
static inline bool tam_chk_mul_##suffix(T a, T b, T *out) {                    \
    bool ov = false;                                                           \
    if (a > 0) {                                                               \
        if (b > 0) ov = a > (TMAX) / b;                                        \
        else if (b < 0) ov = b < (TMIN) / a;                                   \
    } else if (a < 0) {                                                        \
        if (b > 0) ov = a < (TMIN) / b;                                        \
        else if (b < 0) ov = a < (TMAX) / b;                                   \
    }                                                                          \
    *out = ov ? (T)((UT)a * (UT)b) : (T)(a * b);                               \
    return ov;                                                                 \
}
#endif

/* Public typed inline helpers. */
TAM_CHK__DEF_UNSIGNED(size, size_t)
TAM_CHK__DEF_UNSIGNED(u32,  uint32_t)
TAM_CHK__DEF_UNSIGNED(u64,  uint64_t)
TAM_CHK__DEF_SIGNED(i32, int32_t, uint32_t, INT32_MIN, INT32_MAX)
TAM_CHK__DEF_SIGNED(i64, int64_t, uint64_t, INT64_MIN, INT64_MAX)

/* Fundamental-type helpers for _Generic dispatch in the portable fallback. */
TAM_CHK__DEF_SIGNED(_int,   int,       unsigned int,       INT_MIN,   INT_MAX)
TAM_CHK__DEF_UNSIGNED(_uint, unsigned int)
TAM_CHK__DEF_SIGNED(_long,  long,      unsigned long,      LONG_MIN,  LONG_MAX)
TAM_CHK__DEF_UNSIGNED(_ulong, unsigned long)
TAM_CHK__DEF_SIGNED(_llong, long long, unsigned long long, LLONG_MIN, LLONG_MAX)
TAM_CHK__DEF_UNSIGNED(_ullong, unsigned long long)

#undef TAM_CHK__DEF_UNSIGNED
#undef TAM_CHK__DEF_SIGNED

/* Type-generic checked arithmetic: returns true on overflow and writes the
 * wrapped result to *out; returns false when exact. */
#if TAM_CHK__HAS_BUILTIN
#define tam_add_overflow(a, b, out) __builtin_add_overflow((a), (b), (out))
#define tam_sub_overflow(a, b, out) __builtin_sub_overflow((a), (b), (out))
#define tam_mul_overflow(a, b, out) __builtin_mul_overflow((a), (b), (out))
#elif !defined(__cplusplus)
#define tam_add_overflow(a, b, out) _Generic((out), \
    int *:                tam_chk_add__int,         \
    unsigned int *:       tam_chk_add__uint,        \
    long *:               tam_chk_add__long,        \
    unsigned long *:      tam_chk_add__ulong,       \
    long long *:          tam_chk_add__llong,       \
    unsigned long long *: tam_chk_add__ullong       \
)((a), (b), (out))

#define tam_sub_overflow(a, b, out) _Generic((out), \
    int *:                tam_chk_sub__int,         \
    unsigned int *:       tam_chk_sub__uint,        \
    long *:               tam_chk_sub__long,        \
    unsigned long *:      tam_chk_sub__ulong,       \
    long long *:          tam_chk_sub__llong,       \
    unsigned long long *: tam_chk_sub__ullong       \
)((a), (b), (out))

#define tam_mul_overflow(a, b, out) _Generic((out), \
    int *:                tam_chk_mul__int,         \
    unsigned int *:       tam_chk_mul__uint,        \
    long *:               tam_chk_mul__long,        \
    unsigned long *:      tam_chk_mul__ulong,       \
    long long *:          tam_chk_mul__llong,       \
    unsigned long long *: tam_chk_mul__ullong       \
)((a), (b), (out))
#endif

/* ========================================================================= */
/* Saturating Allocation-Size Helpers (return SIZE_MAX on overflow)          */
/* ========================================================================= */

static inline size_t tam_size_add(size_t a, size_t b) {
    size_t r;
    return tam_chk_add_size(a, b, &r) ? SIZE_MAX : r;
}

static inline size_t tam_size_mul(size_t a, size_t b) {
    size_t r;
    return tam_chk_mul_size(a, b, &r) ? SIZE_MAX : r;
}

/* Size of a struct with a trailing flexible array member of `count` elements,
 * saturating to SIZE_MAX on overflow. `p` is only used inside sizeof. */
#define tam_struct_size(p, member, count) \
    tam_size_add(sizeof(*(p)), tam_size_mul(sizeof((p)->member[0]), (size_t)(count)))

/* ========================================================================= */
/* Compile-Time Array Length (rejects pointers under GCC and Clang)          */
/* ========================================================================= */

#if (defined(__GNUC__) || defined(__clang__)) && !defined(__cplusplus)
#define TAM_ARRAY_LEN(a)                                                       \
    (sizeof(a) / sizeof((a)[0]) +                                              \
     0 * sizeof(struct {                                                       \
         _Static_assert(                                                       \
             !__builtin_types_compatible_p(__typeof__(a), __typeof__(&(a)[0])), \
             "TAM_ARRAY_LEN requires an array, not a pointer");                \
         char tam_array_len_ok;                                                \
     }))
#else
#define TAM_ARRAY_LEN(a) (sizeof(a) / sizeof((a)[0]))
#endif

/* ========================================================================= */
/* Safe Reallocation, Memory Hygiene, and OS Randomness                      */
/* ========================================================================= */

/* Overflow-checked array reallocation. On multiplication overflow or out of
 * memory, returns NULL with errno ENOMEM and leaves `ptr` untouched. When
 * `nmemb == 0` or `size == 0`, allocates 1 byte so glibc and musl behave
 * identically and always return a free()-able non-NULL pointer. */
void *tam_reallocarray(void *ptr, size_t nmemb, size_t size);

/* Zero `len` bytes at `ptr` in a way the compiler will not optimize away.
 * Safe when `ptr == NULL` or `len == 0`. */
void tam_memzero(void *ptr, size_t len);

/* Constant-time byte comparison of `len` bytes. Returns true if equal (or if
 * `len == 0`), false if unequal or if either pointer is NULL with `len > 0`. */
bool tam_timingsafe_eq(const void *a, const void *b, size_t len);

/* Fill `buf` with `len` cryptographically random bytes from Linux
 * getrandom(2), retrying on EINTR and short reads. Returns 0 on success;
 * on failure wipes any partial bytes written, sets errno, and returns -1
 * (never silently falls back to /dev/urandom). */
int tam_random_bytes(void *buf, size_t len);

#ifdef __cplusplus
}
#endif

#endif /* TAM_CHK_H */
