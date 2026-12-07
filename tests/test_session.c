/* SPDX-License-Identifier: GPL-3.0-or-later */
/* ASan/UBSan unit tests for libtam-session.a (D-Bus wire codec, mock logind
 * over socketpair with real SCM_RIGHTS fd passing, and GPU discovery). */
#include "tam_session.h"
#include "tam_session_internal.h"
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

/* ---- Minimal D-Bus reply/signal builder for mock logind peer ---- */

struct mock_buf {
	uint8_t data[4096];
	size_t len;
};

static void mb_pad(struct mock_buf *m, size_t a) {
	while (m->len % a != 0)
		m->data[m->len++] = 0;
}

static void mb_u8(struct mock_buf *m, uint8_t v) {
	m->data[m->len++] = v;
}

static void mb_u32(struct mock_buf *m, uint32_t v) {
	mb_pad(m, 4);
	m->data[m->len++] = (uint8_t)(v & 0xffu);
	m->data[m->len++] = (uint8_t)((v >> 8) & 0xffu);
	m->data[m->len++] = (uint8_t)((v >> 16) & 0xffu);
	m->data[m->len++] = (uint8_t)((v >> 24) & 0xffu);
}

static void mb_str(struct mock_buf *m, const char *s) {
	uint32_t n = (uint32_t)strlen(s);
	mb_u32(m, n);
	memcpy(m->data + m->len, s, n);
	m->len += n;
	m->data[m->len++] = 0;
}

static void mb_sig(struct mock_buf *m, const char *s) {
	uint8_t n = (uint8_t)strlen(s);
	mb_u8(m, n);
	memcpy(m->data + m->len, s, n);
	m->len += n;
	m->data[m->len++] = 0;
}

static void mb_hdr_field_str(struct mock_buf *m, uint8_t code, char tc, const char *val) {
	char s[2] = { tc, 0 };
	mb_pad(m, 8);
	mb_u8(m, code);
	mb_sig(m, s);
	if (tc == 'g')
		mb_sig(m, val);
	else
		mb_str(m, val);
}

static void mb_hdr_field_u32(struct mock_buf *m, uint8_t code, uint32_t val) {
	mb_pad(m, 8);
	mb_u8(m, code);
	mb_sig(m, "u");
	mb_u32(m, val);
}

static size_t mb_begin_msg(struct mock_buf *m, uint8_t type, uint32_t serial,
	uint32_t reply_serial, const char *path, const char *iface,
	const char *member, const char *err_name, const char *sig, uint32_t nfds) {
	memset(m, 0, sizeof(*m));
	mb_u8(m, 'l');
	mb_u8(m, type);
	mb_u8(m, 0);
	mb_u8(m, 1);
	mb_u32(m, 0); /* body_len placeholder */
	mb_u32(m, serial);
	mb_u32(m, 0); /* fields_len placeholder */
	if (path) mb_hdr_field_str(m, TAM_DBUS_HDR_PATH, 'o', path);
	if (iface) mb_hdr_field_str(m, TAM_DBUS_HDR_INTERFACE, 's', iface);
	if (member) mb_hdr_field_str(m, TAM_DBUS_HDR_MEMBER, 's', member);
	if (err_name) mb_hdr_field_str(m, TAM_DBUS_HDR_ERROR_NAME, 's', err_name);
	if (reply_serial) mb_hdr_field_u32(m, TAM_DBUS_HDR_REPLY_SERIAL, reply_serial);
	if (sig && *sig) mb_hdr_field_str(m, TAM_DBUS_HDR_SIGNATURE, 'g', sig);
	if (nfds > 0) mb_hdr_field_u32(m, TAM_DBUS_HDR_UNIX_FDS, nfds);
	uint32_t flen = (uint32_t)(m->len - 16u);
	m->data[12] = (uint8_t)(flen & 0xffu);
	m->data[13] = (uint8_t)((flen >> 8) & 0xffu);
	m->data[14] = (uint8_t)((flen >> 16) & 0xffu);
	m->data[15] = (uint8_t)((flen >> 24) & 0xffu);
	mb_pad(m, 8);
	return m->len;
}

static void mb_finish_msg(struct mock_buf *m, size_t body_off) {
	uint32_t blen = (uint32_t)(m->len - body_off);
	m->data[4] = (uint8_t)(blen & 0xffu);
	m->data[5] = (uint8_t)((blen >> 8) & 0xffu);
	m->data[6] = (uint8_t)((blen >> 16) & 0xffu);
	m->data[7] = (uint8_t)((blen >> 24) & 0xffu);
}

static void send_msg_fd(int sock, const struct mock_buf *m, int pass_fd) {
	struct iovec iov = { .iov_base = (void *)m->data, .iov_len = m->len };
	struct msghdr msg;
	memset(&msg, 0, sizeof(msg));
	msg.msg_iov = &iov;
	msg.msg_iovlen = 1;
	union {
		char buf[CMSG_SPACE(sizeof(int))];
		struct cmsghdr align;
	} cmsg_buf;
	if (pass_fd >= 0) {
		memset(&cmsg_buf, 0, sizeof(cmsg_buf));
		msg.msg_control = cmsg_buf.buf;
		msg.msg_controllen = sizeof(cmsg_buf.buf);
		struct cmsghdr *cm = CMSG_FIRSTHDR(&msg);
		cm->cmsg_level = SOL_SOCKET;
		cm->cmsg_type = SCM_RIGHTS;
		cm->cmsg_len = CMSG_LEN(sizeof(int));
		memcpy(CMSG_DATA(cm), &pass_fd, sizeof(int));
	}
	ssize_t n = sendmsg(sock, &msg, MSG_NOSIGNAL);
	assert(n == (ssize_t)m->len);
}

/* ---- Test 1: Pure D-Bus wire codec ---- */

static void test_dbus_codec(void) {
	uint8_t buf[1024];
	struct tam_dbus_builder b;
	size_t len = 0;
	assert(tam_dbus_build_call_begin(&b, buf, sizeof(buf), 7, 0,
		"org.freedesktop.login1", "/org/freedesktop/login1/session/c1",
		"org.freedesktop.login1.Session", "TakeDevice", "uu"));
	assert(tam_dbus_build_u32(&b, 226));
	assert(tam_dbus_build_u32(&b, 0));
	assert(tam_dbus_build_finish(&b, &len));

	size_t total = 0;
	assert(tam_dbus_peek_message(buf, 8, &total) == 0);
	assert(tam_dbus_peek_message(buf, len - 1, &total) == 0);
	assert(tam_dbus_peek_message(buf, len, &total) == 1);
	assert(total == len);

	struct tam_dbus_header hdr;
	assert(tam_dbus_parse_header(buf, len, &hdr));
	assert(hdr.type == TAM_DBUS_MSG_METHOD_CALL);
	assert(hdr.serial == 7);
	assert(strcmp(hdr.path, "/org/freedesktop/login1/session/c1") == 0);
	assert(strcmp(hdr.interface, "org.freedesktop.login1.Session") == 0);
	assert(strcmp(hdr.member, "TakeDevice") == 0);
	assert(strcmp(hdr.signature, "uu") == 0);

	struct tam_dbus_reader r;
	tam_dbus_reader_init(&r, buf, len, hdr.body_offset, hdr.endian);
	uint32_t maj = 0, min = 99;
	assert(tam_dbus_read_u32(&r, &maj) && maj == 226);
	assert(tam_dbus_read_u32(&r, &min) && min == 0);

	/* PropertiesChanged with an earlier non-Active variant and then Active=false. */
	struct mock_buf m;
	size_t boff = mb_begin_msg(&m, TAM_DBUS_MSG_SIGNAL, 9, 0,
		"/org/freedesktop/login1/session/c1",
		"org.freedesktop.DBus.Properties", "PropertiesChanged",
		NULL, "sa{sv}as", 0);
	mb_str(&m, "org.freedesktop.login1.Session");
	mb_pad(&m, 4);
	size_t dict_len_off = m.len;
	mb_u32(&m, 0);
	mb_pad(&m, 8);
	size_t dict_start = m.len;
	/* Entry 1: "State" -> variant s "closing" */
	mb_pad(&m, 8);
	mb_str(&m, "State");
	mb_sig(&m, "s");
	mb_str(&m, "closing");
	/* Entry 2: "Active" -> variant b false */
	mb_pad(&m, 8);
	mb_str(&m, "Active");
	mb_sig(&m, "b");
	mb_u32(&m, 0);
	uint32_t dlen = (uint32_t)(m.len - dict_start);
	m.data[dict_len_off + 0] = (uint8_t)(dlen & 0xffu);
	m.data[dict_len_off + 1] = (uint8_t)((dlen >> 8) & 0xffu);
	m.data[dict_len_off + 2] = (uint8_t)((dlen >> 16) & 0xffu);
	m.data[dict_len_off + 3] = (uint8_t)((dlen >> 24) & 0xffu);
	mb_u32(&m, 0); /* invalidated_properties empty array */
	mb_finish_msg(&m, boff);

	assert(tam_dbus_parse_header(m.data, m.len, &hdr));
	bool found = false, active = true;
	assert(tam_dbus_decode_properties_changed_active(&hdr, m.data, m.len,
		&found, &active));
	assert(found && !active);

	/* Reject malformed endianness and version. */
	uint8_t bad[16] = { 'X', 1, 0, 1 };
	assert(tam_dbus_peek_message(bad, sizeof(bad), &total) == -1);
	bad[0] = 'l';
	bad[3] = 2;
	assert(tam_dbus_peek_message(bad, sizeof(bad), &total) == -1);
}

/* ---- Test 2: Full mock logind peer over socketpair ---- */

struct mock_logind {
	int peer_fd;
	bool saw_take_control;
	bool saw_release_control;
	bool saw_pause_complete;
	uint32_t pause_complete_maj;
	uint32_t pause_complete_min;
	uint32_t switched_vt;
	int released_devices;
	bool fail_get_session_auto;
	bool send_interleaved_pause_on_take;
};

static bool read_line_exact(int fd, char *out, size_t cap) {
	size_t pos = 0;
	while (pos + 1 < cap) {
		char ch = 0;
		ssize_t n = recv(fd, &ch, 1, 0);
		if (n <= 0)
			return false;
		out[pos++] = ch;
		if (pos >= 2 && out[pos - 2] == '\r' && out[pos - 1] == '\n') {
			out[pos - 2] = '\0';
			return true;
		}
	}
	return false;
}

static bool recv_dbus_msg(int fd, uint8_t *buf, size_t cap, size_t *out_len) {
	size_t got = 0;
	for (;;) {
		size_t total = 0;
		int pk = tam_dbus_peek_message(buf, got, &total);
		if (pk == 1) {
			*out_len = total;
			return true;
		}
		if (pk < 0 || got >= cap)
			return false;
		size_t want = (got < 16) ? (16 - got) : (cap - got);
		/* Peek header first so we don't over-read into the next message. */
		if (got >= 16) {
			uint32_t blen = (uint32_t)buf[4] | ((uint32_t)buf[5] << 8) |
				((uint32_t)buf[6] << 16) | ((uint32_t)buf[7] << 24);
			uint32_t flen = (uint32_t)buf[12] | ((uint32_t)buf[13] << 8) |
				((uint32_t)buf[14] << 16) | ((uint32_t)buf[15] << 24);
			size_t boff = (16u + flen + 7u) & ~7u;
			want = (boff + blen) - got;
		}
		ssize_t n = recv(fd, buf + got, want, 0);
		if (n <= 0)
			return false;
		got += (size_t)n;
	}
}

static void *mock_logind_thread(void *arg) {
	struct mock_logind *ml = (struct mock_logind *)arg;
	int fd = ml->peer_fd;
	uint32_t s_serial = 100;

	/* SASL EXTERNAL handshake */
	char nul = 1;
	assert(recv(fd, &nul, 1, 0) == 1 && nul == '\0');
	char line[256];
	assert(read_line_exact(fd, line, sizeof(line)));
	assert(strncmp(line, "AUTH EXTERNAL ", 14) == 0);
	const char *ok = "OK 0123456789abcdef\r\n";
	assert(send(fd, ok, strlen(ok), MSG_NOSIGNAL) == (ssize_t)strlen(ok));
	assert(read_line_exact(fd, line, sizeof(line)));
	assert(strcmp(line, "NEGOTIATE_UNIX_FD") == 0);
	const char *agree = "AGREE_UNIX_FD\r\n";
	assert(send(fd, agree, strlen(agree), MSG_NOSIGNAL) == (ssize_t)strlen(agree));
	assert(read_line_exact(fd, line, sizeof(line)));
	assert(strcmp(line, "BEGIN") == 0);

	uint8_t rx[4096];
	size_t rlen = 0;
	while (recv_dbus_msg(fd, rx, sizeof(rx), &rlen)) {
		struct tam_dbus_header hdr;
		assert(tam_dbus_parse_header(rx, rlen, &hdr));
		struct tam_dbus_reader r;
		tam_dbus_reader_init(&r, rx, rlen, hdr.body_offset, hdr.endian);

		struct mock_buf rep;
		if (strcmp(hdr.member, "Hello") == 0) {
			size_t boff = mb_begin_msg(&rep, TAM_DBUS_MSG_METHOD_RETURN,
				++s_serial, hdr.serial, NULL, NULL, NULL, NULL, "s", 0);
			mb_str(&rep, ":1.42");
			mb_finish_msg(&rep, boff);
			send_msg_fd(fd, &rep, -1);
		} else if (strcmp(hdr.member, "GetSession") == 0) {
			char sid[64];
			assert(tam_dbus_read_string(&r, sid, sizeof(sid)));
			if (ml->fail_get_session_auto && strcmp(sid, "auto") == 0) {
				size_t boff = mb_begin_msg(&rep, TAM_DBUS_MSG_ERROR,
					++s_serial, hdr.serial, NULL, NULL, NULL,
					"org.freedesktop.login1.NoSuchSession", "s", 0);
				mb_str(&rep, "no auto session");
				mb_finish_msg(&rep, boff);
				send_msg_fd(fd, &rep, -1);
			} else {
				size_t boff = mb_begin_msg(&rep, TAM_DBUS_MSG_METHOD_RETURN,
					++s_serial, hdr.serial, NULL, NULL, NULL, NULL, "o", 0);
				mb_str(&rep, "/org/freedesktop/login1/session/c1");
				mb_finish_msg(&rep, boff);
				send_msg_fd(fd, &rep, -1);
			}
		} else if (strcmp(hdr.member, "GetSessionByPID") == 0) {
			size_t boff = mb_begin_msg(&rep, TAM_DBUS_MSG_METHOD_RETURN,
				++s_serial, hdr.serial, NULL, NULL, NULL, NULL, "o", 0);
			mb_str(&rep, "/org/freedesktop/login1/session/c1");
			mb_finish_msg(&rep, boff);
			send_msg_fd(fd, &rep, -1);
		} else if (strcmp(hdr.member, "Get") == 0) {
			char iface[128], prop[64];
			assert(tam_dbus_read_string(&r, iface, sizeof(iface)));
			assert(tam_dbus_read_string(&r, prop, sizeof(prop)));
			size_t boff = mb_begin_msg(&rep, TAM_DBUS_MSG_METHOD_RETURN,
				++s_serial, hdr.serial, NULL, NULL, NULL, NULL, "v", 0);
			if (strcmp(prop, "Active") == 0) {
				mb_sig(&rep, "b");
				mb_u32(&rep, 1);
			} else if (strcmp(prop, "Seat") == 0) {
				mb_sig(&rep, "(so)");
				mb_pad(&rep, 8);
				mb_str(&rep, "seat0");
				mb_str(&rep, "/org/freedesktop/login1/seat/seat0");
			} else if (strcmp(prop, "VTNr") == 0) {
				mb_sig(&rep, "u");
				mb_u32(&rep, 1);
			}
			mb_finish_msg(&rep, boff);
			send_msg_fd(fd, &rep, -1);
		} else if (strcmp(hdr.member, "AddMatch") == 0) {
			size_t boff = mb_begin_msg(&rep, TAM_DBUS_MSG_METHOD_RETURN,
				++s_serial, hdr.serial, NULL, NULL, NULL, NULL, NULL, 0);
			mb_finish_msg(&rep, boff);
			send_msg_fd(fd, &rep, -1);
		} else if (strcmp(hdr.member, "TakeControl") == 0) {
			ml->saw_take_control = true;
			size_t boff = mb_begin_msg(&rep, TAM_DBUS_MSG_METHOD_RETURN,
				++s_serial, hdr.serial, NULL, NULL, NULL, NULL, NULL, 0);
			mb_finish_msg(&rep, boff);
			send_msg_fd(fd, &rep, -1);
		} else if (strcmp(hdr.member, "ReleaseControl") == 0) {
			ml->saw_release_control = true;
		} else if (strcmp(hdr.member, "TakeDevice") == 0) {
			uint32_t maj = 0, min = 0;
			assert(tam_dbus_read_u32(&r, &maj));
			assert(tam_dbus_read_u32(&r, &min));

			if (ml->send_interleaved_pause_on_take) {
				/* Send an interleaved PauseDevice("pause") before the reply! */
				struct mock_buf sig;
				size_t sboff = mb_begin_msg(&sig, TAM_DBUS_MSG_SIGNAL,
					++s_serial, 0, "/org/freedesktop/login1/session/c1",
					"org.freedesktop.login1.Session", "PauseDevice",
					NULL, "uus", 0);
				mb_u32(&sig, maj);
				mb_u32(&sig, min);
				mb_str(&sig, "pause");
				mb_finish_msg(&sig, sboff);
				send_msg_fd(fd, &sig, -1);
			}

			int pipefds[2];
			assert(pipe(pipefds) == 0);
			size_t boff = mb_begin_msg(&rep, TAM_DBUS_MSG_METHOD_RETURN,
				++s_serial, hdr.serial, NULL, NULL, NULL, NULL, "hb", 1);
			mb_u32(&rep, 0); /* fd index 0 */
			mb_u32(&rep, 0); /* paused = false */
			mb_finish_msg(&rep, boff);
			send_msg_fd(fd, &rep, pipefds[0]);
			close(pipefds[0]);
			close(pipefds[1]);
		} else if (strcmp(hdr.member, "ReleaseDevice") == 0) {
			ml->released_devices++;
			size_t boff = mb_begin_msg(&rep, TAM_DBUS_MSG_METHOD_RETURN,
				++s_serial, hdr.serial, NULL, NULL, NULL, NULL, NULL, 0);
			mb_finish_msg(&rep, boff);
			send_msg_fd(fd, &rep, -1);
		} else if (strcmp(hdr.member, "PauseDeviceComplete") == 0) {
			assert(tam_dbus_read_u32(&r, &ml->pause_complete_maj));
			assert(tam_dbus_read_u32(&r, &ml->pause_complete_min));
			ml->saw_pause_complete = true;

			/* Follow up with ResumeDevice (passing a dup fd) + Active=true. */
			int pipefds[2];
			assert(pipe(pipefds) == 0);
			struct mock_buf sig;
			size_t sboff = mb_begin_msg(&sig, TAM_DBUS_MSG_SIGNAL,
				++s_serial, 0, "/org/freedesktop/login1/session/c1",
				"org.freedesktop.login1.Session", "ResumeDevice",
				NULL, "uuh", 1);
			mb_u32(&sig, ml->pause_complete_maj);
			mb_u32(&sig, ml->pause_complete_min);
			mb_u32(&sig, 0);
			mb_finish_msg(&sig, sboff);
			send_msg_fd(fd, &sig, pipefds[0]);
			close(pipefds[0]);
			close(pipefds[1]);

			sboff = mb_begin_msg(&sig, TAM_DBUS_MSG_SIGNAL,
				++s_serial, 0, "/org/freedesktop/login1/session/c1",
				"org.freedesktop.DBus.Properties", "PropertiesChanged",
				NULL, "sa{sv}as", 0);
			mb_str(&sig, "org.freedesktop.login1.Session");
			mb_pad(&sig, 4);
			size_t dlo = sig.len;
			mb_u32(&sig, 0);
			mb_pad(&sig, 8);
			size_t ds = sig.len;
			mb_pad(&sig, 8);
			mb_str(&sig, "Active");
			mb_sig(&sig, "b");
			mb_u32(&sig, 1);
			uint32_t dl = (uint32_t)(sig.len - ds);
			sig.data[dlo + 0] = (uint8_t)(dl & 0xffu);
			sig.data[dlo + 1] = (uint8_t)((dl >> 8) & 0xffu);
			sig.data[dlo + 2] = (uint8_t)((dl >> 16) & 0xffu);
			sig.data[dlo + 3] = (uint8_t)((dl >> 24) & 0xffu);
			mb_u32(&sig, 0);
			mb_finish_msg(&sig, sboff);
			send_msg_fd(fd, &sig, -1);
		} else if (strcmp(hdr.member, "SwitchTo") == 0) {
			assert(tam_dbus_read_u32(&r, &ml->switched_vt));
			size_t boff = mb_begin_msg(&rep, TAM_DBUS_MSG_METHOD_RETURN,
				++s_serial, hdr.serial, NULL, NULL, NULL, NULL, NULL, 0);
			mb_finish_msg(&rep, boff);
			send_msg_fd(fd, &rep, -1);
		}
	}
	close(fd);
	return NULL;
}

struct test_transport_ctx {
	int client_fd;
};

static int tt_connect_bus(void *ctx, int *out_errno) {
	(void)out_errno;
	struct test_transport_ctx *tc = (struct test_transport_ctx *)ctx;
	int fd = tc->client_fd;
	tc->client_fd = -1;
	return fd;
}

static ssize_t tt_send_bytes(void *ctx, int fd, const void *buf, size_t len,
	int *out_errno) {
	(void)ctx;
	ssize_t n = send(fd, buf, len, MSG_NOSIGNAL);
	if (n < 0 && out_errno) *out_errno = errno;
	return n;
}

static ssize_t tt_recv_chunk(void *ctx, int fd, void *buf, size_t len,
	int *out_fds, size_t max_fds, size_t *out_nfds, int *out_errno) {
	(void)ctx;
	if (out_nfds) *out_nfds = 0;
	struct iovec iov = { .iov_base = buf, .iov_len = len };
	union {
		char buf[CMSG_SPACE(sizeof(int) * 8)];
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
		if (out_errno) *out_errno = errno;
		return -1;
	}
	size_t nfds = 0;
	for (struct cmsghdr *cm = CMSG_FIRSTHDR(&msg); cm;
		cm = CMSG_NXTHDR(&msg, cm)) {
		if (cm->cmsg_level != SOL_SOCKET || cm->cmsg_type != SCM_RIGHTS)
			continue;
		size_t count = (size_t)(cm->cmsg_len - CMSG_LEN(0)) / sizeof(int);
		const unsigned char *p = CMSG_DATA(cm);
		for (size_t i = 0; i < count; ++i) {
			int rfd = -1;
			memcpy(&rfd, p + i * sizeof(int), sizeof(int));
			if (out_fds && nfds < max_fds)
				out_fds[nfds++] = rfd;
			else if (rfd >= 0)
				close(rfd);
		}
	}
	if (out_nfds) *out_nfds = nfds;
	return n;
}

static int tt_poll_fd(void *ctx, int fd, short events, int timeout_ms,
	int *out_errno) {
	(void)ctx;
	struct pollfd pfd = { .fd = fd, .events = events };
	int r = poll(&pfd, 1, timeout_ms);
	if (r < 0 && out_errno) *out_errno = errno;
	return r;
}

static void tt_close_fd(void *ctx, int fd) {
	(void)ctx;
	if (fd >= 0) close(fd);
}

static int tt_stat_device(void *ctx, const char *path,
	uint32_t *out_major, uint32_t *out_minor, int *out_errno) {
	(void)ctx;
	if (strcmp(path, "/dev/dri/card0") == 0) {
		*out_major = 226;
		*out_minor = 0;
		return 0;
	}
	if (strcmp(path, "/dev/input/event0") == 0) {
		*out_major = 13;
		*out_minor = 64;
		return 0;
	}
	if (out_errno) *out_errno = ENOENT;
	return -1;
}

static uid_t tt_get_uid(void *ctx) { (void)ctx; return 1000; }
static pid_t tt_get_pid(void *ctx) { (void)ctx; return 1234; }

static void test_mock_logind_lifecycle(void) {
	int sv[2];
	assert(socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, sv) == 0);
	int flags = fcntl(sv[0], F_GETFL, 0);
	assert(fcntl(sv[0], F_SETFL, flags | O_NONBLOCK) == 0);

	struct mock_logind ml;
	memset(&ml, 0, sizeof(ml));
	ml.peer_fd = sv[1];
	ml.fail_get_session_auto = true;
	ml.send_interleaved_pause_on_take = true;

	pthread_t th;
	assert(pthread_create(&th, NULL, mock_logind_thread, &ml) == 0);

	struct test_transport_ctx tctx = { .client_fd = sv[0] };
	struct tam_session_transport_ops ops = {
		.connect_bus = tt_connect_bus,
		.send_bytes = tt_send_bytes,
		.recv_chunk = tt_recv_chunk,
		.poll_fd = tt_poll_fd,
		.close_fd = tt_close_fd,
		.stat_device = tt_stat_device,
		.get_uid = tt_get_uid,
		.get_pid = tt_get_pid,
	};

	unsetenv("XDG_SESSION_ID");
	struct tam_session *s = NULL;
	struct tam_session_error err;
	assert(tam_session_open_with(NULL, &ops, &tctx, &s, &err) == TAM_SESSION_OK);
	assert(s != NULL);
	assert(tam_session_fd(s) >= 0);
	assert(tam_session_is_active(s));
	assert(tam_session_vt(s) == 1);
	assert(strcmp(tam_session_seat_name(s), "seat0") == 0);

	/* Open DRM device: mock peer sends an interleaved PauseDevice("pause")
	 * before the TakeDevice reply! */
	int drm_fd = -1;
	assert(tam_session_open_device(s, "/dev/dri/card0", &drm_fd, &err) == TAM_SESSION_OK);
	assert(drm_fd >= 0);

	/* Wait briefly for ResumeDevice + Active=true triggered by PauseDeviceComplete. */
	struct pollfd pfd = { .fd = tam_session_fd(s), .events = POLLIN };
	(void)poll(&pfd, 1, 200);

	struct tam_session_event evs[16];
	size_t nev = 0;
	assert(tam_session_dispatch(s, evs, 16, &nev, &err) == TAM_SESSION_OK);
	bool saw_inactive = false, saw_paused = false, saw_resumed = false, saw_active = false;
	for (size_t i = 0; i < nev; ++i) {
		if (evs[i].kind == TAM_SESSION_EVENT_ACTIVE_CHANGED && !evs[i].active)
			saw_inactive = true;
		if (evs[i].kind == TAM_SESSION_EVENT_DEVICE_PAUSED && evs[i].major == 226)
			saw_paused = true;
		if (evs[i].kind == TAM_SESSION_EVENT_DEVICE_RESUMED && evs[i].major == 226)
			saw_resumed = true;
		if (evs[i].kind == TAM_SESSION_EVENT_ACTIVE_CHANGED && evs[i].active)
			saw_active = true;
	}
	assert(saw_inactive);
	assert(saw_paused);
	/* If ResumeDevice + Active=true arrived after the first dispatch, poll once more. */
	if (!saw_resumed || !saw_active) {
		(void)poll(&pfd, 1, 200);
		assert(tam_session_dispatch(s, evs, 16, &nev, &err) == TAM_SESSION_OK);
		for (size_t i = 0; i < nev; ++i) {
			if (evs[i].kind == TAM_SESSION_EVENT_DEVICE_RESUMED && evs[i].major == 226)
				saw_resumed = true;
			if (evs[i].kind == TAM_SESSION_EVENT_ACTIVE_CHANGED && evs[i].active)
				saw_active = true;
		}
	}
	assert(saw_resumed);
	assert(saw_active);
	assert(tam_session_is_active(s));

	/* VT switch. */
	assert(tam_session_switch_vt(s, 2, &err) == TAM_SESSION_OK);

	/* Close DRM device explicitly, leave an input device for close() cleanup. */
	ml.send_interleaved_pause_on_take = false;
	int ev_fd = -1;
	assert(tam_session_open_device(s, "/dev/input/event0", &ev_fd, &err) == TAM_SESSION_OK);
	assert(ev_fd >= 0);
	assert(tam_session_close_device(s, drm_fd, &err) == TAM_SESSION_OK);

	tam_session_close(s);
	pthread_join(th, NULL);

	assert(ml.saw_take_control);
	assert(ml.saw_release_control);
	assert(ml.saw_pause_complete);
	assert(ml.pause_complete_maj == 226 && ml.pause_complete_min == 0);
	assert(ml.switched_vt == 2);
	assert(ml.released_devices == 2);
}

/* ---- Test 3: GPU discovery ---- */

static void create_file(const char *path, const char *content) {
	int fd = open(path, O_CREAT | O_WRONLY | O_TRUNC | O_CLOEXEC, 0600);
	assert(fd >= 0);
	if (content) {
		ssize_t n = write(fd, content, strlen(content));
		assert(n == (ssize_t)strlen(content));
	}
	close(fd);
}

static void test_gpu_discovery(void) {
	char tmpl[] = "/tmp/tam-session-gpu-XXXXXX";
	char *root = mkdtemp(tmpl);
	assert(root != NULL);

	char dev_dir[256], sys_dir[256], p[320];
	snprintf(dev_dir, sizeof(dev_dir), "%s/dri", root);
	snprintf(sys_dir, sizeof(sys_dir), "%s/drm", root);
	assert(mkdir(dev_dir, 0700) == 0);
	assert(mkdir(sys_dir, 0700) == 0);

	snprintf(p, sizeof(p), "%s/card0", dev_dir); create_file(p, NULL);
	snprintf(p, sizeof(p), "%s/card1", dev_dir); create_file(p, NULL);
	snprintf(p, sizeof(p), "%s/renderD128", dev_dir); create_file(p, NULL);
	snprintf(p, sizeof(p), "%s/controlD64", dev_dir); create_file(p, NULL);

	snprintf(p, sizeof(p), "%s/card1", sys_dir); assert(mkdir(p, 0700) == 0);
	snprintf(p, sizeof(p), "%s/card1/device", sys_dir); assert(mkdir(p, 0700) == 0);
	snprintf(p, sizeof(p), "%s/card1/device/boot_vga", sys_dir); create_file(p, "1\n");

	struct tam_session_gpu_info gpus[4];
	size_t count = 0;
	struct tam_session_error err;
	assert(tam_session_find_gpus_at(dev_dir, sys_dir, gpus, 4, &count, &err) == TAM_SESSION_OK);
	assert(count == 2);
	/* card1 has boot_vga=1 so it must sort first. */
	assert(gpus[0].boot_vga);
	assert(strstr(gpus[0].path, "/card1") != NULL);
	assert(!gpus[1].boot_vga);
	assert(strstr(gpus[1].path, "/card0") != NULL);

	/* Cleanup temp fixture. */
	snprintf(p, sizeof(p), "%s/card1/device/boot_vga", sys_dir); unlink(p);
	snprintf(p, sizeof(p), "%s/card1/device", sys_dir); rmdir(p);
	snprintf(p, sizeof(p), "%s/card1", sys_dir); rmdir(p);
	rmdir(sys_dir);
	snprintf(p, sizeof(p), "%s/card0", dev_dir); unlink(p);
	snprintf(p, sizeof(p), "%s/card1", dev_dir); unlink(p);
	snprintf(p, sizeof(p), "%s/renderD128", dev_dir); unlink(p);
	snprintf(p, sizeof(p), "%s/controlD64", dev_dir); unlink(p);
	rmdir(dev_dir);
	rmdir(root);
}

int main(void) {
	test_dbus_codec();
	test_mock_logind_lifecycle();
	test_gpu_discovery();
	printf("test_session: ok\n");
	return 0;
}
