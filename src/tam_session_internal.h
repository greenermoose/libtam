/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef TAM_SESSION_INTERNAL_H
#define TAM_SESSION_INTERNAL_H

#include "tam_session.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Bounded D-Bus v1 message and fd limits (allocated once inside struct
 * tam_session; never placed on the stack so frames stay well under 4 KiB). */
#define TAM_DBUS_MAX_MSG  16384u
#define TAM_DBUS_MAX_FDS  16u
#define TAM_DBUS_RX_CAP   (TAM_DBUS_MAX_MSG * 2u)
#define TAM_DBUS_CALL_TIMEOUT_MS 5000

/* D-Bus message types. */
#define TAM_DBUS_MSG_METHOD_CALL   1u
#define TAM_DBUS_MSG_METHOD_RETURN 2u
#define TAM_DBUS_MSG_ERROR         3u
#define TAM_DBUS_MSG_SIGNAL        4u

/* D-Bus message flags. */
#define TAM_DBUS_FLAG_NO_REPLY 1u

/* D-Bus header field codes. */
#define TAM_DBUS_HDR_PATH         1u
#define TAM_DBUS_HDR_INTERFACE    2u
#define TAM_DBUS_HDR_MEMBER       3u
#define TAM_DBUS_HDR_ERROR_NAME   4u
#define TAM_DBUS_HDR_REPLY_SERIAL 5u
#define TAM_DBUS_HDR_DESTINATION  6u
#define TAM_DBUS_HDR_SENDER       7u
#define TAM_DBUS_HDR_SIGNATURE    8u
#define TAM_DBUS_HDR_UNIX_FDS     9u

struct tam_dbus_header {
	uint8_t endian;
	uint8_t type;
	uint8_t flags;
	uint8_t version;
	uint32_t body_len;
	uint32_t serial;
	uint32_t reply_serial;
	uint32_t unix_fds;
	size_t body_offset;
	size_t total_len;
	char path[128];
	char interface[128];
	char member[64];
	char error_name[128];
	char signature[64];
};

struct tam_dbus_builder {
	uint8_t *buf;
	size_t cap;
	size_t len;
	size_t fields_len_off;
	size_t body_off;
	bool overflow;
};

struct tam_dbus_reader {
	const uint8_t *buf;
	size_t len;
	size_t pos;
	bool swap;
};

struct tam_session_device {
	bool used;
	int fd;
	uint32_t major;
	uint32_t minor;
};

struct tam_session {
	struct tam_session_transport_ops ops;
	void *ops_ctx;
	int fd;
	bool connected;
	bool active;
	bool has_control;
	uint32_t next_serial;
	unsigned int vt_nr;
	char session_path[TAM_SESSION_PATH_MAX];
	char seat_name[64];
	char seat_path[TAM_SESSION_PATH_MAX];

	/* Tracked open devices. */
	struct tam_session_device devices[TAM_SESSION_MAX_DEVICES];

	/* Queued events waiting for tam_session_dispatch(). */
	struct tam_session_event events[TAM_SESSION_MAX_EVENTS];
	size_t event_head;
	size_t event_count;

	/* Streaming receive buffer and SCM_RIGHTS fd queue. */
	uint8_t rx_buf[TAM_DBUS_RX_CAP];
	size_t rx_len;
	int rx_fds[TAM_DBUS_MAX_FDS];
	size_t rx_fd_count;

	/* Scratch transmit buffer (reused across calls, zero steady-state alloc). */
	uint8_t tx_buf[TAM_DBUS_MAX_MSG];
};

/* Error helper. */
enum tam_session_result tam_session_fail(struct tam_session_error *err,
	enum tam_session_result code, int system_errno, const char *msg);

/* Pure D-Bus v1 wire codec (tam_session_dbus.c). */
bool tam_dbus_build_call_begin(struct tam_dbus_builder *b,
	uint8_t *buf, size_t cap, uint32_t serial, uint8_t flags,
	const char *dest, const char *path, const char *iface,
	const char *member, const char *sig);
bool tam_dbus_build_u32(struct tam_dbus_builder *b, uint32_t val);
bool tam_dbus_build_bool(struct tam_dbus_builder *b, bool val);
bool tam_dbus_build_string(struct tam_dbus_builder *b, const char *str);
bool tam_dbus_build_finish(struct tam_dbus_builder *b, size_t *out_len);

/* Peek total length of next message in rx buffer.
 * Returns 1 if a full message is available (with *out_total set),
 * 0 if more bytes are needed, -1 on protocol error. */
int tam_dbus_peek_message(const uint8_t *buf, size_t len, size_t *out_total);

/* Parse a complete message header from buf[0..len]. */
bool tam_dbus_parse_header(const uint8_t *buf, size_t len,
	struct tam_dbus_header *out);

void tam_dbus_reader_init(struct tam_dbus_reader *r,
	const uint8_t *buf, size_t len, size_t body_off, uint8_t endian);
bool tam_dbus_read_u32(struct tam_dbus_reader *r, uint32_t *out);
bool tam_dbus_read_bool(struct tam_dbus_reader *r, bool *out);
bool tam_dbus_read_string(struct tam_dbus_reader *r, char *out, size_t cap);
bool tam_dbus_read_signature(struct tam_dbus_reader *r, char *out, size_t cap);
bool tam_dbus_skip_value(struct tam_dbus_reader *r, const char **sig,
	unsigned depth);

/* High-level logind body decoders (pure, OS-free). */
bool tam_dbus_decode_prop_bool(const struct tam_dbus_header *hdr,
	const uint8_t *buf, size_t len, bool *out_val);
bool tam_dbus_decode_prop_u32(const struct tam_dbus_header *hdr,
	const uint8_t *buf, size_t len, uint32_t *out_val);
bool tam_dbus_decode_prop_seat(const struct tam_dbus_header *hdr,
	const uint8_t *buf, size_t len,
	char *seat_name, size_t seat_name_cap,
	char *seat_path, size_t seat_path_cap);
bool tam_dbus_decode_properties_changed_active(
	const struct tam_dbus_header *hdr, const uint8_t *buf, size_t len,
	bool *out_found, bool *out_active);

#endif
