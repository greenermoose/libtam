#include "tam_map.h"
#include "tam_chk.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>

#define TAM_MAP_MIN_CAP 8u

typedef struct {
    uint64_t hash;
    char    *key;     /* owned NUL-terminated copy; NULL means empty slot */
    size_t   key_len;
    void    *val;
} tam_map_slot_t;

struct tam_map {
    tam_map_slot_t *slots;
    size_t          len;
    size_t          cap;  /* 0 (lazy) or power of two >= TAM_MAP_MIN_CAP */
    uint64_t        k0;
    uint64_t        k1;
};

/* --- SipHash-1-3 -------------------------------------------------------- */

static inline uint64_t rotl64(uint64_t x, unsigned b) {
    return (x << b) | (x >> (64u - b));
}

static inline uint64_t load_le64(const unsigned char *p) {
    return ((uint64_t)p[0])       | ((uint64_t)p[1] << 8)  |
           ((uint64_t)p[2] << 16) | ((uint64_t)p[3] << 24) |
           ((uint64_t)p[4] << 32) | ((uint64_t)p[5] << 40) |
           ((uint64_t)p[6] << 48) | ((uint64_t)p[7] << 56);
}

#define SIPROUND()            \
    do {                      \
        v0 += v1;             \
        v1 = rotl64(v1, 13);  \
        v1 ^= v0;             \
        v0 = rotl64(v0, 32);  \
        v2 += v3;             \
        v3 = rotl64(v3, 16);  \
        v3 ^= v2;             \
        v0 += v3;             \
        v3 = rotl64(v3, 21);  \
        v3 ^= v0;             \
        v2 += v1;             \
        v1 = rotl64(v1, 17);  \
        v1 ^= v2;             \
        v2 = rotl64(v2, 32);  \
    } while (0)

uint64_t tam_siphash13(const void *data, size_t len, uint64_t k0, uint64_t k1) {
    uint64_t v0 = 0x736f6d6570736575ULL ^ k0;
    uint64_t v1 = 0x646f72616e646f6dULL ^ k1;
    uint64_t v2 = 0x6c7967656e657261ULL ^ k0;
    uint64_t v3 = 0x7465646279746573ULL ^ k1;

    if (!data) len = 0u;
    const unsigned char *in = (const unsigned char *)data;
    size_t blocks = len / 8u;
    for (size_t i = 0u; i < blocks; i++) {
        uint64_t m = load_le64(in);
        in += 8;
        v3 ^= m;
        SIPROUND();
        v0 ^= m;
    }

    uint64_t b = ((uint64_t)(len & 0xffu)) << 56;
    size_t rem = len & 7u;
    for (size_t i = 0u; i < rem; i++) {
        b |= ((uint64_t)in[i]) << (8u * i);
    }

    v3 ^= b;
    SIPROUND();
    v0 ^= b;

    v2 ^= 0xffu;
    SIPROUND();
    SIPROUND();
    SIPROUND();

    return v0 ^ v1 ^ v2 ^ v3;
}

/* --- Internal helpers --------------------------------------------------- */

static size_t map_max_load(size_t cap) {
    /* cap is 0 or a power of two >= 8, so cap / 4 is exact. */
    return (cap / 4u) * 3u;
}

/* Compute smallest power-of-two capacity >= TAM_MAP_MIN_CAP that holds
 * `min_entries` at <= 75% load. Returns 0 on overflow. */
static size_t map_cap_for_entries(size_t min_entries) {
    size_t cap = TAM_MAP_MIN_CAP;
    while (map_max_load(cap) < min_entries) {
        size_t next = 0u;
        if (tam_chk_mul_size(cap, 2u, &next)) return 0u;
        cap = next;
    }
    size_t bytes = 0u;
    if (tam_chk_mul_size(cap, sizeof(tam_map_slot_t), &bytes)) return 0u;
    return cap;
}

static int map_rehash(tam_map_t *m, size_t new_cap) {
    size_t bytes = 0u;
    if (tam_chk_mul_size(new_cap, sizeof(tam_map_slot_t), &bytes)) {
        errno = ENOMEM;
        return -1;
    }
    tam_map_slot_t *ns = calloc(new_cap, sizeof(tam_map_slot_t));
    if (!ns) {
        errno = ENOMEM;
        return -1;
    }

    size_t mask = new_cap - 1u;
    for (size_t i = 0u; i < m->cap; i++) {
        if (!m->slots[i].key) continue;
        size_t idx = (size_t)(m->slots[i].hash & mask);
        while (ns[idx].key) {
            idx = (idx + 1u) & mask;
        }
        ns[idx] = m->slots[i];
    }

    free(m->slots);
    m->slots = ns;
    m->cap = new_cap;
    return 0;
}

static bool slot_matches(const tam_map_slot_t *s, uint64_t hash, tam_sv_t key) {
    if (s->hash != hash || s->key_len != key.len) return false;
    if (key.len == 0u) return true;
    return memcmp(s->key, key.ptr, key.len) == 0;
}

/* --- Public API --------------------------------------------------------- */

tam_map_t *tam_map_new_seeded(size_t initial_cap, uint64_t k0, uint64_t k1) {
    size_t cap = 0u;
    if (initial_cap > 0u) {
        cap = map_cap_for_entries(initial_cap);
        if (cap == 0u) {
            errno = ENOMEM;
            return NULL;
        }
    }

    tam_map_t *m = calloc(1u, sizeof(*m));
    if (!m) {
        errno = ENOMEM;
        return NULL;
    }
    m->k0 = k0;
    m->k1 = k1;

    if (cap > 0u) {
        if (map_rehash(m, cap) < 0) {
            int saved = errno;
            free(m);
            errno = saved;
            return NULL;
        }
    }
    return m;
}

tam_map_t *tam_map_new(size_t initial_cap) {
    unsigned char seed[16];
    if (tam_random_bytes(seed, sizeof(seed)) < 0) {
        return NULL;
    }
    uint64_t k0 = load_le64(seed);
    uint64_t k1 = load_le64(seed + 8);
    tam_memzero(seed, sizeof(seed));
    return tam_map_new_seeded(initial_cap, k0, k1);
}

void tam_map_free(tam_map_t *m) {
    if (!m) return;
    for (size_t i = 0u; i < m->cap; i++) {
        free(m->slots[i].key);
    }
    free(m->slots);
    free(m);
}

void tam_map_clear(tam_map_t *m) {
    if (!m) return;
    for (size_t i = 0u; i < m->cap; i++) {
        free(m->slots[i].key);
    }
    if (m->slots && m->cap > 0u) {
        memset(m->slots, 0, m->cap * sizeof(tam_map_slot_t));
    }
    m->len = 0u;
}

size_t tam_map_len(const tam_map_t *m) {
    return m ? m->len : 0u;
}

size_t tam_map_cap(const tam_map_t *m) {
    return m ? m->cap : 0u;
}

int tam_map_reserve(tam_map_t *m, size_t min_entries) {
    if (!m) {
        errno = EINVAL;
        return -1;
    }
    if (min_entries == 0u || min_entries <= map_max_load(m->cap)) {
        return 0;
    }
    size_t new_cap = map_cap_for_entries(min_entries);
    if (new_cap == 0u) {
        errno = ENOMEM;
        return -1;
    }
    return map_rehash(m, new_cap);
}

int tam_map_put(tam_map_t *m, tam_sv_t key, void *val, void **out_prev) {
    if (!m || (key.len > 0u && !key.ptr)) {
        errno = EINVAL;
        return -1;
    }

    uint64_t hash = tam_siphash13(key.ptr, key.len, m->k0, m->k1);

    /* Fast path: check if key already exists (zero allocations). */
    if (m->cap > 0u) {
        size_t mask = m->cap - 1u;
        size_t idx = (size_t)(hash & mask);
        while (m->slots[idx].key) {
            if (slot_matches(&m->slots[idx], hash, key)) {
                if (out_prev) *out_prev = m->slots[idx].val;
                m->slots[idx].val = val;
                return 0;
            }
            idx = (idx + 1u) & mask;
        }
    }

    /* New key: copy key first so resize failure leaves map untouched. */
    size_t alloc_len = 0u;
    if (tam_chk_add_size(key.len, 1u, &alloc_len)) {
        errno = ENOMEM;
        return -1;
    }
    char *key_copy = malloc(alloc_len);
    if (!key_copy) {
        errno = ENOMEM;
        return -1;
    }
    if (key.len > 0u) {
        memcpy(key_copy, key.ptr, key.len);
    }
    key_copy[key.len] = '\0';

    if (m->cap == 0u || m->len >= map_max_load(m->cap)) {
        size_t new_cap = TAM_MAP_MIN_CAP;
        if (m->cap > 0u) {
            if (tam_chk_mul_size(m->cap, 2u, &new_cap)) {
                free(key_copy);
                errno = ENOMEM;
                return -1;
            }
        }
        if (map_rehash(m, new_cap) < 0) {
            int saved = errno;
            free(key_copy);
            errno = saved;
            return -1;
        }
    }

    size_t mask = m->cap - 1u;
    size_t idx = (size_t)(hash & mask);
    while (m->slots[idx].key) {
        idx = (idx + 1u) & mask;
    }
    m->slots[idx].hash = hash;
    m->slots[idx].key = key_copy;
    m->slots[idx].key_len = key.len;
    m->slots[idx].val = val;
    m->len++;
    return 1;
}

bool tam_map_get(const tam_map_t *m, tam_sv_t key, void **out_val) {
    if (!m || m->len == 0u || m->cap == 0u || (key.len > 0u && !key.ptr)) {
        return false;
    }
    uint64_t hash = tam_siphash13(key.ptr, key.len, m->k0, m->k1);
    size_t mask = m->cap - 1u;
    size_t idx = (size_t)(hash & mask);
    while (m->slots[idx].key) {
        if (slot_matches(&m->slots[idx], hash, key)) {
            if (out_val) *out_val = m->slots[idx].val;
            return true;
        }
        idx = (idx + 1u) & mask;
    }
    return false;
}

bool tam_map_del(tam_map_t *m, tam_sv_t key, void **out_val) {
    if (!m || m->len == 0u || m->cap == 0u || (key.len > 0u && !key.ptr)) {
        return false;
    }
    uint64_t hash = tam_siphash13(key.ptr, key.len, m->k0, m->k1);
    size_t mask = m->cap - 1u;
    size_t hole = (size_t)(hash & mask);
    while (m->slots[hole].key) {
        if (slot_matches(&m->slots[hole], hash, key)) {
            if (out_val) *out_val = m->slots[hole].val;
            free(m->slots[hole].key);
            m->slots[hole].key = NULL;
            m->slots[hole].key_len = 0u;
            m->slots[hole].val = NULL;
            m->slots[hole].hash = 0u;
            m->len--;

            /* Backward-shift deletion: pull displaced entries toward their
             * home bucket so no tombstones are ever needed. */
            size_t cur = (hole + 1u) & mask;
            while (m->slots[cur].key) {
                size_t home = (size_t)(m->slots[cur].hash & mask);
                if (((hole - home) & mask) < ((cur - home) & mask)) {
                    m->slots[hole] = m->slots[cur];
                    m->slots[cur].key = NULL;
                    m->slots[cur].key_len = 0u;
                    m->slots[cur].val = NULL;
                    m->slots[cur].hash = 0u;
                    hole = cur;
                }
                cur = (cur + 1u) & mask;
            }
            return true;
        }
        hole = (hole + 1u) & mask;
    }
    return false;
}

int tam_map_put_cstr(tam_map_t *m, const char *key, void *val, void **out_prev) {
    if (!key) {
        errno = EINVAL;
        return -1;
    }
    return tam_map_put(m, tam_sv_from_cstr(key), val, out_prev);
}

bool tam_map_get_cstr(const tam_map_t *m, const char *key, void **out_val) {
    if (!key) return false;
    return tam_map_get(m, tam_sv_from_cstr(key), out_val);
}

bool tam_map_del_cstr(tam_map_t *m, const char *key, void **out_val) {
    if (!key) return false;
    return tam_map_del(m, tam_sv_from_cstr(key), out_val);
}

bool tam_map_next(const tam_map_t *m, tam_map_iter_t *it,
                  tam_sv_t *out_key, void **out_val) {
    if (!m || !it) return false;
    while (it->index_ < m->cap) {
        size_t i = it->index_++;
        if (m->slots[i].key) {
            if (out_key) {
                out_key->ptr = m->slots[i].key;
                out_key->len = m->slots[i].key_len;
            }
            if (out_val) {
                *out_val = m->slots[i].val;
            }
            return true;
        }
    }
    return false;
}
