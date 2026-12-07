#include "tam_kms.h"
#include <stdio.h>
#include <string.h>

static enum tam_kms_result solve_fail(struct tam_kms_error *err,
    enum tam_kms_result code, uint32_t obj_id, const char *msg)
{
    if (err) {
        err->code = code;
        err->system_errno = 0;
        err->object_id = obj_id;
        if (msg) {
            snprintf(err->message, sizeof(err->message), "%s", msg);
        } else {
            err->message[0] = '\0';
        }
    }
    return code;
}

static const struct tam_kms_connector *find_connector(
    const struct tam_kms_snapshot *snap, uint32_t id)
{
    for (size_t i = 0; i < snap->connector_count; ++i)
        if (snap->connectors[i].id == id) return &snap->connectors[i];
    return NULL;
}

static int find_crtc_index(const struct tam_kms_snapshot *snap, uint32_t crtc_id)
{
    if (crtc_id == 0) return -1;
    for (size_t i = 0; i < snap->crtc_count; ++i)
        if (snap->crtcs[i].id == crtc_id) return (int)i;
    return -1;
}

/* Assign a unique PRIMARY plane to each chosen CRTC via augmenting paths. */
static bool plane_augment(const struct tam_kms_snapshot *snap,
    size_t slot, const uint32_t *slot_crtc_idx,
    int *plane_owner, bool *visited, bool ignore_history)
{
    uint32_t cbit = UINT32_C(1) << slot_crtc_idx[slot];
    uint32_t crtc_id = snap->crtcs[slot_crtc_idx[slot]].id;

    /* Two passes: prefer a primary plane already on crtc_id, then any compatible one. */
    for (int pass = (ignore_history ? 1 : 0); pass < 2; ++pass) {
        for (size_t p = 0; p < snap->plane_count; ++p) {
            const struct tam_kms_plane *pl = &snap->planes[p];
            if (pl->type != TAM_KMS_PLANE_PRIMARY) continue;
            if ((pl->possible_crtcs & cbit) == 0) continue;
            if (pass == 0 && pl->crtc_id != crtc_id) continue;
            if (visited[p]) continue;
            visited[p] = true;
            if (plane_owner[p] < 0 ||
                plane_augment(snap, (size_t)plane_owner[p], slot_crtc_idx,
                    plane_owner, visited, ignore_history)) {
                plane_owner[p] = (int)slot;
                return true;
            }
        }
    }
    return false;
}

static bool assign_primary_planes(const struct tam_kms_snapshot *snap,
    size_t count, const uint32_t *slot_crtc_idx,
    uint32_t *out_plane_ids, bool ignore_history)
{
    int plane_owner[TAM_KMS_MAX_PLANES];
    for (size_t p = 0; p < snap->plane_count; ++p) plane_owner[p] = -1;

    for (size_t s = 0; s < count; ++s) {
        bool visited[TAM_KMS_MAX_PLANES] = {0};
        if (!plane_augment(snap, s, slot_crtc_idx, plane_owner, visited, ignore_history))
            return false;
    }

    for (size_t s = 0; s < count; ++s) out_plane_ids[s] = 0;
    for (size_t p = 0; p < snap->plane_count; ++p) {
        if (plane_owner[p] >= 0)
            out_plane_ids[plane_owner[p]] = snap->planes[p].id;
    }
    return true;
}

struct solve_ctx {
    const struct tam_kms_snapshot *snap;
    size_t n;
    uint32_t avail_mask[TAM_KMS_MAX_CONNECTORS];
    int pref_kernel[TAM_KMS_MAX_CONNECTORS];
    int pref_prev[TAM_KMS_MAX_CONNECTORS];
    bool ignore_history;

    int cur_assign[TAM_KMS_MAX_CONNECTORS];
    int best_assign[TAM_KMS_MAX_CONNECTORS];
    size_t best_count;
    int best_score;
};

static int popcount32(uint32_t x)
{
    int c = 0;
    while (x) {
        x &= x - 1u;
        ++c;
    }
    return c;
}

static void backtrack(struct solve_ctx *ctx, size_t idx, uint32_t used_crtcs,
    size_t assigned_so_far, int score)
{
    /* Upper bound pruning: even if every remaining connector gets assigned,
     * can we beat best_count (or tie best_count with higher preference score)? */
    size_t remaining = ctx->n - idx;
    if (assigned_so_far + remaining < ctx->best_count) return;
    if (assigned_so_far + remaining == ctx->best_count &&
        score + (int)remaining * 4 <= ctx->best_score)
        return;

    if (idx == ctx->n) {
        if (assigned_so_far > ctx->best_count ||
            (assigned_so_far == ctx->best_count && score > ctx->best_score)) {
            /* Verify that this CRTC set has a valid primary plane matching. */
            uint32_t crtc_idxs[TAM_KMS_MAX_CONNECTORS];
            uint32_t dummy_planes[TAM_KMS_MAX_CONNECTORS];
            size_t k = 0;
            for (size_t i = 0; i < ctx->n; ++i)
                if (ctx->cur_assign[i] >= 0) crtc_idxs[k++] = (uint32_t)ctx->cur_assign[i];
            if (assign_primary_planes(ctx->snap, k, crtc_idxs, dummy_planes, ctx->ignore_history)) {
                ctx->best_count = assigned_so_far;
                ctx->best_score = score;
                memcpy(ctx->best_assign, ctx->cur_assign, ctx->n * sizeof(int));
            }
        }
        return;
    }

    uint32_t free_mask = ctx->avail_mask[idx] & ~used_crtcs;
    /* Try candidate CRTCs in R3 preference order:
     * 1) kernel current CRTC (+4)
     * 2) previous CRTC (+2)
     * 3) remaining CRTCs in ascending stable index order (+0) */
    int order[TAM_KMS_MAX_CRTCS];
    int order_bonus[TAM_KMS_MAX_CRTCS];
    size_t oc = 0;
    uint32_t added = 0;

    if (!ctx->ignore_history && ctx->pref_kernel[idx] >= 0) {
        uint32_t bit = UINT32_C(1) << ctx->pref_kernel[idx];
        if (free_mask & bit) {
            order[oc] = ctx->pref_kernel[idx];
            order_bonus[oc] = 4;
            ++oc;
            added |= bit;
        }
    }
    if (!ctx->ignore_history && ctx->pref_prev[idx] >= 0) {
        uint32_t bit = UINT32_C(1) << ctx->pref_prev[idx];
        if ((free_mask & bit) && !(added & bit)) {
            order[oc] = ctx->pref_prev[idx];
            order_bonus[oc] = 2;
            ++oc;
            added |= bit;
        }
    }
    for (size_t c = 0; c < ctx->snap->crtc_count; ++c) {
        uint32_t bit = UINT32_C(1) << c;
        if ((free_mask & bit) && !(added & bit)) {
            order[oc] = (int)c;
            order_bonus[oc] = 0;
            ++oc;
        }
    }

    for (size_t k = 0; k < oc; ++k) {
        int c = order[k];
        ctx->cur_assign[idx] = c;
        backtrack(ctx, idx + 1, used_crtcs | (UINT32_C(1) << c),
            assigned_so_far + 1, score + order_bonus[k]);
    }

    /* Also consider leaving this connector unassigned if needed to maximize count
     * or when no candidate CRTC was available. */
    if (oc == 0 || assigned_so_far + remaining - 1 >= ctx->best_count) {
        ctx->cur_assign[idx] = -1;
        backtrack(ctx, idx + 1, used_crtcs, assigned_so_far, score);
    }
}

enum tam_kms_result tam_kms_solve_routing(const struct tam_kms_snapshot *snap,
    const struct tam_kms_desired_output *desired, size_t desired_count,
    unsigned int flags, struct tam_kms_routing *out, struct tam_kms_error *err)
{
    struct tam_kms_error local_err;
    if (!err) err = &local_err;
    memset(err, 0, sizeof(*err));
    if (out) memset(out, 0, sizeof(*out));

    if (!snap || !out || (desired_count > 0 && !desired))
        return solve_fail(err, TAM_KMS_INVALID, 0, "Invalid routing solver arguments");
    if (desired_count > TAM_KMS_MAX_CONNECTORS ||
        snap->connector_count > TAM_KMS_MAX_CONNECTORS ||
        snap->crtc_count > TAM_KMS_MAX_CRTCS ||
        snap->plane_count > TAM_KMS_MAX_PLANES)
        return solve_fail(err, TAM_KMS_LIMIT, 0, "KMS topology exceeds solver limits");

    for (size_t i = 0; i < desired_count; ++i) {
        if (desired[i].connector_id == 0)
            return solve_fail(err, TAM_KMS_INVALID, 0, "Zero connector_id in desired outputs");
        for (size_t j = i + 1; j < desired_count; ++j) {
            if (desired[i].connector_id == desired[j].connector_id)
                return solve_fail(err, TAM_KMS_INVALID, desired[i].connector_id,
                    "Duplicate connector_id in desired outputs");
        }
    }

    if (desired_count == 0) return TAM_KMS_OK;

    /* Compute mask of CRTCs that have at least one compatible PRIMARY plane. */
    uint32_t valid_crtc_mask = 0;
    for (size_t c = 0; c < snap->crtc_count; ++c) {
        uint32_t bit = UINT32_C(1) << c;
        for (size_t p = 0; p < snap->plane_count; ++p) {
            if (snap->planes[p].type == TAM_KMS_PLANE_PRIMARY &&
                (snap->planes[p].possible_crtcs & bit) != 0) {
                valid_crtc_mask |= bit;
                break;
            }
        }
    }

    /* Partition desired outputs into assignable candidates and immediate failures. */
    size_t cand_orig[TAM_KMS_MAX_CONNECTORS];
    struct solve_ctx ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.snap = snap;
    ctx.ignore_history = (flags & TAM_KMS_SOLVE_IGNORE_HISTORY) != 0;
    ctx.best_score = -1;

    bool immediately_failed[TAM_KMS_MAX_CONNECTORS] = {0};
    for (size_t i = 0; i < desired_count; ++i) {
        const struct tam_kms_connector *conn = find_connector(snap, desired[i].connector_id);
        if (!conn || conn->connection != TAM_KMS_CONN_CONNECTED) {
            immediately_failed[i] = true;
            continue;
        }
        uint32_t mask = conn->possible_crtcs & valid_crtc_mask;
        if (mask == 0) {
            immediately_failed[i] = true;
            continue;
        }
        size_t idx = ctx.n++;
        cand_orig[idx] = i;
        ctx.avail_mask[idx] = mask;
        ctx.pref_kernel[idx] = find_crtc_index(snap, conn->crtc_id);
        ctx.pref_prev[idx] = find_crtc_index(snap, desired[i].prev_crtc_id);
        ctx.cur_assign[idx] = -1;
        ctx.best_assign[idx] = -1;
    }

    /* Sort candidates in place by ascending popcount (most constrained first)
     * for fast backtracking, preserving desired order on ties. */
    for (size_t i = 1; i < ctx.n; ++i) {
        size_t key_orig = cand_orig[i];
        uint32_t key_mask = ctx.avail_mask[i];
        int key_kern = ctx.pref_kernel[i];
        int key_prev = ctx.pref_prev[i];
        int key_pc = popcount32(key_mask);
        size_t j = i;
        while (j > 0 && popcount32(ctx.avail_mask[j - 1]) > key_pc) {
            cand_orig[j] = cand_orig[j - 1];
            ctx.avail_mask[j] = ctx.avail_mask[j - 1];
            ctx.pref_kernel[j] = ctx.pref_kernel[j - 1];
            ctx.pref_prev[j] = ctx.pref_prev[j - 1];
            --j;
        }
        cand_orig[j] = key_orig;
        ctx.avail_mask[j] = key_mask;
        ctx.pref_kernel[j] = key_kern;
        ctx.pref_prev[j] = key_prev;
    }

    backtrack(&ctx, 0, 0, 0, 0);

    /* Map back to original desired[] order. */
    int final_crtc[TAM_KMS_MAX_CONNECTORS];
    for (size_t i = 0; i < desired_count; ++i) final_crtc[i] = -1;
    for (size_t i = 0; i < ctx.n; ++i) {
        if (ctx.best_assign[i] >= 0)
            final_crtc[cand_orig[i]] = ctx.best_assign[i];
    }

    uint32_t assigned_crtc_idxs[TAM_KMS_MAX_CONNECTORS];
    uint32_t assigned_planes[TAM_KMS_MAX_CONNECTORS];
    size_t route_orig[TAM_KMS_MAX_CONNECTORS];
    size_t rc_count = 0;

    for (size_t i = 0; i < desired_count; ++i) {
        if (!immediately_failed[i] && final_crtc[i] >= 0) {
            assigned_crtc_idxs[rc_count] = (uint32_t)final_crtc[i];
            route_orig[rc_count] = i;
            ++rc_count;
        } else {
            out->unassigned_connectors[out->unassigned_count++] = desired[i].connector_id;
        }
    }

    if (rc_count > 0) {
        if (!assign_primary_planes(snap, rc_count, assigned_crtc_idxs,
                assigned_planes, ctx.ignore_history)) {
            return solve_fail(err, TAM_KMS_NO_CRTC, desired[route_orig[0]].connector_id,
                "Failed to assign primary planes to solved CRTCs");
        }
    }

    /* Assign optional unique CURSOR planes. */
    bool used_cursor[TAM_KMS_MAX_PLANES] = {0};
    out->count = rc_count;
    for (size_t i = 0; i < rc_count; ++i) {
        uint32_t cidx = assigned_crtc_idxs[i];
        uint32_t cbit = UINT32_C(1) << cidx;
        uint32_t cursor_id = 0;
        for (size_t p = 0; p < snap->plane_count; ++p) {
            if (!used_cursor[p] &&
                snap->planes[p].type == TAM_KMS_PLANE_CURSOR &&
                (snap->planes[p].possible_crtcs & cbit) != 0) {
                used_cursor[p] = true;
                cursor_id = snap->planes[p].id;
                break;
            }
        }
        out->routes[i].connector_id = desired[route_orig[i]].connector_id;
        out->routes[i].crtc_id = snap->crtcs[cidx].id;
        out->routes[i].crtc_index = cidx;
        out->routes[i].primary_plane_id = assigned_planes[i];
        out->routes[i].cursor_plane_id = cursor_id;
    }

    if (out->unassigned_count > 0) {
        return solve_fail(err, TAM_KMS_NO_CRTC, out->unassigned_connectors[0],
            "One or more desired connectors could not be assigned a CRTC");
    }
    return TAM_KMS_OK;
}
