/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Wayland wire connection: buffered send/recv, SCM_RIGHTS fd queues,
 * injectable I/O seam, and closure lifecycle. */
#include "tam_wire_internal.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

/* --- Error formatting --- */

void tam_wire_set_err(struct tam_wire_error *err, enum tam_wire_result code,
                      int sys_errno, uint32_t object_id, const char *fmt, ...)
{
	if (err == NULL)
		return;
	err->code = code;
	err->system_errno = sys_errno;
	err->object_id = object_id;
	if (fmt != NULL) {
		va_list ap;
		va_start(ap, fmt);
		vsnprintf(err->message, sizeof(err->message), fmt, ap);
		va_end(ap);
	} else {
		err->message[0] = '\0';
	}
}

static void record_err(struct tam_wire *w, struct tam_wire_error *out,
                       const struct tam_wire_error *src)
{
	if (w != NULL && src != NULL)
		w->last_err = *src;
	if (out != NULL && src != NULL)
		*out = *src;
}

/* --- Default POSIX socket I/O ops --- */

static long posix_sendmsg(int fd, const void *buf, size_t len,
                          const int *fds, size_t nfds,
                          void *ctx, int *out_errno)
{
	(void)ctx;
	struct iovec iov;
	iov.iov_base = (void *)buf;
	iov.iov_len = len;

	union {
		unsigned char buf[CMSG_SPACE(sizeof(int) * TAM_WIRE_FDS_OUT)];
		struct cmsghdr align;
	} ctl;

	struct msghdr msg;
	memset(&msg, 0, sizeof(msg));
	msg.msg_iov = &iov;
	msg.msg_iovlen = 1;

	if (nfds > 0u) {
		if (nfds > TAM_WIRE_FDS_OUT) {
			if (out_errno != NULL)
				*out_errno = EINVAL;
			return -1;
		}
		size_t nbytes = sizeof(int) * nfds;
		memset(&ctl, 0, sizeof(ctl));
		msg.msg_control = ctl.buf;
		msg.msg_controllen = CMSG_SPACE(nbytes);
		struct cmsghdr *c = CMSG_FIRSTHDR(&msg);
		c->cmsg_level = SOL_SOCKET;
		c->cmsg_type = SCM_RIGHTS;
		c->cmsg_len = CMSG_LEN(nbytes);
		memcpy(CMSG_DATA(c), fds, nbytes);
	}

	ssize_t n = sendmsg(fd, &msg, MSG_NOSIGNAL | MSG_DONTWAIT);
	if (n < 0 && out_errno != NULL)
		*out_errno = errno;
	return (long)n;
}

static long posix_recvmsg(int fd, void *buf, size_t cap,
                          int *fds, size_t fds_cap, size_t *out_nfds,
                          bool *out_ctrunc, void *ctx, int *out_errno)
{
	(void)ctx;
	struct iovec iov;
	iov.iov_base = buf;
	iov.iov_len = cap;

	union {
		unsigned char buf[CMSG_SPACE(sizeof(int) * TAM_WIRE_FDS_OUT)];
		struct cmsghdr align;
	} ctl;

	struct msghdr msg;
	memset(&msg, 0, sizeof(msg));
	msg.msg_iov = &iov;
	msg.msg_iovlen = 1;
	msg.msg_control = ctl.buf;
	msg.msg_controllen = sizeof(ctl.buf);

	ssize_t n = recvmsg(fd, &msg, MSG_DONTWAIT | MSG_CMSG_CLOEXEC);
	if (n < 0) {
		if (out_errno != NULL)
			*out_errno = errno;
		return -1;
	}

	size_t got_fds = 0u;
	bool ctrunc = (msg.msg_flags & MSG_CTRUNC) != 0;

	for (struct cmsghdr *c = CMSG_FIRSTHDR(&msg); c != NULL;
	     c = CMSG_NXTHDR(&msg, c)) {
		if (c->cmsg_level != SOL_SOCKET || c->cmsg_type != SCM_RIGHTS)
			continue;
		if (c->cmsg_len < CMSG_LEN(0))
			continue;
		size_t count = (c->cmsg_len - CMSG_LEN(0)) / sizeof(int);
		for (size_t i = 0; i < count; i++) {
			int rfd;
			memcpy(&rfd, CMSG_DATA(c) + i * sizeof(int), sizeof(int));
			if (got_fds < fds_cap) {
				fds[got_fds++] = rfd;
			} else {
				close(rfd);
				ctrunc = true;
			}
		}
	}

	if (out_nfds != NULL)
		*out_nfds = got_fds;
	if (out_ctrunc != NULL)
		*out_ctrunc = ctrunc;
	return (long)n;
}

static int posix_close_fd(int fd, void *ctx)
{
	(void)ctx;
	return close(fd);
}

static int posix_dup_fd(int fd, void *ctx, int *out_errno)
{
	(void)ctx;
	int dup = fcntl(fd, F_DUPFD_CLOEXEC, 0);
	if (dup < 0 && out_errno != NULL)
		*out_errno = errno;
	return dup;
}

static void close_fd_with(struct tam_wire *w, int fd)
{
	if (fd < 0)
		return;
	if (w->ops.close_fd != NULL)
		w->ops.close_fd(fd, w->ops_ctx);
	else
		close(fd);
}

static int dup_fd_with(struct tam_wire *w, int fd, int *out_errno)
{
	if (w->ops.dup_fd != NULL)
		return w->ops.dup_fd(fd, w->ops_ctx, out_errno);
	return posix_dup_fd(fd, NULL, out_errno);
}

/* --- Lifecycle --- */

struct tam_wire *tam_wire_create_with(int fd, enum tam_wire_role role,
                                      const struct tam_wire_io_ops *ops,
                                      void *ops_ctx,
                                      struct tam_wire_error *err)
{
	if (fd < 0 && ops == NULL) {
		tam_wire_set_err(err, TAM_WIRE_INVALID, EBADF, 0,
		                 "negative socket fd");
		return NULL;
	}
	if (role != TAM_WIRE_CLIENT && role != TAM_WIRE_SERVER) {
		tam_wire_set_err(err, TAM_WIRE_INVALID, EINVAL, 0,
		                 "invalid wire role");
		return NULL;
	}
	if (ops != NULL && (ops->sendmsg == NULL || ops->recvmsg == NULL)) {
		tam_wire_set_err(err, TAM_WIRE_INVALID, EINVAL, 0,
		                 "custom io_ops must supply sendmsg and recvmsg");
		return NULL;
	}

	struct tam_wire *w = calloc(1u, sizeof(*w));
	if (w == NULL) {
		tam_wire_set_err(err, TAM_WIRE_NOMEM, ENOMEM, 0,
		                 "out of memory allocating tam_wire");
		return NULL;
	}

	w->fd = fd;
	w->role = role;
	if (ops != NULL) {
		w->ops = *ops;
		w->ops_ctx = ops_ctx;
		w->has_custom_ops = true;
	} else {
		w->ops.sendmsg = posix_sendmsg;
		w->ops.recvmsg = posix_recvmsg;
		w->ops.close_fd = posix_close_fd;
		w->ops.dup_fd = posix_dup_fd;
		w->ops_ctx = NULL;
		w->has_custom_ops = false;
	}

	tam_wire_map_init(&w->map, role);

	struct tam_wire_error local_err;
	if (tam_wire_map_insert_at(&w->map, 1u, &tam_wire_display_interface,
	                           1u, NULL, &local_err) < 0) {
		record_err(w, err, &local_err);
		tam_wire_map_fini(&w->map);
		free(w);
		return NULL;
	}

	return w;
}

struct tam_wire *tam_wire_create(int fd, enum tam_wire_role role,
                                 struct tam_wire_error *err)
{
	return tam_wire_create_with(fd, role, NULL, NULL, err);
}

void tam_wire_destroy(struct tam_wire *w)
{
	if (w == NULL)
		return;
	for (size_t i = 0; i < w->in_nfds; i++)
		close_fd_with(w, w->in_fds[i]);
	for (size_t i = 0; i < w->out_nfds; i++)
		close_fd_with(w, w->out_fds[i]);
	if (w->fd >= 0)
		close_fd_with(w, w->fd);
	tam_wire_map_fini(&w->map);
	free(w);
}

int tam_wire_fd(const struct tam_wire *w)
{
	return w != NULL ? w->fd : -1;
}

enum tam_wire_role tam_wire_role(const struct tam_wire *w)
{
	return w != NULL ? w->role : TAM_WIRE_CLIENT;
}

bool tam_wire_wants_write(const struct tam_wire *w)
{
	return w != NULL && !w->failed && w->out_len > 0u;
}

bool tam_wire_failed(const struct tam_wire *w)
{
	return w == NULL || w->failed;
}

const struct tam_wire_error *tam_wire_last_error(const struct tam_wire *w)
{
	return w != NULL ? &w->last_err : NULL;
}

/* --- Object map wrappers --- */

uint32_t tam_wire_object_new(struct tam_wire *w,
                             const struct tam_wire_interface *iface,
                             uint32_t version, void *data,
                             struct tam_wire_error *err)
{
	if (w == NULL) {
		tam_wire_set_err(err, TAM_WIRE_INVALID, EINVAL, 0, "null wire");
		return 0;
	}
	struct tam_wire_error local_err;
	uint32_t id = tam_wire_map_alloc(&w->map, iface, version, data,
	                                 &local_err);
	if (id == 0u)
		record_err(w, err, &local_err);
	return id;
}

int tam_wire_object_add(struct tam_wire *w, uint32_t id,
                        const struct tam_wire_interface *iface,
                        uint32_t version, void *data,
                        struct tam_wire_error *err)
{
	if (w == NULL) {
		tam_wire_set_err(err, TAM_WIRE_INVALID, EINVAL, id, "null wire");
		return -1;
	}
	struct tam_wire_error local_err;
	if (tam_wire_map_insert_at(&w->map, id, iface, version, data,
	                           &local_err) < 0) {
		record_err(w, err, &local_err);
		return -1;
	}
	return 0;
}

const struct tam_wire_object *tam_wire_object_get(const struct tam_wire *w,
                                                  uint32_t id)
{
	if (w == NULL)
		return NULL;
	return tam_wire_map_get(&w->map, id);
}

int tam_wire_object_set_data(struct tam_wire *w, uint32_t id, void *data)
{
	if (w == NULL)
		return -1;
	struct tam_wire_object *obj = tam_wire_map_get_mut(&w->map, id);
	if (obj == NULL)
		return -1;
	obj->data = data;
	return 0;
}

void tam_wire_object_remove(struct tam_wire *w, uint32_t id)
{
	if (w == NULL)
		return;
	bool send_delete = tam_wire_map_remove(&w->map, id);
	if (send_delete && !w->failed) {
		union tam_wire_arg arg;
		arg.u = id;
		/* There is no caller to retry a discarded delete_id. Continuing
		 * would leave the client and server maps out of sync. */
		if (tam_wire_send(w, 1u, 1u, &arg, 1u, NULL) < 0)
			w->failed = true;
	}
}

void tam_wire_object_ack_delete(struct tam_wire *w, uint32_t id)
{
	if (w == NULL)
		return;
	tam_wire_map_ack_delete(&w->map, id);
}

/* --- Outbound messaging --- */

/* The compositor hung up on a client. What it sent before that, often a
 * wl_display.error saying why, can still be read, so only writing ends.
 * libwayland does the same. */
static int client_hung_up(struct tam_wire *w, struct tam_wire_error *err)
{
	struct tam_wire_error local_err;
	tam_wire_set_err(&local_err, TAM_WIRE_DISCONNECTED, EPIPE, 0,
	                 "the compositor closed the connection");
	for (size_t i = 0; i < w->out_nfds; i++)
		close_fd_with(w, w->out_fds[i]);
	w->out_nfds = 0u;
	w->out_off = w->out_len = 0u;
	w->hung_up = true;
	record_err(w, err, &local_err);
	return -1;
}

int tam_wire_flush(struct tam_wire *w, struct tam_wire_error *err)
{
	if (w == NULL) {
		tam_wire_set_err(err, TAM_WIRE_INVALID, EINVAL, 0, "null wire");
		return -1;
	}
	if (w->failed) {
		record_err(w, err, &w->last_err);
		return -1;
	}

	if (w->hung_up)
		return client_hung_up(w, err);

	unsigned eintr_count = 0u;
	while (w->out_len > 0u) {
		int sys_errno = 0;
		long sent = w->ops.sendmsg(w->fd, w->out + w->out_off, w->out_len,
		                           w->out_fds, w->out_nfds,
		                           w->ops_ctx, &sys_errno);
		if (sent < 0) {
			if (sys_errno == EINTR) {
				if (++eintr_count >= TAM_WIRE_EINTR_LIMIT) {
					struct tam_wire_error local_err;
					tam_wire_set_err(&local_err, TAM_WIRE_IO,
					                 EINTR, 0,
					                 "sendmsg EINTR limit exceeded");
					w->failed = true;
					record_err(w, err, &local_err);
					return -1;
				}
				continue;
			}
			if (sys_errno == EAGAIN || sys_errno == EWOULDBLOCK)
				return 1;
			if (w->role == TAM_WIRE_CLIENT &&
			    (sys_errno == EPIPE || sys_errno == ECONNRESET))
				return client_hung_up(w, err);
			struct tam_wire_error local_err;
			enum tam_wire_result code =
			    (sys_errno == EPIPE || sys_errno == ECONNRESET)
			        ? TAM_WIRE_DISCONNECTED
			        : TAM_WIRE_IO;
			tam_wire_set_err(&local_err, code, sys_errno, 0,
			                 "sendmsg failed: %s",
			                 strerror(sys_errno));
			w->failed = true;
			record_err(w, err, &local_err);
			return -1;
		}
		if (sent == 0) {
			struct tam_wire_error local_err;
			tam_wire_set_err(&local_err, TAM_WIRE_DISCONNECTED, 0, 0,
			                 "sendmsg returned 0");
			w->failed = true;
			record_err(w, err, &local_err);
			return -1;
		}

		eintr_count = 0u;
		/* Ancillary fds are delivered with the first byte sent. */
		for (size_t i = 0; i < w->out_nfds; i++)
			close_fd_with(w, w->out_fds[i]);
		w->out_nfds = 0u;

		w->out_off += (size_t)sent;
		w->out_len -= (size_t)sent;
	}
	w->out_off = 0;
	return 0;
}

int tam_wire_send(struct tam_wire *w, uint32_t object_id, uint16_t opcode,
                  const union tam_wire_arg *args, size_t nargs,
                  struct tam_wire_error *err)
{
	if (w == NULL) {
		tam_wire_set_err(err, TAM_WIRE_INVALID, EINVAL, object_id,
		                 "null wire");
		return -1;
	}
	if (w->failed) {
		record_err(w, err, &w->last_err);
		return -1;
	}

	if (w->hung_up)
		return client_hung_up(w, err);

	const struct tam_wire_object *obj = tam_wire_map_get(&w->map, object_id);
	if (obj == NULL || obj->iface == NULL) {
		struct tam_wire_error local_err;
		tam_wire_set_err(&local_err, TAM_WIRE_INVALID, EINVAL, object_id,
		                 "unknown object %u on send", object_id);
		record_err(w, err, &local_err);
		return -1;
	}

	const struct tam_wire_message *msgs;
	uint16_t count;
	if (w->role == TAM_WIRE_CLIENT) {
		msgs = obj->iface->methods;
		count = obj->iface->method_count;
	} else {
		msgs = obj->iface->events;
		count = obj->iface->event_count;
	}
	if (opcode >= count || msgs == NULL) {
		struct tam_wire_error local_err;
		tam_wire_set_err(&local_err, TAM_WIRE_INVALID, EINVAL, object_id,
		                 "opcode %u out of range for %s",
		                 opcode, obj->iface->name ? obj->iface->name : "?");
		record_err(w, err, &local_err);
		return -1;
	}

	int msg_fds[TAM_WIRE_FDS_OUT];
	size_t msg_len = 0u;
	size_t msg_nfds = 0u;
	struct tam_wire_error local_err;

	if (tam_wire_msg_marshal(object_id, opcode, &msgs[opcode], args, nargs,
	                         w->scratch, sizeof(w->scratch), &msg_len,
	                         msg_fds, TAM_WIRE_FDS_OUT, &msg_nfds,
	                         &local_err) < 0) {
		record_err(w, err, &local_err);
		return -1;
	}

	if (w->out_len + msg_len > sizeof(w->out) ||
	    w->out_nfds + msg_nfds > TAM_WIRE_FDS_OUT) {
		int fl = tam_wire_flush(w, &local_err);
		if (fl < 0) {
			record_err(w, err, &local_err);
			return -1;
		}
		if (w->out_len + msg_len > sizeof(w->out) ||
		    w->out_nfds + msg_nfds > TAM_WIRE_FDS_OUT) {
			tam_wire_set_err(&local_err, TAM_WIRE_LIMIT, EAGAIN,
			                 object_id,
			                 "outbound buffer full (peer not reading)");
			record_err(w, err, &local_err);
			return -1;
		}
	}

	int dup_fds[TAM_WIRE_FDS_OUT];
	for (size_t i = 0; i < msg_nfds; i++) {
		int sys_errno = 0;
		dup_fds[i] = dup_fd_with(w, msg_fds[i], &sys_errno);
		if (dup_fds[i] < 0) {
			for (size_t j = 0; j < i; j++)
				close_fd_with(w, dup_fds[j]);
			tam_wire_set_err(&local_err, TAM_WIRE_IO, sys_errno,
			                 object_id, "dup fd failed: %s",
			                 strerror(sys_errno));
			w->failed = true;
			record_err(w, err, &local_err);
			return -1;
		}
	}

	/* Short writes advance the head. Compact once only when a new
	 * message fits in the queue but would cross the end of the array. */
	if (w->out_off + w->out_len + msg_len > sizeof(w->out)) {
		memmove(w->out, w->out + w->out_off, w->out_len);
		w->out_off = 0;
	}
	memcpy(w->out + w->out_off + w->out_len, w->scratch, msg_len);
	w->out_len += msg_len;
	for (size_t i = 0; i < msg_nfds; i++)
		w->out_fds[w->out_nfds++] = dup_fds[i];

	return 0;
}

int tam_wire_post_error(struct tam_wire *w, uint32_t object_id, uint32_t code,
                        const char *msg, struct tam_wire_error *err)
{
	if (w == NULL || w->role != TAM_WIRE_SERVER) {
		tam_wire_set_err(err, TAM_WIRE_INVALID, EINVAL, object_id,
		                 "post_error requires server role");
		return -1;
	}
	union tam_wire_arg args[3];
	args[0].o = object_id != 0u ? object_id : 1u;
	args[1].u = code;
	args[2].s = msg != NULL ? msg : "";
	return tam_wire_send(w, 1u, 0u, args, 3u, err);
}

/* --- Inbound messaging --- */

static void pop_in_fds(struct tam_wire *w, size_t count, bool close_them)
{
	if (count > w->in_nfds)
		count = w->in_nfds;
	if (close_them) {
		for (size_t i = 0; i < count; i++)
			close_fd_with(w, w->in_fds[i]);
	}
	if (count < w->in_nfds) {
		memmove(w->in_fds, w->in_fds + count,
		        (w->in_nfds - count) * sizeof(int));
	}
	w->in_nfds -= count;
}

/* The server created objects in an event we are dropping. Nobody here will
 * use them, but their ids are taken: mark each as seen and free, or the next
 * new id would look like a gap. */
static void skip_new_ids(struct tam_wire *w,
                         const struct tam_wire_interface *iface,
                         const char *sig, const uint8_t *p, size_t len)
{
	for (; *sig != '\0'; sig++) {
		uint32_t word;
		if (strchr("iufsona", *sig) == NULL)
			continue; /* a version, '?', or a descriptor */
		if (len < 4u)
			return;
		memcpy(&word, p, 4u);
		size_t used = 4u;
		if (*sig == 's' || *sig == 'a') {
			if (word > len - 4u)
				return;
			used += ((size_t)word + 3u) & ~(size_t)3u;
			if (used > len)
				return;
		} else if (*sig == 'n' && word >= TAM_WIRE_SERVER_ID_MIN) {
			struct tam_wire_error ignored;
			if (tam_wire_map_insert_at(&w->map, word, iface, 1u, NULL,
			                           &ignored) == 0)
				(void)tam_wire_map_remove(&w->map, word);
		}
		p += used;
		len -= used;
	}
}

static size_t count_sig_fds(const char *sig)
{
	size_t n = 0u;
	if (sig == NULL)
		return 0u;
	for (const char *p = sig; *p != '\0'; p++) {
		if (*p == 'h')
			n++;
	}
	return n;
}

long tam_wire_read(struct tam_wire *w, struct tam_wire_error *err)
{
	if (w == NULL) {
		tam_wire_set_err(err, TAM_WIRE_INVALID, EINVAL, 0, "null wire");
		return -1;
	}
	if (w->failed) {
		record_err(w, err, &w->last_err);
		return -1;
	}

	if (w->in_off > 0u) {
		if (w->in_off < w->in_len)
			memmove(w->in, w->in + w->in_off, w->in_len - w->in_off);
		w->in_len -= w->in_off;
		w->in_off = 0u;
	}

	if (w->in_len >= sizeof(w->in)) {
		struct tam_wire_error local_err;
		tam_wire_set_err(&local_err, TAM_WIRE_LIMIT, ENOBUFS, 0,
		                 "inbound buffer full");
		w->failed = true;
		record_err(w, err, &local_err);
		return -1;
	}

	int tmp_fds[TAM_WIRE_FDS_OUT];
	unsigned eintr_count = 0u;

	for (;;) {
		size_t got_fds = 0u;
		bool ctrunc = false;
		int sys_errno = 0;

		long got = w->ops.recvmsg(w->fd, w->in + w->in_len,
		                          sizeof(w->in) - w->in_len,
		                          tmp_fds, TAM_WIRE_FDS_OUT, &got_fds,
		                          &ctrunc, w->ops_ctx, &sys_errno);
		if (got < 0) {
			if (sys_errno == EINTR) {
				if (++eintr_count >= TAM_WIRE_EINTR_LIMIT) {
					struct tam_wire_error local_err;
					tam_wire_set_err(&local_err, TAM_WIRE_IO,
					                 EINTR, 0,
					                 "recvmsg EINTR limit exceeded");
					w->failed = true;
					record_err(w, err, &local_err);
					return -1;
				}
				continue;
			}
			if (sys_errno == EAGAIN || sys_errno == EWOULDBLOCK)
				return -2;
			struct tam_wire_error local_err;
			enum tam_wire_result code =
			    (sys_errno == ECONNRESET || sys_errno == EPIPE)
			        ? TAM_WIRE_DISCONNECTED
			        : TAM_WIRE_IO;
			tam_wire_set_err(&local_err, code, sys_errno, 0,
			                 "recvmsg failed: %s",
			                 strerror(sys_errno));
			w->failed = true;
			record_err(w, err, &local_err);
			return -1;
		}

		for (size_t i = 0; i < got_fds; i++) {
			if (w->in_nfds < TAM_WIRE_FDS_IN) {
				w->in_fds[w->in_nfds++] = tmp_fds[i];
			} else {
				close_fd_with(w, tmp_fds[i]);
				ctrunc = true;
			}
		}

		if (ctrunc) {
			struct tam_wire_error local_err;
			tam_wire_set_err(&local_err, TAM_WIRE_LIMIT, EMFILE, 0,
			                 "ancillary fd queue truncated (MSG_CTRUNC)");
			w->failed = true;
			record_err(w, err, &local_err);
			return -1;
		}

		if (got == 0) {
			struct tam_wire_error local_err;
			tam_wire_set_err(&local_err, TAM_WIRE_DISCONNECTED, 0, 0,
			                 "peer closed connection");
			record_err(w, err, &local_err);
			return 0;
		}

		w->in_len += (size_t)got;
		return got;
	}
}

int tam_wire_next(struct tam_wire *w, struct tam_wire_closure *out,
                  struct tam_wire_error *err)
{
	if (w == NULL || out == NULL) {
		tam_wire_set_err(err, TAM_WIRE_INVALID, EINVAL, 0,
		                 "invalid arguments to next");
		return -1;
	}
	if (w->failed) {
		record_err(w, err, &w->last_err);
		return -1;
	}

	for (;;) {
		size_t avail = w->in_len - w->in_off;
		if (avail < 8u)
			return 0;

		uint32_t header[2];
		memcpy(header, w->in + w->in_off, 8u);
		uint32_t obj_id = header[0];
		size_t size = (size_t)(header[1] >> 16);
		uint16_t opcode = (uint16_t)(header[1] & 0xffffu);

		if (size < 8u || size > TAM_WIRE_MSG_MAX || (size % 4u) != 0u) {
			struct tam_wire_error local_err;
			tam_wire_set_err(&local_err, TAM_WIRE_PROTOCOL, EINVAL,
			                 obj_id,
			                 "invalid message size %zu", size);
			w->failed = true;
			record_err(w, err, &local_err);
			return -1;
		}

		if (avail < size)
			return 0;

		const uint8_t *payload = w->in + w->in_off + 8u;
		size_t payload_len = size - 8u;

		/* Client receiving an event for a zombie object: drop the
		 * message and close any fds it carried so the fd queue stays
		 * aligned with subsequent messages. */
		if (w->role == TAM_WIRE_CLIENT &&
		    tam_wire_map_is_zombie(&w->map, obj_id)) {
			const struct tam_wire_map_slot *slot =
			    (obj_id < TAM_WIRE_SERVER_ID_MIN &&
			     obj_id < w->map.client_side.count)
			        ? &w->map.client_side.slots[obj_id]
			        : NULL;
			if (slot != NULL && slot->obj.iface != NULL &&
			    opcode < slot->obj.iface->event_count &&
			    slot->obj.iface->events != NULL) {
				/* Inserting an id may move the slots. */
				const struct tam_wire_interface *iface = slot->obj.iface;
				const char *sig = iface->events[opcode].signature;
				pop_in_fds(w, count_sig_fds(sig), true);
				skip_new_ids(w, iface, sig, payload, payload_len);
			}
			w->in_off += size;
			continue;
		}

		const struct tam_wire_object *obj =
		    tam_wire_map_get(&w->map, obj_id);
		/* The server may have created the object through one we had
		 * already destroyed, so we never learned its id. libwayland
		 * clients ignore these events too. */
		if (obj == NULL && w->role == TAM_WIRE_CLIENT) {
			w->in_off += size;
			continue;
		}
		if (obj == NULL || obj->iface == NULL) {
			struct tam_wire_error local_err;
			tam_wire_set_err(&local_err, TAM_WIRE_PROTOCOL, EINVAL,
			                 obj_id, "unknown object %u", obj_id);
			w->failed = true;
			record_err(w, err, &local_err);
			return -1;
		}

		const struct tam_wire_message *msgs;
		uint16_t msg_count;
		if (w->role == TAM_WIRE_SERVER) {
			msgs = obj->iface->methods;
			msg_count = obj->iface->method_count;
		} else {
			msgs = obj->iface->events;
			msg_count = obj->iface->event_count;
		}

		if (opcode >= msg_count || msgs == NULL) {
			struct tam_wire_error local_err;
			tam_wire_set_err(&local_err, TAM_WIRE_PROTOCOL, EINVAL,
			                 obj_id,
			                 "invalid opcode %u for %s",
			                 opcode,
			                 obj->iface->name ? obj->iface->name : "?");
			w->failed = true;
			record_err(w, err, &local_err);
			return -1;
		}

		const struct tam_wire_message *msg = &msgs[opcode];
		size_t fd_pos = 0u;
		struct tam_wire_error local_err;

		if (tam_wire_msg_demarshal(&w->map, obj, opcode, msg,
		                           payload, payload_len,
		                           w->in_fds, w->in_nfds, &fd_pos,
		                           out, &local_err) < 0) {
			/* Close any fds belonging to the rejected message so
			 * they do not leak. */
			size_t expected_fds = count_sig_fds(msg->signature);
			size_t drop_fds = fd_pos > expected_fds ? fd_pos : expected_fds;
			pop_in_fds(w, drop_fds, true);
			w->failed = true;
			record_err(w, err, &local_err);
			return -1;
		}

		/* Consume message bytes and transfer fd ownership to *out. */
		w->in_off += size;
		if (fd_pos > 0u)
			pop_in_fds(w, fd_pos, false);

		/* Register typed new_ids automatically (untyped new_id such as
		 * wl_registry.bind is left for the handler to call object_add). */
		uint32_t parent_ver = obj->version;
		for (uint16_t i = 0; i < out->nargs; i++) {
			if (out->arg_types[i] == 'n' && out->args[i].n != 0u &&
			    msg->types != NULL && msg->types[i] != NULL) {
				if (tam_wire_map_insert_at(&w->map,
				                           out->args[i].n,
				                           msg->types[i],
				                           parent_ver, NULL,
				                           &local_err) < 0) {
					tam_wire_closure_release(out);
					w->failed = true;
					record_err(w, err, &local_err);
					return -1;
				}
				/* Refresh out->object in case map_insert grew
				 * and reallocated the slots array! */
				out->object = tam_wire_map_get(&w->map, obj_id);
			}
		}

		/* Client-side automatic zombie release on wl_display.delete_id. */
		if (w->role == TAM_WIRE_CLIENT && obj_id == 1u &&
		    opcode == 1u && out->nargs == 1u) {
			tam_wire_map_ack_delete(&w->map, out->args[0].u);
		}

		return 1;
	}
}

int tam_wire_closure_take_fd(struct tam_wire_closure *c, size_t arg_index)
{
	if (c == NULL || arg_index >= c->nargs)
		return -1;
	if (c->arg_types[arg_index] != 'h')
		return -1;
	int fd = c->args[arg_index].h;
	c->args[arg_index].h = -1;
	return fd;
}

void tam_wire_closure_release(struct tam_wire_closure *c)
{
	if (c == NULL)
		return;
	for (uint16_t i = 0; i < c->nargs && i < TAM_WIRE_MAX_ARGS; i++) {
		if (c->arg_types[i] == 'h' && c->args[i].h >= 0) {
			close(c->args[i].h);
			c->args[i].h = -1;
		}
	}
}
