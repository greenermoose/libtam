/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Unit, socketpair, ops-seam, fd-leak, map-cap, and zero-alloc tests for
 * libtam-wire.a. */
#include "tam_wire_internal.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

static int g_pass = 0;
static int g_fail = 0;

#define CHECK(cond, msg) do { \
	if (cond) { \
		g_pass++; \
	} else { \
		g_fail++; \
		fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, msg); \
	} \
} while (0)

/* --- Allocation counter via --wrap --- */

extern void *__real_malloc(size_t size);
extern void *__real_calloc(size_t nmemb, size_t size);
extern void *__real_realloc(void *ptr, size_t size);

static bool g_count_allocs = false;
static size_t g_alloc_count = 0;

void *__wrap_malloc(size_t size)
{
	if (g_count_allocs)
		g_alloc_count++;
	return __real_malloc(size);
}

void *__wrap_calloc(size_t nmemb, size_t size)
{
	if (g_count_allocs)
		g_alloc_count++;
	return __real_calloc(nmemb, size);
}

void *__wrap_realloc(void *ptr, size_t size)
{
	if (g_count_allocs)
		g_alloc_count++;
	return __real_realloc(ptr, size);
}

/* --- Helpers --- */

static int count_open_fds(void)
{
	DIR *d = opendir("/proc/self/fd");
	if (d == NULL)
		return -1;
	int n = 0;
	struct dirent *de;
	while ((de = readdir(d)) != NULL) {
		if (de->d_name[0] != '.')
			n++;
	}
	closedir(d);
	return n;
}

static int make_pipe_fd(char tag)
{
	int p[2];
	if (pipe2(p, O_CLOEXEC) < 0)
		return -1;
	if (write(p[1], &tag, 1) != 1) {
		close(p[0]);
		close(p[1]);
		return -1;
	}
	close(p[1]);
	return p[0];
}

static char read_tag_and_close(int fd)
{
	char c = 0;
	ssize_t n = read(fd, &c, 1);
	close(fd);
	return n == 1 ? c : 0;
}

/* --- Test interfaces --- */

static const struct tam_wire_interface test_child_iface;
static const struct tam_wire_interface test_other_iface;

static const struct tam_wire_interface *const all_types_types[] = {
	NULL, NULL, NULL, NULL, NULL,
	&test_child_iface, &test_child_iface,
	&test_child_iface, NULL, NULL
};

static const struct tam_wire_message test_parent_methods[] = {
	/* 0: all arg types */
	{ "all_types", "iufs?so?onah", all_types_types },
	/* 1: since version 2 */
	{ "v2_only", "2u", NULL },
	/* 2: string + fd */
	{ "str_fd", "sh", NULL },
	/* 3: untyped new_id (wl_registry.bind shape) */
	{ "untyped_bind", "usun", NULL },
	/* 4: single fd */
	{ "send_fd", "uh", NULL },
};

static const struct tam_wire_message test_parent_events[] = {
	/* 0: event with fd */
	{ "ev_fd", "uh", NULL },
	/* 1: server new_id */
	{ "ev_offer", "n", &all_types_types[7] },
};

static const struct tam_wire_interface test_parent_iface = {
	.name = "test_parent",
	.version = 2,
	.method_count = 5,
	.event_count = 2,
	.methods = test_parent_methods,
	.events = test_parent_events,
};

static const struct tam_wire_interface test_child_iface = {
	.name = "test_child",
	.version = 1,
	.method_count = 0,
	.event_count = 0,
	.methods = NULL,
	.events = NULL,
};

static const struct tam_wire_interface test_other_iface = {
	.name = "test_other",
	.version = 1,
	.method_count = 0,
	.event_count = 0,
	.methods = NULL,
	.events = NULL,
};

/* --- 1. Signature + marshal/demarshal round-trip --- */

static void test_roundtrip_all_types(void)
{
	int sv[2];
	CHECK(socketpair(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC,
	                 0, sv) == 0, "socketpair");
	struct tam_wire_error err;
	struct tam_wire *cli = tam_wire_create(sv[0], TAM_WIRE_CLIENT, &err);
	struct tam_wire *srv = tam_wire_create(sv[1], TAM_WIRE_SERVER, &err);
	CHECK(cli != NULL && srv != NULL, "create client & server");

	uint32_t parent_id = tam_wire_object_new(cli, &test_parent_iface, 2, NULL, &err);
	uint32_t child_id = tam_wire_object_new(cli, &test_child_iface, 1, NULL, &err);
	uint32_t new_child_id = tam_wire_object_new(cli, &test_child_iface, 1, NULL, &err);
	CHECK(parent_id == 2 && child_id == 3 && new_child_id == 4, "sequential client ids");

	CHECK(tam_wire_object_add(srv, parent_id, &test_parent_iface, 2, NULL, &err) == 0,
	      "server add parent");
	CHECK(tam_wire_object_add(srv, child_id, &test_child_iface, 1, NULL, &err) == 0,
	      "server add child");

	uint8_t arr_bytes[5] = { 0x11, 0x22, 0x33, 0x44, 0x55 };
	int fd = make_pipe_fd('Z');
	CHECK(fd >= 0, "make_pipe_fd");

	union tam_wire_arg args[10];
	args[0].i = -42;
	args[1].u = 0xdeadbeefu;
	args[2].f = tam_wire_fixed_from_double(-12.5);
	args[3].s = "hello";
	args[4].s = NULL; /* ?s */
	args[5].o = child_id;
	args[6].o = 0;    /* ?o */
	args[7].n = new_child_id;
	args[8].a.data = arr_bytes;
	args[8].a.len = sizeof(arr_bytes);
	args[9].h = fd;

	CHECK(tam_wire_send(cli, parent_id, 0, args, 10, &err) == 0, "send all_types");
	close(fd);
	CHECK(tam_wire_wants_write(cli), "wants_write true");
	CHECK(tam_wire_flush(cli, &err) == 0, "flush");
	CHECK(!tam_wire_wants_write(cli), "wants_write false after flush");

	CHECK(tam_wire_read(srv, &err) > 0, "server read");
	struct tam_wire_closure cl;
	CHECK(tam_wire_next(srv, &cl, &err) == 1, "server next");
	CHECK(cl.object_id == parent_id && cl.opcode == 0 && cl.nargs == 10, "closure header");
	CHECK(cl.args[0].i == -42, "arg i");
	CHECK(cl.args[1].u == 0xdeadbeefu, "arg u");
	CHECK(tam_wire_fixed_to_double(cl.args[2].f) == -12.5, "arg f");
	CHECK(cl.args[3].s != NULL && strcmp(cl.args[3].s, "hello") == 0, "arg s");
	CHECK(cl.args[4].s == NULL, "arg ?s NULL");
	CHECK(cl.args[5].o == child_id, "arg o");
	CHECK(cl.args[6].o == 0, "arg ?o 0");
	CHECK(cl.args[7].n == new_child_id, "arg n");
	CHECK(cl.args[8].a.len == 5 && memcmp(cl.args[8].a.data, arr_bytes, 5) == 0, "arg a");
	int rfd = tam_wire_closure_take_fd(&cl, 9);
	CHECK(rfd >= 0 && read_tag_and_close(rfd) == 'Z', "arg h content");
	tam_wire_closure_release(&cl);

	/* Typed new_id was auto-registered on server with parent's version. */
	const struct tam_wire_object *nc = tam_wire_object_get(srv, new_child_id);
	CHECK(nc != NULL && nc->iface == &test_child_iface && nc->version == 2,
	      "typed new_id auto-registered");

	/* Empty array & untyped new_id round-trip. */
	uint32_t bound_id = tam_wire_object_new(cli, &test_other_iface, 1, NULL, &err);
	union tam_wire_arg bargs[4];
	bargs[0].u = 7;
	bargs[1].s = "test_other";
	bargs[2].u = 1;
	bargs[3].n = bound_id;
	CHECK(tam_wire_send(cli, parent_id, 3, bargs, 4, &err) == 0, "send untyped_bind");
	CHECK(tam_wire_flush(cli, &err) == 0, "flush untyped_bind");
	CHECK(tam_wire_read(srv, &err) > 0, "read untyped_bind");
	CHECK(tam_wire_next(srv, &cl, &err) == 1, "next untyped_bind");
	CHECK(cl.args[0].u == 7 && strcmp(cl.args[1].s, "test_other") == 0 &&
	      cl.args[2].u == 1 && cl.args[3].n == bound_id, "untyped_bind values");
	/* Untyped new_id is NOT auto-registered; handler calls object_add. */
	CHECK(tam_wire_object_get(srv, bound_id) == NULL, "untyped new_id not auto-added");
	CHECK(tam_wire_object_add(srv, bound_id, &test_other_iface, 1, NULL, &err) == 0,
	      "handler adds untyped new_id");
	tam_wire_closure_release(&cl);

	tam_wire_destroy(cli);
	tam_wire_destroy(srv);
}

/* --- 2. Rejection cases --- */

static void send_raw(int fd, const void *buf, size_t len)
{
	ssize_t n = send(fd, buf, len, MSG_NOSIGNAL);
	CHECK(n == (ssize_t)len, "send_raw");
}

static void test_rejections(void)
{
	struct tam_wire_error err;
	struct tam_wire_closure cl;

	/* 2a: size < 8, size > 4096, misaligned size */
	uint32_t bad_sizes[3] = { 4u, 4100u, 10u };
	for (int k = 0; k < 3; k++) {
		int sv[2];
		CHECK(socketpair(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC,
		                 0, sv) == 0, "socketpair");
		struct tam_wire *srv = tam_wire_create(sv[1], TAM_WIRE_SERVER, &err);
		uint32_t hdr[2] = { 1u, (bad_sizes[k] << 16) | 0u };
		send_raw(sv[0], hdr, sizeof(hdr));
		CHECK(tam_wire_read(srv, &err) > 0, "read bad size");
		CHECK(tam_wire_next(srv, &cl, &err) == -1 &&
		      err.code == TAM_WIRE_PROTOCOL, "reject bad size");
		tam_wire_destroy(srv);
		close(sv[0]);
	}

	/* 2b: unknown object, unknown opcode, since-version too high */
	{
		int sv[2];
		CHECK(socketpair(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC,
		                 0, sv) == 0, "socketpair");
		struct tam_wire *srv = tam_wire_create(sv[1], TAM_WIRE_SERVER, &err);
		uint32_t hdr[2] = { 99u, (8u << 16) | 0u };
		send_raw(sv[0], hdr, sizeof(hdr));
		CHECK(tam_wire_read(srv, &err) > 0, "read unknown obj");
		CHECK(tam_wire_next(srv, &cl, &err) == -1 &&
		      err.code == TAM_WIRE_PROTOCOL && err.object_id == 99u,
		      "reject unknown obj");
		tam_wire_destroy(srv);
		close(sv[0]);
	}
	{
		int sv[2];
		CHECK(socketpair(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC,
		                 0, sv) == 0, "socketpair");
		struct tam_wire *srv = tam_wire_create(sv[1], TAM_WIRE_SERVER, &err);
		uint32_t hdr[2] = { 1u, (8u << 16) | 9u };
		send_raw(sv[0], hdr, sizeof(hdr));
		CHECK(tam_wire_read(srv, &err) > 0, "read unknown opcode");
		CHECK(tam_wire_next(srv, &cl, &err) == -1 &&
		      err.code == TAM_WIRE_PROTOCOL, "reject unknown opcode");
		tam_wire_destroy(srv);
		close(sv[0]);
	}
	{
		int sv[2];
		CHECK(socketpair(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC,
		                 0, sv) == 0, "socketpair");
		struct tam_wire *srv = tam_wire_create(sv[1], TAM_WIRE_SERVER, &err);
		CHECK(tam_wire_object_add(srv, 2, &test_parent_iface, 1, NULL, &err) == 0,
		      "add v1 parent");
		uint32_t msg[3] = { 2u, (12u << 16) | 1u, 123u }; /* v2_only */
		send_raw(sv[0], msg, sizeof(msg));
		CHECK(tam_wire_read(srv, &err) > 0, "read v2_only");
		CHECK(tam_wire_next(srv, &cl, &err) == -1 &&
		      err.code == TAM_WIRE_PROTOCOL, "reject since-version > obj version");
		tam_wire_destroy(srv);
		close(sv[0]);
	}

	/* 2c: string missing NUL, embedded NUL, null where non-nullable, missing fd,
	 * and verify fd attached to rejected message is closed immediately! */
	{
		int base_fds = count_open_fds();
		int sv[2];
		CHECK(socketpair(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC,
		                 0, sv) == 0, "socketpair");
		struct tam_wire *srv = tam_wire_create(sv[1], TAM_WIRE_SERVER, &err);
		CHECK(tam_wire_object_add(srv, 2, &test_parent_iface, 2, NULL, &err) == 0,
		      "add parent");

		/* Send str_fd ("sh") with an embedded NUL in string + 1 real fd. */
		uint32_t msg[4];
		msg[0] = 2u;
		msg[1] = (16u << 16) | 2u; /* opcode 2 = str_fd */
		msg[2] = 4u; /* len 4 */
		memcpy(&msg[3], "a\0b\0", 4);

		int pfd = make_pipe_fd('X');
		struct iovec iov = { msg, sizeof(msg) };
		union {
			unsigned char buf[CMSG_SPACE(sizeof(int))];
			struct cmsghdr align;
		} ctl;
		memset(&ctl, 0, sizeof(ctl));
		struct msghdr mh;
		memset(&mh, 0, sizeof(mh));
		mh.msg_iov = &iov;
		mh.msg_iovlen = 1;
		mh.msg_control = ctl.buf;
		mh.msg_controllen = CMSG_SPACE(sizeof(int));
		struct cmsghdr *c = CMSG_FIRSTHDR(&mh);
		c->cmsg_level = SOL_SOCKET;
		c->cmsg_type = SCM_RIGHTS;
		c->cmsg_len = CMSG_LEN(sizeof(int));
		memcpy(CMSG_DATA(c), &pfd, sizeof(int));
		CHECK(sendmsg(sv[0], &mh, MSG_NOSIGNAL) == (ssize_t)sizeof(msg),
		      "send malformed str_fd");
		close(pfd);

		CHECK(tam_wire_read(srv, &err) > 0, "read malformed str_fd");
		int before_reject_fds = count_open_fds();
		CHECK(tam_wire_next(srv, &cl, &err) == -1 &&
		      err.code == TAM_WIRE_PROTOCOL, "reject embedded NUL string");
		int after_reject_fds = count_open_fds();
		CHECK(after_reject_fds == before_reject_fds - 1,
		      "fd of rejected message closed immediately");

		tam_wire_destroy(srv);
		close(sv[0]);
		CHECK(count_open_fds() == base_fds, "no fd leak after rejection");
	}

	/* 2d: bad new_id (gap), missing fd, wrong object interface */
	{
		int sv[2];
		CHECK(socketpair(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC,
		                 0, sv) == 0, "socketpair");
		struct tam_wire *srv = tam_wire_create(sv[1], TAM_WIRE_SERVER, &err);
		/* wl_display.sync(new_id=5) when count is 2 -> gap! */
		uint32_t msg[3] = { 1u, (12u << 16) | 0u, 5u };
		send_raw(sv[0], msg, sizeof(msg));
		CHECK(tam_wire_read(srv, &err) > 0, "read gap new_id");
		CHECK(tam_wire_next(srv, &cl, &err) == -1 &&
		      err.code == TAM_WIRE_PROTOCOL, "reject gap new_id");
		tam_wire_destroy(srv);
		close(sv[0]);
	}
	{
		int sv[2];
		CHECK(socketpair(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC,
		                 0, sv) == 0, "socketpair");
		struct tam_wire *srv = tam_wire_create(sv[1], TAM_WIRE_SERVER, &err);
		CHECK(tam_wire_object_add(srv, 2, &test_parent_iface, 2, NULL, &err) == 0,
		      "add parent");
		/* send_fd ("uh") with no fd sent */
		uint32_t msg[3] = { 2u, (12u << 16) | 4u, 7u };
		send_raw(sv[0], msg, sizeof(msg));
		CHECK(tam_wire_read(srv, &err) > 0, "read missing fd");
		CHECK(tam_wire_next(srv, &cl, &err) == -1 &&
		      err.code == TAM_WIRE_PROTOCOL, "reject missing fd");
		tam_wire_destroy(srv);
		close(sv[0]);
	}
	{
		int sv[2];
		CHECK(socketpair(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC,
		                 0, sv) == 0, "socketpair");
		struct tam_wire *srv = tam_wire_create(sv[1], TAM_WIRE_SERVER, &err);
		CHECK(tam_wire_object_add(srv, 2, &test_parent_iface, 2, NULL, &err) == 0,
		      "add parent");
		CHECK(tam_wire_object_add(srv, 3, &test_other_iface, 1, NULL, &err) == 0,
		      "add wrong-type obj");
		/* all_types expects test_child at arg 5, pass test_other (id 3) */
		uint32_t msg[13] = {
			2u, (52u << 16) | 0u,
			1u, 2u, 3u,
			4u, 0x00616263u, /* "cba" */
			0u,              /* ?s = NULL */
			3u,              /* wrong interface! */
			0u,              /* ?o = 0 */
			4u,              /* new_id = 4 */
			0u,              /* array len 0 */
			0u               /* unused */
		};
		msg[1] = (48u << 16) | 0u;
		send_raw(sv[0], msg, 48);
		CHECK(tam_wire_read(srv, &err) > 0, "read wrong iface");
		CHECK(tam_wire_next(srv, &cl, &err) == -1 &&
		      err.code == TAM_WIRE_PROTOCOL && err.object_id == 3u,
		      "reject wrong object interface");
		tam_wire_destroy(srv);
		close(sv[0]);
	}
}

/* --- 3. Map lifecycle, zombies + fd drop, server range, cap --- */

/* Explicit insertion must unlink a free id, including a middle slot.
 * Exercise both the immediate and the delete_id recycling paths. */
static void test_reinsert(enum tam_wire_role role)
{
	int sv[2];
	CHECK(socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, sv) == 0, "pair");
	struct tam_wire *w = tam_wire_create(sv[0], role, NULL);
	uint32_t ids[3];
	for (int i = 0; i < 3; i++) {
		ids[i] = tam_wire_object_new(w, &test_child_iface, 1, NULL, NULL);
		CHECK(ids[i] != 0, "allocate own id");
	}
	for (int i = 0; i < 3; i++) {
		tam_wire_object_remove(w, ids[i]);
		if (role == TAM_WIRE_CLIENT)
			tam_wire_object_ack_delete(w, ids[i]);
	}
	CHECK(tam_wire_object_add(w, ids[1], &test_parent_iface, 2, ids, NULL) == 0,
	      "reinsert middle id");
	CHECK(tam_wire_object_new(w, &test_child_iface, 1, NULL, NULL) == ids[2],
	      "recycle free head");
	CHECK(tam_wire_object_new(w, &test_child_iface, 1, NULL, NULL) == ids[0],
	      "recycle free tail past explicit id");
	const struct tam_wire_object *explicit = tam_wire_object_get(w, ids[1]);
	CHECK(explicit && explicit->data == ids, "explicit id still live");
	tam_wire_destroy(w);
	close(sv[1]);
}

static void test_map_lifecycle(void)
{
	struct tam_wire_error err;
	int sv[2];
	CHECK(socketpair(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC,
	                 0, sv) == 0, "socketpair");
	struct tam_wire *cli = tam_wire_create(sv[0], TAM_WIRE_CLIENT, &err);
	struct tam_wire *srv = tam_wire_create(sv[1], TAM_WIRE_SERVER, &err);

	uint32_t id2 = tam_wire_object_new(cli, &test_parent_iface, 1, NULL, &err);
	uint32_t id3 = tam_wire_object_new(cli, &test_parent_iface, 1, NULL, &err);
	CHECK(id2 == 2 && id3 == 3, "client ids 2 and 3");
	CHECK(tam_wire_object_add(srv, 2, &test_parent_iface, 1, NULL, &err) == 0, "srv add 2");
	CHECK(tam_wire_object_add(srv, 3, &test_parent_iface, 1, NULL, &err) == 0, "srv add 3");

	/* Client removes id2 -> zombie, NOT reused yet. */
	tam_wire_object_remove(cli, id2);
	CHECK(tam_wire_object_get(cli, id2) == NULL, "zombie hidden from get");
	uint32_t id4 = tam_wire_object_new(cli, &test_parent_iface, 1, NULL, &err);
	CHECK(id4 == 4, "zombie id not reused before delete_id");

	/* Server sends an event with an fd to id2 (now a zombie on client),
	 * then removes id2 (which queues delete_id(2)). Client must drop
	 * the zombie event AND close its fd, then process delete_id(2) and
	 * reuse id2! */
	int base_fds = count_open_fds();
	int pfd = make_pipe_fd('Q');
	union tam_wire_arg ev_args[2];
	ev_args[0].u = 99;
	ev_args[1].h = pfd;
	CHECK(tam_wire_send(srv, id2, 0, ev_args, 2, &err) == 0, "srv send ev_fd to zombie");
	close(pfd);
	tam_wire_object_remove(srv, id2); /* queues wl_display.delete_id(2) */
	CHECK(tam_wire_flush(srv, &err) == 0, "srv flush");

	CHECK(tam_wire_read(cli, &err) > 0, "cli read zombie ev + delete_id");
	struct tam_wire_closure cl;
	CHECK(tam_wire_next(cli, &cl, &err) == 1, "cli next skips zombie and yields delete_id");
	CHECK(cl.object_id == 1 && cl.opcode == 1 && cl.args[0].u == id2,
	      "received delete_id(2)");
	tam_wire_closure_release(&cl);
	CHECK(count_open_fds() == base_fds, "zombie event fd closed");

	uint32_t reused = tam_wire_object_new(cli, &test_parent_iface, 1, NULL, &err);
	CHECK(reused == id2, "id 2 reused after delete_id");

	/* Server-allocated ids (>= 0xff000000). */
	uint32_t sid0 = tam_wire_object_new(srv, &test_child_iface, 1, NULL, &err);
	uint32_t sid1 = tam_wire_object_new(srv, &test_child_iface, 1, NULL, &err);
	CHECK(sid0 == TAM_WIRE_SERVER_ID_MIN && sid1 == TAM_WIRE_SERVER_ID_MIN + 1u,
	      "server-side id range");
	/* Send server new_id event to client; client auto-registers it. */
	union tam_wire_arg oarg;
	oarg.n = sid0;
	CHECK(tam_wire_send(srv, id3, 1, &oarg, 1, &err) == 0, "srv send ev_offer");
	CHECK(tam_wire_flush(srv, &err) == 0, "srv flush ev_offer");
	CHECK(tam_wire_read(cli, &err) > 0, "cli read ev_offer");
	CHECK(tam_wire_next(cli, &cl, &err) == 1, "cli next ev_offer");
	CHECK(cl.args[0].n == sid0, "ev_offer id");
	CHECK(tam_wire_object_get(cli, sid0) != NULL, "client auto-registered server id");
	tam_wire_closure_release(&cl);

	/* Server recycles sid0 immediately on remove. */
	tam_wire_object_remove(srv, sid0);
	uint32_t sid_reused = tam_wire_object_new(srv, &test_child_iface, 1, NULL, &err);
	CHECK(sid_reused == sid0, "server id recycled");

	/* Cap check: id above TAM_WIRE_MAP_LIMIT is always rejected. */
	CHECK(tam_wire_object_add(srv, TAM_WIRE_MAP_LIMIT + 1u,
	                          &test_child_iface, 1, NULL, &err) == -1 &&
	      err.code == TAM_WIRE_LIMIT, "reject id > TAM_WIRE_MAP_LIMIT");

#ifdef TAM_WIRE_MAP_MAX_TEST
	/* Fill up to TAM_WIRE_MAP_LIMIT and confirm next alloc hits TAM_WIRE_LIMIT. */
	uint32_t last = 0;
	for (uint32_t k = 0; k < TAM_WIRE_MAP_LIMIT + 5u; k++) {
		uint32_t nid = tam_wire_object_new(cli, &test_child_iface, 1, NULL, &err);
		if (nid == 0) {
			CHECK(err.code == TAM_WIRE_LIMIT, "hit TAM_WIRE_LIMIT on alloc");
			break;
		}
		last = nid;
	}
	CHECK(last == TAM_WIRE_MAP_LIMIT, "allocated up to exact TAM_WIRE_MAP_LIMIT");
#endif

	tam_wire_destroy(cli);
	tam_wire_destroy(srv);
}

/* --- 4. 60 fds across flushes + split reads + hangup --- */

static void test_many_fds_and_hangup(void)
{
	int base_fds = count_open_fds();
	int sv[2];
	CHECK(socketpair(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC,
	                 0, sv) == 0, "socketpair");
	struct tam_wire_error err;
	struct tam_wire *cli = tam_wire_create(sv[0], TAM_WIRE_CLIENT, &err);
	struct tam_wire *srv = tam_wire_create(sv[1], TAM_WIRE_SERVER, &err);

	uint32_t pid = tam_wire_object_new(cli, &test_parent_iface, 2, NULL, &err);
	CHECK(tam_wire_object_add(srv, pid, &test_parent_iface, 2, NULL, &err) == 0, "add");

	/* Send 60 messages each carrying an fd (exceeds TAM_WIRE_FDS_OUT=28,
	 * forcing multiple flushes). */
	int received = 0;
	for (int i = 0; i < 60; i++) {
		int pfd = make_pipe_fd((char)('A' + (i % 26)));
		union tam_wire_arg args[2];
		args[0].u = (uint32_t)i;
		args[1].h = pfd;
		CHECK(tam_wire_send(cli, pid, 4, args, 2, &err) == 0, "send_fd");
		close(pfd);
		/* Periodically drain server so socket buffers don't stall. */
		if ((i % 20) == 19) {
			CHECK(tam_wire_flush(cli, &err) == 0, "flush batch");
			while (tam_wire_read(srv, &err) > 0) {
				struct tam_wire_closure cl;
				while (tam_wire_next(srv, &cl, &err) == 1) {
					int fd = tam_wire_closure_take_fd(&cl, 1);
					char tag = read_tag_and_close(fd);
					CHECK(tag == (char)('A' + ((int)cl.args[0].u % 26)),
					      "fd tag matches sequence");
					tam_wire_closure_release(&cl);
					received++;
				}
			}
		}
	}
	CHECK(received == 60, "all 60 fds received intact");

	/* Peer hangup -> tam_wire_read returns 0. */
	tam_wire_destroy(cli);
	CHECK(tam_wire_read(srv, &err) == 0 &&
	      err.code == TAM_WIRE_DISCONNECTED, "hangup detected");
	tam_wire_destroy(srv);

	CHECK(count_open_fds() == base_fds, "zero fd leak after 60-fd transfer");
}

/* --- 5. Ops-seam tests: partial sendmsg, split reads, EINTR, MSG_CTRUNC --- */

struct mock_io {
	uint8_t wire_buf[TAM_WIRE_BUF_CAP + 16];
	int block_call;
	size_t wire_len;
	size_t wire_pos;
	int eintr_left;
	int eagain_left;
	size_t max_send_chunk;
	size_t max_recv_chunk;
	bool inject_ctrunc;
	int send_calls;
	int fds_sent_calls;
};

static long mock_sendmsg(int fd, const void *buf, size_t len,
                         const int *fds, size_t nfds,
                         void *ctx, int *out_errno)
{
	(void)fd;
	(void)fds;
	struct mock_io *m = ctx;
	m->send_calls++;
	if (m->eintr_left > 0) {
		m->eintr_left--;
		*out_errno = EINTR;
		return -1;
	}
	if (m->eagain_left > 0 || m->send_calls == m->block_call) {
		if (m->eagain_left > 0)
			m->eagain_left--;
		*out_errno = EAGAIN;
		return -1;
	}
	size_t n = len;
	if (m->max_send_chunk > 0 && n > m->max_send_chunk)
		n = m->max_send_chunk;
	if (nfds > 0)
		m->fds_sent_calls++;
	if (n > sizeof(m->wire_buf) - m->wire_len) {
		*out_errno = EOVERFLOW;
		return -1;
	}
	memcpy(m->wire_buf + m->wire_len, buf, n);
	m->wire_len += n;
	return (long)n;
}

static long mock_recvmsg(int fd, void *buf, size_t cap,
                         int *fds, size_t fds_cap, size_t *out_nfds,
                         bool *out_ctrunc, void *ctx, int *out_errno)
{
	(void)fd;
	(void)fds;
	(void)fds_cap;
	struct mock_io *m = ctx;
	if (m->eintr_left > 0) {
		m->eintr_left--;
		*out_errno = EINTR;
		return -1;
	}
	*out_nfds = 0;
	*out_ctrunc = m->inject_ctrunc;
	if (m->wire_pos >= m->wire_len) {
		*out_errno = EAGAIN;
		return -1;
	}
	size_t avail = m->wire_len - m->wire_pos;
	size_t n = avail < cap ? avail : cap;
	if (m->max_recv_chunk > 0 && n > m->max_recv_chunk)
		n = m->max_recv_chunk;
	memcpy(buf, m->wire_buf + m->wire_pos, n);
	m->wire_pos += n;
	return (long)n;
}

static int mock_close_fd(int fd, void *ctx)
{
	(void)fd;
	(void)ctx;
	return 0;
}

static int mock_dup_fd(int fd, void *ctx, int *out_errno)
{
	(void)ctx;
	(void)out_errno;
	return fd;
}

static bool fill_queue(struct tam_wire *w)
{
	union tam_wire_arg arg = { .u = 42 };
	for (size_t i = 0; i < TAM_WIRE_BUF_CAP / 12; ++i) {
		if (tam_wire_send(w, 1, 1, &arg, 1, NULL) < 0)
			return false;
	}
	return true;
}

static void test_backpressure(void)
{
	static struct mock_io mio;
	struct tam_wire_io_ops ops = {
		.sendmsg = mock_sendmsg, .recvmsg = mock_recvmsg,
		.close_fd = mock_close_fd, .dup_fd = mock_dup_fd,
	};
	struct tam_wire *w = tam_wire_create_with(99, TAM_WIRE_SERVER, &ops, &mio, NULL);
	struct tam_wire_error err;
	union tam_wire_arg arg = { .u = 43 };
	/* Leave just four bytes in the tail, then block after eight sent. */
	CHECK(fill_queue(w), "fill queue");
	mio.max_send_chunk = 8;
	mio.block_call = 2;
	CHECK(tam_wire_flush(w, &err) == 1 && mio.wire_len == 8, "short write then block");
	CHECK(tam_wire_send(w, 1, 1, &arg, 1, &err) == 0, "append after partial flush");
	CHECK(tam_wire_flush(w, &err) == 0, "drain queued tail");
	CHECK(mio.wire_len == (TAM_WIRE_BUF_CAP / 12 + 1) * 12, "all bytes sent once");
	uint32_t last = 0;
	if (mio.wire_len >= sizeof(last))
		memcpy(&last, mio.wire_buf + mio.wire_len - sizeof(last), sizeof(last));
	CHECK(last == 43, "last message retained");
	tam_wire_destroy(w);

	/* remove() has no status return. Losing delete_id must be fatal. */
	w = tam_wire_create_with(99, TAM_WIRE_SERVER, &ops, &mio, NULL);
	CHECK(tam_wire_object_add(w, 2, &test_parent_iface, 1, NULL, NULL) == 0,
	      "register retiring object");
	CHECK(fill_queue(w), "fill queue");
	mio.eagain_left = 1;
	tam_wire_object_remove(w, 2);
	CHECK(tam_wire_failed(w) && tam_wire_last_error(w)->code == TAM_WIRE_LIMIT,
	      "unqueueable delete_id fails the connection");
	tam_wire_destroy(w);
}

static void test_ops_seam(void)
{
	static struct mock_io mio;
	memset(&mio, 0, sizeof(mio));
	mio.max_send_chunk = 3;
	mio.max_recv_chunk = 2;
	mio.eintr_left = 2;
	mio.eagain_left = 1;

	struct tam_wire_io_ops ops = {
		.sendmsg = mock_sendmsg,
		.recvmsg = mock_recvmsg,
		.close_fd = mock_close_fd,
		.dup_fd = mock_dup_fd,
	};
	struct tam_wire_error err;
	struct tam_wire *cli = tam_wire_create_with(99, TAM_WIRE_CLIENT, &ops, &mio, &err);
	struct tam_wire *srv = tam_wire_create_with(99, TAM_WIRE_SERVER, &ops, &mio, &err);

	uint32_t cb = tam_wire_object_new(cli, &tam_wire_callback_interface, 1, NULL, &err);
	union tam_wire_arg a;
	a.n = cb;
	CHECK(tam_wire_send(cli, 1, 0, &a, 1, &err) == 0, "mock send sync");
	/* First flush hits 2 EINTRs then 1 EAGAIN -> returns 1. */
	CHECK(tam_wire_flush(cli, &err) == 1, "flush EAGAIN");
	CHECK(tam_wire_wants_write(cli), "wants_write after EAGAIN");
	/* Second flush drains in 3-byte chunks. */
	CHECK(tam_wire_flush(cli, &err) == 0, "flush completes in 3-byte chunks");
	CHECK(mio.wire_len == 12, "12 bytes written");

	/* Server reads 2 bytes at a time -> partial reads return 0 until all 12 bytes arrive. */
	struct tam_wire_closure cl;
	int decoded = 0;
	for (int step = 0; step < 20; step++) {
		long r = tam_wire_read(srv, &err);
		if (r == -2)
			break;
		CHECK(r > 0, "partial read");
		int rc = tam_wire_next(srv, &cl, &err);
		if (rc == 1) {
			decoded++;
			CHECK(cl.object_id == 1 && cl.opcode == 0 && cl.args[0].n == cb,
			      "decoded split sync");
			tam_wire_closure_release(&cl);
		}
	}
	CHECK(decoded == 1, "decoded once after split reads");

	/* MSG_CTRUNC marks connection failed. */
	mio.wire_pos = 0;
	mio.inject_ctrunc = true;
	CHECK(tam_wire_read(srv, &err) == -1 && err.code == TAM_WIRE_LIMIT &&
	      tam_wire_failed(srv), "MSG_CTRUNC fails connection");

	/* EINTR limit exceeded. */
	mio.inject_ctrunc = false;
	mio.eintr_left = 100;
	CHECK(tam_wire_send(cli, 1, 0, &a, 1, &err) == 0, "queue sync");
	CHECK(tam_wire_flush(cli, &err) == -1 && err.code == TAM_WIRE_IO &&
	      err.system_errno == EINTR, "EINTR limit fails flush");

	tam_wire_destroy(cli);
	tam_wire_destroy(srv);
}

/* --- 6. Zero steady-state heap allocations --- */

static void test_zero_steady_state_alloc(void)
{
	int sv[2];
	CHECK(socketpair(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC,
	                 0, sv) == 0, "socketpair");
	struct tam_wire_error err;
	struct tam_wire *cli = tam_wire_create(sv[0], TAM_WIRE_CLIENT, &err);
	struct tam_wire *srv = tam_wire_create(sv[1], TAM_WIRE_SERVER, &err);

	uint32_t pid = tam_wire_object_new(cli, &test_parent_iface, 2, NULL, &err);
	CHECK(tam_wire_object_add(srv, pid, &test_parent_iface, 2, NULL, &err) == 0, "add");

	g_alloc_count = 0;
	g_count_allocs = true;
	for (int i = 0; i < 100; i++) {
		union tam_wire_arg a;
		a.u = (uint32_t)i;
		CHECK(tam_wire_send(cli, pid, 1, &a, 1, &err) == 0, "steady send");
		CHECK(tam_wire_flush(cli, &err) == 0, "steady flush");
		CHECK(tam_wire_read(srv, &err) > 0, "steady read");
		struct tam_wire_closure cl;
		CHECK(tam_wire_next(srv, &cl, &err) == 1 && cl.args[0].u == (uint32_t)i,
		      "steady next");
		tam_wire_closure_release(&cl);
	}
	g_count_allocs = false;
	CHECK(g_alloc_count == 0, "zero heap allocations during steady-state messaging");

	tam_wire_destroy(cli);
	tam_wire_destroy(srv);
}

/* --- 7. Socket helpers: listen, lock, stale cleanup, connect, peer_cred --- */

static void test_sockets(void)
{
	char tmpl[] = "/tmp/tam-wire-test-XXXXXX";
	char *dir = mkdtemp(tmpl);
	CHECK(dir != NULL, "mkdtemp");
	if (dir == NULL)
		return;

	const char *old_xdg = getenv("XDG_RUNTIME_DIR");
	char saved_xdg[256] = { 0 };
	if (old_xdg != NULL)
		snprintf(saved_xdg, sizeof(saved_xdg), "%s", old_xdg);
	setenv("XDG_RUNTIME_DIR", dir, 1);

	struct tam_wire_error err;
	char name[64] = { 0 };
	int lock_fd = -1;
	int lfd = tam_wire_listen(NULL, name, sizeof(name), &lock_fd, &err);
	CHECK(lfd >= 0 && lock_fd >= 0 && strcmp(name, "wayland-1") == 0,
	      "listen auto-picks wayland-1");

	/* Second auto-listen skips locked wayland-1 and picks wayland-2. */
	char name2[64] = { 0 };
	int lock_fd2 = -1;
	int lfd2 = tam_wire_listen(NULL, name2, sizeof(name2), &lock_fd2, &err);
	CHECK(lfd2 >= 0 && strcmp(name2, "wayland-2") == 0,
	      "second listen skips locked wayland-1 and picks wayland-2");

	/* Connect via WAYLAND_DISPLAY and check SO_PEERCRED. */
	setenv("WAYLAND_DISPLAY", name, 1);
	unsetenv("WAYLAND_SOCKET");
	int cfd = tam_wire_connect(&err);
	CHECK(cfd >= 0, "tam_wire_connect via WAYLAND_DISPLAY");
	int afd = accept4(lfd, NULL, NULL, SOCK_NONBLOCK | SOCK_CLOEXEC);
	CHECK(afd >= 0, "accept4");

	pid_t pid = 0;
	uid_t uid = (uid_t)-1;
	gid_t gid = (gid_t)-1;
	CHECK(tam_wire_peer_cred(afd, &pid, &uid, &gid) == 0 &&
	      pid == getpid() && uid == getuid() && gid == getgid(),
	      "SO_PEERCRED matches self");
	close(afd);
	close(cfd);

	/* WAYLAND_SOCKET takes precedence and is unset after connect. */
	int sv[2];
	CHECK(socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, sv) == 0, "socketpair");
	char fdbuf[16];
	snprintf(fdbuf, sizeof(fdbuf), "%d", sv[0]);
	setenv("WAYLAND_SOCKET", fdbuf, 1);
	int ws_fd = tam_wire_connect(&err);
	CHECK(ws_fd == sv[0] && getenv("WAYLAND_SOCKET") == NULL,
	      "WAYLAND_SOCKET used and unset");
	close(sv[0]);
	close(sv[1]);

	/* Close lfd and lock_fd (leaving stale socket file), re-listen on wayland-1
	 * must clean up stale socket and succeed. */
	close(lfd);
	close(lock_fd);
	int lock_fd3 = -1;
	int lfd3 = tam_wire_listen("wayland-1", name, sizeof(name), &lock_fd3, &err);
	CHECK(lfd3 >= 0, "stale socket cleaned and rebound");

	close(lfd2);
	close(lock_fd2);
	close(lfd3);
	close(lock_fd3);

	/* Clean up temp dir. */
	char path[320];
	snprintf(path, sizeof(path), "%s/wayland-1", dir); unlink(path);
	snprintf(path, sizeof(path), "%s/wayland-1.lock", dir); unlink(path);
	snprintf(path, sizeof(path), "%s/wayland-2", dir); unlink(path);
	snprintf(path, sizeof(path), "%s/wayland-2.lock", dir); unlink(path);
	rmdir(dir);

	if (saved_xdg[0] != '\0')
		setenv("XDG_RUNTIME_DIR", saved_xdg, 1);
	else
		unsetenv("XDG_RUNTIME_DIR");
}

int main(void)
{
	test_roundtrip_all_types();
	test_rejections();
	test_map_lifecycle();
	test_reinsert(TAM_WIRE_CLIENT);
	test_reinsert(TAM_WIRE_SERVER);
	test_many_fds_and_hangup();
	test_ops_seam();
	test_backpressure();
	test_zero_steady_state_alloc();
	test_sockets();

	printf("test_wire: %d passed, %d failed\n", g_pass, g_fail);
	return g_fail == 0 ? 0 : 1;
}
