/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Interoperability test between libtam-wire.a and real libwayland-client /
 * libwayland-server. Runs outside the sandbox when testing Unix sockets. */
#include "tam_wire.h"

#include <errno.h>
#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include <wayland-client.h>
#include <wayland-server.h>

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

/* --- Test 1: Our server (tam_wire) <-> real libwayland-client --- */

struct srv_thread_ctx {
	int fd;
	bool saw_registry;
	bool saw_sync;
	bool post_error;
};

static void *our_server_thread(void *arg)
{
	struct srv_thread_ctx *ctx = arg;
	struct tam_wire_error err;
	struct tam_wire *srv = tam_wire_create(ctx->fd, TAM_WIRE_SERVER, &err);
	if (srv == NULL)
		return NULL;

	for (int iter = 0; iter < 50 && !tam_wire_failed(srv); iter++) {
		struct pollfd pfd = { .fd = tam_wire_fd(srv), .events = POLLIN };
		if (poll(&pfd, 1, 2000) <= 0)
			break;
		long r = tam_wire_read(srv, &err);
		if (r == 0)
			break;
		if (r < 0 && r != -2)
			break;

		struct tam_wire_closure cl;
		while (tam_wire_next(srv, &cl, &err) == 1) {
			if (cl.object_id == 1u && cl.opcode == 1u) {
				/* wl_display.get_registry(new_id) */
				ctx->saw_registry = true;
				uint32_t reg_id = cl.args[0].n;
				/* Advertise a fake global. */
				union tam_wire_arg g[3];
				g[0].u = 42u;
				g[1].s = "tam_test_global";
				g[2].u = 3u;
				tam_wire_send(srv, reg_id, 0u, g, 3u, &err);
			} else if (cl.object_id == 1u && cl.opcode == 0u) {
				/* wl_display.sync(new_id) */
				ctx->saw_sync = true;
				uint32_t cb_id = cl.args[0].n;
				if (ctx->post_error) {
					tam_wire_post_error(
					    srv, 1u,
					    TAM_WIRE_DISPLAY_ERR_INVALID_METHOD,
					    "tam_wire test protocol error",
					    &err);
				} else {
					union tam_wire_arg d;
					d.u = 777u;
					tam_wire_send(srv, cb_id, 0u, &d, 1u, &err);
					tam_wire_object_remove(srv, cb_id);
				}
			}
			tam_wire_closure_release(&cl);
		}
		tam_wire_flush(srv, &err);
		if (ctx->post_error && ctx->saw_sync)
			break;
	}

	tam_wire_destroy(srv);
	return NULL;
}

struct cli_reg_state {
	uint32_t name;
	char iface[64];
	uint32_t version;
	bool got_global;
};

static void on_global(void *data, struct wl_registry *reg, uint32_t name,
                      const char *interface, uint32_t version)
{
	(void)reg;
	struct cli_reg_state *st = data;
	st->name = name;
	snprintf(st->iface, sizeof(st->iface), "%s", interface);
	st->version = version;
	st->got_global = true;
}

static void on_global_remove(void *data, struct wl_registry *reg, uint32_t name)
{
	(void)data;
	(void)reg;
	(void)name;
}

static const struct wl_registry_listener reg_listener = {
	.global = on_global,
	.global_remove = on_global_remove,
};

static void test_our_server_vs_libwayland_client(void)
{
	/* 1a: get_registry + global + roundtrip */
	int sv[2];
	CHECK(socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, sv) == 0,
	      "socketpair 1a");
	struct srv_thread_ctx sctx = { .fd = sv[1], .post_error = false };
	pthread_t th;
	CHECK(pthread_create(&th, NULL, our_server_thread, &sctx) == 0,
	      "pthread_create 1a");

	struct wl_display *dpy = wl_display_connect_to_fd(sv[0]);
	CHECK(dpy != NULL, "wl_display_connect_to_fd");
	struct wl_registry *reg = wl_display_get_registry(dpy);
	struct cli_reg_state rst;
	memset(&rst, 0, sizeof(rst));
	wl_registry_add_listener(reg, &reg_listener, &rst);
	CHECK(wl_display_roundtrip(dpy) >= 0, "wl_display_roundtrip succeeds");
	CHECK(rst.got_global && rst.name == 42u &&
	      strcmp(rst.iface, "tam_test_global") == 0 && rst.version == 3u,
	      "libwayland-client received our global");
	wl_registry_destroy(reg);
	wl_display_disconnect(dpy);
	pthread_join(th, NULL);
	CHECK(sctx.saw_registry && sctx.saw_sync, "our server saw registry + sync");

	/* 1b: wl_display.error delivery */
	CHECK(socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, sv) == 0,
	      "socketpair 1b");
	struct srv_thread_ctx sctx2 = { .fd = sv[1], .post_error = true };
	CHECK(pthread_create(&th, NULL, our_server_thread, &sctx2) == 0,
	      "pthread_create 1b");

	dpy = wl_display_connect_to_fd(sv[0]);
	CHECK(dpy != NULL, "wl_display_connect_to_fd 1b");
	CHECK(wl_display_roundtrip(dpy) == -1, "roundtrip fails on protocol error");
	uint32_t pid = 0;
	const struct wl_interface *piface = NULL;
	int derr = wl_display_get_error(dpy);
	uint32_t pcode = wl_display_get_protocol_error(dpy, &piface, &pid);
	CHECK(derr == EINVAL &&
	      pcode == TAM_WIRE_DISPLAY_ERR_INVALID_METHOD && pid == 1u &&
	      piface == &wl_display_interface,
	      "libwayland-client decoded our wl_display.error");
	wl_display_disconnect(dpy);
	pthread_join(th, NULL);
}

/* --- Test 2: Our client (tam_wire) <-> real libwayland-server --- */

static void dummy_bind(struct wl_client *client, void *data,
                       uint32_t version, uint32_t id)
{
	(void)client;
	(void)data;
	(void)version;
	(void)id;
}

static void test_our_client_vs_libwayland_server(void)
{
	struct wl_display *dpy = wl_display_create();
	CHECK(dpy != NULL, "wl_display_create");
	struct wl_global *glob = wl_global_create(dpy, &wl_compositor_interface,
	                                          4, NULL, dummy_bind);
	CHECK(glob != NULL, "wl_global_create");

	int sv[2];
	CHECK(socketpair(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC,
	                 0, sv) == 0, "socketpair 2");
	struct wl_client *wcli = wl_client_create(dpy, sv[1]);
	CHECK(wcli != NULL, "wl_client_create");

	struct tam_wire_error err;
	struct tam_wire *cli = tam_wire_create(sv[0], TAM_WIRE_CLIENT, &err);
	CHECK(cli != NULL, "tam_wire_create client");

	/* Send wl_display.get_registry and wl_display.sync. */
	uint32_t reg_id = tam_wire_object_new(cli, &tam_wire_registry_interface,
	                                      1, NULL, &err);
	uint32_t cb_id = tam_wire_object_new(cli, &tam_wire_callback_interface,
	                                     1, NULL, &err);
	union tam_wire_arg a;
	a.n = reg_id;
	CHECK(tam_wire_send(cli, 1u, 1u, &a, 1u, &err) == 0, "send get_registry");
	a.n = cb_id;
	CHECK(tam_wire_send(cli, 1u, 0u, &a, 1u, &err) == 0, "send sync");
	CHECK(tam_wire_flush(cli, &err) == 0, "flush client");

	/* Drive real libwayland-server event loop once. */
	struct wl_event_loop *loop = wl_display_get_event_loop(dpy);
	CHECK(wl_event_loop_dispatch(loop, 100) >= 0, "wl_event_loop_dispatch");
	wl_display_flush_clients(dpy);

	/* Read and decode server's events with our client. */
	bool saw_compositor_global = false;
	bool saw_done = false;
	bool saw_delete_cb = false;

	CHECK(tam_wire_read(cli, &err) > 0, "client read from libwayland-server");
	struct tam_wire_closure cl;
	while (tam_wire_next(cli, &cl, &err) == 1) {
		if (cl.object_id == reg_id && cl.opcode == 0u) {
			if (strcmp(cl.args[1].s, "wl_compositor") == 0 &&
			    cl.args[2].u == 4u)
				saw_compositor_global = true;
		} else if (cl.object_id == cb_id && cl.opcode == 0u) {
			saw_done = true;
		} else if (cl.object_id == 1u && cl.opcode == 1u &&
		           cl.args[0].u == cb_id) {
			saw_delete_cb = true;
		}
		tam_wire_closure_release(&cl);
	}

	CHECK(saw_compositor_global, "client received wl_compositor global");
	CHECK(saw_done, "client received wl_callback.done");
	CHECK(saw_delete_cb, "client received wl_display.delete_id for callback");

	/* Callback id was freed automatically by delete_id -> next alloc reuses it. */
	uint32_t next_id = tam_wire_object_new(cli, &tam_wire_callback_interface,
	                                       1, NULL, &err);
	CHECK(next_id == cb_id, "callback id reused after server delete_id");

	tam_wire_destroy(cli);
	wl_client_destroy(wcli);
	wl_global_destroy(glob);
	wl_display_destroy(dpy);
}

int main(void)
{
	test_our_server_vs_libwayland_client();
	test_our_client_vs_libwayland_server();

	printf("test_wire_interop: %d passed, %d failed\n", g_pass, g_fail);
	return g_fail == 0 ? 0 : 1;
}
