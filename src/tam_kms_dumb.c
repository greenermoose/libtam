#include "tam_kms.h"
#include <drm/drm.h>
#include <drm/drm_fourcc.h>
#include <drm/drm_mode.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>

#define DUMB_IOCTL_ATTEMPTS 4
#define DUMB_MAX_SIDE 16384u

static int real_ioctl(void *ctx, int fd, unsigned long req, void *arg)
{
    (void)ctx;
    return ioctl(fd, req, arg);
}

static int run_ioctl(tam_kms_ioctl_fn call, void *ctx, int fd,
    unsigned long req, void *arg)
{
    for (int i = 0; i < DUMB_IOCTL_ATTEMPTS; ++i) {
        if (call(ctx, fd, req, arg) == 0) {
            return 0;
        }
        if (errno != EINTR) {
            return -1;
        }
    }
    return -1;
}

static enum tam_kms_result fail(struct tam_kms_error *err,
    enum tam_kms_result code, int sys_errno, const char *msg)
{
    err->code = code;
    err->system_errno = sys_errno;
    err->object_id = 0;
    snprintf(err->message, sizeof(err->message), "%s", msg);
    return code;
}

enum tam_kms_result tam_kms_dumb_create_with(int fd, uint32_t width,
    uint32_t height, struct tam_kms_dumb *out, struct tam_kms_error *err,
    tam_kms_ioctl_fn ioctl_fn, void *ctx)
{
    struct tam_kms_error local_err;
    struct tam_kms_error ignored;
    if (!err) {
        err = &local_err;
    }
    memset(err, 0, sizeof(*err));
    if (out) {
        memset(out, 0, sizeof(*out));
    }
    if (fd < 0 || !out || !ioctl_fn || width == 0 || height == 0 ||
        width > DUMB_MAX_SIDE || height > DUMB_MAX_SIDE) {
        return fail(err, TAM_KMS_INVALID, 0, "Invalid dumb buffer arguments");
    }

    struct drm_mode_create_dumb create = {
        .width = width, .height = height, .bpp = 32,
    };
    if (run_ioctl(ioctl_fn, ctx, fd, DRM_IOCTL_MODE_CREATE_DUMB,
            &create) != 0) {
        return fail(err, TAM_KMS_IO, errno,
            "DRM_IOCTL_MODE_CREATE_DUMB failed");
    }
    struct tam_kms_dumb buf = {
        .width = width, .height = height, .pitch = create.pitch,
        .handle = create.handle,
    };
    /* The caller writes height * pitch bytes, so check what came back. */
    if (create.pitch < width * 4u || create.pitch % 4u != 0 ||
        create.size > SIZE_MAX ||
        create.size < (uint64_t)create.pitch * height) {
        (void)tam_kms_dumb_destroy_with(fd, &buf, &ignored, ioctl_fn, ctx);
        return fail(err, TAM_KMS_INVALID, 0,
            "Kernel returned an impossible dumb buffer size");
    }
    buf.size = (size_t)create.size;

    struct drm_mode_fb_cmd2 cmd = {
        .width = width, .height = height, .pixel_format = DRM_FORMAT_XRGB8888,
        .handles = {create.handle}, .pitches = {create.pitch},
    };
    if (run_ioctl(ioctl_fn, ctx, fd, DRM_IOCTL_MODE_ADDFB2, &cmd) != 0) {
        int saved = errno;
        (void)tam_kms_dumb_destroy_with(fd, &buf, &ignored, ioctl_fn, ctx);
        return fail(err, TAM_KMS_IO, saved, "DRM_IOCTL_MODE_ADDFB2 failed");
    }
    buf.fb = (struct tam_kms_fb){.fb_id = cmd.fb_id, .owned = true};

    struct drm_mode_map_dumb map = {.handle = create.handle};
    if (run_ioctl(ioctl_fn, ctx, fd, DRM_IOCTL_MODE_MAP_DUMB, &map) != 0) {
        int saved = errno;
        (void)tam_kms_dumb_destroy_with(fd, &buf, &ignored, ioctl_fn, ctx);
        return fail(err, TAM_KMS_IO, saved, "DRM_IOCTL_MODE_MAP_DUMB failed");
    }
    void *mem = mmap(NULL, buf.size, PROT_READ | PROT_WRITE, MAP_SHARED, fd,
        (off_t)map.offset);
    if (mem == MAP_FAILED) {
        int saved = errno;
        (void)tam_kms_dumb_destroy_with(fd, &buf, &ignored, ioctl_fn, ctx);
        return fail(err, TAM_KMS_IO, saved, "Cannot map dumb buffer");
    }
    buf.map = mem;
    *out = buf;
    return TAM_KMS_OK;
}

enum tam_kms_result tam_kms_dumb_create(int fd, uint32_t width,
    uint32_t height, struct tam_kms_dumb *out, struct tam_kms_error *err)
{
    return tam_kms_dumb_create_with(fd, width, height, out, err, real_ioctl,
        NULL);
}

enum tam_kms_result tam_kms_dumb_destroy_with(int fd, struct tam_kms_dumb *buf,
    struct tam_kms_error *err, tam_kms_ioctl_fn ioctl_fn, void *ctx)
{
    struct tam_kms_error local_err;
    if (!err) {
        err = &local_err;
    }
    memset(err, 0, sizeof(*err));
    if (fd < 0 || !buf || !ioctl_fn) {
        return fail(err, TAM_KMS_INVALID, 0, "Invalid dumb buffer arguments");
    }
    if (buf->map) {
        munmap(buf->map, buf->size);
    }
    enum tam_kms_result rc = tam_kms_fb_destroy_with(fd, &buf->fb, err,
        ioctl_fn, ctx);
    if (buf->handle != 0) {
        struct drm_mode_destroy_dumb destroy = {.handle = buf->handle};
        if (run_ioctl(ioctl_fn, ctx, fd, DRM_IOCTL_MODE_DESTROY_DUMB,
                &destroy) != 0 && rc == TAM_KMS_OK) {
            rc = fail(err, TAM_KMS_IO, errno,
                "DRM_IOCTL_MODE_DESTROY_DUMB failed");
        }
    }
    memset(buf, 0, sizeof(*buf));
    return rc;
}

enum tam_kms_result tam_kms_dumb_destroy(int fd, struct tam_kms_dumb *buf,
    struct tam_kms_error *err)
{
    return tam_kms_dumb_destroy_with(fd, buf, err, real_ioctl, NULL);
}
