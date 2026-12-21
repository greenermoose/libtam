/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Experimental compositor device-access session over systemd-logind (not frozen
 * at 1.0; fd-based, libc-only, zero libdbus-1 / libsystemd / libseat / libudev
 * runtime dependency).
 *
 * Self-contained C17 header: no D-Bus, systemd, or Linux kernel header leaks.
 * Zero steady-state heap allocations during dispatch, device open/close, or
 * VT switching. */
#ifndef TAM_SESSION_H
#define TAM_SESSION_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

#ifdef __cplusplus
extern "C" {
#endif

#define TAM_SESSION_MAX_DEVICES 64
#define TAM_SESSION_MAX_EVENTS  32
#define TAM_SESSION_PATH_MAX    128

enum tam_session_result {
	TAM_SESSION_OK = 0,
	TAM_SESSION_INVALID,
	TAM_SESSION_IO,
	TAM_SESSION_AUTH,
	TAM_SESSION_PROTOCOL,
	TAM_SESSION_REMOTE_ERROR,
	TAM_SESSION_PERMISSION,
	TAM_SESSION_BUSY,
	TAM_SESSION_NOT_FOUND,
	TAM_SESSION_LIMIT,
	TAM_SESSION_DISCONNECTED,
	TAM_SESSION_NOMEM
};

struct tam_session_error {
	enum tam_session_result code;
	int system_errno;
	char message[160];
};

enum tam_session_event_kind {
	TAM_SESSION_EVENT_ACTIVE_CHANGED = 1,
	TAM_SESSION_EVENT_DEVICE_PAUSED,
	TAM_SESSION_EVENT_DEVICE_RESUMED,
	TAM_SESSION_EVENT_DEVICE_GONE,
	TAM_SESSION_EVENT_DISCONNECTED
};

struct tam_session_event {
	enum tam_session_event_kind kind;
	bool active;
	uint32_t major;
	uint32_t minor;
};

struct tam_session_gpu_info {
	char path[64];
	uint32_t major;
	uint32_t minor;
	bool boot_vga;
};

/* Injectable transport/OS seam for deterministic hardware-free testing.
 * Production callers use tam_session_open(); tests use tam_session_open_with(). */
struct tam_session_transport_ops {
	int (*connect_bus)(void *ctx, int *out_errno);
	ssize_t (*send_bytes)(void *ctx, int fd, const void *buf, size_t len,
		int *out_errno);
	ssize_t (*recv_chunk)(void *ctx, int fd, void *buf, size_t len,
		int *out_fds, size_t max_fds, size_t *out_nfds, int *out_errno);
	int (*poll_fd)(void *ctx, int fd, short events, int timeout_ms,
		int *out_errno);
	void (*close_fd)(void *ctx, int fd);
	int (*stat_device)(void *ctx, const char *path,
		uint32_t *out_major, uint32_t *out_minor, int *out_errno);
	uid_t (*get_uid)(void *ctx);
	pid_t (*get_pid)(void *ctx);
};

struct tam_session;

/* Open a logind device-access session on the system bus and TakeControl(false).
 * If session_id_hint is NULL or empty, checks XDG_SESSION_ID, then "auto",
 * falling back to GetSessionByPID(0). */
enum tam_session_result tam_session_open(const char *session_id_hint,
	struct tam_session **out, struct tam_session_error *err);

enum tam_session_result tam_session_open_with(const char *session_id_hint,
	const struct tam_session_transport_ops *ops, void *ops_ctx,
	struct tam_session **out, struct tam_session_error *err);

/* Release all still-open devices via ReleaseDevice, call ReleaseControl, and
 * close the system-bus socket. Safe to call with NULL. */
void tam_session_close(struct tam_session *s);

/* Non-blocking system-bus fd for integrating into wl_event_loop or tam_loop. */
int tam_session_fd(const struct tam_session *s);

bool tam_session_is_active(const struct tam_session *s);
unsigned int tam_session_vt(const struct tam_session *s);
const char *tam_session_seat_name(const struct tam_session *s);
const char *tam_session_object_path(const struct tam_session *s);

/* Open a character device (DRM card or evdev node) via logind TakeDevice.
 * Returns a CLOEXEC fd in *out_fd. Any signals arriving before the reply are
 * queued internally and returned by tam_session_dispatch(). */
enum tam_session_result tam_session_open_device(struct tam_session *s,
	const char *path, int *out_fd, struct tam_session_error *err);

/* Release a device previously opened via tam_session_open_device() and close
 * its fd. */
enum tam_session_result tam_session_close_device(struct tam_session *s,
	int fd, struct tam_session_error *err);

/* Request a VT switch via org.freedesktop.login1.Seat.SwitchTo(vt). */
enum tam_session_result tam_session_switch_vt(struct tam_session *s,
	unsigned int vt, struct tam_session_error *err);

/* Read pending messages from the system-bus socket (non-blocking), update
 * internal active state, acknowledge PauseDevice("pause") with
 * PauseDeviceComplete, close duplicate ResumeDevice fds, and drain up to
 * max_events events into events[]. */
enum tam_session_result tam_session_dispatch(struct tam_session *s,
	struct tam_session_event *events, size_t max_events, size_t *out_count,
	struct tam_session_error *err);

/* Enumerate primary DRM character devices (/dev/dri/card*, major 226,
 * minor < 64), sorted with boot_vga first, then ascending card number. */
enum tam_session_result tam_session_find_gpus(
	struct tam_session_gpu_info *out, size_t max_gpus, size_t *out_count,
	struct tam_session_error *err);

/* Testable variant scanning custom /dev/dri and /sys/class/drm directories. */
enum tam_session_result tam_session_find_gpus_at(
	const char *dev_dri_dir, const char *sys_drm_dir,
	struct tam_session_gpu_info *out, size_t max_gpus, size_t *out_count,
	struct tam_session_error *err);

#ifdef __cplusplus
}
#endif

#endif
