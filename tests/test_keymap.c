/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Unit tests for libtam-keymap.a (compiled layouts, keysym tables,
 * modifier/latch/lock/group/LED state machine, and XKB_V1 text export). */
#include "tam_keymap.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failed = 0;

#define CHECK(expr) do { \
	if (!(expr)) { \
		fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #expr); \
		failed++; \
	} \
} while (0)

static void test_keysym_roundtrip(void)
{
	char buf[64];

	CHECK(tam_keysym_from_name("a", false) == 'a');
	CHECK(tam_keysym_from_name("A", false) == 'A');
	CHECK(tam_keysym_from_name("Return", false) == TAM_KEYSYM_Return);
	CHECK(tam_keysym_from_name("return", true) == TAM_KEYSYM_Return);
	CHECK(tam_keysym_from_name("return", false) == TAM_KEYSYM_NO_SYMBOL);
	CHECK(tam_keysym_from_name("Caps_Lock", false) == TAM_KEYSYM_Caps_Lock);
	CHECK(tam_keysym_from_name("Multi_key", false) == TAM_KEYSYM_Multi_key);
	CHECK(tam_keysym_from_name("XF86AudioRaiseVolume", false) ==
		TAM_KEYSYM_XF86AudioRaiseVolume);
	CHECK(tam_keysym_from_name("xf86audioraisevolume", true) ==
		TAM_KEYSYM_XF86AudioRaiseVolume);
	CHECK(tam_keysym_from_name("Page_Up", false) == TAM_KEYSYM_Prior);
	CHECK(tam_keysym_from_name("Page_Down", false) == TAM_KEYSYM_Next);
	CHECK(tam_keysym_from_name("EuroSign", false) == 0x20acu);
	CHECK(tam_keysym_from_name("U00E9", false) == 0x00e9u);
	CHECK(tam_keysym_from_name("U2603", false) == 0x01002603u);

	CHECK(tam_keysym_to_name(TAM_KEYSYM_Return, buf, sizeof(buf)) > 0 &&
		strcmp(buf, "Return") == 0);
	CHECK(tam_keysym_to_name('q', buf, sizeof(buf)) == 1 &&
		strcmp(buf, "q") == 0);
	CHECK(tam_keysym_to_name(TAM_KEYSYM_XF86AudioMute, buf, sizeof(buf)) > 0 &&
		strcmp(buf, "XF86AudioMute") == 0);
	CHECK(tam_keysym_to_name(0x01002603u, buf, sizeof(buf)) > 0 &&
		strcmp(buf, "U2603") == 0);

	CHECK(tam_keysym_to_lower('A') == 'a');
	CHECK(tam_keysym_to_upper('a') == 'A');
	CHECK(tam_keysym_to_lower(0x00c9u) == 0x00e9u); /* Eacute -> eacute */
	CHECK(tam_keysym_to_lower(0x13bcu) == 0x13bdu); /* OE -> oe */
	CHECK(tam_keysym_to_utf32('a') == 'a');
	CHECK(tam_keysym_to_utf32(0x20acu) == 0x20acu);
	CHECK(tam_keysym_to_utf32(0x13bdu) == 0x0153u);
	CHECK(tam_keysym_to_utf32(0x01002603u) == 0x2603u);
}

static void test_builtin_layouts(void)
{
	CHECK(tam_keymap_builtin_count() == 7u);
	const char *expected[] = {
		"us", "uk", "de", "fr", "us-intl", "dvorak", "colemak"
	};
	for (size_t i = 0; i < sizeof(expected) / sizeof(expected[0]); i++) {
		struct tam_keymap km;
		struct tam_keymap_error err;
		struct tam_keymap_spec sp = { .layouts = expected[i] };
		CHECK(tam_keymap_compile(&km, &sp, &err) == TAM_KEYMAP_OK);
		CHECK(tam_keymap_num_groups(&km) == 1u);
		CHECK(strcmp(tam_keymap_group_name(&km, 0), expected[i]) == 0);
	}

	/* Variant resolution: us + intl -> us-intl, gb -> uk */
	struct tam_keymap km;
	struct tam_keymap_error err;
	struct tam_keymap_spec sp_intl = { .layouts = "us", .variants = "intl" };
	CHECK(tam_keymap_compile(&km, &sp_intl, &err) == TAM_KEYMAP_OK);
	CHECK(strcmp(tam_keymap_group_name(&km, 0), "us-intl") == 0);

	struct tam_keymap_spec sp_gb = { .layouts = "gb" };
	CHECK(tam_keymap_compile(&km, &sp_gb, &err) == TAM_KEYMAP_OK);
	CHECK(strcmp(tam_keymap_group_name(&km, 0), "uk") == 0);

	/* Error paths */
	struct tam_keymap_spec sp_bad = { .layouts = "nonexistent" };
	CHECK(tam_keymap_compile(&km, &sp_bad, &err) == TAM_KEYMAP_UNKNOWN_LAYOUT);
	CHECK(err.code == TAM_KEYMAP_UNKNOWN_LAYOUT && err.message[0] != '\0');

	struct tam_keymap_spec sp_badopt = { .layouts = "us", .options = "bogus:opt" };
	CHECK(tam_keymap_compile(&km, &sp_badopt, &err) == TAM_KEYMAP_UNKNOWN_OPTION);
}

static void test_state_machine(void)
{
	struct tam_keymap km;
	struct tam_keymap_spec sp = {
		.layouts = "us,de",
		.options = "compose:ralt,grp:alt_shift_toggle"
	};
	CHECK(tam_keymap_compile(&km, &sp, NULL) == TAM_KEYMAP_OK);
	CHECK(tam_keymap_num_groups(&km) == 2u);
	CHECK(strcmp(tam_keymap_group_name(&km, 0), "us") == 0);
	CHECK(strcmp(tam_keymap_group_name(&km, 1), "de") == 0);

	struct tam_keymap_state st;
	tam_keymap_state_init(&st);

	/* Basic US typing: KEY_A=30, KEY_1=2, KEY_Y=21, KEY_Z=44 */
	CHECK(tam_keymap_state_key_sym(&st, &km, 30) == 'a');
	CHECK(tam_keymap_state_key_sym(&st, &km, 2) == '1');
	CHECK(tam_keymap_state_key_sym(&st, &km, 21) == 'y');

	/* Multi-key Shift refcounting: LShift=42, RShift=54 */
	uint32_t chg = tam_keymap_state_key(&st, &km, 42, true);
	CHECK((chg & TAM_KEYMAP_CHG_DEPRESSED) != 0);
	CHECK(tam_keymap_state_key_sym(&st, &km, 30) == 'A');
	CHECK(tam_keymap_state_key_sym(&st, &km, 2) == '!');
	CHECK(tam_keymap_state_key_sym(&st, &km, 15) == TAM_KEYSYM_ISO_Left_Tab);

	/* Hold RShift, release LShift: Shift must stay depressed! */
	tam_keymap_state_key(&st, &km, 54, true);
	tam_keymap_state_key(&st, &km, 42, false);
	CHECK((st.depressed & TAM_KEYMAP_MOD_SHIFT) != 0);
	CHECK(tam_keymap_state_key_sym(&st, &km, 30) == 'A');
	tam_keymap_state_key(&st, &km, 54, false);
	CHECK((st.depressed & TAM_KEYMAP_MOD_SHIFT) == 0);

	/* Caps Lock toggle (KEY_CAPSLOCK=58): shifts letters, not digits */
	chg = tam_keymap_state_key(&st, &km, 58, true);
	CHECK((chg & (TAM_KEYMAP_CHG_LOCKED | TAM_KEYMAP_CHG_LEDS)) ==
		(TAM_KEYMAP_CHG_LOCKED | TAM_KEYMAP_CHG_LEDS));
	CHECK((st.leds & TAM_KEYMAP_LED_CAPS) != 0);
	CHECK(tam_keymap_state_key_sym(&st, &km, 30) == 'A');
	CHECK(tam_keymap_state_key_sym(&st, &km, 2) == '1');
	tam_keymap_state_key(&st, &km, 58, false);
	tam_keymap_state_key(&st, &km, 58, true);
	tam_keymap_state_key(&st, &km, 58, false);
	CHECK((st.locked & TAM_KEYMAP_MOD_LOCK) == 0);
	CHECK((st.leds & TAM_KEYMAP_LED_CAPS) == 0);

	/* Right Alt with compose:ralt -> Multi_key, does NOT set Mod1 */
	CHECK(tam_keymap_state_key_sym(&st, &km, 100) == TAM_KEYSYM_Multi_key);
	tam_keymap_state_key(&st, &km, 100, true);
	CHECK((st.depressed & TAM_KEYMAP_MOD_MOD1) == 0);
	tam_keymap_state_key(&st, &km, 100, false);

	/* Keypad NumLock (KEY_NUMLOCK=69, KEY_KP7=71) */
	CHECK(tam_keymap_state_key_sym(&st, &km, 71) == TAM_KEYSYM_KP_Home);
	tam_keymap_state_key(&st, &km, 69, true);
	tam_keymap_state_key(&st, &km, 69, false);
	CHECK((st.leds & TAM_KEYMAP_LED_NUM) != 0);
	CHECK(tam_keymap_state_key_sym(&st, &km, 71) == TAM_KEYSYM_KP_7);

	/* Ctrl+Alt+F1..F12 -> XF86Switch_VT_1..12 (LCTRL=29, LALT=56, F1=59, F12=88) */
	tam_keymap_state_key(&st, &km, 29, true);
	tam_keymap_state_key(&st, &km, 56, true);
	CHECK(tam_keymap_state_key_sym(&st, &km, 59) == TAM_KEYSYM_XF86Switch_VT_1);
	CHECK(tam_keymap_state_key_sym(&st, &km, 88) == TAM_KEYSYM_XF86Switch_VT_12);
	tam_keymap_state_key(&st, &km, 56, false);
	tam_keymap_state_key(&st, &km, 29, false);

	/* grp:alt_shift_toggle switches US -> DE (KEY_Y=21 becomes 'z') */
	tam_keymap_state_key(&st, &km, 56, true);
	chg = tam_keymap_state_key(&st, &km, 42, true);
	CHECK((chg & TAM_KEYMAP_CHG_GROUP) != 0);
	CHECK(st.group == 1u);
	tam_keymap_state_key(&st, &km, 42, false);
	tam_keymap_state_key(&st, &km, 56, false);
	CHECK(tam_keymap_state_key_sym(&st, &km, 21) == 'z');

	/* Reverse keycode lookup */
	CHECK(tam_keymap_find_keycode(&km, 0, 'a') == 30u);
	CHECK(tam_keymap_find_keycode(&km, 0, 'A') == 30u);
	CHECK(tam_keymap_find_keycode(&km, 0, TAM_KEYSYM_Return) == 28u);
	CHECK(tam_keymap_find_keycode(&km, 1, 'z') == 21u);
}

static void test_xkb_v1_export(void)
{
	struct tam_keymap km;
	struct tam_keymap_spec sp = {
		.layouts = "us,de",
		.options = "compose:ralt"
	};
	CHECK(tam_keymap_compile(&km, &sp, NULL) == TAM_KEYMAP_OK);

	size_t need = 0;
	CHECK(tam_keymap_to_xkb_v1(&km, NULL, 0, &need, NULL) == TAM_KEYMAP_OK);
	CHECK(need > 1000u && need < 65536u);

	/* Too-small buffer returns TAM_KEYMAP_TOO_SMALL */
	char tiny[16];
	struct tam_keymap_error err;
	CHECK(tam_keymap_to_xkb_v1(&km, tiny, sizeof(tiny), &need, &err) ==
		TAM_KEYMAP_TOO_SMALL);

	char *buf = malloc(need + 1u);
	CHECK(buf != NULL);
	if (buf != NULL) {
		size_t written = 0;
		CHECK(tam_keymap_to_xkb_v1(&km, buf, need + 1u, &written, &err) ==
			TAM_KEYMAP_OK);
		CHECK(written == need);
		CHECK(strstr(buf, "xkb_keymap {") != NULL);
		CHECK(strstr(buf, "xkb_keycodes ") != NULL);
		CHECK(strstr(buf, "xkb_types ") != NULL);
		CHECK(strstr(buf, "xkb_compat ") != NULL);
		CHECK(strstr(buf, "xkb_symbols ") != NULL);
		CHECK(strstr(buf, "name[group1]=\"us\";") != NULL);
		CHECK(strstr(buf, "name[group2]=\"de\";") != NULL);
		CHECK(strstr(buf, "key <RALT> { [ Multi_key ] };") != NULL);
		free(buf);
	}
}

int main(void)
{
	test_keysym_roundtrip();
	test_builtin_layouts();
	test_state_machine();
	test_xkb_v1_export();
	if (failed != 0) {
		fprintf(stderr, "test_keymap: %d failures\n", failed);
		return 1;
	}
	puts("test_keymap: ok");
	return 0;
}
