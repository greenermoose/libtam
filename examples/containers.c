/* Small, self-contained demonstration of the libtam container helpers.
 * Build with: cc -std=c17 -D_GNU_SOURCE -D_FILE_OFFSET_BITS=64 \
 *                 -Iinclude examples/containers.c libtam.a -o containers
 * The JSON is a fixed literal; no files, network, or subprocesses are used. */
#include <tam.h>

#include <stdio.h>

int main(void)
{
    tam_arena_t *arena = NULL;
    tam_map_t *map = NULL;
    tam_vec_t values = TAM_VEC_INIT(int64_t);
    tam_sv_t name = TAM_SV_EMPTY;
    int rc = 1;

    arena = tam_arena_new(0);
    if (!arena)
        goto done;

    char *tag = tam_arena_strdup(arena, "containers");
    if (!tag)
        goto done;
    printf("arena: %s\n", tag);

    /* tam_json is a pull reader over a bounded, in-memory buffer. */
    const char doc[] = "{\"name\":\"tam\",\"values\":[1,2,3]}";
    tam_json_t j;
    if (tam_json_init(&j, doc, sizeof doc - 1, NULL) != 0)
        goto done;

    int64_t sum = 0;
    for (tam_json_type_t t = tam_json_next(&j); t != TAM_JSON_END;
         t = tam_json_next(&j)) {
        if (t == TAM_JSON_ERROR)
            goto done;
        if (t == TAM_JSON_KEY && tam_json_string_eq_cstr(&j, "name")) {
            if (tam_json_string_arena(&j, arena, &name) != 0)
                goto done;
        } else if (t == TAM_JSON_NUMBER) {
            int64_t v = 0;
            if (tam_json_i64(&j, &v) != 0)
                goto done;
            if (TAM_VEC_PUSH(&values, int64_t, v) != 0)
                goto done;
            sum += v;
        }
    }
    if (name.len == 0)
        goto done;
    printf("name: " TAM_SV_FMT "\n", TAM_SV_ARG(name));

    /* tam_vec owns a growable array; the typed macros keep accesses checked. */
    int64_t *items = TAM_VEC_DATA(&values, int64_t);
    printf("values: %zu", values.len);
    for (size_t i = 0; i < values.len; i++)
        printf(" %lld", (long long)items[i]);
    putchar('\n');

    /* tam_map copies its keys; values here point at local variables. */
    map = tam_map_new(0);
    if (!map)
        goto done;
    if (tam_map_put_cstr(map, "count", &values.len, NULL) != 1)
        goto done;
    if (tam_map_put_cstr(map, "sum", &sum, NULL) != 1)
        goto done;

    tam_map_iter_t it = TAM_MAP_ITER_INIT;
    tam_sv_t key = TAM_SV_EMPTY;
    void *val = NULL;
    while (tam_map_next(map, &it, &key, &val)) {
        printf("map: " TAM_SV_FMT "=", TAM_SV_ARG(key));
        if (tam_sv_eq_cstr(key, "sum"))
            printf("%lld\n", (long long)sum);
        else
            printf("%zu\n", *(size_t *)val);
    }

    rc = 0;
done:
    tam_map_free(map);
    tam_vec_free(&values);
    tam_arena_free(arena);
    return rc;
}
