#include "tam_kms.h"
#include <assert.h>
#include <drm/drm.h>
#include <drm/drm_mode.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* Helper property IDs for synthetic snapshots. */
enum {
    P_CONN_CRTC_ID = 10,
    P_CRTC_ACTIVE = 20,
    P_CRTC_MODE_ID = 21,
    P_CRTC_GAMMA_LUT = 22,
    P_CRTC_GAMMA_LUT_SIZE = 23,
    P_PLANE_TYPE = 30,
    P_PLANE_CRTC_ID = 31,
    P_PLANE_FB_ID = 32,
    P_PLANE_SRC_X = 33,
    P_PLANE_SRC_Y = 34,
    P_PLANE_SRC_W = 35,
    P_PLANE_SRC_H = 36,
    P_PLANE_CRTC_X = 37,
    P_PLANE_CRTC_Y = 38,
    P_PLANE_CRTC_W = 39,
    P_PLANE_CRTC_H = 40,
    P_PLANE_IN_FORMATS = 41
};

static void init_conn(struct tam_kms_connector *c, uint32_t id, const char *name,
    uint32_t conn_state, uint32_t possible_crtcs, uint32_t crtc_id)
{
    memset(c, 0, sizeof(*c));
    c->id = id;
    snprintf(c->name, sizeof(c->name), "%s", name);
    c->connection = conn_state;
    c->possible_crtcs = possible_crtcs;
    c->crtc_id = crtc_id;
    c->props.crtc_id = P_CONN_CRTC_ID;
}

static void init_crtc(struct tam_kms_crtc *r, uint32_t id, uint32_t index,
    bool active, uint32_t mode_id)
{
    memset(r, 0, sizeof(*r));
    r->id = id;
    r->index = index;
    r->active = active;
    r->mode_id = mode_id;
    r->gamma_lut_size = 256;
    r->props.active = P_CRTC_ACTIVE;
    r->props.mode_id = P_CRTC_MODE_ID;
    r->props.gamma_lut = P_CRTC_GAMMA_LUT;
    r->props.gamma_lut_size = P_CRTC_GAMMA_LUT_SIZE;
}

static void init_plane(struct tam_kms_plane *p, uint32_t id,
    enum tam_kms_plane_type type, uint32_t possible_crtcs,
    uint32_t crtc_id, uint32_t fb_id)
{
    memset(p, 0, sizeof(*p));
    p->id = id;
    p->type = type;
    p->possible_crtcs = possible_crtcs;
    p->crtc_id = crtc_id;
    p->fb_id = fb_id;
    p->props.type = P_PLANE_TYPE;
    p->props.crtc_id = P_PLANE_CRTC_ID;
    p->props.fb_id = P_PLANE_FB_ID;
    p->props.src_x = P_PLANE_SRC_X;
    p->props.src_y = P_PLANE_SRC_Y;
    p->props.src_w = P_PLANE_SRC_W;
    p->props.src_h = P_PLANE_SRC_H;
    p->props.crtc_x = P_PLANE_CRTC_X;
    p->props.crtc_y = P_PLANE_CRTC_Y;
    p->props.crtc_w = P_PLANE_CRTC_W;
    p->props.crtc_h = P_PLANE_CRTC_H;
    p->props.in_formats = P_PLANE_IN_FORMATS;
}

static bool req_has(const struct tam_kms_request *req,
    uint32_t obj_id, uint32_t prop_id, uint64_t value)
{
    for (size_t i = 0; i < req->count; ++i) {
        if (req->entries[i].obj_id == obj_id &&
            req->entries[i].prop_id == prop_id &&
            req->entries[i].value == value)
            return true;
    }
    return false;
}

static struct tam_kms_snapshot *make_b14_snapshot(void)
{
    struct tam_kms_snapshot *s = calloc(1, sizeof(*s));
    assert(s != NULL);
    snprintf(s->driver, sizeof(s->driver), "amdgpu");

    /* Exact B14 bosgame kernel routing:
     * HDMI-A-1 (128) -> 108, DP-1 (139) -> 114, DP-2 (148) -> 120.
     * Plus a 4th CRTC (126) left lit by a previous master to test R2 cleanup. */
    s->crtc_count = 4;
    init_crtc(&s->crtcs[0], 108, 0, true, 501);
    init_crtc(&s->crtcs[1], 114, 1, true, 502);
    init_crtc(&s->crtcs[2], 120, 2, true, 503);
    init_crtc(&s->crtcs[3], 126, 3, true, 504);

    s->connector_count = 3;
    init_conn(&s->connectors[0], 128, "HDMI-A-1", TAM_KMS_CONN_CONNECTED, 0x0fu, 108);
    init_conn(&s->connectors[1], 139, "DP-1", TAM_KMS_CONN_CONNECTED, 0x0fu, 114);
    init_conn(&s->connectors[2], 148, "DP-2", TAM_KMS_CONN_CONNECTED, 0x0fu, 120);

    s->plane_count = 6;
    init_plane(&s->planes[0], 68, TAM_KMS_PLANE_PRIMARY, 0x01u, 108, 161);
    init_plane(&s->planes[1], 60, TAM_KMS_PLANE_PRIMARY, 0x02u, 114, 167);
    init_plane(&s->planes[2], 52, TAM_KMS_PLANE_PRIMARY, 0x04u, 120, 173);
    init_plane(&s->planes[3], 44, TAM_KMS_PLANE_PRIMARY, 0x08u, 126, 179);
    /* Unused overlay plane left lit by previous master. */
    init_plane(&s->planes[4], 70, TAM_KMS_PLANE_OVERLAY, 0x0fu, 108, 999);
    init_plane(&s->planes[5], 103, TAM_KMS_PLANE_CURSOR, 0x01u, 108, 180);
    return s;
}

static void test_b14_resume_keeps_kernel_routing_and_modesets_whole_device(void)
{
    struct tam_kms_snapshot *s = make_b14_snapshot();

    /* Cached/previous routing rotated (exact B14 failure state):
     * HDMI-A-1 -> 114, DP-1 -> 120, DP-2 -> 108. */
    struct tam_kms_desired_output desired[3] = {
        {.connector_id = 128, .prev_crtc_id = 114},
        {.connector_id = 139, .prev_crtc_id = 120},
        {.connector_id = 148, .prev_crtc_id = 108}
    };
    struct tam_kms_routing routing;
    struct tam_kms_error err;
    enum tam_kms_result rc = tam_kms_solve_routing(s, desired, 3, 0, &routing, &err);
    assert(rc == TAM_KMS_OK);
    assert(routing.count == 3);
    assert(routing.unassigned_count == 0);

    /* R1 + R3: resume plan MUST keep the kernel's routing, ignoring stale cached routing. */
    assert(routing.routes[0].connector_id == 128 && routing.routes[0].crtc_id == 108 &&
           routing.routes[0].primary_plane_id == 68 && routing.routes[0].cursor_plane_id == 103);
    assert(routing.routes[1].connector_id == 139 && routing.routes[1].crtc_id == 114 &&
           routing.routes[1].primary_plane_id == 60);
    assert(routing.routes[2].connector_id == 148 && routing.routes[2].crtc_id == 120 &&
           routing.routes[2].primary_plane_id == 52);

    /* R4 step 1: IGNORE_HISTORY still finds a valid 3-output assignment. */
    struct tam_kms_routing fresh;
    rc = tam_kms_solve_routing(s, desired, 3, TAM_KMS_SOLVE_IGNORE_HISTORY, &fresh, &err);
    assert(rc == TAM_KMS_OK);
    assert(fresh.count == 3);
    assert(fresh.routes[0].crtc_id != fresh.routes[1].crtc_id);
    assert(fresh.routes[1].crtc_id != fresh.routes[2].crtc_id);
    assert(fresh.routes[0].crtc_id != fresh.routes[2].crtc_id);

    /* R2: build whole-device modeset request. */
    struct tam_kms_output_config cfgs[3];
    memset(cfgs, 0, sizeof(cfgs));
    for (size_t i = 0; i < 3; ++i) {
        cfgs[i].connector_id = routing.routes[i].connector_id;
        cfgs[i].crtc_id = routing.routes[i].crtc_id;
        cfgs[i].primary_plane_id = routing.routes[i].primary_plane_id;
        cfgs[i].mode_blob_id = 800u + (uint32_t)i;
        cfgs[i].fb_id = 900u + (uint32_t)i;
        cfgs[i].src_w = 1920; cfgs[i].src_h = 1080;
        cfgs[i].crtc_w = 1920; cfgs[i].crtc_h = 1080;
        cfgs[i].has_gamma_lut = (i == 0);
        cfgs[i].gamma_lut_blob_id = 777;
    }

    struct tam_kms_request *req = calloc(1, sizeof(*req));
    assert(req != NULL);
    rc = tam_kms_build_modeset(s, cfgs, 3, req, &err);
    assert(rc == TAM_KMS_OK);
    assert(req->allow_modeset == true);

    /* All three connectors named with kernel CRTCs. */
    assert(req_has(req, 128, P_CONN_CRTC_ID, 108));
    assert(req_has(req, 139, P_CONN_CRTC_ID, 114));
    assert(req_has(req, 148, P_CONN_CRTC_ID, 120));

    /* All three active CRTCs enabled; gamma LUT set on CRTC 108. */
    assert(req_has(req, 108, P_CRTC_ACTIVE, 1));
    assert(req_has(req, 108, P_CRTC_MODE_ID, 800));
    assert(req_has(req, 108, P_CRTC_GAMMA_LUT, 777));
    assert(req_has(req, 114, P_CRTC_ACTIVE, 1));
    assert(req_has(req, 120, P_CRTC_ACTIVE, 1));

    /* Unused lit CRTC 126 explicitly turned off (R2). */
    assert(req_has(req, 126, P_CRTC_ACTIVE, 0));
    assert(req_has(req, 126, P_CRTC_MODE_ID, 0));

    /* Unused lit planes (44, overlay 70, cursor 103) explicitly turned off (R2). */
    assert(req_has(req, 44, P_PLANE_FB_ID, 0));
    assert(req_has(req, 44, P_PLANE_CRTC_ID, 0));
    assert(req_has(req, 70, P_PLANE_FB_ID, 0));
    assert(req_has(req, 70, P_PLANE_CRTC_ID, 0));
    assert(req_has(req, 103, P_PLANE_FB_ID, 0));
    assert(req_has(req, 103, P_PLANE_CRTC_ID, 0));

    /* Active primary plane 68 has 16.16 fixed-point SRC_W/SRC_H. */
    assert(req_has(req, 68, P_PLANE_FB_ID, 900));
    assert(req_has(req, 68, P_PLANE_SRC_W, (uint64_t)1920u << 16));
    assert(req_has(req, 68, P_PLANE_SRC_H, (uint64_t)1080u << 16));

    /* Partial enable: turn off DP-2 (148) -> connector 148 CRTC_ID=0, CRTC 120 off, plane 52 off. */
    rc = tam_kms_build_modeset(s, cfgs, 2, req, &err);
    assert(rc == TAM_KMS_OK);
    assert(req_has(req, 148, P_CONN_CRTC_ID, 0));
    assert(req_has(req, 120, P_CRTC_ACTIVE, 0));
    assert(req_has(req, 120, P_CRTC_MODE_ID, 0));
    assert(req_has(req, 52, P_PLANE_FB_ID, 0));
    assert(req_has(req, 52, P_PLANE_CRTC_ID, 0));

    /* Per-output pageflip (allow_modeset = false, touches only plane 68 + CRTC 108 gamma). */
    rc = tam_kms_build_pageflip(s, &cfgs[0], req, &err);
    assert(rc == TAM_KMS_OK);
    assert(req->allow_modeset == false);
    assert(req_has(req, 68, P_PLANE_FB_ID, 900));
    assert(req_has(req, 108, P_CRTC_GAMMA_LUT, 777));
    assert(!req_has(req, 128, P_CONN_CRTC_ID, 108));
    assert(!req_has(req, 114, P_CRTC_ACTIVE, 1));

    free(req);
    free(s);
}

static void test_dp_mst_appear_and_disappear(void)
{
    struct tam_kms_snapshot *s = make_b14_snapshot();
    /* Initially only HDMI-A-1 and DP-1 are lit; DP-2 disconnected; DP-MST connector 160 appears. */
    s->connectors[2].connection = TAM_KMS_CONN_DISCONNECTED;
    s->connectors[2].crtc_id = 0;
    s->crtcs[2].active = false;
    s->connector_count = 4;
    init_conn(&s->connectors[3], 160, "DP-3", TAM_KMS_CONN_CONNECTED, 0x0fu, 0);

    struct tam_kms_desired_output desired[3] = {
        {.connector_id = 128, .prev_crtc_id = 0},
        {.connector_id = 139, .prev_crtc_id = 0},
        {.connector_id = 160, .prev_crtc_id = 0}
    };
    struct tam_kms_routing routing;
    struct tam_kms_error err;
    enum tam_kms_result rc = tam_kms_solve_routing(s, desired, 3, 0, &routing, &err);
    assert(rc == TAM_KMS_OK);
    assert(routing.count == 3);
    assert(routing.routes[0].crtc_id == 108);
    assert(routing.routes[1].crtc_id == 114);
    assert(routing.routes[2].connector_id == 160);
    assert(routing.routes[2].crtc_id == 120); /* Next free CRTC in stable order. */

    /* Now DP-MST disappears (becomes disconnected). */
    s->connectors[3].connection = TAM_KMS_CONN_DISCONNECTED;
    rc = tam_kms_solve_routing(s, desired, 3, 0, &routing, &err);
    assert(rc == TAM_KMS_NO_CRTC);
    assert(routing.count == 2);
    assert(routing.unassigned_count == 1);
    assert(routing.unassigned_connectors[0] == 160);

    /* Modeset with the two remaining outputs explicitly detaches DP-3 (160). */
    struct tam_kms_output_config cfgs[2];
    memset(cfgs, 0, sizeof(cfgs));
    for (size_t i = 0; i < 2; ++i) {
        cfgs[i].connector_id = routing.routes[i].connector_id;
        cfgs[i].crtc_id = routing.routes[i].crtc_id;
        cfgs[i].primary_plane_id = routing.routes[i].primary_plane_id;
        cfgs[i].mode_blob_id = 800u + (uint32_t)i;
        cfgs[i].fb_id = 900u + (uint32_t)i;
        cfgs[i].src_w = 1920; cfgs[i].src_h = 1080;
        cfgs[i].crtc_w = 1920; cfgs[i].crtc_h = 1080;
    }
    struct tam_kms_request *req = calloc(1, sizeof(*req));
    assert(req != NULL);
    rc = tam_kms_build_modeset(s, cfgs, 2, req, &err);
    assert(rc == TAM_KMS_OK);
    assert(req_has(req, 160, P_CONN_CRTC_ID, 0));
    assert(req_has(req, 120, P_CRTC_ACTIVE, 0));

    /* Now DP-MST connector vanishes completely from the snapshot. */
    s->connector_count = 3;
    rc = tam_kms_solve_routing(s, desired, 3, 0, &routing, &err);
    assert(rc == TAM_KMS_NO_CRTC);
    assert(routing.count == 2);
    assert(routing.unassigned_count == 1);
    assert(routing.unassigned_connectors[0] == 160);

    free(req);
    free(s);
}

static void test_no_possible_crtc_and_backtracking(void)
{
    struct tam_kms_snapshot *s = calloc(1, sizeof(*s));
    assert(s != NULL);
    s->crtc_count = 2;
    init_crtc(&s->crtcs[0], 10, 0, false, 0);
    init_crtc(&s->crtcs[1], 11, 1, false, 0);
    s->plane_count = 2;
    init_plane(&s->planes[0], 20, TAM_KMS_PLANE_PRIMARY, 0x01u, 0, 0);
    init_plane(&s->planes[1], 21, TAM_KMS_PLANE_PRIMARY, 0x02u, 0, 0);

    /* Connector 100: flexible (CRTC 0 or 1); Connector 101: restricted (CRTC 0 only);
     * Connector 102: impossible (possible_crtcs = 0). */
    s->connector_count = 3;
    init_conn(&s->connectors[0], 100, "DP-1", TAM_KMS_CONN_CONNECTED, 0x03u, 0);
    init_conn(&s->connectors[1], 101, "HDMI-A-1", TAM_KMS_CONN_CONNECTED, 0x01u, 0);
    init_conn(&s->connectors[2], 102, "VGA-1", TAM_KMS_CONN_CONNECTED, 0x00u, 0);

    /* Request [100, 101]: greedy would give 100->CRTC 10 and starve 101;
     * backtracking must assign 100->CRTC 11 and 101->CRTC 10. */
    struct tam_kms_desired_output pair[2] = {
        {.connector_id = 100},
        {.connector_id = 101}
    };
    struct tam_kms_routing routing;
    struct tam_kms_error err;
    enum tam_kms_result rc = tam_kms_solve_routing(s, pair, 2, 0, &routing, &err);
    assert(rc == TAM_KMS_OK);
    assert(routing.count == 2);
    assert(routing.routes[0].connector_id == 100 && routing.routes[0].crtc_id == 11);
    assert(routing.routes[1].connector_id == 101 && routing.routes[1].crtc_id == 10);

    /* Request [100, 101, 102]: 102 has no possible CRTC -> TAM_KMS_NO_CRTC,
     * 100 and 101 still get valid routes. */
    struct tam_kms_desired_output triple[3] = {
        {.connector_id = 100},
        {.connector_id = 101},
        {.connector_id = 102}
    };
    rc = tam_kms_solve_routing(s, triple, 3, 0, &routing, &err);
    assert(rc == TAM_KMS_NO_CRTC);
    assert(routing.count == 2);
    assert(routing.unassigned_count == 1);
    assert(routing.unassigned_connectors[0] == 102);
    assert(err.object_id == 102);

    free(s);
}

static size_t build_in_formats_blob(uint8_t *buf, size_t cap)
{
    struct drm_format_modifier_blob hdr = {0};
    uint32_t formats[2] = {0x34325258u /* XR24 */, 0x34325241u /* AR24 */};
    struct drm_format_modifier mods[2] = {
        {.formats = 0x3u, .offset = 0, .modifier = 0},
        {.formats = 0x1u, .offset = 0, .modifier = UINT64_C(0x0200000000000001)}
    };
    hdr.version = FORMAT_BLOB_CURRENT;
    hdr.count_formats = 2;
    hdr.formats_offset = sizeof(hdr);
    hdr.count_modifiers = 2;
    hdr.modifiers_offset = sizeof(hdr) + sizeof(formats);
    size_t total = sizeof(hdr) + sizeof(formats) + sizeof(mods);
    assert(total <= cap);
    memcpy(buf, &hdr, sizeof(hdr));
    memcpy(buf + hdr.formats_offset, formats, sizeof(formats));
    memcpy(buf + hdr.modifiers_offset, mods, sizeof(mods));
    return total;
}

static void test_parse_in_formats(void)
{
    uint8_t buf[256];
    size_t len = build_in_formats_blob(buf, sizeof(buf));

    struct tam_kms_format fmts[8];
    size_t count = 0;
    struct tam_kms_error err;
    enum tam_kms_result rc = tam_kms_parse_in_formats(buf, len, fmts, 8, &count, &err);
    assert(rc == TAM_KMS_OK);
    assert(count == 2);
    assert(fmts[0].fourcc == 0x34325258u);
    assert(fmts[0].modifier_count == 2);
    assert(fmts[0].modifiers[0] == 0);
    assert(fmts[0].modifiers[1] == UINT64_C(0x0200000000000001));
    assert(fmts[1].fourcc == 0x34325241u);
    assert(fmts[1].modifier_count == 1);
    assert(fmts[1].modifiers[0] == 0);

    /* Truncated blob rejected. */
    rc = tam_kms_parse_in_formats(buf, 8, fmts, 8, &count, &err);
    assert(rc == TAM_KMS_INVALID);

    /* Bad version rejected. */
    buf[0] = 99;
    rc = tam_kms_parse_in_formats(buf, len, fmts, 8, &count, &err);
    assert(rc == TAM_KMS_UNSUPPORTED);
}

/* ---- Fake DRM ioctl harness for tam_kms_snapshot_read_with ---- */

struct fake_drm {
    uint8_t in_formats_blob[256];
    size_t in_formats_len;
};

static int fake_ioctl(void *ctx, int fd, unsigned long req, void *arg)
{
    struct fake_drm *f = (struct fake_drm *)ctx;
    (void)fd;

    if (req == DRM_IOCTL_SET_CLIENT_CAP) {
        return 0;
    }
    if (req == DRM_IOCTL_VERSION) {
        struct drm_version *v = (struct drm_version *)arg;
        const char *name = "amdgpu";
        if (v->name && v->name_len > 0)
            snprintf(v->name, v->name_len, "%s", name);
        v->name_len = strlen(name);
        return 0;
    }
    if (req == DRM_IOCTL_MODE_GETRESOURCES) {
        struct drm_mode_card_res *r = (struct drm_mode_card_res *)arg;
        uint32_t conns[3] = {128, 139, 148};
        uint32_t crtcs[3] = {108, 114, 120};
        if (r->connector_id_ptr)
            memcpy((void *)(uintptr_t)r->connector_id_ptr, conns, sizeof(conns));
        if (r->crtc_id_ptr)
            memcpy((void *)(uintptr_t)r->crtc_id_ptr, crtcs, sizeof(crtcs));
        r->count_connectors = 3;
        r->count_crtcs = 3;
        return 0;
    }
    if (req == DRM_IOCTL_MODE_GETCONNECTOR) {
        struct drm_mode_get_connector *c = (struct drm_mode_get_connector *)arg;
        c->connection = TAM_KMS_CONN_CONNECTED;
        c->mm_width = 600;
        c->mm_height = 340;
        uint32_t enc = 0;
        if (c->connector_id == 128) {
            c->connector_type = DRM_MODE_CONNECTOR_HDMIA;
            c->connector_type_id = 1;
            enc = 127;
        } else if (c->connector_id == 139) {
            c->connector_type = DRM_MODE_CONNECTOR_DisplayPort;
            c->connector_type_id = 1;
            enc = 138;
        } else if (c->connector_id == 148) {
            c->connector_type = DRM_MODE_CONNECTOR_DisplayPort;
            c->connector_type_id = 2;
            enc = 147;
        } else {
            errno = ENOENT;
            return -1;
        }
        struct drm_mode_modeinfo m = {
            .clock = 148500, .hdisplay = 1920, .vdisplay = 1080,
            .vrefresh = 60, .type = DRM_MODE_TYPE_PREFERRED, .name = "1920x1080"
        };
        if (c->modes_ptr && c->count_modes >= 1)
            memcpy((void *)(uintptr_t)c->modes_ptr, &m, sizeof(m));
        if (c->encoders_ptr && c->count_encoders >= 1)
            memcpy((void *)(uintptr_t)c->encoders_ptr, &enc, sizeof(enc));
        c->count_modes = 1;
        c->count_encoders = 1;
        return 0;
    }
    if (req == DRM_IOCTL_MODE_GETENCODER) {
        struct drm_mode_get_encoder *e = (struct drm_mode_get_encoder *)arg;
        e->possible_crtcs = 0x7u;
        return 0;
    }
    if (req == DRM_IOCTL_MODE_GETPLANERESOURCES) {
        struct drm_mode_get_plane_res *pr = (struct drm_mode_get_plane_res *)arg;
        uint32_t pids[3] = {68, 60, 52};
        if (pr->plane_id_ptr)
            memcpy((void *)(uintptr_t)pr->plane_id_ptr, pids, sizeof(pids));
        pr->count_planes = 3;
        return 0;
    }
    if (req == DRM_IOCTL_MODE_GETPLANE) {
        struct drm_mode_get_plane *p = (struct drm_mode_get_plane *)arg;
        if (p->plane_id == 68) { p->possible_crtcs = 0x1u; p->crtc_id = 108; p->fb_id = 161; }
        else if (p->plane_id == 60) { p->possible_crtcs = 0x2u; p->crtc_id = 114; p->fb_id = 167; }
        else if (p->plane_id == 52) { p->possible_crtcs = 0x4u; p->crtc_id = 120; p->fb_id = 173; }
        else { errno = ENOENT; return -1; }
        return 0;
    }
    if (req == DRM_IOCTL_MODE_OBJ_GETPROPERTIES) {
        struct drm_mode_obj_get_properties *op = (struct drm_mode_obj_get_properties *)arg;
        uint32_t ids[16];
        uint64_t vals[16];
        uint32_t n = 0;
        if (op->obj_type == DRM_MODE_OBJECT_CONNECTOR) {
            ids[n] = P_CONN_CRTC_ID;
            vals[n] = (op->obj_id == 128) ? 108 : (op->obj_id == 139 ? 114 : 120);
            n++;
        } else if (op->obj_type == DRM_MODE_OBJECT_CRTC) {
            ids[n] = P_CRTC_ACTIVE; vals[n++] = 1;
            ids[n] = P_CRTC_MODE_ID; vals[n++] = 500;
            ids[n] = P_CRTC_GAMMA_LUT; vals[n++] = 0;
            ids[n] = P_CRTC_GAMMA_LUT_SIZE; vals[n++] = 256;
        } else if (op->obj_type == DRM_MODE_OBJECT_PLANE) {
            uint64_t cid = (op->obj_id == 68) ? 108 : (op->obj_id == 60 ? 114 : 120);
            ids[n] = P_PLANE_TYPE; vals[n++] = TAM_KMS_PLANE_PRIMARY;
            ids[n] = P_PLANE_CRTC_ID; vals[n++] = cid;
            ids[n] = P_PLANE_FB_ID; vals[n++] = 161;
            ids[n] = P_PLANE_SRC_X; vals[n++] = 0;
            ids[n] = P_PLANE_SRC_Y; vals[n++] = 0;
            ids[n] = P_PLANE_SRC_W; vals[n++] = 0;
            ids[n] = P_PLANE_SRC_H; vals[n++] = 0;
            ids[n] = P_PLANE_CRTC_X; vals[n++] = 0;
            ids[n] = P_PLANE_CRTC_Y; vals[n++] = 0;
            ids[n] = P_PLANE_CRTC_W; vals[n++] = 0;
            ids[n] = P_PLANE_CRTC_H; vals[n++] = 0;
            ids[n] = P_PLANE_IN_FORMATS; vals[n++] = 700;
        }
        if (op->props_ptr && op->prop_values_ptr && op->count_props >= n) {
            memcpy((void *)(uintptr_t)op->props_ptr, ids, n * sizeof(uint32_t));
            memcpy((void *)(uintptr_t)op->prop_values_ptr, vals, n * sizeof(uint64_t));
        }
        op->count_props = n;
        return 0;
    }
    if (req == DRM_IOCTL_MODE_GETPROPERTY) {
        struct drm_mode_get_property *mp = (struct drm_mode_get_property *)arg;
        const char *name = "";
        switch (mp->prop_id) {
        case P_CONN_CRTC_ID: name = "CRTC_ID"; break;
        case P_CRTC_ACTIVE: name = "ACTIVE"; break;
        case P_CRTC_MODE_ID: name = "MODE_ID"; break;
        case P_CRTC_GAMMA_LUT: name = "GAMMA_LUT"; break;
        case P_CRTC_GAMMA_LUT_SIZE: name = "GAMMA_LUT_SIZE"; break;
        case P_PLANE_TYPE: name = "type"; break;
        case P_PLANE_CRTC_ID: name = "CRTC_ID"; break;
        case P_PLANE_FB_ID: name = "FB_ID"; break;
        case P_PLANE_SRC_X: name = "SRC_X"; break;
        case P_PLANE_SRC_Y: name = "SRC_Y"; break;
        case P_PLANE_SRC_W: name = "SRC_W"; break;
        case P_PLANE_SRC_H: name = "SRC_H"; break;
        case P_PLANE_CRTC_X: name = "CRTC_X"; break;
        case P_PLANE_CRTC_Y: name = "CRTC_Y"; break;
        case P_PLANE_CRTC_W: name = "CRTC_W"; break;
        case P_PLANE_CRTC_H: name = "CRTC_H"; break;
        case P_PLANE_IN_FORMATS: name = "IN_FORMATS"; break;
        default: break;
        }
        snprintf(mp->name, sizeof(mp->name), "%s", name);
        return 0;
    }
    if (req == DRM_IOCTL_MODE_GETPROPBLOB) {
        struct drm_mode_get_blob *b = (struct drm_mode_get_blob *)arg;
        if (b->blob_id == 700) {
            if (b->data && b->length >= f->in_formats_len)
                memcpy((void *)(uintptr_t)b->data, f->in_formats_blob, f->in_formats_len);
            b->length = (uint32_t)f->in_formats_len;
            return 0;
        }
        errno = ENOENT;
        return -1;
    }
    errno = EINVAL;
    return -1;
}

static void test_snapshot_read_end_to_end(void)
{
    struct fake_drm f = {0};
    f.in_formats_len = build_in_formats_blob(f.in_formats_blob, sizeof(f.in_formats_blob));

    struct tam_kms_snapshot *snap = NULL;
    struct tam_kms_error err;
    enum tam_kms_result rc = tam_kms_snapshot_read_with(42, &snap, &err, fake_ioctl, &f);
    assert(rc == TAM_KMS_OK);
    assert(snap != NULL);
    assert(strcmp(snap->driver, "amdgpu") == 0);
    assert(snap->connector_count == 3);
    assert(snap->crtc_count == 3);
    assert(snap->plane_count == 3);

    assert(strcmp(snap->connectors[0].name, "HDMI-A-1") == 0);
    assert(strcmp(snap->connectors[1].name, "DP-1") == 0);
    assert(strcmp(snap->connectors[2].name, "DP-2") == 0);
    assert(snap->connectors[0].possible_crtcs == 0x7u);
    assert(snap->connectors[0].crtc_id == 108);
    assert(snap->connectors[1].crtc_id == 114);
    assert(snap->connectors[2].crtc_id == 120);
    assert(snap->connectors[0].mode_count == 1);
    assert(snap->connectors[0].modes[0].hdisplay == 1920);
    assert(snap->crtcs[0].gamma_lut_size == 256);
    assert(snap->planes[0].type == TAM_KMS_PLANE_PRIMARY);
    assert(snap->planes[0].format_count == 2);
    assert(snap->planes[0].formats[0].fourcc == 0x34325258u);

    /* Feed the read snapshot into solver with B14 rotated prev_crtc_id. */
    struct tam_kms_desired_output desired[3] = {
        {.connector_id = 128, .prev_crtc_id = 114},
        {.connector_id = 139, .prev_crtc_id = 120},
        {.connector_id = 148, .prev_crtc_id = 108}
    };
    struct tam_kms_routing routing;
    rc = tam_kms_solve_routing(snap, desired, 3, 0, &routing, &err);
    assert(rc == TAM_KMS_OK);
    assert(routing.routes[0].crtc_id == 108);
    assert(routing.routes[1].crtc_id == 114);
    assert(routing.routes[2].crtc_id == 120);

    tam_kms_snapshot_free(snap);
}

/* ---- K2 tests: apply, blobs, dmabuf FB import, flip events, uevents ---- */

struct fake_apply_ctx {
    uint32_t last_flags;
    uint32_t last_count_objs;
    uint32_t last_total_props;
    uint64_t last_user_data;
    int atomic_errno;

    uint32_t next_blob_id;
    int blob_destroy_calls;
    uint32_t last_destroyed_blob;

    int prime_calls;
    int gem_close_calls;
    int addfb2_calls;
    uint32_t last_addfb2_flags;
    uint64_t last_addfb2_modifier;
    bool closefb_unsupported;
    int closefb_calls;
    int rmfb_calls;
};

static int fake_apply_ioctl(void *ctx, int fd, unsigned long req, void *arg)
{
    struct fake_apply_ctx *a = (struct fake_apply_ctx *)ctx;
    (void)fd;

    if (req == DRM_IOCTL_MODE_ATOMIC) {
        struct drm_mode_atomic *at = (struct drm_mode_atomic *)arg;
        a->last_flags = at->flags;
        a->last_count_objs = at->count_objs;
        a->last_user_data = at->user_data;
        const uint32_t *counts = (const uint32_t *)(uintptr_t)at->count_props_ptr;
        uint32_t tot = 0;
        for (uint32_t i = 0; i < at->count_objs; ++i) tot += counts[i];
        a->last_total_props = tot;
        if (a->atomic_errno != 0) {
            errno = a->atomic_errno;
            return -1;
        }
        return 0;
    }
    if (req == DRM_IOCTL_MODE_CREATEPROPBLOB) {
        struct drm_mode_create_blob *cb = (struct drm_mode_create_blob *)arg;
        assert(cb->data != 0 && cb->length > 0);
        cb->blob_id = ++a->next_blob_id;
        return 0;
    }
    if (req == DRM_IOCTL_MODE_DESTROYPROPBLOB) {
        struct drm_mode_destroy_blob *db = (struct drm_mode_destroy_blob *)arg;
        a->blob_destroy_calls++;
        a->last_destroyed_blob = db->blob_id;
        return 0;
    }
    if (req == DRM_IOCTL_PRIME_FD_TO_HANDLE) {
        struct drm_prime_handle *ph = (struct drm_prime_handle *)arg;
        a->prime_calls++;
        /* Return the same handle for both planes to test GEM_CLOSE dedup. */
        ph->handle = 77;
        return 0;
    }
    if (req == DRM_IOCTL_GEM_CLOSE) {
        a->gem_close_calls++;
        return 0;
    }
    if (req == DRM_IOCTL_MODE_ADDFB2) {
        struct drm_mode_fb_cmd2 *cmd = (struct drm_mode_fb_cmd2 *)arg;
        a->addfb2_calls++;
        a->last_addfb2_flags = cmd->flags;
        a->last_addfb2_modifier = cmd->modifier[0];
        cmd->fb_id = 333;
        return 0;
    }
#ifdef DRM_IOCTL_MODE_CLOSEFB
    if (req == DRM_IOCTL_MODE_CLOSEFB) {
        a->closefb_calls++;
        if (a->closefb_unsupported) {
            errno = EINVAL;
            return -1;
        }
        return 0;
    }
#endif
    if (req == DRM_IOCTL_MODE_RMFB) {
        a->rmfb_calls++;
        return 0;
    }
    errno = EINVAL;
    return -1;
}

static void test_apply_blobs_and_fb_import(void)
{
    struct fake_apply_ctx actx = {.next_blob_id = 900};
    struct tam_kms_error err;

    /* Atomic apply grouping & flags. */
    struct tam_kms_request *req = calloc(1, sizeof(*req));
    assert(req != NULL);
    req->allow_modeset = true;
    req->entries[0] = (struct tam_kms_prop_entry){.obj_id = 128, .prop_id = 10, .value = 108};
    req->entries[1] = (struct tam_kms_prop_entry){.obj_id = 108, .prop_id = 20, .value = 1};
    req->entries[2] = (struct tam_kms_prop_entry){.obj_id = 108, .prop_id = 21, .value = 901};
    req->count = 3;

    enum tam_kms_result rc = tam_kms_apply_with(5, req,
        TAM_KMS_APPLY_TEST_ONLY | TAM_KMS_APPLY_NONBLOCK, 0x1234u,
        &err, fake_apply_ioctl, &actx);
    assert(rc == TAM_KMS_OK);
    assert(actx.last_count_objs == 2);
    assert(actx.last_total_props == 3);
    assert(actx.last_user_data == 0x1234u);
    assert((actx.last_flags & DRM_MODE_ATOMIC_TEST_ONLY) != 0);
    assert((actx.last_flags & DRM_MODE_ATOMIC_NONBLOCK) != 0);
    assert((actx.last_flags & DRM_MODE_ATOMIC_ALLOW_MODESET) != 0);

    actx.atomic_errno = EINVAL;
    rc = tam_kms_apply_with(5, req, TAM_KMS_APPLY_TEST_ONLY, 0,
        &err, fake_apply_ioctl, &actx);
    assert(rc == TAM_KMS_IO && err.system_errno == EINVAL);
    free(req);

    /* Mode and gamma LUT blobs + previous-master unowned safety. */
    struct tam_kms_mode mode = {.clock = 148500, .hdisplay = 1920, .vdisplay = 1080, .name = "1920x1080"};
    struct tam_kms_blob mblob = {0};
    rc = tam_kms_blob_create_mode_with(5, &mode, &mblob, &err, fake_apply_ioctl, &actx);
    assert(rc == TAM_KMS_OK && mblob.owned && mblob.id == 901);

    struct tam_kms_gamma_lut_entry lut[4] = {{0, 0, 0, 0}, {21845, 21845, 21845, 0},
        {43690, 43690, 43690, 0}, {65535, 65535, 65535, 0}};
    struct tam_kms_blob gblob = {0};
    rc = tam_kms_blob_create_gamma_with(5, lut, 4, &gblob, &err, fake_apply_ioctl, &actx);
    assert(rc == TAM_KMS_OK && gblob.owned && gblob.id == 902);

    struct tam_kms_blob foreign = {.id = 501, .owned = false};
    rc = tam_kms_blob_destroy_with(5, &foreign, &err, fake_apply_ioctl, &actx);
    assert(rc == TAM_KMS_OK && actx.blob_destroy_calls == 0);

    rc = tam_kms_blob_destroy_with(5, &mblob, &err, fake_apply_ioctl, &actx);
    assert(rc == TAM_KMS_OK && !mblob.owned && mblob.id == 0 && actx.blob_destroy_calls == 1);
    rc = tam_kms_blob_destroy_with(5, &gblob, &err, fake_apply_ioctl, &actx);
    assert(rc == TAM_KMS_OK && !gblob.owned && gblob.id == 0 && actx.blob_destroy_calls == 2);

    /* DMABUF FB import with modifier + GEM_CLOSE dedup + CLOSEFB / RMFB fallback. */
    struct tam_kms_dmabuf dmabuf = {
        .width = 1920, .height = 1080, .fourcc = 0x34325258u,
        .modifier = UINT64_C(0x0200000000000001), .has_modifier = true,
        .num_planes = 2, .fds = {10, 11, -1, -1}, .strides = {7680, 7680, 0, 0},
        .offsets = {0, 8294400, 0, 0}
    };
    struct tam_kms_fb fb = {0};
    rc = tam_kms_fb_import_dmabuf_with(5, &dmabuf, &fb, &err, fake_apply_ioctl, &actx);
    assert(rc == TAM_KMS_OK && fb.owned && fb.fb_id == 333);
    assert(actx.prime_calls == 2);
    assert(actx.gem_close_calls == 1); /* Deduplicated handle 77 closed once. */
    assert((actx.last_addfb2_flags & DRM_MODE_FB_MODIFIERS) != 0);
    assert(actx.last_addfb2_modifier == UINT64_C(0x0200000000000001));

    rc = tam_kms_fb_destroy_with(5, &fb, &err, fake_apply_ioctl, &actx);
    assert(rc == TAM_KMS_OK && !fb.owned && fb.fb_id == 0);
    assert(actx.closefb_calls == 1 && actx.rmfb_calls == 0);

    /* Fallback to RMFB when CLOSEFB returns EINVAL. */
    actx.closefb_unsupported = true;
    fb.fb_id = 444;
    fb.owned = true;
    rc = tam_kms_fb_destroy_with(5, &fb, &err, fake_apply_ioctl, &actx);
    assert(rc == TAM_KMS_OK && actx.rmfb_calls == 1);
}

struct fake_dumb {
    int created, destroyed, fbs, fbs_closed;
    uint32_t pitch;
    unsigned long fail_req;
};

static int fake_dumb_ioctl(void *ctx, int fd, unsigned long req, void *arg)
{
    struct fake_dumb *d = (struct fake_dumb *)ctx;
    (void)fd;
    if (req == d->fail_req) {
        errno = ENOSPC;
        return -1;
    }
    if (req == DRM_IOCTL_MODE_CREATE_DUMB) {
        struct drm_mode_create_dumb *c = (struct drm_mode_create_dumb *)arg;
        assert(c->bpp == 32);
        c->pitch = d->pitch;
        c->size = (uint64_t)d->pitch * c->height;
        c->handle = 7;
        d->created++;
        return 0;
    }
    if (req == DRM_IOCTL_MODE_ADDFB2) {
        struct drm_mode_fb_cmd2 *cmd = (struct drm_mode_fb_cmd2 *)arg;
        assert(cmd->pixel_format == 0x34325258u && cmd->handles[0] == 7 &&
            cmd->pitches[0] == d->pitch);
        cmd->fb_id = 555;
        d->fbs++;
        return 0;
    }
    if (req == DRM_IOCTL_MODE_MAP_DUMB) {
        ((struct drm_mode_map_dumb *)arg)->offset = 0;
        return 0;
    }
    if (req == DRM_IOCTL_MODE_DESTROY_DUMB) {
        assert(((struct drm_mode_destroy_dumb *)arg)->handle == 7);
        d->destroyed++;
        return 0;
    }
    /* CLOSEFB, or RMFB where the headers lack it. */
    d->fbs_closed++;
    return 0;
}

static void test_dumb_buffers(void)
{
    /* A plain file stands in for the card, so the mapping is real. */
    FILE *file = tmpfile();
    assert(file != NULL && ftruncate(fileno(file), 64 * 4) == 0);
    int fd = fileno(file);
    struct tam_kms_error err;
    struct tam_kms_dumb buf;

    struct fake_dumb d = {.pitch = 64};
    enum tam_kms_result rc = tam_kms_dumb_create_with(fd, 10, 4, &buf, &err,
        fake_dumb_ioctl, &d);
    assert(rc == TAM_KMS_OK && buf.pitch == 64 && buf.size == 256);
    assert(buf.fb.fb_id == 555 && buf.fb.owned && buf.map != NULL);
    memset(buf.map, 0x5a, buf.size);
    rc = tam_kms_dumb_destroy_with(fd, &buf, &err, fake_dumb_ioctl, &d);
    assert(rc == TAM_KMS_OK && buf.map == NULL && buf.handle == 0);
    assert(d.created == 1 && d.destroyed == 1 && d.fbs == 1 &&
        d.fbs_closed == 1);
    /* A second destroy does nothing. */
    rc = tam_kms_dumb_destroy_with(fd, &buf, &err, fake_dumb_ioctl, &d);
    assert(rc == TAM_KMS_OK && d.destroyed == 1 && d.fbs_closed == 1);

    /* Each failure leaves nothing behind. */
    const unsigned long steps[] = {DRM_IOCTL_MODE_CREATE_DUMB,
        DRM_IOCTL_MODE_ADDFB2, DRM_IOCTL_MODE_MAP_DUMB};
    for (size_t i = 0; i < sizeof(steps) / sizeof(steps[0]); ++i) {
        struct fake_dumb f = {.pitch = 64, .fail_req = steps[i]};
        rc = tam_kms_dumb_create_with(fd, 10, 4, &buf, &err,
            fake_dumb_ioctl, &f);
        assert(rc == TAM_KMS_IO && err.system_errno == ENOSPC);
        assert(buf.handle == 0 && buf.map == NULL && !buf.fb.owned);
        assert(f.created == f.destroyed && f.fbs == f.fbs_closed);
    }

    /* A pitch too small for the width is refused, not written past. */
    struct fake_dumb small = {.pitch = 16};
    rc = tam_kms_dumb_create_with(fd, 10, 4, &buf, &err, fake_dumb_ioctl,
        &small);
    assert(rc == TAM_KMS_INVALID && small.destroyed == 1 && small.fbs == 0);
    rc = tam_kms_dumb_create_with(fd, 0, 4, &buf, &err, fake_dumb_ioctl,
        &small);
    assert(rc == TAM_KMS_INVALID && small.created == 1);
    fclose(file);
}

struct flip_log {
    size_t count;
    struct tam_kms_flip_event events[4];
};

static void record_flip(const struct tam_kms_flip_event *ev, void *ctx)
{
    struct flip_log *log = (struct flip_log *)ctx;
    if (log->count < 4) log->events[log->count++] = *ev;
}

static void test_flip_event_dispatch_and_uevent_parse(void)
{
    int pfd[2];
    assert(pipe(pfd) == 0);
    int fl = fcntl(pfd[0], F_GETFL, 0);
    assert(fl >= 0 && fcntl(pfd[0], F_SETFL, fl | O_NONBLOCK) == 0);

    struct drm_event_vblank evs[2] = {
        {
            .base = {.type = DRM_EVENT_FLIP_COMPLETE, .length = sizeof(struct drm_event_vblank)},
            .user_data = 0xaaaa, .tv_sec = 100, .tv_usec = 250000,
            .sequence = 42, .crtc_id = 108
        },
        {
            .base = {.type = DRM_EVENT_FLIP_COMPLETE, .length = sizeof(struct drm_event_vblank)},
            .user_data = 0xbbbb, .tv_sec = 100, .tv_usec = 266667,
            .sequence = 43, .crtc_id = 114
        }
    };
    assert(write(pfd[1], evs, sizeof(evs)) == (ssize_t)sizeof(evs));

    struct flip_log log = {0};
    size_t dispatched = 0;
    struct tam_kms_error err;
    enum tam_kms_result rc = tam_kms_dispatch_events(pfd[0], record_flip, &log, &dispatched, &err);
    assert(rc == TAM_KMS_OK && dispatched == 2 && log.count == 2);
    assert(log.events[0].crtc_id == 108 && log.events[0].sequence == 42 && log.events[0].user_data == 0xaaaa);
    assert(log.events[1].crtc_id == 114 && log.events[1].sequence == 43 && log.events[1].tv_usec == 266667);

    /* Non-blocking empty pipe returns TAM_KMS_OK with 0 dispatched. */
    rc = tam_kms_dispatch_events(pfd[0], record_flip, &log, &dispatched, &err);
    assert(rc == TAM_KMS_OK && dispatched == 0);
    close(pfd[0]);
    close(pfd[1]);

    /* Pure netlink uevent payload parser. */
    static const char payload[] =
        "change@/devices/pci0000:00/0000:05:00.0/drm/card1\0"
        "ACTION=change\0"
        "SUBSYSTEM=drm\0"
        "DEVNAME=dri/card1\0"
        "HOTPLUG=1\0"
        "CONNECTOR=139\0";
    struct tam_kms_uevent uev;
    rc = tam_kms_uevent_parse(payload, sizeof(payload), &uev);
    assert(rc == TAM_KMS_OK);
    assert(uev.hotplug == true);
    assert(uev.lease == false);
    assert(uev.connector_id == 139);
    assert(strcmp(uev.action, "change") == 0);
    assert(strcmp(uev.subsystem, "drm") == 0);
    assert(strcmp(uev.devname, "dri/card1") == 0);
}

int main(void)
{
    test_b14_resume_keeps_kernel_routing_and_modesets_whole_device();
    test_dp_mst_appear_and_disappear();
    test_no_possible_crtc_and_backtracking();
    test_parse_in_formats();
    test_snapshot_read_end_to_end();
    test_apply_blobs_and_fb_import();
    test_dumb_buffers();
    test_flip_event_dispatch_and_uevent_parse();
    printf("test_kms: all 8 suites passed\n");
    return 0;
}
