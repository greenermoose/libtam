#include "tam_kms.h"
#include <drm/drm.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static enum tam_kms_result ev_fail(struct tam_kms_error *err,
    enum tam_kms_result code, int sys_errno, const char *msg)
{
    if (err) {
        err->code = code;
        err->system_errno = sys_errno;
        err->object_id = 0;
        if (msg) {
            snprintf(err->message, sizeof(err->message), "%s", msg);
        } else {
            err->message[0] = '\0';
        }
    }
    return code;
}

enum tam_kms_result tam_kms_dispatch_events(int fd, tam_kms_flip_cb cb,
    void *ctx, size_t *out_dispatched, struct tam_kms_error *err)
{
    struct tam_kms_error local_err;
    if (!err) err = &local_err;
    memset(err, 0, sizeof(*err));
    if (out_dispatched) *out_dispatched = 0;

    if (fd < 0 || !cb)
        return ev_fail(err, TAM_KMS_INVALID, 0, "Invalid event dispatch arguments");

    uint8_t buf[2048];
    ssize_t n;
    do {
        n = read(fd, buf, sizeof(buf));
    } while (n < 0 && errno == EINTR);

    if (n < 0) {
        if (errno == EAGAIN || errno == EWOULDBLOCK)
            return TAM_KMS_OK;
        return ev_fail(err, TAM_KMS_IO, errno, "Reading DRM events failed");
    }
    if (n == 0) return TAM_KMS_OK;

    size_t dispatched = 0;
    size_t offset = 0;
    size_t total = (size_t)n;
    while (offset + sizeof(struct drm_event) <= total) {
        struct drm_event hdr;
        memcpy(&hdr, buf + offset, sizeof(hdr));
        if (hdr.length < sizeof(struct drm_event) || hdr.length > total - offset)
            return ev_fail(err, TAM_KMS_IO, 0, "Malformed DRM event length");

        if (hdr.type == DRM_EVENT_FLIP_COMPLETE &&
            hdr.length >= sizeof(struct drm_event_vblank)) {
            struct drm_event_vblank vb;
            memcpy(&vb, buf + offset, sizeof(vb));
            struct tam_kms_flip_event ev = {
                .crtc_id = vb.crtc_id,
                .sequence = vb.sequence,
                .tv_sec = vb.tv_sec,
                .tv_usec = vb.tv_usec,
                .user_data = vb.user_data
            };
            cb(&ev, ctx);
            dispatched++;
        }
        offset += hdr.length;
    }

    if (out_dispatched) *out_dispatched = dispatched;
    return TAM_KMS_OK;
}
