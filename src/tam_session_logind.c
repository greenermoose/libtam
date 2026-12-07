/* SPDX-License-Identifier: GPL-3.0-or-later */
/* systemd-logind D-Bus client (libc-only, fd-based, SCM_RIGHTS fd passing). */
#include "tam_session_internal.h"
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <sys/un.h>
#include <unistd.h>

#define SYSTEM_BUS_PATH "/run/dbus/system_bus_socket"
#define DBUS_DEST       "org.freedesktop.DBus"
#define DBUS_PATH       "/org/freedesktop/DBus"
#define DBUS_IFACE      "org.freedesktop.DBus"
#define DBUS_PROPS      "org.freedesktop.DBus.Properties"
#define LOGIN1_DEST     "org.freedesktop.login1"
#define LOGIN1_PATH     "/org/freedesktop/login1"
#define LOGIN1_MANAGER  "org.freedesktop.login1.Manager"
#define LOGIN1_SESSION  "org.freedesktop.login1.Session"
#define LOGIN1_SEAT     "org.freedesktop.login1.Seat"

enum tam_session_result tam_session_fail(struct tam_session_error *err,
	enum tam_session_result code, int system_errno, const char *msg) {
	if (err) {
		err->code = code;
		err->system_errno = system_errno;
		snprintf(err->message, sizeof(err->message), "%s", msg ? msg : "");
	}
	return code;
}

/* ---- Production OS transport ops ---- */

static int prod_connect_bus(void *ctx, int *out_errno) {
	(void)ctx;
	int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
	if (fd < 0) {
		if (out_errno)
			*out_errno = errno;
		return -1;
	}
	struct sockaddr_un addr;
	memset(&addr, 0, sizeof(addr));
	addr.sun_family = AF_UNIX;
	snprintf(addr.sun_path, sizeof(addr.sun_path), "%s", SYSTEM_BUS_PATH);
	for (;;) {
		if (connect(fd, (const struct sockaddr *)&addr, sizeof(addr)) == 0)
			return fd;
		if (errno == EINTR)
			continue;
		if (errno == EINPROGRESS) {
			struct pollfd pfd = { .fd = fd, .events = POLLOUT };
			int pr = poll(&pfd, 1, TAM_DBUS_CALL_TIMEOUT_MS);
			if (pr <= 0) {
				int e = pr == 0 ? ETIMEDOUT : errno;
				close(fd);
				if (out_errno)
					*out_errno = e;
				return -1;
			}
			int so_err = 0;
			socklen_t slen = sizeof(so_err);
			if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &so_err, &slen) < 0 ||
				so_err != 0) {
				int e = so_err ? so_err : errno;
				close(fd);
				if (out_errno)
					*out_errno = e;
				return -1;
			}
			return fd;
		}
		int e = errno;
		close(fd);
		if (out_errno)
			*out_errno = e;
		return -1;
	}
}

static ssize_t prod_send_bytes(void *ctx, int fd, const void *buf, size_t len,
	int *out_errno) {
	(void)ctx;
	ssize_t n = send(fd, buf, len, MSG_NOSIGNAL);
	if (n < 0 && out_errno)
		*out_errno = errno;
	return n;
}

static ssize_t prod_recv_chunk(void *ctx, int fd, void *buf, size_t len,
	int *out_fds, size_t max_fds, size_t *out_nfds, int *out_errno) {
	(void)ctx;
	if (out_nfds)
		*out_nfds = 0;
	struct iovec iov = { .iov_base = buf, .iov_len = len };
	union {
		char buf[CMSG_SPACE(sizeof(int) * TAM_DBUS_MAX_FDS)];
		struct cmsghdr align;
	} cmsg_buf;
	memset(&cmsg_buf, 0, sizeof(cmsg_buf));
	struct msghdr msg;
	memset(&msg, 0, sizeof(msg));
	msg.msg_iov = &iov;
	msg.msg_iovlen = 1;
	msg.msg_control = cmsg_buf.buf;
	msg.msg_controllen = sizeof(cmsg_buf.buf);

	ssize_t n = recvmsg(fd, &msg, MSG_CMSG_CLOEXEC);
	if (n < 0) {
		if (out_errno)
			*out_errno = errno;
		return -1;
	}
	size_t nfds = 0;
	for (struct cmsghdr *cm = CMSG_FIRSTHDR(&msg); cm;
		cm = CMSG_NXTHDR(&msg, cm)) {
		if (cm->cmsg_level != SOL_SOCKET || cm->cmsg_type != SCM_RIGHTS)
			continue;
		size_t data_len = cm->cmsg_len > CMSG_LEN(0) ?
			(size_t)(cm->cmsg_len - CMSG_LEN(0)) : 0u;
		size_t count = data_len / sizeof(int);
		const unsigned char *p = CMSG_DATA(cm);
		for (size_t i = 0; i < count; ++i) {
			int rfd = -1;
			memcpy(&rfd, p + i * sizeof(int), sizeof(int));
			if (rfd < 0)
				continue;
			if (out_fds && nfds < max_fds)
				out_fds[nfds++] = rfd;
			else
				close(rfd);
		}
	}
	if (out_nfds)
		*out_nfds = nfds;
	return n;
}

static int prod_poll_fd(void *ctx, int fd, short events, int timeout_ms,
	int *out_errno) {
	(void)ctx;
	struct pollfd pfd = { .fd = fd, .events = events };
	int r = poll(&pfd, 1, timeout_ms);
	if (r < 0 && out_errno)
		*out_errno = errno;
	return r;
}

static void prod_close_fd(void *ctx, int fd) {
	(void)ctx;
	if (fd >= 0)
		close(fd);
}

static int prod_stat_device(void *ctx, const char *path,
	uint32_t *out_major, uint32_t *out_minor, int *out_errno) {
	(void)ctx;
	struct stat st;
	if (stat(path, &st) < 0) {
		if (out_errno)
			*out_errno = errno;
		return -1;
	}
	if (!S_ISCHR(st.st_mode)) {
		if (out_errno)
			*out_errno = EINVAL;
		return -1;
	}
	*out_major = (uint32_t)major(st.st_rdev);
	*out_minor = (uint32_t)minor(st.st_rdev);
	return 0;
}

static uid_t prod_get_uid(void *ctx) {
	(void)ctx;
	return geteuid();
}

static pid_t prod_get_pid(void *ctx) {
	(void)ctx;
	return getpid();
}

static const struct tam_session_transport_ops prod_transport_ops = {
	.connect_bus = prod_connect_bus,
	.send_bytes = prod_send_bytes,
	.recv_chunk = prod_recv_chunk,
	.poll_fd = prod_poll_fd,
	.close_fd = prod_close_fd,
	.stat_device = prod_stat_device,
	.get_uid = prod_get_uid,
	.get_pid = prod_get_pid,
};

/* ---- Event queue & fd helpers ---- */

static void enqueue_event(struct tam_session *s,
	const struct tam_session_event *ev) {
	if (!s || !ev)
		return;
	if (s->event_count == TAM_SESSION_MAX_EVENTS) {
		s->event_head = (s->event_head + 1u) % TAM_SESSION_MAX_EVENTS;
		s->event_count--;
	}
	size_t idx = (s->event_head + s->event_count) % TAM_SESSION_MAX_EVENTS;
	s->events[idx] = *ev;
	s->event_count++;
}

static void mark_disconnected(struct tam_session *s) {
	if (!s->connected)
		return;
	s->connected = false;
	struct tam_session_event ev = { .kind = TAM_SESSION_EVENT_DISCONNECTED };
	enqueue_event(s, &ev);
}

static void close_rx_fds(struct tam_session *s, size_t count) {
	if (count > s->rx_fd_count)
		count = s->rx_fd_count;
	for (size_t i = 0; i < count; ++i) {
		if (s->rx_fds[i] >= 0)
			s->ops.close_fd(s->ops_ctx, s->rx_fds[i]);
	}
	if (count < s->rx_fd_count) {
		memmove(s->rx_fds, s->rx_fds + count,
			(s->rx_fd_count - count) * sizeof(int));
	}
	s->rx_fd_count -= count;
}

static bool send_all(struct tam_session *s, const void *buf, size_t len,
	struct tam_session_error *err) {
	const uint8_t *p = (const uint8_t *)buf;
	size_t sent = 0;
	for (int iter = 0; sent < len && iter < 256; ++iter) {
		int e = 0;
		ssize_t n = s->ops.send_bytes(s->ops_ctx, s->fd, p + sent,
			len - sent, &e);
		if (n > 0) {
			sent += (size_t)n;
			continue;
		}
		if (n < 0 && e == EINTR)
			continue;
		if (n < 0 && (e == EAGAIN || e == EWOULDBLOCK)) {
			int pe = 0;
			int pr = s->ops.poll_fd(s->ops_ctx, s->fd, POLLOUT,
				TAM_DBUS_CALL_TIMEOUT_MS, &pe);
			if (pr > 0)
				continue;
			if (pr < 0 && pe == EINTR)
				continue;
			mark_disconnected(s);
			tam_session_fail(err, TAM_SESSION_IO, pr == 0 ? ETIMEDOUT : pe,
				"timed out writing to system bus");
			return false;
		}
		mark_disconnected(s);
		tam_session_fail(err, TAM_SESSION_DISCONNECTED, e,
			"system bus write failed");
		return false;
	}
	if (sent < len) {
		mark_disconnected(s);
		tam_session_fail(err, TAM_SESSION_IO, EIO,
			"incomplete write to system bus");
		return false;
	}
	return true;
}

/* Non-blocking read of one chunk into s->rx_buf / s->rx_fds.
 * Returns 1 if bytes read, 0 on EAGAIN, -1 on EOF/error. */
static int recv_chunk_nonblock(struct tam_session *s,
	struct tam_session_error *err) {
	if (s->rx_len >= sizeof(s->rx_buf)) {
		tam_session_fail(err, TAM_SESSION_PROTOCOL, EMSGSIZE,
			"system bus receive buffer overflow");
		return -1;
	}
	int new_fds[TAM_DBUS_MAX_FDS];
	size_t nfds = 0;
	int e = 0;
	ssize_t n = s->ops.recv_chunk(s->ops_ctx, s->fd,
		s->rx_buf + s->rx_len, sizeof(s->rx_buf) - s->rx_len,
		new_fds, TAM_DBUS_MAX_FDS, &nfds, &e);
	if (n < 0) {
		if (e == EINTR || e == EAGAIN || e == EWOULDBLOCK)
			return 0;
		mark_disconnected(s);
		tam_session_fail(err, TAM_SESSION_DISCONNECTED, e,
			"system bus read failed");
		return -1;
	}
	if (n == 0) {
		for (size_t i = 0; i < nfds; ++i)
			s->ops.close_fd(s->ops_ctx, new_fds[i]);
		mark_disconnected(s);
		tam_session_fail(err, TAM_SESSION_DISCONNECTED, EPIPE,
			"system bus disconnected");
		return -1;
	}
	s->rx_len += (size_t)n;
	for (size_t i = 0; i < nfds; ++i) {
		if (s->rx_fd_count < TAM_DBUS_MAX_FDS)
			s->rx_fds[s->rx_fd_count++] = new_fds[i];
		else
			s->ops.close_fd(s->ops_ctx, new_fds[i]);
	}
	return 1;
}

/* ---- SASL EXTERNAL handshake ---- */

static bool read_sasl_line(struct tam_session *s, char *line, size_t cap,
	struct tam_session_error *err) {
	size_t pos = 0;
	for (int iter = 0; iter < 512; ++iter) {
		uint8_t ch = 0;
		size_t nfds = 0;
		int e = 0;
		ssize_t n = s->ops.recv_chunk(s->ops_ctx, s->fd, &ch, 1u,
			NULL, 0u, &nfds, &e);
		if (n == 1) {
			if (pos + 1u < cap)
				line[pos++] = (char)ch;
			if (pos >= 2u && line[pos - 2u] == '\r' && line[pos - 1u] == '\n') {
				line[pos - 2u] = '\0';
				return true;
			}
			continue;
		}
		if (n < 0 && e == EINTR)
			continue;
		if (n < 0 && (e == EAGAIN || e == EWOULDBLOCK)) {
			int pe = 0;
			int pr = s->ops.poll_fd(s->ops_ctx, s->fd, POLLIN,
				TAM_DBUS_CALL_TIMEOUT_MS, &pe);
			if (pr > 0)
				continue;
			if (pr < 0 && pe == EINTR)
				continue;
			tam_session_fail(err, TAM_SESSION_AUTH,
				pr == 0 ? ETIMEDOUT : pe, "SASL auth timed out");
			return false;
		}
		tam_session_fail(err, TAM_SESSION_AUTH, e, "SASL auth EOF");
		return false;
	}
	tam_session_fail(err, TAM_SESSION_AUTH, EPROTO, "SASL line too long");
	return false;
}

static bool sasl_handshake(struct tam_session *s,
	struct tam_session_error *err) {
	char uid_dec[32];
	snprintf(uid_dec, sizeof(uid_dec), "%lu",
		(unsigned long)s->ops.get_uid(s->ops_ctx));

	char req[128];
	size_t off = 0;
	req[off++] = '\0';
	int n = snprintf(req + off, sizeof(req) - off, "AUTH EXTERNAL ");
	if (n < 0 || (size_t)n >= sizeof(req) - off)
		return false;
	off += (size_t)n;
	static const char hex[] = "0123456789abcdef";
	for (size_t i = 0; uid_dec[i] != '\0' && off + 4u < sizeof(req); ++i) {
		unsigned char c = (unsigned char)uid_dec[i];
		req[off++] = hex[c >> 4];
		req[off++] = hex[c & 0x0fu];
	}
	req[off++] = '\r';
	req[off++] = '\n';

	if (!send_all(s, req, off, err))
		return false;

	char line[256];
	if (!read_sasl_line(s, line, sizeof(line), err))
		return false;
	if (strncmp(line, "OK ", 3u) != 0) {
		tam_session_fail(err, TAM_SESSION_AUTH, EACCES,
			"system bus rejected SASL EXTERNAL auth");
		return false;
	}

	const char *neg = "NEGOTIATE_UNIX_FD\r\n";
	if (!send_all(s, neg, strlen(neg), err))
		return false;
	if (!read_sasl_line(s, line, sizeof(line), err))
		return false;
	if (strcmp(line, "AGREE_UNIX_FD") != 0) {
		tam_session_fail(err, TAM_SESSION_AUTH, EOPNOTSUPP,
			"system bus declined UNIX_FD passing");
		return false;
	}

	const char *begin = "BEGIN\r\n";
	return send_all(s, begin, strlen(begin), err);
}

/* ---- Signal handling & synchronous call engine ---- */

static uint32_t alloc_serial(struct tam_session *s) {
	s->next_serial++;
	if (s->next_serial == 0u)
		s->next_serial = 1u;
	return s->next_serial;
}

static void send_pause_complete(struct tam_session *s,
	uint32_t major, uint32_t minor) {
	if (!s->connected || !s->session_path[0])
		return;
	struct tam_dbus_builder b;
	size_t msg_len = 0;
	if (!tam_dbus_build_call_begin(&b, s->tx_buf, sizeof(s->tx_buf),
			alloc_serial(s), TAM_DBUS_FLAG_NO_REPLY,
			LOGIN1_DEST, s->session_path, LOGIN1_SESSION,
			"PauseDeviceComplete", "uu") ||
		!tam_dbus_build_u32(&b, major) ||
		!tam_dbus_build_u32(&b, minor) ||
		!tam_dbus_build_finish(&b, &msg_len))
		return;
	(void)send_all(s, s->tx_buf, msg_len, NULL);
}

/* Handle one parsed signal sitting at s->rx_buf[0..hdr->total_len].
 * Consumes hdr->unix_fds from s->rx_fds (closing any received fds). */
static void handle_signal(struct tam_session *s,
	const struct tam_dbus_header *hdr) {
	if (strcmp(hdr->interface, LOGIN1_SESSION) == 0 &&
		strcmp(hdr->member, "PauseDevice") == 0 &&
		strcmp(hdr->signature, "uus") == 0) {
		struct tam_dbus_reader r;
		tam_dbus_reader_init(&r, s->rx_buf, hdr->total_len,
			hdr->body_offset, hdr->endian);
		uint32_t major = 0, minor = 0;
		char ptype[32];
		if (tam_dbus_read_u32(&r, &major) &&
			tam_dbus_read_u32(&r, &minor) &&
			tam_dbus_read_string(&r, ptype, sizeof(ptype))) {
			if (strcmp(ptype, "gone") == 0) {
				struct tam_session_event ev = {
					.kind = TAM_SESSION_EVENT_DEVICE_GONE,
					.major = major,
					.minor = minor,
				};
				enqueue_event(s, &ev);
			} else {
				if (s->active) {
					s->active = false;
					struct tam_session_event aev = {
						.kind = TAM_SESSION_EVENT_ACTIVE_CHANGED,
						.active = false,
					};
					enqueue_event(s, &aev);
				}
				struct tam_session_event pev = {
					.kind = TAM_SESSION_EVENT_DEVICE_PAUSED,
					.major = major,
					.minor = minor,
				};
				enqueue_event(s, &pev);
				if (strcmp(ptype, "pause") == 0)
					send_pause_complete(s, major, minor);
			}
		}
	} else if (strcmp(hdr->interface, LOGIN1_SESSION) == 0 &&
		strcmp(hdr->member, "ResumeDevice") == 0 &&
		strcmp(hdr->signature, "uuh") == 0) {
		struct tam_dbus_reader r;
		tam_dbus_reader_init(&r, s->rx_buf, hdr->total_len,
			hdr->body_offset, hdr->endian);
		uint32_t major = 0, minor = 0, fd_idx = 0;
		if (tam_dbus_read_u32(&r, &major) &&
			tam_dbus_read_u32(&r, &minor) &&
			tam_dbus_read_u32(&r, &fd_idx)) {
			struct tam_session_event ev = {
				.kind = TAM_SESSION_EVENT_DEVICE_RESUMED,
				.major = major,
				.minor = minor,
			};
			enqueue_event(s, &ev);
		}
	} else if (strcmp(hdr->interface, DBUS_PROPS) == 0 &&
		strcmp(hdr->member, "PropertiesChanged") == 0) {
		bool found = false;
		bool active = s->active;
		if (tam_dbus_decode_properties_changed_active(hdr,
				s->rx_buf, hdr->total_len, &found, &active) &&
			found && active != s->active) {
			s->active = active;
			struct tam_session_event ev = {
				.kind = TAM_SESSION_EVENT_ACTIVE_CHANGED,
				.active = active,
			};
			enqueue_event(s, &ev);
		}
	}

	if (hdr->unix_fds > 0u)
		close_rx_fds(s, hdr->unix_fds);
}

static void consume_rx_message(struct tam_session *s, size_t total_len) {
	if (total_len >= s->rx_len) {
		s->rx_len = 0;
		return;
	}
	memmove(s->rx_buf, s->rx_buf + total_len, s->rx_len - total_len);
	s->rx_len -= total_len;
}

static enum tam_session_result map_remote_error(const char *error_name,
	struct tam_session_error *err) {
	enum tam_session_result code = TAM_SESSION_REMOTE_ERROR;
	int eno = EIO;
	if (error_name) {
		if (strstr(error_name, "AccessDenied") || strstr(error_name, "EPERM") ||
			strstr(error_name, "EACCES")) {
			code = TAM_SESSION_PERMISSION;
			eno = EACCES;
		} else if (strstr(error_name, "DeviceTaken") ||
			strstr(error_name, "EBUSY")) {
			code = TAM_SESSION_BUSY;
			eno = EBUSY;
		} else if (strstr(error_name, "NoSuchSession") ||
			strstr(error_name, "NoSessionForPID") ||
			strstr(error_name, "ENOENT")) {
			code = TAM_SESSION_NOT_FOUND;
			eno = ENOENT;
		}
	}
	return tam_session_fail(err, code, eno,
		error_name && *error_name ? error_name : "D-Bus remote error");
}

/* Wait for the reply to `serial`. Leaves the reply message at s->rx_buf[0..hdr->total_len]
 * so the caller can decode it in place before calling consume_rx_message(). */
static enum tam_session_result wait_reply(struct tam_session *s,
	uint32_t serial, struct tam_dbus_header *out_hdr,
	struct tam_session_error *err) {
	for (int iter = 0; iter < 512; ++iter) {
		size_t total = 0;
		int pk = tam_dbus_peek_message(s->rx_buf, s->rx_len, &total);
		if (pk < 0) {
			mark_disconnected(s);
			return tam_session_fail(err, TAM_SESSION_PROTOCOL, EPROTO,
				"malformed D-Bus message on system bus");
		}
		if (pk == 1) {
			struct tam_dbus_header hdr;
			if (!tam_dbus_parse_header(s->rx_buf, total, &hdr)) {
				mark_disconnected(s);
				return tam_session_fail(err, TAM_SESSION_PROTOCOL, EPROTO,
					"invalid D-Bus header on system bus");
			}
			if ((hdr.type == TAM_DBUS_MSG_METHOD_RETURN ||
				hdr.type == TAM_DBUS_MSG_ERROR) &&
				hdr.reply_serial == serial) {
				if (hdr.type == TAM_DBUS_MSG_ERROR) {
					if (hdr.unix_fds > 0u)
						close_rx_fds(s, hdr.unix_fds);
					char ename[128];
					snprintf(ename, sizeof(ename), "%s", hdr.error_name);
					consume_rx_message(s, total);
					return map_remote_error(ename, err);
				}
				*out_hdr = hdr;
				return TAM_SESSION_OK;
			}
			if (hdr.type == TAM_DBUS_MSG_SIGNAL) {
				handle_signal(s, &hdr);
			} else if (hdr.unix_fds > 0u) {
				close_rx_fds(s, hdr.unix_fds);
			}
			consume_rx_message(s, total);
			continue;
		}

		int r = recv_chunk_nonblock(s, err);
		if (r < 0)
			return err ? err->code : TAM_SESSION_DISCONNECTED;
		if (r == 0) {
			int pe = 0;
			int pr = s->ops.poll_fd(s->ops_ctx, s->fd, POLLIN,
				TAM_DBUS_CALL_TIMEOUT_MS, &pe);
			if (pr < 0 && pe == EINTR)
				continue;
			if (pr <= 0) {
				return tam_session_fail(err, TAM_SESSION_IO,
					pr == 0 ? ETIMEDOUT : pe,
					"timed out waiting for logind reply");
			}
		}
	}
	return tam_session_fail(err, TAM_SESSION_PROTOCOL, EPROTO,
		"exceeded reply wait bound");
}

static enum tam_session_result call_empty_reply(struct tam_session *s,
	const char *dest, const char *path, const char *iface, const char *member,
	const char *sig, const uint8_t *msg, size_t msg_len, uint32_t serial,
	struct tam_session_error *err) {
	(void)dest; (void)path; (void)iface; (void)member; (void)sig;
	if (!send_all(s, msg, msg_len, err))
		return err ? err->code : TAM_SESSION_IO;
	struct tam_dbus_header hdr;
	enum tam_session_result rc = wait_reply(s, serial, &hdr, err);
	if (rc != TAM_SESSION_OK)
		return rc;
	if (hdr.unix_fds > 0u)
		close_rx_fds(s, hdr.unix_fds);
	consume_rx_message(s, hdr.total_len);
	return TAM_SESSION_OK;
}

static enum tam_session_result call_hello(struct tam_session *s,
	struct tam_session_error *err) {
	uint32_t serial = alloc_serial(s);
	struct tam_dbus_builder b;
	size_t msg_len = 0;
	if (!tam_dbus_build_call_begin(&b, s->tx_buf, sizeof(s->tx_buf),
			serial, 0u, DBUS_DEST, DBUS_PATH, DBUS_IFACE, "Hello", NULL) ||
		!tam_dbus_build_finish(&b, &msg_len))
		return tam_session_fail(err, TAM_SESSION_PROTOCOL, EINVAL,
			"failed to build Hello");
	return call_empty_reply(s, DBUS_DEST, DBUS_PATH, DBUS_IFACE, "Hello",
		NULL, s->tx_buf, msg_len, serial, err);
}

static enum tam_session_result call_add_match(struct tam_session *s,
	const char *rule, struct tam_session_error *err) {
	uint32_t serial = alloc_serial(s);
	struct tam_dbus_builder b;
	size_t msg_len = 0;
	if (!tam_dbus_build_call_begin(&b, s->tx_buf, sizeof(s->tx_buf),
			serial, 0u, DBUS_DEST, DBUS_PATH, DBUS_IFACE, "AddMatch", "s") ||
		!tam_dbus_build_string(&b, rule) ||
		!tam_dbus_build_finish(&b, &msg_len))
		return tam_session_fail(err, TAM_SESSION_PROTOCOL, EINVAL,
			"failed to build AddMatch");
	return call_empty_reply(s, DBUS_DEST, DBUS_PATH, DBUS_IFACE, "AddMatch",
		"s", s->tx_buf, msg_len, serial, err);
}

static enum tam_session_result call_get_session(struct tam_session *s,
	const char *session_id, struct tam_session_error *err) {
	uint32_t serial = alloc_serial(s);
	struct tam_dbus_builder b;
	size_t msg_len = 0;
	if (!tam_dbus_build_call_begin(&b, s->tx_buf, sizeof(s->tx_buf),
			serial, 0u, LOGIN1_DEST, LOGIN1_PATH, LOGIN1_MANAGER,
			"GetSession", "s") ||
		!tam_dbus_build_string(&b, session_id) ||
		!tam_dbus_build_finish(&b, &msg_len))
		return tam_session_fail(err, TAM_SESSION_PROTOCOL, EINVAL,
			"failed to build GetSession");
	if (!send_all(s, s->tx_buf, msg_len, err))
		return err ? err->code : TAM_SESSION_IO;
	struct tam_dbus_header hdr;
	enum tam_session_result rc = wait_reply(s, serial, &hdr, err);
	if (rc != TAM_SESSION_OK)
		return rc;
	struct tam_dbus_reader r;
	tam_dbus_reader_init(&r, s->rx_buf, hdr.total_len, hdr.body_offset,
		hdr.endian);
	bool ok = (strcmp(hdr.signature, "o") == 0) &&
		tam_dbus_read_string(&r, s->session_path, sizeof(s->session_path));
	if (hdr.unix_fds > 0u)
		close_rx_fds(s, hdr.unix_fds);
	consume_rx_message(s, hdr.total_len);
	if (!ok || !s->session_path[0])
		return tam_session_fail(err, TAM_SESSION_PROTOCOL, EPROTO,
			"invalid GetSession reply");
	return TAM_SESSION_OK;
}

static enum tam_session_result call_get_session_by_pid(struct tam_session *s,
	uint32_t pid, struct tam_session_error *err) {
	uint32_t serial = alloc_serial(s);
	struct tam_dbus_builder b;
	size_t msg_len = 0;
	if (!tam_dbus_build_call_begin(&b, s->tx_buf, sizeof(s->tx_buf),
			serial, 0u, LOGIN1_DEST, LOGIN1_PATH, LOGIN1_MANAGER,
			"GetSessionByPID", "u") ||
		!tam_dbus_build_u32(&b, pid) ||
		!tam_dbus_build_finish(&b, &msg_len))
		return tam_session_fail(err, TAM_SESSION_PROTOCOL, EINVAL,
			"failed to build GetSessionByPID");
	if (!send_all(s, s->tx_buf, msg_len, err))
		return err ? err->code : TAM_SESSION_IO;
	struct tam_dbus_header hdr;
	enum tam_session_result rc = wait_reply(s, serial, &hdr, err);
	if (rc != TAM_SESSION_OK)
		return rc;
	struct tam_dbus_reader r;
	tam_dbus_reader_init(&r, s->rx_buf, hdr.total_len, hdr.body_offset,
		hdr.endian);
	bool ok = (strcmp(hdr.signature, "o") == 0) &&
		tam_dbus_read_string(&r, s->session_path, sizeof(s->session_path));
	if (hdr.unix_fds > 0u)
		close_rx_fds(s, hdr.unix_fds);
	consume_rx_message(s, hdr.total_len);
	if (!ok || !s->session_path[0])
		return tam_session_fail(err, TAM_SESSION_PROTOCOL, EPROTO,
			"invalid GetSessionByPID reply");
	return TAM_SESSION_OK;
}

static enum tam_session_result call_get_prop(struct tam_session *s,
	const char *prop, struct tam_dbus_header *out_hdr,
	struct tam_session_error *err) {
	uint32_t serial = alloc_serial(s);
	struct tam_dbus_builder b;
	size_t msg_len = 0;
	if (!tam_dbus_build_call_begin(&b, s->tx_buf, sizeof(s->tx_buf),
			serial, 0u, LOGIN1_DEST, s->session_path, DBUS_PROPS,
			"Get", "ss") ||
		!tam_dbus_build_string(&b, LOGIN1_SESSION) ||
		!tam_dbus_build_string(&b, prop) ||
		!tam_dbus_build_finish(&b, &msg_len))
		return tam_session_fail(err, TAM_SESSION_PROTOCOL, EINVAL,
			"failed to build Properties.Get");
	if (!send_all(s, s->tx_buf, msg_len, err))
		return err ? err->code : TAM_SESSION_IO;
	return wait_reply(s, serial, out_hdr, err);
}

static enum tam_session_result call_take_control(struct tam_session *s,
	struct tam_session_error *err) {
	uint32_t serial = alloc_serial(s);
	struct tam_dbus_builder b;
	size_t msg_len = 0;
	if (!tam_dbus_build_call_begin(&b, s->tx_buf, sizeof(s->tx_buf),
			serial, 0u, LOGIN1_DEST, s->session_path, LOGIN1_SESSION,
			"TakeControl", "b") ||
		!tam_dbus_build_bool(&b, false) ||
		!tam_dbus_build_finish(&b, &msg_len))
		return tam_session_fail(err, TAM_SESSION_PROTOCOL, EINVAL,
			"failed to build TakeControl");
	return call_empty_reply(s, LOGIN1_DEST, s->session_path, LOGIN1_SESSION,
		"TakeControl", "b", s->tx_buf, msg_len, serial, err);
}

static void call_release_control(struct tam_session *s) {
	if (!s->connected || !s->has_control || !s->session_path[0])
		return;
	uint32_t serial = alloc_serial(s);
	struct tam_dbus_builder b;
	size_t msg_len = 0;
	if (!tam_dbus_build_call_begin(&b, s->tx_buf, sizeof(s->tx_buf),
			serial, TAM_DBUS_FLAG_NO_REPLY, LOGIN1_DEST, s->session_path,
			LOGIN1_SESSION, "ReleaseControl", NULL) ||
		!tam_dbus_build_finish(&b, &msg_len))
		return;
	(void)send_all(s, s->tx_buf, msg_len, NULL);
	s->has_control = false;
}

static enum tam_session_result call_release_device(struct tam_session *s,
	uint32_t major, uint32_t minor, struct tam_session_error *err) {
	uint32_t serial = alloc_serial(s);
	struct tam_dbus_builder b;
	size_t msg_len = 0;
	if (!tam_dbus_build_call_begin(&b, s->tx_buf, sizeof(s->tx_buf),
			serial, 0u, LOGIN1_DEST, s->session_path, LOGIN1_SESSION,
			"ReleaseDevice", "uu") ||
		!tam_dbus_build_u32(&b, major) ||
		!tam_dbus_build_u32(&b, minor) ||
		!tam_dbus_build_finish(&b, &msg_len))
		return tam_session_fail(err, TAM_SESSION_PROTOCOL, EINVAL,
			"failed to build ReleaseDevice");
	return call_empty_reply(s, LOGIN1_DEST, s->session_path, LOGIN1_SESSION,
		"ReleaseDevice", "uu", s->tx_buf, msg_len, serial, err);
}

/* ---- Public API ---- */

enum tam_session_result tam_session_open_with(const char *session_id_hint,
	const struct tam_session_transport_ops *ops, void *ops_ctx,
	struct tam_session **out, struct tam_session_error *err) {
	if (out)
		*out = NULL;
	if (!out || !ops || !ops->connect_bus || !ops->send_bytes ||
		!ops->recv_chunk || !ops->poll_fd || !ops->close_fd ||
		!ops->stat_device || !ops->get_uid)
		return tam_session_fail(err, TAM_SESSION_INVALID, EINVAL,
			"invalid tam_session_open_with arguments");

	struct tam_session *s = calloc(1, sizeof(*s));
	if (!s)
		return tam_session_fail(err, TAM_SESSION_NOMEM, ENOMEM,
			"cannot allocate tam_session");
	s->ops = *ops;
	s->ops_ctx = ops_ctx;
	s->fd = -1;
	for (size_t i = 0; i < TAM_SESSION_MAX_DEVICES; ++i)
		s->devices[i].fd = -1;
	for (size_t i = 0; i < TAM_DBUS_MAX_FDS; ++i)
		s->rx_fds[i] = -1;

	int ce = 0;
	s->fd = s->ops.connect_bus(s->ops_ctx, &ce);
	if (s->fd < 0) {
		free(s);
		return tam_session_fail(err, TAM_SESSION_IO, ce,
			"cannot connect to system D-Bus");
	}
	s->connected = true;

	enum tam_session_result rc = TAM_SESSION_OK;
	if (!sasl_handshake(s, err)) {
		rc = err ? err->code : TAM_SESSION_AUTH;
		goto fail;
	}

	rc = call_hello(s, err);
	if (rc != TAM_SESSION_OK)
		goto fail;

	const char *sid = (session_id_hint && *session_id_hint) ?
		session_id_hint : getenv("XDG_SESSION_ID");
	if (sid && *sid) {
		rc = call_get_session(s, sid, err);
	} else {
		rc = call_get_session(s, "auto", err);
		if (rc != TAM_SESSION_OK && s->connected)
			rc = call_get_session_by_pid(s, 0u, err);
	}
	if (rc != TAM_SESSION_OK)
		goto fail;

	/* Read Active, Seat, and VTNr properties. */
	struct tam_dbus_header hdr;
	rc = call_get_prop(s, "Active", &hdr, err);
	if (rc != TAM_SESSION_OK)
		goto fail;
	bool active = false;
	bool ok = tam_dbus_decode_prop_bool(&hdr, s->rx_buf, hdr.total_len, &active);
	if (hdr.unix_fds > 0u)
		close_rx_fds(s, hdr.unix_fds);
	consume_rx_message(s, hdr.total_len);
	if (!ok) {
		rc = tam_session_fail(err, TAM_SESSION_PROTOCOL, EPROTO,
			"invalid Active property reply");
		goto fail;
	}
	s->active = active;

	rc = call_get_prop(s, "Seat", &hdr, err);
	if (rc != TAM_SESSION_OK)
		goto fail;
	ok = tam_dbus_decode_prop_seat(&hdr, s->rx_buf, hdr.total_len,
		s->seat_name, sizeof(s->seat_name),
		s->seat_path, sizeof(s->seat_path));
	if (hdr.unix_fds > 0u)
		close_rx_fds(s, hdr.unix_fds);
	consume_rx_message(s, hdr.total_len);
	if (!ok || !s->seat_path[0]) {
		rc = tam_session_fail(err, TAM_SESSION_PROTOCOL, EPROTO,
			"invalid Seat property reply");
		goto fail;
	}

	rc = call_get_prop(s, "VTNr", &hdr, err);
	if (rc == TAM_SESSION_OK) {
		uint32_t vtnr = 0;
		if (tam_dbus_decode_prop_u32(&hdr, s->rx_buf, hdr.total_len, &vtnr))
			s->vt_nr = vtnr;
		if (hdr.unix_fds > 0u)
			close_rx_fds(s, hdr.unix_fds);
		consume_rx_message(s, hdr.total_len);
	} else if (!s->connected) {
		goto fail;
	}

	/* Subscribe to Session signals and PropertiesChanged. */
	char rule[256];
	snprintf(rule, sizeof(rule),
		"type='signal',sender='" LOGIN1_DEST "',interface='" LOGIN1_SESSION
		"',path='%s'", s->session_path);
	rc = call_add_match(s, rule, err);
	if (rc != TAM_SESSION_OK)
		goto fail;

	snprintf(rule, sizeof(rule),
		"type='signal',sender='" LOGIN1_DEST "',interface='" DBUS_PROPS
		"',member='PropertiesChanged',path='%s'", s->session_path);
	rc = call_add_match(s, rule, err);
	if (rc != TAM_SESSION_OK)
		goto fail;

	rc = call_take_control(s, err);
	if (rc != TAM_SESSION_OK)
		goto fail;
	s->has_control = true;

	*out = s;
	return TAM_SESSION_OK;

fail:
	tam_session_close(s);
	return rc != TAM_SESSION_OK ? rc :
		(err ? err->code : TAM_SESSION_IO);
}

enum tam_session_result tam_session_open(const char *session_id_hint,
	struct tam_session **out, struct tam_session_error *err) {
	return tam_session_open_with(session_id_hint, &prod_transport_ops, NULL,
		out, err);
}

void tam_session_close(struct tam_session *s) {
	if (!s)
		return;
	for (size_t i = 0; i < TAM_SESSION_MAX_DEVICES; ++i) {
		if (!s->devices[i].used)
			continue;
		if (s->connected && s->has_control)
			(void)call_release_device(s, s->devices[i].major,
				s->devices[i].minor, NULL);
		if (s->devices[i].fd >= 0)
			s->ops.close_fd(s->ops_ctx, s->devices[i].fd);
		s->devices[i].used = false;
		s->devices[i].fd = -1;
	}
	call_release_control(s);
	close_rx_fds(s, s->rx_fd_count);
	if (s->fd >= 0) {
		s->ops.close_fd(s->ops_ctx, s->fd);
		s->fd = -1;
	}
	free(s);
}

int tam_session_fd(const struct tam_session *s) {
	return s ? s->fd : -1;
}

bool tam_session_is_active(const struct tam_session *s) {
	return s ? s->active : false;
}

unsigned int tam_session_vt(const struct tam_session *s) {
	return s ? s->vt_nr : 0u;
}

const char *tam_session_seat_name(const struct tam_session *s) {
	return s ? s->seat_name : "";
}

const char *tam_session_object_path(const struct tam_session *s) {
	return s ? s->session_path : "";
}

enum tam_session_result tam_session_open_device(struct tam_session *s,
	const char *path, int *out_fd, struct tam_session_error *err) {
	if (out_fd)
		*out_fd = -1;
	if (!s || !path || !*path || !out_fd)
		return tam_session_fail(err, TAM_SESSION_INVALID, EINVAL,
			"invalid tam_session_open_device arguments");
	if (!s->connected)
		return tam_session_fail(err, TAM_SESSION_DISCONNECTED, ENOTCONN,
			"session disconnected");

	size_t slot = TAM_SESSION_MAX_DEVICES;
	for (size_t i = 0; i < TAM_SESSION_MAX_DEVICES; ++i) {
		if (!s->devices[i].used) {
			slot = i;
			break;
		}
	}
	if (slot == TAM_SESSION_MAX_DEVICES)
		return tam_session_fail(err, TAM_SESSION_LIMIT, EMFILE,
			"session device table full");

	uint32_t major = 0, minor = 0;
	int se = 0;
	if (s->ops.stat_device(s->ops_ctx, path, &major, &minor, &se) < 0)
		return tam_session_fail(err,
			se == ENOENT ? TAM_SESSION_NOT_FOUND : TAM_SESSION_IO,
			se, "cannot stat device path");

	uint32_t serial = alloc_serial(s);
	struct tam_dbus_builder b;
	size_t msg_len = 0;
	if (!tam_dbus_build_call_begin(&b, s->tx_buf, sizeof(s->tx_buf),
			serial, 0u, LOGIN1_DEST, s->session_path, LOGIN1_SESSION,
			"TakeDevice", "uu") ||
		!tam_dbus_build_u32(&b, major) ||
		!tam_dbus_build_u32(&b, minor) ||
		!tam_dbus_build_finish(&b, &msg_len))
		return tam_session_fail(err, TAM_SESSION_PROTOCOL, EINVAL,
			"failed to build TakeDevice");
	if (!send_all(s, s->tx_buf, msg_len, err))
		return err ? err->code : TAM_SESSION_IO;

	struct tam_dbus_header hdr;
	enum tam_session_result rc = wait_reply(s, serial, &hdr, err);
	if (rc != TAM_SESSION_OK)
		return rc;

	struct tam_dbus_reader r;
	tam_dbus_reader_init(&r, s->rx_buf, hdr.total_len, hdr.body_offset,
		hdr.endian);
	uint32_t fd_idx = 0;
	bool paused = false;
	bool ok = (strcmp(hdr.signature, "hb") == 0) &&
		tam_dbus_read_u32(&r, &fd_idx) &&
		tam_dbus_read_bool(&r, &paused) &&
		hdr.unix_fds > 0u &&
		fd_idx < hdr.unix_fds &&
		hdr.unix_fds <= s->rx_fd_count;
	consume_rx_message(s, hdr.total_len);

	if (!ok) {
		if (hdr.unix_fds > 0u)
			close_rx_fds(s, hdr.unix_fds);
		return tam_session_fail(err, TAM_SESSION_PROTOCOL, EPROTO,
			"invalid TakeDevice reply");
	}

	int dev_fd = s->rx_fds[fd_idx];
	s->rx_fds[fd_idx] = -1;
	close_rx_fds(s, hdr.unix_fds);

	s->devices[slot].used = true;
	s->devices[slot].fd = dev_fd;
	s->devices[slot].major = major;
	s->devices[slot].minor = minor;
	*out_fd = dev_fd;
	return TAM_SESSION_OK;
}

enum tam_session_result tam_session_close_device(struct tam_session *s,
	int fd, struct tam_session_error *err) {
	if (!s || fd < 0)
		return tam_session_fail(err, TAM_SESSION_INVALID, EINVAL,
			"invalid tam_session_close_device arguments");
	for (size_t i = 0; i < TAM_SESSION_MAX_DEVICES; ++i) {
		if (!s->devices[i].used || s->devices[i].fd != fd)
			continue;
		uint32_t major = s->devices[i].major;
		uint32_t minor = s->devices[i].minor;
		s->devices[i].used = false;
		s->devices[i].fd = -1;
		enum tam_session_result rc = TAM_SESSION_OK;
		if (s->connected && s->has_control)
			rc = call_release_device(s, major, minor, err);
		s->ops.close_fd(s->ops_ctx, fd);
		return rc;
	}
	return tam_session_fail(err, TAM_SESSION_NOT_FOUND, ENOENT,
		"device fd not tracked by session");
}

enum tam_session_result tam_session_switch_vt(struct tam_session *s,
	unsigned int vt, struct tam_session_error *err) {
	if (!s || vt == 0u)
		return tam_session_fail(err, TAM_SESSION_INVALID, EINVAL,
			"invalid VT number");
	if (!s->connected)
		return tam_session_fail(err, TAM_SESSION_DISCONNECTED, ENOTCONN,
			"session disconnected");
	if (!s->seat_path[0])
		return tam_session_fail(err, TAM_SESSION_NOT_FOUND, ENOENT,
			"session has no seat object path");

	uint32_t serial = alloc_serial(s);
	struct tam_dbus_builder b;
	size_t msg_len = 0;
	if (!tam_dbus_build_call_begin(&b, s->tx_buf, sizeof(s->tx_buf),
			serial, 0u, LOGIN1_DEST, s->seat_path, LOGIN1_SEAT,
			"SwitchTo", "u") ||
		!tam_dbus_build_u32(&b, (uint32_t)vt) ||
		!tam_dbus_build_finish(&b, &msg_len))
		return tam_session_fail(err, TAM_SESSION_PROTOCOL, EINVAL,
			"failed to build SwitchTo");
	return call_empty_reply(s, LOGIN1_DEST, s->seat_path, LOGIN1_SEAT,
		"SwitchTo", "u", s->tx_buf, msg_len, serial, err);
}

enum tam_session_result tam_session_dispatch(struct tam_session *s,
	struct tam_session_event *events, size_t max_events, size_t *out_count,
	struct tam_session_error *err) {
	if (out_count)
		*out_count = 0;
	if (!s)
		return tam_session_fail(err, TAM_SESSION_INVALID, EINVAL,
			"NULL session");

	/* Drain available socket bytes (non-blocking) and parse all complete
	 * messages into s->events. */
	if (s->connected) {
		for (int reads = 0; reads < 32; ++reads) {
			int r = recv_chunk_nonblock(s, err);
			if (r <= 0)
				break;
		}
	}

	for (int msgs = 0; msgs < 64; ++msgs) {
		size_t total = 0;
		int pk = tam_dbus_peek_message(s->rx_buf, s->rx_len, &total);
		if (pk == 0)
			break;
		if (pk < 0) {
			mark_disconnected(s);
			tam_session_fail(err, TAM_SESSION_PROTOCOL, EPROTO,
				"malformed D-Bus message during dispatch");
			break;
		}
		struct tam_dbus_header hdr;
		if (!tam_dbus_parse_header(s->rx_buf, total, &hdr)) {
			mark_disconnected(s);
			tam_session_fail(err, TAM_SESSION_PROTOCOL, EPROTO,
				"invalid D-Bus header during dispatch");
			break;
		}
		if (hdr.type == TAM_DBUS_MSG_SIGNAL) {
			handle_signal(s, &hdr);
		} else if (hdr.unix_fds > 0u) {
			close_rx_fds(s, hdr.unix_fds);
		}
		consume_rx_message(s, total);
	}

	size_t delivered = 0;
	while (s->event_count > 0u && (!events || delivered < max_events)) {
		if (events)
			events[delivered] = s->events[s->event_head];
		s->event_head = (s->event_head + 1u) % TAM_SESSION_MAX_EVENTS;
		s->event_count--;
		delivered++;
		if (!events)
			break;
	}
	if (out_count)
		*out_count = delivered;

	return s->connected ? TAM_SESSION_OK : TAM_SESSION_DISCONNECTED;
}
