/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Checks generated wayland.xml tam_wire_interface tables. */
#include "tam_wire.h"
#include "tam_wire_protocol.h"
#include "tam_wire_xdg_protocol.h"
#include "tam_wire_viewporter_protocol.h"
#include "tam_wire_fractional_protocol.h"
#include "tam_wire_pointer_warp_protocol.h"
#include "tam_wire_internal.h"

#include <stdio.h>
#include <string.h>

static int g_pass;
static int g_fail;

#define CHECK(cond, msg) do { \
	if (cond) { \
		g_pass++; \
	} else { \
		g_fail++; \
		fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, msg); \
	} \
} while (0)

static void check_iface_basics(const struct tam_wire_interface *iface,
                               const char *expect_name, uint32_t expect_version,
                               uint16_t expect_methods, uint16_t expect_events)
{
	char buf[160];
	CHECK(iface != NULL, "interface pointer");
	if (iface == NULL)
		return;
	snprintf(buf, sizeof(buf), "%s name", expect_name);
	CHECK(iface->name != NULL && strcmp(iface->name, expect_name) == 0, buf);
	snprintf(buf, sizeof(buf), "%s version", expect_name);
	CHECK(iface->version == expect_version, buf);
	snprintf(buf, sizeof(buf), "%s method_count", expect_name);
	CHECK(iface->method_count == expect_methods, buf);
	snprintf(buf, sizeof(buf), "%s event_count", expect_name);
	CHECK(iface->event_count == expect_events, buf);
	if (expect_methods > 0)
		CHECK(iface->methods != NULL, "methods non-NULL");
	else
		CHECK(iface->methods == NULL, "methods NULL");
	if (expect_events > 0)
		CHECK(iface->events != NULL, "events non-NULL");
	else
		CHECK(iface->events == NULL, "events NULL");
}

static void check_message(const struct tam_wire_message *msg,
                          const char *expect_name, const char *expect_sig)
{
	char buf[160];
	CHECK(msg != NULL, "message pointer");
	if (msg == NULL)
		return;
	snprintf(buf, sizeof(buf), "message %s name", expect_name);
	CHECK(msg->name != NULL && strcmp(msg->name, expect_name) == 0, buf);
	snprintf(buf, sizeof(buf), "message %s signature", expect_name);
	CHECK(msg->signature != NULL && strcmp(msg->signature, expect_sig) == 0, buf);

	struct tam_wire_error err;
	struct tam_wire_sig_info si;
	CHECK(tam_wire_sig_parse(msg->signature, &si, &err) == 0, "sig_parse");
	if (msg->types != NULL) {
		for (size_t i = 0; i < si.nargs; i++) {
			/* Typed slots must point at a named interface. */
			if (msg->types[i] != NULL) {
				CHECK(msg->types[i]->name != NULL, "typed iface name");
			}
		}
	}
}

static void check_all_sigs(const struct tam_wire_interface *iface)
{
	struct tam_wire_error err;
	struct tam_wire_sig_info si;
	for (uint16_t i = 0; i < iface->method_count; i++) {
		CHECK(tam_wire_sig_parse(iface->methods[i].signature, &si, &err) == 0,
		      "method signature parses");
	}
	for (uint16_t i = 0; i < iface->event_count; i++) {
		CHECK(tam_wire_sig_parse(iface->events[i].signature, &si, &err) == 0,
		      "event signature parses");
	}
}

int main(void)
{
	/* Core three used by tam_wire_create / interop. */
	check_iface_basics(&tam_wire_display_interface, "wl_display", 1, 2, 2);
	check_message(&tam_wire_display_interface.methods[0], "sync", "n");
	check_message(&tam_wire_display_interface.methods[1], "get_registry", "n");
	check_message(&tam_wire_display_interface.events[0], "error", "ous");
	check_message(&tam_wire_display_interface.events[1], "delete_id", "u");
	CHECK(tam_wire_display_interface.methods[0].types != NULL &&
	      tam_wire_display_interface.methods[0].types[0] ==
	          &tam_wire_callback_interface,
	      "sync -> callback");
	CHECK(tam_wire_display_interface.methods[1].types != NULL &&
	      tam_wire_display_interface.methods[1].types[0] ==
	          &tam_wire_registry_interface,
	      "get_registry -> registry");

	check_iface_basics(&tam_wire_callback_interface, "wl_callback", 1, 0, 1);
	check_message(&tam_wire_callback_interface.events[0], "done", "u");

	check_iface_basics(&tam_wire_registry_interface, "wl_registry", 1, 1, 2);
	check_message(&tam_wire_registry_interface.methods[0], "bind", "usun");
	CHECK(tam_wire_registry_interface.methods[0].types == NULL,
	      "bind untyped new_id has NULL types");
	check_message(&tam_wire_registry_interface.events[0], "global", "usu");
	check_message(&tam_wire_registry_interface.events[1], "global_remove", "u");

	/* A few more generated interfaces for breadth. */
	check_iface_basics(&tam_wire_compositor_interface, "wl_compositor", 7, 3, 0);
	check_message(&tam_wire_compositor_interface.methods[0], "create_surface", "n");
	check_message(&tam_wire_compositor_interface.methods[1], "create_region", "n");
	check_message(&tam_wire_compositor_interface.methods[2], "release", "7");
	CHECK(tam_wire_compositor_interface.methods[0].types != NULL &&
	      tam_wire_compositor_interface.methods[0].types[0] ==
	          &tam_wire_surface_interface,
	      "create_surface -> surface");

	check_iface_basics(&tam_wire_shm_interface, "wl_shm", 3, 2, 1);
	check_message(&tam_wire_shm_interface.methods[0], "create_pool", "nhi");
	check_message(&tam_wire_shm_interface.methods[1], "release", "2");

	/* Every generated signature must parse. */
	const struct tam_wire_interface *all[] = {
		&tam_wire_display_interface,
		&tam_wire_registry_interface,
		&tam_wire_callback_interface,
		&tam_wire_compositor_interface,
		&tam_wire_shm_pool_interface,
		&tam_wire_shm_interface,
		&tam_wire_buffer_interface,
		&tam_wire_data_offer_interface,
		&tam_wire_data_source_interface,
		&tam_wire_data_device_interface,
		&tam_wire_data_device_manager_interface,
		&tam_wire_shell_interface,
		&tam_wire_shell_surface_interface,
		&tam_wire_surface_interface,
		&tam_wire_seat_interface,
		&tam_wire_pointer_interface,
		&tam_wire_keyboard_interface,
		&tam_wire_touch_interface,
		&tam_wire_output_interface,
		&tam_wire_region_interface,
		&tam_wire_subcompositor_interface,
		&tam_wire_subsurface_interface,
		&tam_wire_fixes_interface,
	};
	CHECK(sizeof(all) / sizeof(all[0]) == 23u, "23 core interfaces");
	for (size_t i = 0; i < sizeof(all) / sizeof(all[0]); i++)
		check_all_sigs(all[i]);

	/* Extension tables used by the tam-pane nested client (0.7.55). */
	check_iface_basics(&tam_wire_xdg_wm_base_interface, "xdg_wm_base", 7, 4, 1);
	check_message(&tam_wire_xdg_wm_base_interface.methods[2], "get_xdg_surface", "no");
	check_message(&tam_wire_xdg_wm_base_interface.methods[3], "pong", "u");
	check_message(&tam_wire_xdg_wm_base_interface.events[0], "ping", "u");
	check_iface_basics(&tam_wire_xdg_surface_interface, "xdg_surface", 7, 5, 1);
	check_message(&tam_wire_xdg_surface_interface.methods[4], "ack_configure", "u");
	check_message(&tam_wire_xdg_surface_interface.events[0], "configure", "u");
	check_iface_basics(&tam_wire_xdg_toplevel_interface, "xdg_toplevel", 7, 14, 4);
	check_message(&tam_wire_xdg_toplevel_interface.methods[2], "set_title", "s");
	check_message(&tam_wire_xdg_toplevel_interface.methods[3], "set_app_id", "s");
	check_message(&tam_wire_xdg_toplevel_interface.events[0], "configure", "iia");
	check_message(&tam_wire_xdg_toplevel_interface.events[1], "close", "");
	check_iface_basics(&tam_wire_wp_viewporter_interface, "wp_viewporter", 1, 2, 0);
	check_message(&tam_wire_wp_viewporter_interface.methods[1], "get_viewport", "no");
	check_iface_basics(&tam_wire_wp_viewport_interface, "wp_viewport", 1, 3, 0);
	check_message(&tam_wire_wp_viewport_interface.methods[2], "set_destination", "ii");
	check_iface_basics(&tam_wire_wp_fractional_scale_manager_v1_interface,
	                   "wp_fractional_scale_manager_v1", 1, 2, 0);
	check_iface_basics(&tam_wire_wp_fractional_scale_v1_interface,
	                   "wp_fractional_scale_v1", 1, 1, 1);
	check_message(&tam_wire_wp_fractional_scale_v1_interface.events[0],
	              "preferred_scale", "u");
	check_iface_basics(&tam_wire_tam_pointer_warp_v1_interface,
	                   "tam_pointer_warp_v1", 1, 2, 0);
	check_message(&tam_wire_tam_pointer_warp_v1_interface.methods[0], "destroy", "");
	check_message(&tam_wire_tam_pointer_warp_v1_interface.methods[1], "warp", "off");
	const struct tam_wire_message *warp = &tam_wire_tam_pointer_warp_v1_interface.methods[1];
	CHECK(warp->types && warp->types[0] == &tam_wire_surface_interface,
	      "warp targets a wl_surface");

	const struct tam_wire_interface *ext[] = {
		&tam_wire_xdg_wm_base_interface,
		&tam_wire_xdg_positioner_interface,
		&tam_wire_xdg_surface_interface,
		&tam_wire_xdg_toplevel_interface,
		&tam_wire_xdg_popup_interface,
		&tam_wire_wp_viewporter_interface,
		&tam_wire_wp_viewport_interface,
		&tam_wire_wp_fractional_scale_manager_v1_interface,
		&tam_wire_wp_fractional_scale_v1_interface,
		&tam_wire_tam_pointer_warp_v1_interface,
	};
	for (size_t i = 0; i < sizeof(ext) / sizeof(ext[0]); i++)
		check_all_sigs(ext[i]);

	printf("test_wire_protocol: %d passed, %d failed\n", g_pass, g_fail);
	return g_fail == 0 ? 0 : 1;
}
