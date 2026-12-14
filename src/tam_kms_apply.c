#include "tam_kms.h"
#include <drm/drm.h>
#include <drm/drm_mode.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>

#define APPLY_IOCTL_ATTEMPTS 4
#define MAX_GAMMA_ENTRIES    65536u
/* Stack fast-path cap: 128 props uses ~2.7 KiB (< 4 KiB frame limit) and
 * covers all normal pageflips (~12 props) and multi-monitor modesets (~50)
 * with zero heap allocations. Larger requests fall back to heap. */
#define APPLY_STACK_PROPS    128u

static enum tam_kms_result apply_fail(struct tam_kms_error *err,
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

static int run_ioctl(tam_kms_ioctl_fn call, void *ctx, int fd,
    unsigned long req, void *arg)
{
    for (int i = 0; i < APPLY_IOCTL_ATTEMPTS; ++i) {
        if (call(ctx, fd, req, arg) == 0) return 0;
        if (errno != EINTR) return -1;
    }
    return -1;
}

static int real_ioctl(void *ctx, int fd, unsigned long req, void *arg)
{
    (void)ctx;
    return ioctl(fd, req, arg);
}

enum tam_kms_result tam_kms_apply_with(int fd, const struct tam_kms_request *req,
    unsigned int flags, uint64_t user_data, struct tam_kms_error *err,
    tam_kms_ioctl_fn ioctl_fn, void *ctx)
{
    struct tam_kms_error local_err;
    if (!err) err = &local_err;
    memset(err, 0, sizeof(*err));

    if (fd < 0 || !req || !ioctl_fn)
        return apply_fail(err, TAM_KMS_INVALID, 0, 0, "Invalid atomic apply arguments");
    if (req->count == 0 || req->count > TAM_KMS_MAX_PROPS)
        return apply_fail(err, TAM_KMS_INVALID, 0, 0, "Invalid atomic request entry count");

    /* Group entries by obj_id as required by DRM_IOCTL_MODE_ATOMIC.
     * Fast path: stack arrays (zero heap) + O(N) run-length pass when
     * entries are already grouped by obj_id (as tam_kms_build_* emits). */
    size_t n = req->count;
    uint32_t s_objs[APPLY_STACK_PROPS];
    uint32_t s_counts[APPLY_STACK_PROPS];
    uint32_t s_props[APPLY_STACK_PROPS];
    uint64_t s_vals[APPLY_STACK_PROPS];
    bool s_used[APPLY_STACK_PROPS];

    uint32_t *objs = s_objs;
    uint32_t *counts = s_counts;
    uint32_t *props = s_props;
    uint64_t *vals = s_vals;
    bool *used = s_used;
    bool heap_alloc = (n > APPLY_STACK_PROPS);

    if (heap_alloc) {
        objs = calloc(n, sizeof(uint32_t));
        counts = calloc(n, sizeof(uint32_t));
        props = calloc(n, sizeof(uint32_t));
        vals = calloc(n, sizeof(uint64_t));
        used = calloc(n, sizeof(bool));
        if (!objs || !counts || !props || !vals || !used) {
            free(objs); free(counts); free(props); free(vals); free(used);
            return apply_fail(err, TAM_KMS_NOMEM, ENOMEM, 0, "Cannot allocate atomic commit arrays");
        }
    }

    /* Check if entries are already contiguous by obj_id in one O(N) pass. */
    bool contiguous = true;
    size_t obj_count = 0;
    for (size_t i = 0; i < n; ++i) {
        uint32_t oid = req->entries[i].obj_id;
        props[i] = req->entries[i].prop_id;
        vals[i] = req->entries[i].value;
        if (obj_count > 0 && objs[obj_count - 1] == oid) {
            counts[obj_count - 1]++;
        } else {
            for (size_t k = 0; k < obj_count; ++k) {
                if (objs[k] == oid) {
                    contiguous = false;
                    break;
                }
            }
            if (!contiguous)
                break;
            objs[obj_count] = oid;
            counts[obj_count] = 1;
            obj_count++;
        }
    }

    if (!contiguous) {
        if (!heap_alloc)
            memset(used, 0, n * sizeof(bool));
        obj_count = 0;
        size_t prop_cursor = 0;
        for (size_t i = 0; i < n; ++i) {
            if (used[i]) continue;
            uint32_t oid = req->entries[i].obj_id;
            objs[obj_count] = oid;
            uint32_t c = 0;
            for (size_t j = i; j < n; ++j) {
                if (!used[j] && req->entries[j].obj_id == oid) {
                    used[j] = true;
                    props[prop_cursor] = req->entries[j].prop_id;
                    vals[prop_cursor] = req->entries[j].value;
                    prop_cursor++;
                    c++;
                }
            }
            counts[obj_count] = c;
            obj_count++;
        }
    }

    uint32_t drm_flags = 0;
    if (flags & TAM_KMS_APPLY_TEST_ONLY) drm_flags |= DRM_MODE_ATOMIC_TEST_ONLY;
    if (flags & TAM_KMS_APPLY_NONBLOCK) drm_flags |= DRM_MODE_ATOMIC_NONBLOCK;
    if (flags & TAM_KMS_APPLY_PAGE_FLIP_EVENT) drm_flags |= DRM_MODE_PAGE_FLIP_EVENT;
    if ((flags & TAM_KMS_APPLY_ALLOW_MODESET) || req->allow_modeset)
        drm_flags |= DRM_MODE_ATOMIC_ALLOW_MODESET;

    struct drm_mode_atomic atom = {0};
    atom.flags = drm_flags;
    atom.count_objs = (uint32_t)obj_count;
    atom.objs_ptr = (uintptr_t)objs;
    atom.count_props_ptr = (uintptr_t)counts;
    atom.props_ptr = (uintptr_t)props;
    atom.prop_values_ptr = (uintptr_t)vals;
    atom.user_data = user_data;

    int rc = run_ioctl(ioctl_fn, ctx, fd, DRM_IOCTL_MODE_ATOMIC, &atom);
    int saved = errno;
    if (heap_alloc) {
        free(objs); free(counts); free(props); free(vals); free(used);
    }

    if (rc != 0) {
        enum tam_kms_result code = (saved == ENOENT || saved == ENODEV) ?
            TAM_KMS_STALE : TAM_KMS_IO;
        return apply_fail(err, code, saved, 0, "DRM_IOCTL_MODE_ATOMIC failed");
    }
    return TAM_KMS_OK;
}

enum tam_kms_result tam_kms_apply(int fd, const struct tam_kms_request *req,
    unsigned int flags, uint64_t user_data, struct tam_kms_error *err)
{
    return tam_kms_apply_with(fd, req, flags, user_data, err, real_ioctl, NULL);
}

enum tam_kms_result tam_kms_blob_create_mode_with(int fd,
    const struct tam_kms_mode *mode, struct tam_kms_blob *out,
    struct tam_kms_error *err, tam_kms_ioctl_fn ioctl_fn, void *ctx)
{
    struct tam_kms_error local_err;
    if (!err) err = &local_err;
    memset(err, 0, sizeof(*err));
    if (out) { out->id = 0; out->owned = false; }

    if (fd < 0 || !mode || !out || !ioctl_fn)
        return apply_fail(err, TAM_KMS_INVALID, 0, 0, "Invalid mode blob arguments");

    struct drm_mode_modeinfo kmode = {0};
    kmode.clock = mode->clock;
    kmode.hdisplay = mode->hdisplay;
    kmode.hsync_start = mode->hsync_start;
    kmode.hsync_end = mode->hsync_end;
    kmode.htotal = mode->htotal;
    kmode.hskew = mode->hskew;
    kmode.vdisplay = mode->vdisplay;
    kmode.vsync_start = mode->vsync_start;
    kmode.vsync_end = mode->vsync_end;
    kmode.vtotal = mode->vtotal;
    kmode.vscan = mode->vscan;
    kmode.vrefresh = mode->vrefresh;
    kmode.flags = mode->flags;
    kmode.type = mode->type;
    memcpy(kmode.name, mode->name, sizeof(kmode.name));

    struct drm_mode_create_blob cb = {
        .data = (uintptr_t)&kmode,
        .length = (uint32_t)sizeof(kmode)
    };
    if (run_ioctl(ioctl_fn, ctx, fd, DRM_IOCTL_MODE_CREATEPROPBLOB, &cb) != 0)
        return apply_fail(err, TAM_KMS_IO, errno, 0, "DRM_IOCTL_MODE_CREATEPROPBLOB (mode) failed");

    out->id = cb.blob_id;
    out->owned = true;
    return TAM_KMS_OK;
}

enum tam_kms_result tam_kms_blob_create_mode(int fd,
    const struct tam_kms_mode *mode, struct tam_kms_blob *out,
    struct tam_kms_error *err)
{
    return tam_kms_blob_create_mode_with(fd, mode, out, err, real_ioctl, NULL);
}

enum tam_kms_result tam_kms_blob_create_gamma_with(int fd,
    const struct tam_kms_gamma_lut_entry *lut, size_t count,
    struct tam_kms_blob *out, struct tam_kms_error *err,
    tam_kms_ioctl_fn ioctl_fn, void *ctx)
{
    struct tam_kms_error local_err;
    if (!err) err = &local_err;
    memset(err, 0, sizeof(*err));
    if (out) { out->id = 0; out->owned = false; }

    if (fd < 0 || !lut || count == 0 || !out || !ioctl_fn)
        return apply_fail(err, TAM_KMS_INVALID, 0, 0, "Invalid gamma LUT blob arguments");
    if (count > MAX_GAMMA_ENTRIES)
        return apply_fail(err, TAM_KMS_LIMIT, 0, 0, "Gamma LUT size exceeds limit");

    struct drm_color_lut *klut = calloc(count, sizeof(*klut));
    if (!klut)
        return apply_fail(err, TAM_KMS_NOMEM, ENOMEM, 0, "Cannot allocate gamma LUT buffer");

    for (size_t i = 0; i < count; ++i) {
        klut[i].red = lut[i].red;
        klut[i].green = lut[i].green;
        klut[i].blue = lut[i].blue;
        klut[i].reserved = lut[i].reserved;
    }

    struct drm_mode_create_blob cb = {
        .data = (uintptr_t)klut,
        .length = (uint32_t)(count * sizeof(*klut))
    };
    int rc = run_ioctl(ioctl_fn, ctx, fd, DRM_IOCTL_MODE_CREATEPROPBLOB, &cb);
    int saved = errno;
    free(klut);

    if (rc != 0)
        return apply_fail(err, TAM_KMS_IO, saved, 0, "DRM_IOCTL_MODE_CREATEPROPBLOB (gamma) failed");

    out->id = cb.blob_id;
    out->owned = true;
    return TAM_KMS_OK;
}

enum tam_kms_result tam_kms_blob_create_gamma(int fd,
    const struct tam_kms_gamma_lut_entry *lut, size_t count,
    struct tam_kms_blob *out, struct tam_kms_error *err)
{
    return tam_kms_blob_create_gamma_with(fd, lut, count, out, err, real_ioctl, NULL);
}

enum tam_kms_result tam_kms_blob_destroy_with(int fd, struct tam_kms_blob *blob,
    struct tam_kms_error *err, tam_kms_ioctl_fn ioctl_fn, void *ctx)
{
    struct tam_kms_error local_err;
    if (!err) err = &local_err;
    memset(err, 0, sizeof(*err));

    if (!blob || fd < 0 || !ioctl_fn)
        return apply_fail(err, TAM_KMS_INVALID, 0, 0, "Invalid blob destroy arguments");

    /* Never delete blobs owned by a previous DRM master. */
    if (!blob->owned || blob->id == 0)
        return TAM_KMS_OK;

    struct drm_mode_destroy_blob db = {.blob_id = blob->id};
    uint32_t bid = blob->id;
    blob->id = 0;
    blob->owned = false;

    if (run_ioctl(ioctl_fn, ctx, fd, DRM_IOCTL_MODE_DESTROYPROPBLOB, &db) != 0)
        return apply_fail(err, TAM_KMS_IO, errno, bid, "DRM_IOCTL_MODE_DESTROYPROPBLOB failed");

    return TAM_KMS_OK;
}

enum tam_kms_result tam_kms_blob_destroy(int fd, struct tam_kms_blob *blob,
    struct tam_kms_error *err)
{
    return tam_kms_blob_destroy_with(fd, blob, err, real_ioctl, NULL);
}

static void close_unique_handles(int fd, const uint32_t *handles, size_t count,
    tam_kms_ioctl_fn ioctl_fn, void *ctx)
{
    for (size_t i = 0; i < count; ++i) {
        if (handles[i] == 0) continue;
        bool dup = false;
        for (size_t j = 0; j < i; ++j) {
            if (handles[j] == handles[i]) { dup = true; break; }
        }
        if (dup) continue;
        struct drm_gem_close gc = {.handle = handles[i]};
        (void)run_ioctl(ioctl_fn, ctx, fd, DRM_IOCTL_GEM_CLOSE, &gc);
    }
}

enum tam_kms_result tam_kms_fb_import_dmabuf_with(int fd,
    const struct tam_kms_dmabuf *buf, struct tam_kms_fb *out,
    struct tam_kms_error *err, tam_kms_ioctl_fn ioctl_fn, void *ctx)
{
    struct tam_kms_error local_err;
    if (!err) err = &local_err;
    memset(err, 0, sizeof(*err));
    if (out) { out->fb_id = 0; out->owned = false; }

    if (fd < 0 || !buf || !out || !ioctl_fn)
        return apply_fail(err, TAM_KMS_INVALID, 0, 0, "Invalid dmabuf import arguments");
    if (buf->width == 0 || buf->height == 0 || buf->fourcc == 0 ||
        buf->num_planes == 0 || buf->num_planes > 4)
        return apply_fail(err, TAM_KMS_INVALID, 0, 0, "Invalid dmabuf geometry or plane count");

    uint32_t handles[4] = {0};
    for (size_t i = 0; i < buf->num_planes; ++i) {
        if (buf->fds[i] < 0) {
            close_unique_handles(fd, handles, i, ioctl_fn, ctx);
            return apply_fail(err, TAM_KMS_INVALID, 0, 0, "Negative dmabuf plane fd");
        }
        struct drm_prime_handle ph = {.fd = buf->fds[i], .flags = 0, .handle = 0};
        if (run_ioctl(ioctl_fn, ctx, fd, DRM_IOCTL_PRIME_FD_TO_HANDLE, &ph) != 0) {
            int saved = errno;
            close_unique_handles(fd, handles, i, ioctl_fn, ctx);
            return apply_fail(err, TAM_KMS_IO, saved, 0, "DRM_IOCTL_PRIME_FD_TO_HANDLE failed");
        }
        handles[i] = ph.handle;
    }

    struct drm_mode_fb_cmd2 cmd = {0};
    cmd.width = buf->width;
    cmd.height = buf->height;
    cmd.pixel_format = buf->fourcc;
    if (buf->has_modifier) cmd.flags = DRM_MODE_FB_MODIFIERS;
    for (size_t i = 0; i < buf->num_planes; ++i) {
        cmd.handles[i] = handles[i];
        cmd.pitches[i] = buf->strides[i];
        cmd.offsets[i] = buf->offsets[i];
        if (buf->has_modifier) cmd.modifier[i] = buf->modifier;
    }

    int rc = run_ioctl(ioctl_fn, ctx, fd, DRM_IOCTL_MODE_ADDFB2, &cmd);
    int saved = errno;
    /* Framebuffer holds its own kernel reference to the GEM objects. */
    close_unique_handles(fd, handles, buf->num_planes, ioctl_fn, ctx);

    if (rc != 0)
        return apply_fail(err, TAM_KMS_IO, saved, 0, "DRM_IOCTL_MODE_ADDFB2 failed");

    out->fb_id = cmd.fb_id;
    out->owned = true;
    return TAM_KMS_OK;
}

enum tam_kms_result tam_kms_fb_import_dmabuf(int fd,
    const struct tam_kms_dmabuf *buf, struct tam_kms_fb *out,
    struct tam_kms_error *err)
{
    return tam_kms_fb_import_dmabuf_with(fd, buf, out, err, real_ioctl, NULL);
}

enum tam_kms_result tam_kms_fb_destroy_with(int fd, struct tam_kms_fb *fb,
    struct tam_kms_error *err, tam_kms_ioctl_fn ioctl_fn, void *ctx)
{
    struct tam_kms_error local_err;
    if (!err) err = &local_err;
    memset(err, 0, sizeof(*err));

    if (fd < 0 || !fb || !ioctl_fn)
        return apply_fail(err, TAM_KMS_INVALID, 0, 0, "Invalid FB destroy arguments");
    if (!fb->owned || fb->fb_id == 0)
        return TAM_KMS_OK;

    uint32_t id = fb->fb_id;
    fb->fb_id = 0;
    fb->owned = false;

#ifdef DRM_IOCTL_MODE_CLOSEFB
    struct drm_mode_closefb cfb = {.fb_id = id, .pad = 0};
    if (run_ioctl(ioctl_fn, ctx, fd, DRM_IOCTL_MODE_CLOSEFB, &cfb) == 0)
        return TAM_KMS_OK;
    if (errno != EINVAL && errno != ENOTTY)
        return apply_fail(err, TAM_KMS_IO, errno, id, "DRM_IOCTL_MODE_CLOSEFB failed");
#endif

    uint32_t rm_id = id;
    if (run_ioctl(ioctl_fn, ctx, fd, DRM_IOCTL_MODE_RMFB, &rm_id) != 0)
        return apply_fail(err, TAM_KMS_IO, errno, id, "DRM_IOCTL_MODE_RMFB failed");
    return TAM_KMS_OK;
}

enum tam_kms_result tam_kms_fb_destroy(int fd, struct tam_kms_fb *fb,
    struct tam_kms_error *err)
{
    return tam_kms_fb_destroy_with(fd, fb, err, real_ioctl, NULL);
}
