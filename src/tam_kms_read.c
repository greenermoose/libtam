#include "tam_kms.h"
#include "tam_display.h"
#include <drm/drm.h>
#include <drm/drm_mode.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>

#define KMS_IOCTL_ATTEMPTS 4
#define KMS_MAX_BLOB_BYTES (256u * 1024u)
#define KMS_MAX_OBJ_PROPS  128u
#define KMS_MAX_ENCODERS   32u

struct kms_reader {
    int fd;
    tam_kms_ioctl_fn call;
    void *ctx;
    struct tam_kms_error *err;
};

static enum tam_kms_result kms_fail(struct tam_kms_error *err,
    enum tam_kms_result code, int sys_errno, uint32_t obj_id, const char *msg)
{
    if (err) {
        err->code = code;
        err->system_errno = sys_errno;
        err->object_id = obj_id;
        if (msg) {
            snprintf(err->message, sizeof(err->message), "%s", msg);
        } else {
            err->message[0] = '\0';
        }
    }
    return code;
}

static void sanitize_ascii(char *s, size_t cap)
{
    if (!s || cap == 0) return;
    s[cap - 1] = '\0';
    for (size_t i = 0; s[i]; ++i) {
        unsigned char c = (unsigned char)s[i];
        if (c < 32u || c > 126u) s[i] = '?';
    }
}

static enum tam_kms_result kms_ioctl(struct kms_reader *r, unsigned long req,
    void *arg, uint32_t obj_id, const char *what)
{
    for (int i = 0; i < KMS_IOCTL_ATTEMPTS; ++i) {
        if (r->call(r->ctx, r->fd, req, arg) == 0) return TAM_KMS_OK;
        if (errno != EINTR) break;
    }
    int saved = errno;
    enum tam_kms_result code = (saved == ENOENT || saved == ENODEV) ?
        TAM_KMS_STALE : TAM_KMS_IO;
    return kms_fail(r->err, code, saved, obj_id, what);
}

enum tam_kms_result tam_kms_parse_in_formats(const void *blob, size_t len,
    struct tam_kms_format *out, size_t max_formats, size_t *out_count,
    struct tam_kms_error *err)
{
    struct tam_kms_error local_err;
    if (!err) err = &local_err;
    memset(err, 0, sizeof(*err));
    if (out_count) *out_count = 0;
    if (!blob || !out || !out_count)
        return kms_fail(err, TAM_KMS_INVALID, 0, 0, "Invalid IN_FORMATS arguments");
    if (len < sizeof(struct drm_format_modifier_blob))
        return kms_fail(err, TAM_KMS_INVALID, 0, 0, "IN_FORMATS blob shorter than header");

    const uint8_t *base = (const uint8_t *)blob;
    struct drm_format_modifier_blob hdr;
    memcpy(&hdr, base, sizeof(hdr));
    if (hdr.version != FORMAT_BLOB_CURRENT)
        return kms_fail(err, TAM_KMS_UNSUPPORTED, 0, 0, "Unsupported IN_FORMATS blob version");

    size_t fmt_bytes = (size_t)hdr.count_formats * sizeof(uint32_t);
    size_t mod_bytes = (size_t)hdr.count_modifiers * sizeof(struct drm_format_modifier);
    if ((size_t)hdr.formats_offset > len || fmt_bytes > len - (size_t)hdr.formats_offset)
        return kms_fail(err, TAM_KMS_INVALID, 0, 0, "IN_FORMATS formats table out of bounds");
    if ((size_t)hdr.modifiers_offset > len || mod_bytes > len - (size_t)hdr.modifiers_offset)
        return kms_fail(err, TAM_KMS_INVALID, 0, 0, "IN_FORMATS modifiers table out of bounds");

    size_t count = hdr.count_formats;
    if (count > max_formats) count = max_formats;

    for (size_t i = 0; i < count; ++i) {
        uint32_t fourcc = 0;
        memcpy(&fourcc, base + hdr.formats_offset + i * sizeof(uint32_t), sizeof(fourcc));
        out[i].fourcc = fourcc;
        out[i].modifier_count = 0;
    }

    for (size_t m = 0; m < hdr.count_modifiers; ++m) {
        struct drm_format_modifier mod;
        memcpy(&mod, base + hdr.modifiers_offset + m * sizeof(mod), sizeof(mod));
        for (size_t bit = 0; bit < 64u; ++bit) {
            if ((mod.formats & (UINT64_C(1) << bit)) == 0) continue;
            size_t idx = (size_t)mod.offset + bit;
            if (idx >= count) continue;
            if (out[idx].modifier_count < TAM_KMS_MAX_MODIFIERS) {
                out[idx].modifiers[out[idx].modifier_count++] = mod.modifier;
            }
        }
    }

    *out_count = count;
    return TAM_KMS_OK;
}

static enum tam_kms_result read_blob(struct kms_reader *r, uint32_t blob_id,
    void **out_buf, size_t *out_len)
{
    *out_buf = NULL;
    *out_len = 0;
    if (blob_id == 0) return TAM_KMS_OK;

    for (int attempt = 0; attempt < KMS_IOCTL_ATTEMPTS; ++attempt) {
        struct drm_mode_get_blob b = {.blob_id = blob_id};
        enum tam_kms_result rc = kms_ioctl(r, DRM_IOCTL_MODE_GETPROPBLOB, &b,
            blob_id, "DRM_IOCTL_MODE_GETPROPBLOB size query failed");
        if (rc) return rc;
        if (b.length == 0) return TAM_KMS_OK;
        if (b.length > KMS_MAX_BLOB_BYTES)
            return kms_fail(r->err, TAM_KMS_LIMIT, 0, blob_id, "DRM property blob exceeds limit");

        void *buf = malloc(b.length);
        if (!buf)
            return kms_fail(r->err, TAM_KMS_NOMEM, ENOMEM, blob_id, "Cannot allocate DRM blob buffer");

        uint32_t expected = b.length;
        b.data = (uintptr_t)buf;
        rc = kms_ioctl(r, DRM_IOCTL_MODE_GETPROPBLOB, &b,
            blob_id, "DRM_IOCTL_MODE_GETPROPBLOB read failed");
        if (rc) {
            free(buf);
            return rc;
        }
        if (b.length == expected) {
            *out_buf = buf;
            *out_len = b.length;
            return TAM_KMS_OK;
        }
        free(buf);
    }
    return kms_fail(r->err, TAM_KMS_STALE, 0, blob_id, "DRM property blob did not stabilize");
}

struct raw_props {
    size_t count;
    uint32_t ids[KMS_MAX_OBJ_PROPS];
    uint64_t values[KMS_MAX_OBJ_PROPS];
    char names[KMS_MAX_OBJ_PROPS][DRM_PROP_NAME_LEN];
};

static enum tam_kms_result read_obj_props(struct kms_reader *r, uint32_t obj_id,
    uint32_t obj_type, struct raw_props *out)
{
    memset(out, 0, sizeof(*out));
    for (int attempt = 0; attempt < KMS_IOCTL_ATTEMPTS; ++attempt) {
        struct drm_mode_obj_get_properties p = {.obj_id = obj_id, .obj_type = obj_type};
        enum tam_kms_result rc = kms_ioctl(r, DRM_IOCTL_MODE_OBJ_GETPROPERTIES, &p,
            obj_id, "DRM_IOCTL_MODE_OBJ_GETPROPERTIES count failed");
        if (rc) return rc;
        if (p.count_props > KMS_MAX_OBJ_PROPS)
            return kms_fail(r->err, TAM_KMS_LIMIT, 0, obj_id, "Too many DRM properties on object");
        uint32_t count = p.count_props;
        p.props_ptr = (uintptr_t)out->ids;
        p.prop_values_ptr = (uintptr_t)out->values;
        rc = kms_ioctl(r, DRM_IOCTL_MODE_OBJ_GETPROPERTIES, &p,
            obj_id, "DRM_IOCTL_MODE_OBJ_GETPROPERTIES read failed");
        if (rc) return rc;
        if (p.count_props != count) continue;

        out->count = count;
        for (size_t i = 0; i < count; ++i) {
            struct drm_mode_get_property meta = {.prop_id = out->ids[i]};
            rc = kms_ioctl(r, DRM_IOCTL_MODE_GETPROPERTY, &meta,
                out->ids[i], "DRM_IOCTL_MODE_GETPROPERTY failed");
            if (rc) return rc;
            memcpy(out->names[i], meta.name, DRM_PROP_NAME_LEN);
            sanitize_ascii(out->names[i], DRM_PROP_NAME_LEN);
        }
        return TAM_KMS_OK;
    }
    return kms_fail(r->err, TAM_KMS_STALE, 0, obj_id, "DRM object properties did not stabilize");
}

static enum tam_kms_result read_card_res(struct kms_reader *r,
    uint32_t *conn_ids, size_t *conn_count,
    uint32_t *crtc_ids, size_t *crtc_count)
{
    for (int attempt = 0; attempt < KMS_IOCTL_ATTEMPTS; ++attempt) {
        struct drm_mode_card_res res = {0};
        enum tam_kms_result rc = kms_ioctl(r, DRM_IOCTL_MODE_GETRESOURCES, &res,
            0, "DRM_IOCTL_MODE_GETRESOURCES count failed");
        if (rc) return rc;
        if (res.count_connectors > TAM_KMS_MAX_CONNECTORS ||
            res.count_crtcs > TAM_KMS_MAX_CRTCS)
            return kms_fail(r->err, TAM_KMS_LIMIT, 0, 0, "DRM connectors or CRTCs exceed limit");

        uint32_t nc = res.count_connectors;
        uint32_t nr = res.count_crtcs;
        res.connector_id_ptr = (uintptr_t)conn_ids;
        res.crtc_id_ptr = (uintptr_t)crtc_ids;
        res.count_fbs = 0;
        res.count_encoders = 0;
        rc = kms_ioctl(r, DRM_IOCTL_MODE_GETRESOURCES, &res,
            0, "DRM_IOCTL_MODE_GETRESOURCES read failed");
        if (rc) return rc;
        if (res.count_connectors == nc && res.count_crtcs == nr) {
            *conn_count = nc;
            *crtc_count = nr;
            return TAM_KMS_OK;
        }
    }
    return kms_fail(r->err, TAM_KMS_STALE, 0, 0, "DRM card resources did not stabilize");
}

static enum tam_kms_result read_connector(struct kms_reader *r, uint32_t conn_id,
    struct tam_kms_connector *dst, struct raw_props *rp)
{
    uint32_t encoders[KMS_MAX_ENCODERS];
    struct drm_mode_modeinfo *modes = calloc(TAM_KMS_MAX_MODES, sizeof(*modes));
    if (!modes)
        return kms_fail(r->err, TAM_KMS_NOMEM, ENOMEM, conn_id, "Cannot allocate mode buffer");

    enum tam_kms_result rc = TAM_KMS_STALE;
    for (int attempt = 0; attempt < KMS_IOCTL_ATTEMPTS; ++attempt) {
        struct drm_mode_get_connector c = {.connector_id = conn_id};
        rc = kms_ioctl(r, DRM_IOCTL_MODE_GETCONNECTOR, &c,
            conn_id, "DRM_IOCTL_MODE_GETCONNECTOR count failed");
        if (rc) goto out;

        uint32_t nmodes = c.count_modes;
        if (nmodes > TAM_KMS_MAX_MODES) nmodes = TAM_KMS_MAX_MODES;
        uint32_t nenc = c.count_encoders;
        if (nenc > KMS_MAX_ENCODERS) nenc = KMS_MAX_ENCODERS;

        c.count_modes = nmodes;
        c.modes_ptr = nmodes ? (uintptr_t)modes : 0;
        c.count_encoders = nenc;
        c.encoders_ptr = nenc ? (uintptr_t)encoders : 0;
        c.count_props = 0;
        rc = kms_ioctl(r, DRM_IOCTL_MODE_GETCONNECTOR, &c,
            conn_id, "DRM_IOCTL_MODE_GETCONNECTOR read failed");
        if (rc) goto out;

        if (c.count_modes > nmodes || c.count_encoders > nenc) {
            rc = TAM_KMS_STALE;
            continue;
        }

        dst->id = conn_id;
        dst->connection = c.connection;
        dst->mm_width = c.mm_width;
        dst->mm_height = c.mm_height;
        dst->subpixel = c.subpixel;
        tam_display_connector_name(c.connector_type, c.connector_type_id,
            dst->name, sizeof(dst->name));

        dst->mode_count = c.count_modes;
        for (size_t m = 0; m < dst->mode_count; ++m) {
            dst->modes[m].clock = modes[m].clock;
            dst->modes[m].hdisplay = modes[m].hdisplay;
            dst->modes[m].hsync_start = modes[m].hsync_start;
            dst->modes[m].hsync_end = modes[m].hsync_end;
            dst->modes[m].htotal = modes[m].htotal;
            dst->modes[m].hskew = modes[m].hskew;
            dst->modes[m].vdisplay = modes[m].vdisplay;
            dst->modes[m].vsync_start = modes[m].vsync_start;
            dst->modes[m].vsync_end = modes[m].vsync_end;
            dst->modes[m].vtotal = modes[m].vtotal;
            dst->modes[m].vscan = modes[m].vscan;
            dst->modes[m].vrefresh = modes[m].vrefresh;
            dst->modes[m].flags = modes[m].flags;
            dst->modes[m].type = modes[m].type;
            memcpy(dst->modes[m].name, modes[m].name, sizeof(dst->modes[m].name));
            sanitize_ascii(dst->modes[m].name, sizeof(dst->modes[m].name));
        }

        uint32_t possible = 0;
        for (size_t e = 0; e < c.count_encoders; ++e) {
            struct drm_mode_get_encoder enc = {.encoder_id = encoders[e]};
            rc = kms_ioctl(r, DRM_IOCTL_MODE_GETENCODER, &enc,
                encoders[e], "DRM_IOCTL_MODE_GETENCODER failed");
            if (rc) goto out;
            possible |= enc.possible_crtcs;
        }
        dst->possible_crtcs = possible;
        rc = TAM_KMS_OK;
        break;
    }

    if (rc) {
        if (rc == TAM_KMS_STALE)
            rc = kms_fail(r->err, TAM_KMS_STALE, 0, conn_id, "Connector did not stabilize");
        goto out;
    }

    rc = read_obj_props(r, conn_id, DRM_MODE_OBJECT_CONNECTOR, rp);
    if (rc) goto out;
    for (size_t i = 0; i < rp->count; ++i) {
        if (strcmp(rp->names[i], "CRTC_ID") == 0) {
            dst->props.crtc_id = rp->ids[i];
            dst->crtc_id = (uint32_t)rp->values[i];
        } else if (strcmp(rp->names[i], "link-status") == 0) {
            dst->props.link_status = rp->ids[i];
        } else if (strcmp(rp->names[i], "non-desktop") == 0) {
            dst->props.non_desktop = rp->ids[i];
            dst->non_desktop = rp->values[i] != 0;
        } else if (strcmp(rp->names[i], "max bpc") == 0) {
            dst->props.max_bpc = rp->ids[i];
        }
    }
    if (dst->props.crtc_id == 0)
        rc = kms_fail(r->err, TAM_KMS_UNSUPPORTED, 0, conn_id, "Connector lacks CRTC_ID property");

out:
    free(modes);
    return rc;
}

static enum tam_kms_result read_crtc(struct kms_reader *r, uint32_t crtc_id,
    uint32_t index, struct tam_kms_crtc *dst, struct raw_props *rp)
{
    dst->id = crtc_id;
    dst->index = index;
    enum tam_kms_result rc = read_obj_props(r, crtc_id, DRM_MODE_OBJECT_CRTC, rp);
    if (rc) return rc;
    for (size_t i = 0; i < rp->count; ++i) {
        if (strcmp(rp->names[i], "ACTIVE") == 0) {
            dst->props.active = rp->ids[i];
            dst->active = rp->values[i] != 0;
        } else if (strcmp(rp->names[i], "MODE_ID") == 0) {
            dst->props.mode_id = rp->ids[i];
            dst->mode_id = (uint32_t)rp->values[i];
        } else if (strcmp(rp->names[i], "GAMMA_LUT") == 0) {
            dst->props.gamma_lut = rp->ids[i];
            dst->gamma_lut_id = (uint32_t)rp->values[i];
        } else if (strcmp(rp->names[i], "GAMMA_LUT_SIZE") == 0) {
            dst->props.gamma_lut_size = rp->ids[i];
            dst->gamma_lut_size = (uint32_t)rp->values[i];
        } else if (strcmp(rp->names[i], "VRR_ENABLED") == 0) {
            dst->props.vrr_enabled = rp->ids[i];
        }
    }
    if (dst->gamma_lut_size == 0) {
        struct drm_mode_crtc mc = {.crtc_id = crtc_id};
        if (r->call(r->ctx, r->fd, DRM_IOCTL_MODE_GETCRTC, &mc) == 0 &&
                mc.gamma_size > 0) {
            dst->gamma_lut_size = mc.gamma_size;
        }
    }
    if (dst->props.active == 0 || dst->props.mode_id == 0)
        return kms_fail(r->err, TAM_KMS_UNSUPPORTED, 0, crtc_id, "CRTC lacks ACTIVE or MODE_ID property");
    return TAM_KMS_OK;
}

static enum tam_kms_result read_planes(struct kms_reader *r,
    struct tam_kms_snapshot *snap, struct raw_props *rp)
{
    uint32_t plane_ids[TAM_KMS_MAX_PLANES];
    size_t count = 0;
    enum tam_kms_result rc = TAM_KMS_STALE;

    for (int attempt = 0; attempt < KMS_IOCTL_ATTEMPTS; ++attempt) {
        struct drm_mode_get_plane_res res = {0};
        rc = kms_ioctl(r, DRM_IOCTL_MODE_GETPLANERESOURCES, &res,
            0, "DRM_IOCTL_MODE_GETPLANERESOURCES count failed");
        if (rc) return rc;
        if (res.count_planes > TAM_KMS_MAX_PLANES)
            return kms_fail(r->err, TAM_KMS_LIMIT, 0, 0, "DRM plane count exceeds limit");
        uint32_t np = res.count_planes;
        res.plane_id_ptr = (uintptr_t)plane_ids;
        rc = kms_ioctl(r, DRM_IOCTL_MODE_GETPLANERESOURCES, &res,
            0, "DRM_IOCTL_MODE_GETPLANERESOURCES read failed");
        if (rc) return rc;
        if (res.count_planes == np) {
            count = np;
            rc = TAM_KMS_OK;
            break;
        }
        rc = TAM_KMS_STALE;
    }
    if (rc) return kms_fail(r->err, TAM_KMS_STALE, 0, 0, "DRM planes did not stabilize");

    snap->plane_count = count;
    for (size_t i = 0; i < count; ++i) {
        struct drm_mode_get_plane gp = {.plane_id = plane_ids[i]};
        rc = kms_ioctl(r, DRM_IOCTL_MODE_GETPLANE, &gp,
            plane_ids[i], "DRM_IOCTL_MODE_GETPLANE failed");
        if (rc) return rc;

        struct tam_kms_plane *dst = &snap->planes[i];
        dst->id = plane_ids[i];
        dst->possible_crtcs = gp.possible_crtcs;
        dst->crtc_id = gp.crtc_id;
        dst->fb_id = gp.fb_id;

        rc = read_obj_props(r, plane_ids[i], DRM_MODE_OBJECT_PLANE, rp);
        if (rc) return rc;

        uint32_t in_formats_blob_id = 0;
        for (size_t j = 0; j < rp->count; ++j) {
            const char *name = rp->names[j];
            uint32_t pid = rp->ids[j];
            uint64_t val = rp->values[j];
            if (strcmp(name, "type") == 0) {
                dst->props.type = pid;
                if (val == TAM_KMS_PLANE_PRIMARY) dst->type = TAM_KMS_PLANE_PRIMARY;
                else if (val == TAM_KMS_PLANE_CURSOR) dst->type = TAM_KMS_PLANE_CURSOR;
                else dst->type = TAM_KMS_PLANE_OVERLAY;
            } else if (strcmp(name, "CRTC_ID") == 0) {
                dst->props.crtc_id = pid;
                dst->crtc_id = (uint32_t)val;
            } else if (strcmp(name, "FB_ID") == 0) {
                dst->props.fb_id = pid;
                dst->fb_id = (uint32_t)val;
            } else if (strcmp(name, "SRC_X") == 0) {
                dst->props.src_x = pid;
            } else if (strcmp(name, "SRC_Y") == 0) {
                dst->props.src_y = pid;
            } else if (strcmp(name, "SRC_W") == 0) {
                dst->props.src_w = pid;
            } else if (strcmp(name, "SRC_H") == 0) {
                dst->props.src_h = pid;
            } else if (strcmp(name, "CRTC_X") == 0) {
                dst->props.crtc_x = pid;
            } else if (strcmp(name, "CRTC_Y") == 0) {
                dst->props.crtc_y = pid;
            } else if (strcmp(name, "CRTC_W") == 0) {
                dst->props.crtc_w = pid;
            } else if (strcmp(name, "CRTC_H") == 0) {
                dst->props.crtc_h = pid;
            } else if (strcmp(name, "IN_FORMATS") == 0) {
                dst->props.in_formats = pid;
                in_formats_blob_id = (uint32_t)val;
            }
        }

        if (dst->props.crtc_id == 0 || dst->props.fb_id == 0)
            return kms_fail(r->err, TAM_KMS_UNSUPPORTED, 0, plane_ids[i],
                "Plane lacks CRTC_ID or FB_ID property");

        if (in_formats_blob_id != 0) {
            void *blob = NULL;
            size_t blen = 0;
            rc = read_blob(r, in_formats_blob_id, &blob, &blen);
            if (rc) return rc;
            if (blob && blen > 0) {
                rc = tam_kms_parse_in_formats(blob, blen, dst->formats,
                    TAM_KMS_MAX_FORMATS, &dst->format_count, r->err);
                free(blob);
                if (rc) return rc;
            } else {
                free(blob);
            }
        }
        if (dst->format_count == 0 && gp.count_format_types > 0) {
            uint32_t nf = gp.count_format_types;
            if (nf > TAM_KMS_MAX_FORMATS) nf = TAM_KMS_MAX_FORMATS;
            uint32_t *fmts = calloc(nf, sizeof(*fmts));
            if (fmts) {
                struct drm_mode_get_plane gp2 = {
                    .plane_id = plane_ids[i],
                    .count_format_types = nf,
                    .format_type_ptr = (uintptr_t)fmts,
                };
                if (r->call(r->ctx, r->fd, DRM_IOCTL_MODE_GETPLANE, &gp2) == 0) {
                    size_t got = gp2.count_format_types < nf ? gp2.count_format_types : nf;
                    for (size_t k = 0; k < got && dst->format_count < TAM_KMS_MAX_FORMATS; ++k) {
                        struct tam_kms_format *f = &dst->formats[dst->format_count++];
                        f->fourcc = fmts[k];
                        f->modifier_count = 0;
                        if (f->modifier_count < TAM_KMS_MAX_MODIFIERS)
                            f->modifiers[f->modifier_count++] = UINT64_C(0x00ffffffffffffff);
                        if (f->modifier_count < TAM_KMS_MAX_MODIFIERS)
                            f->modifiers[f->modifier_count++] = 0;
                    }
                }
                free(fmts);
            }
        }
    }
    return TAM_KMS_OK;
}

enum tam_kms_result tam_kms_snapshot_read_with(int fd,
    struct tam_kms_snapshot **out, struct tam_kms_error *err,
    tam_kms_ioctl_fn ioctl_fn, void *ctx)
{
    struct tam_kms_error local_err;
    if (!err) err = &local_err;
    memset(err, 0, sizeof(*err));
    if (out) *out = NULL;
    if (!out || fd < 0 || !ioctl_fn)
        return kms_fail(err, TAM_KMS_INVALID, 0, 0, "Invalid KMS snapshot arguments");

    struct tam_kms_snapshot *snap = calloc(1, sizeof(*snap));
    struct raw_props *rp = calloc(1, sizeof(*rp));
    if (!snap || !rp) {
        free(snap);
        free(rp);
        return kms_fail(err, TAM_KMS_NOMEM, ENOMEM, 0, "Cannot allocate KMS snapshot");
    }

    struct kms_reader r = {.fd = fd, .call = ioctl_fn, .ctx = ctx, .err = err};
    enum tam_kms_result rc;

    struct drm_set_client_cap cap = {.capability = DRM_CLIENT_CAP_UNIVERSAL_PLANES, .value = 1};
    rc = kms_ioctl(&r, DRM_IOCTL_SET_CLIENT_CAP, &cap, 0, "DRM_CLIENT_CAP_UNIVERSAL_PLANES failed");
    if (rc) goto fail;

    cap.capability = DRM_CLIENT_CAP_ATOMIC;
    rc = kms_ioctl(&r, DRM_IOCTL_SET_CLIENT_CAP, &cap, 0, "DRM_CLIENT_CAP_ATOMIC failed");
    if (rc) {
        if (err->system_errno == EINVAL)
            rc = kms_fail(err, TAM_KMS_UNSUPPORTED, EINVAL, 0, "Atomic KMS not supported by driver");
        goto fail;
    }

    struct drm_version ver = {.name = snap->driver, .name_len = sizeof(snap->driver) - 1};
    rc = kms_ioctl(&r, DRM_IOCTL_VERSION, &ver, 0, "DRM_IOCTL_VERSION failed");
    if (rc) goto fail;
    sanitize_ascii(snap->driver, sizeof(snap->driver));

    struct drm_get_cap gcap = {.capability = DRM_CAP_ADDFB2_MODIFIERS};
    if (r.call(r.ctx, r.fd, DRM_IOCTL_GET_CAP, &gcap) == 0) {
        snap->addfb2_modifiers_known = true;
        snap->addfb2_modifiers = gcap.value != 0;
    }
    gcap.capability = DRM_CAP_CURSOR_WIDTH;
    gcap.value = 0;
    snap->cursor_width = (r.call(r.ctx, r.fd, DRM_IOCTL_GET_CAP, &gcap) == 0 &&
            gcap.value > 0 && gcap.value <= 4096) ? (uint32_t)gcap.value : 64u;
    gcap.capability = DRM_CAP_CURSOR_HEIGHT;
    gcap.value = 0;
    snap->cursor_height = (r.call(r.ctx, r.fd, DRM_IOCTL_GET_CAP, &gcap) == 0 &&
            gcap.value > 0 && gcap.value <= 4096) ? (uint32_t)gcap.value : 64u;

    uint32_t conn_ids[TAM_KMS_MAX_CONNECTORS];
    uint32_t crtc_ids[TAM_KMS_MAX_CRTCS];
    rc = read_card_res(&r, conn_ids, &snap->connector_count, crtc_ids, &snap->crtc_count);
    if (rc) goto fail;

    for (size_t i = 0; i < snap->crtc_count; ++i) {
        rc = read_crtc(&r, crtc_ids[i], (uint32_t)i, &snap->crtcs[i], rp);
        if (rc) goto fail;
    }

    for (size_t i = 0; i < snap->connector_count; ++i) {
        rc = read_connector(&r, conn_ids[i], &snap->connectors[i], rp);
        if (rc) goto fail;
    }

    rc = read_planes(&r, snap, rp);
    if (rc) goto fail;

    free(rp);
    *out = snap;
    return TAM_KMS_OK;

fail:
    free(rp);
    free(snap);
    return rc;
}

static int real_ioctl(void *ctx, int fd, unsigned long req, void *arg)
{
    (void)ctx;
    return ioctl(fd, req, arg);
}

enum tam_kms_result tam_kms_snapshot_read(int fd,
    struct tam_kms_snapshot **out, struct tam_kms_error *err)
{
    return tam_kms_snapshot_read_with(fd, out, err, real_ioctl, NULL);
}

void tam_kms_snapshot_free(struct tam_kms_snapshot *snap)
{
    free(snap);
}
