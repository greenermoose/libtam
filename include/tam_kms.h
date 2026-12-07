#ifndef TAM_KMS_H
#define TAM_KMS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Compositor-mode atomic KMS module (fd-based, session-agnostic, no libdrm
 * runtime dependency). Pure solver and request builder have no OS calls so
 * they can be tested on synthetic topologies without hardware. */

#define TAM_KMS_MAX_CONNECTORS 32
#define TAM_KMS_MAX_CRTCS      16
#define TAM_KMS_MAX_PLANES     64
#define TAM_KMS_MAX_MODES      64
#define TAM_KMS_MAX_FORMATS    64
#define TAM_KMS_MAX_MODIFIERS  32
#define TAM_KMS_MAX_PROPS      1024

/* Connector connection values matching Linux DRM_MODE_*. */
#define TAM_KMS_CONN_CONNECTED    1u
#define TAM_KMS_CONN_DISCONNECTED 2u
#define TAM_KMS_CONN_UNKNOWN      3u

/* Solver flags. */
#define TAM_KMS_SOLVE_IGNORE_HISTORY (1u << 0)

enum tam_kms_result {
    TAM_KMS_OK = 0,
    TAM_KMS_INVALID,
    TAM_KMS_IO,
    TAM_KMS_LIMIT,
    TAM_KMS_STALE,
    TAM_KMS_UNSUPPORTED,
    TAM_KMS_NO_CRTC,
    TAM_KMS_NOMEM
};

enum tam_kms_plane_type {
    TAM_KMS_PLANE_OVERLAY = 0,
    TAM_KMS_PLANE_PRIMARY = 1,
    TAM_KMS_PLANE_CURSOR  = 2
};

struct tam_kms_error {
    enum tam_kms_result code;
    int system_errno;
    uint32_t object_id;
    char message[160];
};

/* Mirror of struct drm_mode_modeinfo so public headers stay self-contained. */
struct tam_kms_mode {
    uint32_t clock;
    uint16_t hdisplay;
    uint16_t hsync_start;
    uint16_t hsync_end;
    uint16_t htotal;
    uint16_t hskew;
    uint16_t vdisplay;
    uint16_t vsync_start;
    uint16_t vsync_end;
    uint16_t vtotal;
    uint16_t vscan;
    uint32_t vrefresh;
    uint32_t flags;
    uint32_t type;
    char name[32];
};

struct tam_kms_format {
    uint32_t fourcc;
    size_t modifier_count;
    uint64_t modifiers[TAM_KMS_MAX_MODIFIERS];
};

struct tam_kms_conn_props {
    uint32_t crtc_id;
    uint32_t link_status;
    uint32_t non_desktop;
    uint32_t max_bpc;
};

struct tam_kms_crtc_props {
    uint32_t active;
    uint32_t mode_id;
    uint32_t gamma_lut;
    uint32_t gamma_lut_size;
    uint32_t vrr_enabled;
};

struct tam_kms_plane_props {
    uint32_t type;
    uint32_t crtc_id;
    uint32_t fb_id;
    uint32_t src_x;
    uint32_t src_y;
    uint32_t src_w;
    uint32_t src_h;
    uint32_t crtc_x;
    uint32_t crtc_y;
    uint32_t crtc_w;
    uint32_t crtc_h;
    uint32_t in_formats;
};

struct tam_kms_connector {
    uint32_t id;
    char name[40];
    uint32_t connection;
    uint32_t possible_crtcs;
    uint32_t crtc_id;
    uint32_t mm_width;
    uint32_t mm_height;
    uint32_t subpixel;
    bool non_desktop;
    size_t mode_count;
    struct tam_kms_mode modes[TAM_KMS_MAX_MODES];
    struct tam_kms_conn_props props;
};

struct tam_kms_crtc {
    uint32_t id;
    uint32_t index;
    bool active;
    uint32_t mode_id;
    uint32_t gamma_lut_id;
    uint32_t gamma_lut_size;
    struct tam_kms_crtc_props props;
};

struct tam_kms_plane {
    uint32_t id;
    enum tam_kms_plane_type type;
    uint32_t possible_crtcs;
    uint32_t crtc_id;
    uint32_t fb_id;
    size_t format_count;
    struct tam_kms_format formats[TAM_KMS_MAX_FORMATS];
    struct tam_kms_plane_props props;
};

struct tam_kms_snapshot {
    char driver[64];
    size_t connector_count;
    size_t crtc_count;
    size_t plane_count;
    struct tam_kms_connector connectors[TAM_KMS_MAX_CONNECTORS];
    struct tam_kms_crtc crtcs[TAM_KMS_MAX_CRTCS];
    struct tam_kms_plane planes[TAM_KMS_MAX_PLANES];
};

/* ---- Read side (R1) ---- */

typedef int (*tam_kms_ioctl_fn)(void *ctx, int fd, unsigned long req, void *arg);

/* Read a fresh KMS snapshot from a caller-supplied DRM fd (R1).
 * Enables DRM_CLIENT_CAP_UNIVERSAL_PLANES and DRM_CLIENT_CAP_ATOMIC on fd,
 * caches property IDs, resolves connector possible_crtcs from encoders, and
 * parses plane IN_FORMATS blobs. On success, caller frees *out with
 * tam_kms_snapshot_free(). */
enum tam_kms_result tam_kms_snapshot_read(int fd,
    struct tam_kms_snapshot **out, struct tam_kms_error *err);

/* Deterministic test seam: uses ioctl_fn instead of ioctl(2). */
enum tam_kms_result tam_kms_snapshot_read_with(int fd,
    struct tam_kms_snapshot **out, struct tam_kms_error *err,
    tam_kms_ioctl_fn ioctl_fn, void *ctx);

void tam_kms_snapshot_free(struct tam_kms_snapshot *snap);

/* Pure parser for a kernel drm_format_modifier_blob (plane IN_FORMATS). */
enum tam_kms_result tam_kms_parse_in_formats(const void *blob, size_t len,
    struct tam_kms_format *out, size_t max_formats, size_t *out_count,
    struct tam_kms_error *err);

/* ---- Pure routing solver (R3) ---- */

struct tam_kms_desired_output {
    uint32_t connector_id;
    uint32_t prev_crtc_id; /* 0 if none */
};

struct tam_kms_route {
    uint32_t connector_id;
    uint32_t crtc_id;
    uint32_t crtc_index;
    uint32_t primary_plane_id;
    uint32_t cursor_plane_id; /* 0 if none available */
};

struct tam_kms_routing {
    size_t count;
    struct tam_kms_route routes[TAM_KMS_MAX_CONNECTORS];
    size_t unassigned_count;
    uint32_t unassigned_connectors[TAM_KMS_MAX_CONNECTORS];
};

/* Pure routing solver (R3).
 * Priority unless TAM_KMS_SOLVE_IGNORE_HISTORY is set:
 *   1. Keep the kernel's current connector->CRTC routing (snap->connectors[i].crtc_id)
 *      whenever valid and conflict-free (zero flicker at handoff, eliminates B14).
 *   2. Keep prev_crtc_id if valid and free.
 *   3. Exact backtracking assignment in deterministic stable order over possible_crtcs.
 * Each assigned CRTC is paired with a unique PRIMARY plane (and optional CURSOR plane).
 * If any desired connector cannot be assigned, its id is recorded in
 * out->unassigned_connectors and TAM_KMS_NO_CRTC is returned while valid routes
 * for the remaining connectors are still populated in out->routes. */
enum tam_kms_result tam_kms_solve_routing(const struct tam_kms_snapshot *snap,
    const struct tam_kms_desired_output *desired, size_t desired_count,
    unsigned int flags, struct tam_kms_routing *out, struct tam_kms_error *err);

/* ---- Pure atomic request builder (R2) ---- */

struct tam_kms_prop_entry {
    uint32_t obj_id;
    uint32_t prop_id;
    uint64_t value;
};

struct tam_kms_request {
    bool allow_modeset;
    size_t count;
    struct tam_kms_prop_entry entries[TAM_KMS_MAX_PROPS];
};

struct tam_kms_output_config {
    uint32_t connector_id;
    uint32_t crtc_id;
    uint32_t primary_plane_id;
    uint32_t mode_blob_id;
    uint32_t fb_id;
    uint32_t src_w;  /* integer pixels; converted to 16.16 fixed point */
    uint32_t src_h;
    int32_t crtc_x;
    int32_t crtc_y;
    uint32_t crtc_w;
    uint32_t crtc_h;
    bool has_gamma_lut;
    uint32_t gamma_lut_blob_id; /* 0 clears GAMMA_LUT */
};

/* Build a whole-device atomic modeset request (R2).
 * Always sets out->allow_modeset = true and explicitly names every connector,
 * CRTC, and plane in snap: enabled outputs are configured, and every unused
 * connector (CRTC_ID=0), CRTC (ACTIVE=0, MODE_ID=0), and plane (FB_ID=0,
 * CRTC_ID=0) is explicitly turned off. */
enum tam_kms_result tam_kms_build_modeset(const struct tam_kms_snapshot *snap,
    const struct tam_kms_output_config *outputs, size_t output_count,
    struct tam_kms_request *out, struct tam_kms_error *err);

/* Build a per-output non-modeset page flip request (R2).
 * Sets out->allow_modeset = false and updates only the output's primary plane
 * (and GAMMA_LUT on its CRTC if has_gamma_lut is true). */
enum tam_kms_result tam_kms_build_pageflip(const struct tam_kms_snapshot *snap,
    const struct tam_kms_output_config *output,
    struct tam_kms_request *out, struct tam_kms_error *err);

#ifdef __cplusplus
}
#endif

#endif
