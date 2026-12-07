#include "tam_kms.h"
#include <errno.h>
#include <linux/netlink.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

static enum tam_kms_result uev_fail(struct tam_kms_error *err,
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

int tam_kms_uevent_open(struct tam_kms_error *err)
{
    struct tam_kms_error local_err;
    if (!err) err = &local_err;
    memset(err, 0, sizeof(*err));

    int fd = socket(AF_NETLINK, SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC,
        NETLINK_KOBJECT_UEVENT);
    if (fd < 0) {
        uev_fail(err, TAM_KMS_IO, errno, "Failed to open netlink uevent socket");
        return -1;
    }

    struct sockaddr_nl sa = {0};
    sa.nl_family = AF_NETLINK;
    sa.nl_pid = 0;
    sa.nl_groups = 1u; /* Kernel uevents only (KOBJECT_UEVENT). */

    if (bind(fd, (struct sockaddr *)&sa, sizeof(sa)) < 0) {
        int saved = errno;
        close(fd);
        uev_fail(err, TAM_KMS_IO, saved, "Failed to bind netlink uevent socket");
        return -1;
    }
    return fd;
}

static bool parse_u32_strict(const char *s, uint32_t *out)
{
    if (!s || !*s) return false;
    uint64_t val = 0;
    for (const char *p = s; *p; ++p) {
        if (*p < '0' || *p > '9') return false;
        val = val * 10u + (uint64_t)(*p - '0');
        if (val > UINT32_MAX) return false;
    }
    *out = (uint32_t)val;
    return true;
}

enum tam_kms_result tam_kms_uevent_parse(const char *buf, size_t len,
    struct tam_kms_uevent *out)
{
    if (!buf || !out) return TAM_KMS_INVALID;
    memset(out, 0, sizeof(*out));

    size_t pos = 0;
    while (pos < len) {
        const char *nul = memchr(buf + pos, '\0', len - pos);
        size_t slen = nul ? (size_t)(nul - (buf + pos)) : (len - pos);
        const char *entry = buf + pos;

        if (slen > 7 && strncmp(entry, "ACTION=", 7) == 0) {
            size_t n = slen - 7;
            if (n >= sizeof(out->action)) n = sizeof(out->action) - 1;
            memcpy(out->action, entry + 7, n);
            out->action[n] = '\0';
        } else if (slen > 10 && strncmp(entry, "SUBSYSTEM=", 10) == 0) {
            size_t n = slen - 10;
            if (n >= sizeof(out->subsystem)) n = sizeof(out->subsystem) - 1;
            memcpy(out->subsystem, entry + 10, n);
            out->subsystem[n] = '\0';
        } else if (slen > 8 && strncmp(entry, "DEVNAME=", 8) == 0) {
            size_t n = slen - 8;
            if (n >= sizeof(out->devname)) n = sizeof(out->devname) - 1;
            memcpy(out->devname, entry + 8, n);
            out->devname[n] = '\0';
        } else if (slen == 9 && strncmp(entry, "HOTPLUG=1", 9) == 0) {
            out->hotplug = true;
        } else if (slen == 7 && strncmp(entry, "LEASE=1", 7) == 0) {
            out->lease = true;
        } else if (slen > 10 && strncmp(entry, "CONNECTOR=", 10) == 0) {
            char tmp[16];
            size_t n = slen - 10;
            if (n < sizeof(tmp)) {
                memcpy(tmp, entry + 10, n);
                tmp[n] = '\0';
                uint32_t cid = 0;
                if (parse_u32_strict(tmp, &cid)) out->connector_id = cid;
            }
        }

        pos += slen + (nul ? 1u : 0u);
    }

    return TAM_KMS_OK;
}

enum tam_kms_result tam_kms_uevent_read(int netlink_fd,
    struct tam_kms_uevent *out, bool *out_got_event,
    struct tam_kms_error *err)
{
    struct tam_kms_error local_err;
    if (!err) err = &local_err;
    memset(err, 0, sizeof(*err));
    if (out_got_event) *out_got_event = false;

    if (netlink_fd < 0 || !out || !out_got_event)
        return uev_fail(err, TAM_KMS_INVALID, 0, "Invalid uevent read arguments");

    char buf[2048];
    struct sockaddr_nl sa = {0};
    struct iovec iov = {.iov_base = buf, .iov_len = sizeof(buf)};
    struct msghdr msg = {0};
    msg.msg_name = &sa;
    msg.msg_namelen = sizeof(sa);
    msg.msg_iov = &iov;
    msg.msg_iovlen = 1;

    ssize_t n;
    do {
        n = recvmsg(netlink_fd, &msg, 0);
    } while (n < 0 && errno == EINTR);

    if (n < 0) {
        if (errno == EAGAIN || errno == EWOULDBLOCK)
            return TAM_KMS_OK;
        return uev_fail(err, TAM_KMS_IO, errno, "Reading netlink uevent failed");
    }

    /* Ignore spoofed userspace netlink messages; kernel uevents have nl_pid == 0. */
    if (sa.nl_pid != 0)
        return TAM_KMS_OK;

    enum tam_kms_result rc = tam_kms_uevent_parse(buf, (size_t)n, out);
    if (rc == TAM_KMS_OK) *out_got_event = true;
    return rc;
}
