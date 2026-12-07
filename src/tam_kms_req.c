#include "tam_kms.h"
#include <stdio.h>
#include <string.h>

static enum tam_kms_result req_fail(struct tam_kms_error *err,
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

static enum tam_kms_result emit(struct tam_kms_request *req,
    uint32_t obj_id, uint32_t prop_id, uint64_t value,
    struct tam_kms_error *err)
{
    if (prop_id == 0)
        return req_fail(err, TAM_KMS_UNSUPPORTED, obj_id,
            "Missing required DRM property ID");
    if (req->count >= TAM_KMS_MAX_PROPS)
        return req_fail(err, TAM_KMS_LIMIT, obj_id,
            "Atomic request exceeds TAM_KMS_MAX_PROPS");
    req->entries[req->count].obj_id = obj_id;
    req->entries[req->count].prop_id = prop_id;
    req->entries[req->count].value = value;
    req->count++;
    return TAM_KMS_OK;
}

static const struct tam_kms_output_config *find_by_conn(
    const struct tam_kms_output_config *outputs, size_t count, uint32_t id)
{
    for (size_t i = 0; i < count; ++i)
        if (outputs[i].connector_id == id) return &outputs[i];
    return NULL;
}

static const struct tam_kms_output_config *find_by_crtc(
    const struct tam_kms_output_config *outputs, size_t count, uint32_t id)
{
    for (size_t i = 0; i < count; ++i)
        if (outputs[i].crtc_id == id) return &outputs[i];
    return NULL;
}

static const struct tam_kms_output_config *find_by_plane(
    const struct tam_kms_output_config *outputs, size_t count, uint32_t id)
{
    for (size_t i = 0; i < count; ++i)
        if (outputs[i].primary_plane_id == id) return &outputs[i];
    return NULL;
}

static bool has_connector(const struct tam_kms_snapshot *snap, uint32_t id)
{
    for (size_t i = 0; i < snap->connector_count; ++i)
        if (snap->connectors[i].id == id) return true;
    return false;
}

static const struct tam_kms_crtc *find_crtc(const struct tam_kms_snapshot *snap, uint32_t id)
{
    for (size_t i = 0; i < snap->crtc_count; ++i)
        if (snap->crtcs[i].id == id) return &snap->crtcs[i];
    return NULL;
}

static const struct tam_kms_plane *find_plane(const struct tam_kms_snapshot *snap, uint32_t id)
{
    for (size_t i = 0; i < snap->plane_count; ++i)
        if (snap->planes[i].id == id) return &snap->planes[i];
    return NULL;
}

static enum tam_kms_result emit_plane_enable(struct tam_kms_request *req,
    const struct tam_kms_plane *pl, const struct tam_kms_output_config *cfg,
    struct tam_kms_error *err)
{
    enum tam_kms_result rc;
    if ((rc = emit(req, pl->id, pl->props.crtc_id, cfg->crtc_id, err))) return rc;
    if ((rc = emit(req, pl->id, pl->props.fb_id, cfg->fb_id, err))) return rc;
    if ((rc = emit(req, pl->id, pl->props.src_x, 0, err))) return rc;
    if ((rc = emit(req, pl->id, pl->props.src_y, 0, err))) return rc;
    if ((rc = emit(req, pl->id, pl->props.src_w, (uint64_t)cfg->src_w << 16, err))) return rc;
    if ((rc = emit(req, pl->id, pl->props.src_h, (uint64_t)cfg->src_h << 16, err))) return rc;
    if ((rc = emit(req, pl->id, pl->props.crtc_x, (uint64_t)(int64_t)cfg->crtc_x, err))) return rc;
    if ((rc = emit(req, pl->id, pl->props.crtc_y, (uint64_t)(int64_t)cfg->crtc_y, err))) return rc;
    if ((rc = emit(req, pl->id, pl->props.crtc_w, cfg->crtc_w, err))) return rc;
    if ((rc = emit(req, pl->id, pl->props.crtc_h, cfg->crtc_h, err))) return rc;
    return TAM_KMS_OK;
}

enum tam_kms_result tam_kms_build_modeset(const struct tam_kms_snapshot *snap,
    const struct tam_kms_output_config *outputs, size_t output_count,
    struct tam_kms_request *out, struct tam_kms_error *err)
{
    struct tam_kms_error local_err;
    if (!err) err = &local_err;
    memset(err, 0, sizeof(*err));
    if (out) memset(out, 0, sizeof(*out));

    if (!snap || !out || (output_count > 0 && !outputs))
        return req_fail(err, TAM_KMS_INVALID, 0, "Invalid modeset request arguments");

    /* Validate outputs: non-zero IDs, exist in snapshot, and no duplicates. */
    for (size_t i = 0; i < output_count; ++i) {
        const struct tam_kms_output_config *c = &outputs[i];
        if (!c->connector_id || !c->crtc_id || !c->primary_plane_id ||
            !c->mode_blob_id || !c->fb_id || !c->src_w || !c->src_h ||
            !c->crtc_w || !c->crtc_h)
            return req_fail(err, TAM_KMS_INVALID, c->connector_id,
                "Incomplete output configuration for modeset");
        if (!has_connector(snap, c->connector_id))
            return req_fail(err, TAM_KMS_STALE, c->connector_id,
                "Connector not found in KMS snapshot");
        if (!find_crtc(snap, c->crtc_id))
            return req_fail(err, TAM_KMS_STALE, c->crtc_id,
                "CRTC not found in KMS snapshot");
        if (!find_plane(snap, c->primary_plane_id))
            return req_fail(err, TAM_KMS_STALE, c->primary_plane_id,
                "Primary plane not found in KMS snapshot");
        for (size_t j = i + 1; j < output_count; ++j) {
            if (c->connector_id == outputs[j].connector_id ||
                c->crtc_id == outputs[j].crtc_id ||
                c->primary_plane_id == outputs[j].primary_plane_id)
                return req_fail(err, TAM_KMS_INVALID, c->connector_id,
                    "Duplicate connector, CRTC, or plane in modeset");
        }
    }

    out->allow_modeset = true;
    enum tam_kms_result rc;

    /* R2: Name every connector in snap. */
    for (size_t i = 0; i < snap->connector_count; ++i) {
        const struct tam_kms_connector *conn = &snap->connectors[i];
        const struct tam_kms_output_config *cfg = find_by_conn(outputs, output_count, conn->id);
        uint64_t crtc_val = cfg ? cfg->crtc_id : 0;
        if ((rc = emit(out, conn->id, conn->props.crtc_id, crtc_val, err))) return rc;
    }

    /* R2: Name every CRTC in snap; explicitly turn off unused CRTCs. */
    for (size_t i = 0; i < snap->crtc_count; ++i) {
        const struct tam_kms_crtc *crtc = &snap->crtcs[i];
        const struct tam_kms_output_config *cfg = find_by_crtc(outputs, output_count, crtc->id);
        if (cfg) {
            if ((rc = emit(out, crtc->id, crtc->props.active, 1, err))) return rc;
            if ((rc = emit(out, crtc->id, crtc->props.mode_id, cfg->mode_blob_id, err))) return rc;
            if (cfg->has_gamma_lut) {
                if ((rc = emit(out, crtc->id, crtc->props.gamma_lut,
                        cfg->gamma_lut_blob_id, err))) return rc;
            }
        } else {
            if ((rc = emit(out, crtc->id, crtc->props.active, 0, err))) return rc;
            if ((rc = emit(out, crtc->id, crtc->props.mode_id, 0, err))) return rc;
        }
    }

    /* R2: Name every plane in snap; explicitly disable unused planes. */
    for (size_t i = 0; i < snap->plane_count; ++i) {
        const struct tam_kms_plane *pl = &snap->planes[i];
        const struct tam_kms_output_config *cfg = find_by_plane(outputs, output_count, pl->id);
        if (cfg) {
            if ((rc = emit_plane_enable(out, pl, cfg, err))) return rc;
        } else {
            if ((rc = emit(out, pl->id, pl->props.fb_id, 0, err))) return rc;
            if ((rc = emit(out, pl->id, pl->props.crtc_id, 0, err))) return rc;
        }
    }

    return TAM_KMS_OK;
}

enum tam_kms_result tam_kms_build_pageflip(const struct tam_kms_snapshot *snap,
    const struct tam_kms_output_config *output,
    struct tam_kms_request *out, struct tam_kms_error *err)
{
    struct tam_kms_error local_err;
    if (!err) err = &local_err;
    memset(err, 0, sizeof(*err));
    if (out) memset(out, 0, sizeof(*out));

    if (!snap || !output || !out)
        return req_fail(err, TAM_KMS_INVALID, 0, "Invalid pageflip request arguments");
    if (!output->crtc_id || !output->primary_plane_id || !output->fb_id ||
        !output->src_w || !output->src_h || !output->crtc_w || !output->crtc_h)
        return req_fail(err, TAM_KMS_INVALID, output->connector_id,
            "Incomplete output configuration for pageflip");

    const struct tam_kms_crtc *crtc = find_crtc(snap, output->crtc_id);
    if (!crtc)
        return req_fail(err, TAM_KMS_STALE, output->crtc_id, "CRTC not found in KMS snapshot");
    const struct tam_kms_plane *pl = find_plane(snap, output->primary_plane_id);
    if (!pl)
        return req_fail(err, TAM_KMS_STALE, output->primary_plane_id,
            "Primary plane not found in KMS snapshot");

    out->allow_modeset = false;
    enum tam_kms_result rc = emit_plane_enable(out, pl, output, err);
    if (rc) return rc;
    if (output->has_gamma_lut) {
        rc = emit(out, crtc->id, crtc->props.gamma_lut, output->gamma_lut_blob_id, err);
        if (rc) return rc;
    }
    return TAM_KMS_OK;
}
