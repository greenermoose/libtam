/* SPDX-License-Identifier: GPL-3.0-or-later */
/* What a toolkit relies on from libtam-wire as a client: who closes a
 * descriptor, when an object id can be used again, and which buffer a
 * release is for. Real protocol messages over a socket pair. */
#include <dirent.h>
#include <fcntl.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include "check.h"
#include "tam_wire.h"
#include "tam_wire_cursor_shape_protocol.h"
#include "tam_wire_layer_shell_protocol.h"
#include "tam_wire_primary_selection_protocol.h"
#include "tam_wire_protocol.h"
#include "tam_wire_shortcuts_inhibit_protocol.h"
#include "tam_wire_tablet_protocol.h"
#include "tam_wire_text_input_protocol.h"
#include "tam_wire_xdg_protocol.h"

/* Opcodes from the protocol files. */
enum { SHM_CREATE_POOL = 0, POOL_CREATE_BUFFER = 0, BUFFER_DESTROY = 0,
	BUFFER_RELEASE = 0, KEYBOARD_KEYMAP = 0, SOURCE_SEND = 1,
	DISPLAY_DELETE_ID = 1 };

static int open_fds(void)
{
	DIR *d = opendir("/proc/self/fd");
	int n = 0;
	while (d != NULL && readdir(d) != NULL)
		n++;
	if (d != NULL)
		closedir(d);
	return n;
}

struct pair {
	struct tam_wire *client, *server;
	struct tam_wire_error err;
};

static void pair_open(struct pair *p)
{
	int sv[2];
	CHECK(socketpair(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0,
		sv) == 0);
	p->client = tam_wire_create(sv[0], TAM_WIRE_CLIENT, &p->err);
	p->server = tam_wire_create(sv[1], TAM_WIRE_SERVER, &p->err);
	CHECK(p->client != NULL && p->server != NULL);
}

static void pair_close(struct pair *p)
{
	tam_wire_destroy(p->client);
	tam_wire_destroy(p->server);
}

/* An object both sides know, as if it had been bound. */
static uint32_t shared(struct pair *p, const struct tam_wire_interface *iface,
	void *data)
{
	uint32_t id = tam_wire_object_new(p->client, iface, 1, data, &p->err);
	CHECK(id != 0);
	CHECK(tam_wire_object_add(p->server, id, iface, 1, NULL, &p->err) == 0);
	return id;
}

/* Move what from has queued into to. */
static void deliver(struct pair *p, struct tam_wire *from, struct tam_wire *to)
{
	CHECK(tam_wire_flush(from, &p->err) == 0);
	CHECK(tam_wire_read(to, &p->err) > 0);
}

static void test_received_fd(void)
{
	int before = open_fds();
	struct pair p;
	pair_open(&p);
	uint32_t keyboard = shared(&p, &tam_wire_keyboard_interface, NULL);
	int fd = open("/dev/null", O_RDONLY | O_CLOEXEC);
	const union tam_wire_arg keymap[] = { { .u = 1 }, { .h = fd }, { .u = 9 } };
	struct tam_wire_closure c;

	/* Taken: it is the caller's, survives the release, and is not
	 * inherited by child programs. The sender still has its own. */
	CHECK(tam_wire_send(p.server, keyboard, KEYBOARD_KEYMAP, keymap, 3,
		&p.err) == 0);
	deliver(&p, p.server, p.client);
	CHECK(tam_wire_next(p.client, &c, &p.err) == 1 && c.object_id == keyboard);
	int got = tam_wire_closure_take_fd(&c, 1);
	tam_wire_closure_release(&c);
	CHECK(got >= 0 && got != fd);
	CHECK((fcntl(got, F_GETFD) & FD_CLOEXEC) != 0);
	CHECK(fcntl(fd, F_GETFD) >= 0);
	CHECK(close(got) == 0);

	/* Not taken: the release closes it. */
	int open_now = open_fds();
	CHECK(tam_wire_send(p.server, keyboard, KEYBOARD_KEYMAP, keymap, 3,
		&p.err) == 0);
	deliver(&p, p.server, p.client);
	CHECK(tam_wire_next(p.client, &c, &p.err) == 1);
	CHECK(open_fds() == open_now + 1);
	tam_wire_closure_release(&c);
	CHECK(open_fds() == open_now);

	/* Read from the socket but never looked at: closing the connection
	 * closes it. */
	CHECK(tam_wire_send(p.server, keyboard, KEYBOARD_KEYMAP, keymap, 3,
		&p.err) == 0);
	deliver(&p, p.server, p.client);
	close(fd);
	pair_close(&p);
	CHECK(open_fds() == before);
}

static void test_sent_fd(void)
{
	int before = open_fds();
	struct pair p;
	pair_open(&p);
	uint32_t shm = shared(&p, &tam_wire_shm_interface, NULL);
	int fd = open("/dev/zero", O_RDWR | O_CLOEXEC);
	uint32_t pool = tam_wire_object_new(p.client, &tam_wire_shm_pool_interface,
		1, NULL, &p.err);
	const union tam_wire_arg args[] = { { .n = pool }, { .h = fd },
		{ .i = 4096 } };
	/* The caller may close its descriptor as soon as the request is queued. */
	CHECK(tam_wire_send(p.client, shm, SHM_CREATE_POOL, args, 3, &p.err) == 0);
	CHECK(close(fd) == 0);
	deliver(&p, p.client, p.server);
	struct tam_wire_closure c;
	CHECK(tam_wire_next(p.server, &c, &p.err) == 1);
	int got = tam_wire_closure_take_fd(&c, 1);
	char byte = 1;
	CHECK(got >= 0 && read(got, &byte, 1) == 1 && byte == 0);
	close(got);
	tam_wire_closure_release(&c);
	CHECK(tam_wire_object_get(p.server, pool) != NULL);
	pair_close(&p);
	CHECK(open_fds() == before);
}

static uint32_t make_buffer(struct pair *p, uint32_t pool, void *data)
{
	uint32_t id = tam_wire_object_new(p->client, &tam_wire_buffer_interface, 1,
		data, &p->err);
	const union tam_wire_arg args[] = { { .n = id }, { .i = 0 }, { .i = 8 },
		{ .i = 8 }, { .i = 32 }, { .u = 1 } };
	CHECK(tam_wire_send(p->client, pool, POOL_CREATE_BUFFER, args, 6,
		&p->err) == 0);
	deliver(p, p->client, p->server);
	/* Requests queued earlier come first. */
	struct tam_wire_closure c;
	bool created = false;
	while (!created && tam_wire_next(p->server, &c, &p->err) == 1) {
		created = c.object_id == pool && c.args[0].n == id;
		tam_wire_closure_release(&c);
	}
	CHECK(created);
	return id;
}

/* A release for a buffer we already destroyed must not reach the buffer that
 * takes its id next: the toolkit would draw into pixels still on screen. */
static void test_buffer_release(void)
{
	struct pair p;
	pair_open(&p);
	int first = 1, second = 2, third = 3;
	uint32_t pool = shared(&p, &tam_wire_shm_pool_interface, NULL);
	uint32_t a = make_buffer(&p, pool, &first);
	uint32_t b = make_buffer(&p, pool, &second);
	struct tam_wire_closure c;

	/* The event carries the data of the buffer it is for. */
	CHECK(tam_wire_send(p.server, b, BUFFER_RELEASE, NULL, 0, &p.err) == 0);
	deliver(&p, p.server, p.client);
	CHECK(tam_wire_next(p.client, &c, &p.err) == 1);
	CHECK(c.object_id == b && c.object->data == &second);
	tam_wire_closure_release(&c);

	/* The release crosses our destroy on the wire. */
	CHECK(tam_wire_send(p.server, a, BUFFER_RELEASE, NULL, 0, &p.err) == 0);
	CHECK(tam_wire_send(p.client, a, BUFFER_DESTROY, NULL, 0, &p.err) == 0);
	tam_wire_object_remove(p.client, a);
	CHECK(tam_wire_object_get(p.client, a) == NULL);
	uint32_t early = make_buffer(&p, pool, &third);
	CHECK(early != a); /* not free until the server says so */

	/* make_buffer's server read took the destroy; answer it. */
	tam_wire_object_remove(p.server, a);
	deliver(&p, p.server, p.client);
	int deleted = 0, released = 0, r;
	while ((r = tam_wire_next(p.client, &c, &p.err)) == 1) {
		deleted += c.object_id == 1 && c.opcode == DISPLAY_DELETE_ID &&
			c.args[0].u == a;
		released += c.object_id != 1;
		tam_wire_closure_release(&c);
	}
	CHECK(r == 0 && deleted == 1 && released == 0);

	/* Now the id is free, and a release is for the new buffer. */
	uint32_t reused = make_buffer(&p, pool, &first);
	CHECK(reused == a);
	CHECK(tam_wire_send(p.server, reused, BUFFER_RELEASE, NULL, 0, &p.err) == 0);
	deliver(&p, p.server, p.client);
	CHECK(tam_wire_next(p.client, &c, &p.err) == 1);
	CHECK(c.object_id == a && c.object->data == &first);
	tam_wire_closure_release(&c);
	pair_close(&p);
}

/* A clipboard request for an object we destroyed carries a descriptor. It is
 * closed, and the next message is still read correctly. */
static void test_fd_for_destroyed_object(void)
{
	int before = open_fds();
	struct pair p;
	pair_open(&p);
	uint32_t source = shared(&p, &tam_wire_data_source_interface, NULL);
	uint32_t keyboard = shared(&p, &tam_wire_keyboard_interface, NULL);
	int fd = open("/dev/null", O_WRONLY | O_CLOEXEC);
	const union tam_wire_arg send[] = { { .s = "text/plain" }, { .h = fd } };
	const union tam_wire_arg keymap[] = { { .u = 1 }, { .h = fd }, { .u = 77 } };
	CHECK(tam_wire_send(p.server, source, SOURCE_SEND, send, 2, &p.err) == 0);
	CHECK(tam_wire_send(p.server, keyboard, KEYBOARD_KEYMAP, keymap, 3,
		&p.err) == 0);
	close(fd);
	tam_wire_object_remove(p.client, source);
	deliver(&p, p.server, p.client);
	struct tam_wire_closure c;
	CHECK(tam_wire_next(p.client, &c, &p.err) == 1);
	CHECK(c.object_id == keyboard && c.args[2].u == 77);
	tam_wire_closure_release(&c);
	pair_close(&p);
	CHECK(open_fds() == before);
}

/* A clipboard offer that crosses the destruction of its device. The client
 * never learns the offer's id, so events for it must be ignored. */
static void test_offer_from_destroyed_device(void)
{
	struct pair p;
	pair_open(&p);
	uint32_t device = shared(&p, &tam_wire_data_device_interface, NULL);
	uint32_t keyboard = shared(&p, &tam_wire_keyboard_interface, NULL);
	uint32_t offer = tam_wire_object_new(p.server,
		&tam_wire_data_offer_interface, 1, NULL, &p.err);
	const union tam_wire_arg data_offer = { .n = offer };
	const union tam_wire_arg mime = { .s = "text/plain" };
	CHECK(tam_wire_send(p.server, device, 0, &data_offer, 1, &p.err) == 0);
	CHECK(tam_wire_send(p.server, offer, 0, &mime, 1, &p.err) == 0);
	const union tam_wire_arg rate[] = { { .u = 5 }, { .u = 0 }, { .u = 0 },
		{ .u = 0 }, { .u = 3 } };
	CHECK(tam_wire_send(p.server, keyboard, 4, rate, 5, &p.err) == 0);
	tam_wire_object_remove(p.client, device);
	deliver(&p, p.server, p.client);
	struct tam_wire_closure c;
	int r = tam_wire_next(p.client, &c, &p.err);
	CHECK(r == 1 && c.object_id == keyboard && c.args[4].u == 3);
	if (r == 1)
		tam_wire_closure_release(&c);
	CHECK(!tam_wire_failed(p.client));

	/* The next offer has an id after the one the client never saw. */
	device = shared(&p, &tam_wire_data_device_interface, NULL);
	const union tam_wire_arg next = { .n = tam_wire_object_new(p.server,
		&tam_wire_data_offer_interface, 1, NULL, &p.err) };
	CHECK(next.n == offer + 1);
	CHECK(tam_wire_send(p.server, device, 0, &next, 1, &p.err) == 0);
	CHECK(tam_wire_send(p.server, next.n, 0, &mime, 1, &p.err) == 0);
	deliver(&p, p.server, p.client);
	r = tam_wire_next(p.client, &c, &p.err);
	CHECK(r == 1 && c.object_id == device && c.args[0].n == next.n);
	r = tam_wire_next(p.client, &c, &p.err);
	CHECK(r == 1 && c.object_id == next.n &&
		strcmp(c.args[0].s, "text/plain") == 0);
	pair_close(&p);
}

static bool message(const struct tam_wire_message *m, const char *name,
	const char *signature)
{
	return strcmp(m->name, name) == 0 && strcmp(m->signature, signature) == 0;
}

/* A compositor that refuses something posts an error and hangs up. The
 * client's next write then fails, and it must still be able to read why. */
static void test_error_after_hangup(void)
{
	struct pair p;
	pair_open(&p);
	CHECK(tam_wire_post_error(p.server, 1, 2, "no such thing", &p.err) == 0);
	CHECK(tam_wire_flush(p.server, &p.err) == 0);
	tam_wire_destroy(p.server);
	p.server = NULL;

	int before = open_fds();
	int fd = open("/dev/null", O_RDONLY | O_CLOEXEC);
	uint32_t shm = tam_wire_object_new(p.client, &tam_wire_shm_interface, 1,
		NULL, &p.err);
	const union tam_wire_arg pool[] = {
		{ .n = tam_wire_object_new(p.client, &tam_wire_shm_pool_interface, 1,
			NULL, &p.err) }, { .h = fd }, { .i = 64 } };
	CHECK(tam_wire_send(p.client, shm, SHM_CREATE_POOL, pool, 3, &p.err) == 0);
	close(fd);
	CHECK(tam_wire_flush(p.client, &p.err) == -1);
	CHECK(p.err.code == TAM_WIRE_DISCONNECTED);
	CHECK(open_fds() == before);
	CHECK(!tam_wire_wants_write(p.client));
	CHECK(tam_wire_send(p.client, shm, SHM_CREATE_POOL, pool, 3, &p.err) == -1);
	CHECK(p.err.code == TAM_WIRE_DISCONNECTED);

	struct tam_wire_closure c;
	CHECK(tam_wire_read(p.client, &p.err) > 0);
	CHECK(tam_wire_next(p.client, &c, &p.err) == 1);
	CHECK(c.object_id == 1 && c.opcode == 0 && c.args[1].u == 2);
	CHECK(strcmp(c.args[2].s, "no such thing") == 0);
	CHECK(tam_wire_read(p.client, &p.err) <= 0);
	CHECK(p.err.code == TAM_WIRE_DISCONNECTED);
	pair_close(&p);
}

static void test_tables(void)
{
	CHECK(message(&tam_wire_wp_cursor_shape_manager_v1_interface.methods[1],
		"get_pointer", "no"));
	CHECK(message(&tam_wire_wp_cursor_shape_device_v1_interface.methods[1],
		"set_shape", "uu"));
	CHECK(tam_wire_wp_cursor_shape_manager_v1_interface.methods[2].types[1] ==
		&tam_wire_zwp_tablet_tool_v2_interface);
	CHECK(message(&tam_wire_zwp_primary_selection_offer_v1_interface.methods[0],
		"receive", "sh"));
	CHECK(message(&tam_wire_zwp_primary_selection_device_v1_interface.events[1],
		"selection", "?o"));
	CHECK(message(&tam_wire_zwp_text_input_v3_interface.events[3],
		"commit_string", "?s"));
	CHECK(message(&tam_wire_zwp_text_input_v3_interface.events[5], "done", "u"));
	const struct tam_wire_message *layer =
		&tam_wire_zwlr_layer_shell_v1_interface.methods[0];
	CHECK(message(layer, "get_layer_surface", "no?ous"));
	CHECK(layer->types[0] == &tam_wire_zwlr_layer_surface_v1_interface);
	CHECK(message(&tam_wire_zwlr_layer_surface_v1_interface.events[0],
		"configure", "uuu"));
	CHECK(message(
		&tam_wire_zwp_keyboard_shortcuts_inhibit_manager_v1_interface.methods[1],
		"inhibit_shortcuts", "noo"));
	CHECK(message(&tam_wire_xdg_wm_base_interface.events[0], "ping", "u"));
}

int main(void)
{
	test_received_fd();
	test_sent_fd();
	test_buffer_release();
	test_fd_for_destroyed_object();
	test_offer_from_destroyed_device();
	test_error_after_hangup();
	test_tables();
	CHECK_DONE("test_wire_client");
}
