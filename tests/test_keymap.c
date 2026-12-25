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

	/* shift:both_capslock_cancel: both Shifts lock, one Shift unlocks. */
	struct tam_keymap both;
	struct tam_keymap_spec sp_both = {
		.layouts = "us", .options = "compose:menu,shift:both_capslock_cancel"
	};
	CHECK(tam_keymap_compile(&both, &sp_both, NULL) == TAM_KEYMAP_OK);
	struct tam_keymap_state bs;
	tam_keymap_state_init(&bs);
	tam_keymap_state_key(&bs, &both, 42, true);
	CHECK((bs.locked & TAM_KEYMAP_MOD_LOCK) == 0);
	tam_keymap_state_key(&bs, &both, 54, true);
	CHECK((bs.locked & TAM_KEYMAP_MOD_LOCK) != 0);
	tam_keymap_state_key(&bs, &both, 42, false);
	tam_keymap_state_key(&bs, &both, 54, false);
	CHECK((bs.leds & TAM_KEYMAP_LED_CAPS) != 0);
	CHECK(tam_keymap_state_key_sym(&bs, &both, 30) == 'A');
	/* One Shift alone unlocks. */
	tam_keymap_state_key(&bs, &both, 54, true);
	tam_keymap_state_key(&bs, &both, 54, false);
	CHECK((bs.locked & TAM_KEYMAP_MOD_LOCK) == 0);
	CHECK(tam_keymap_state_key_sym(&bs, &both, 30) == 'a');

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

static void check_roundtrip_spec(const struct tam_keymap_spec *sp)
{
	struct tam_keymap orig, parsed;
	struct tam_keymap_error err;
	CHECK(tam_keymap_compile(&orig, sp, &err) == TAM_KEYMAP_OK);

	size_t need = 0;
	CHECK(tam_keymap_to_xkb_v1(&orig, NULL, 0, &need, &err) == TAM_KEYMAP_OK);
	CHECK(need > 0 && need < TAM_KEYMAP_XKB_V1_MAX_SIZE);

	char *buf = malloc(need + 1u);
	CHECK(buf != NULL);
	if (buf == NULL)
		return;
	size_t written = 0;
	CHECK(tam_keymap_to_xkb_v1(&orig, buf, need + 1u, &written, &err) ==
		TAM_KEYMAP_OK);
	CHECK(written == need);

	/* Round-trip without trailing NUL (exact length). */
	memset(&parsed, 0xa5, sizeof(parsed));
	CHECK(tam_keymap_from_xkb_v1(&parsed, buf, written, &err) == TAM_KEYMAP_OK);
	CHECK(memcmp(&orig, &parsed, sizeof(orig)) == 0);

	/* Round-trip with Wayland single trailing NUL (written + 1). */
	memset(&parsed, 0x5a, sizeof(parsed));
	CHECK(tam_keymap_from_xkb_v1(&parsed, buf, written + 1u, &err) ==
		TAM_KEYMAP_OK);
	CHECK(memcmp(&orig, &parsed, sizeof(orig)) == 0);

	free(buf);
}

static void check_reject_unchanged(const char *text, size_t len,
	const struct tam_keymap *sentinel)
{
	struct tam_keymap dst = *sentinel;
	struct tam_keymap_error err;
	memset(&err, 0, sizeof(err));
	enum tam_keymap_result rc = tam_keymap_from_xkb_v1(&dst, text, len, &err);
	CHECK(rc != TAM_KEYMAP_OK);
	CHECK(err.code == rc && err.message[0] != '\0');
	CHECK(memcmp(&dst, sentinel, sizeof(dst)) == 0);
}

static void test_xkb_v1_roundtrip(void)
{
	/* All built-in layouts individually. */
	size_t nbuiltin = tam_keymap_builtin_count();
	for (size_t i = 0; i < nbuiltin; i++) {
		struct tam_keymap_spec sp = { .layouts = tam_keymap_builtin_name(i) };
		check_roundtrip_spec(&sp);
	}

	/* Variants and country-code alias. */
	check_roundtrip_spec(&(struct tam_keymap_spec){
		.layouts = "us", .variants = "intl" });
	check_roundtrip_spec(&(struct tam_keymap_spec){
		.layouts = "us", .variants = "dvorak" });
	check_roundtrip_spec(&(struct tam_keymap_spec){
		.layouts = "gb" });
	check_roundtrip_spec(&(struct tam_keymap_spec){
		.layouts = "us,de", .variants = "intl," });

	/* Every built-in pair (7 x 7 = 49) and a 4-group layout. */
	for (size_t i = 0; i < nbuiltin; i++) {
		for (size_t j = 0; j < nbuiltin; j++) {
			char pair[64];
			snprintf(pair, sizeof(pair), "%s,%s",
				tam_keymap_builtin_name(i),
				tam_keymap_builtin_name(j));
			struct tam_keymap_spec sp = { .layouts = pair };
			check_roundtrip_spec(&sp);
		}
	}
	check_roundtrip_spec(&(struct tam_keymap_spec){
		.layouts = "us,de,fr,us-intl" });

	/* Every supported option individually. */
	static const char *const all_opts[] = {
		"compose:ralt",
		"compose:lwin",
		"compose:rwin",
		"compose:menu",
		"compose:caps",
		"caps:ctrl_modifier",
		"ctrl:nocaps",
		"caps:escape",
		"caps:swapescape",
		"caps:none",
		"grp:alt_shift_toggle",
		"grp:ctrl_shift_toggle",
		"grp:caps_toggle",
		"grp:win_space_toggle",
		"shift:both_capslock_cancel",
	};
	for (size_t i = 0; i < sizeof(all_opts) / sizeof(all_opts[0]); i++) {
		struct tam_keymap_spec sp = {
			.layouts = "us,de",
			.options = all_opts[i]
		};
		check_roundtrip_spec(&sp);
	}

	/* Multi-option combinations. */
	check_roundtrip_spec(&(struct tam_keymap_spec){
		.layouts = "us,de",
		.options = "compose:menu,shift:both_capslock_cancel,grp:alt_shift_toggle"
	});
	check_roundtrip_spec(&(struct tam_keymap_spec){
		.layouts = "fr,colemak",
		.options = "compose:ralt,compose:lwin,compose:rwin,compose:menu,"
		           "caps:swapescape,grp:ctrl_shift_toggle,grp:win_space_toggle"
	});

	/* Build a valid baseline keymap and a sentinel map for rejection tests. */
	struct tam_keymap base, sentinel;
	CHECK(tam_keymap_compile(&base, &(struct tam_keymap_spec){
		.layouts = "us,de", .options = "compose:menu" }, NULL) == TAM_KEYMAP_OK);
	CHECK(tam_keymap_compile(&sentinel, &(struct tam_keymap_spec){
		.layouts = "fr", .options = "compose:ralt" }, NULL) == TAM_KEYMAP_OK);

	size_t need = 0;
	CHECK(tam_keymap_to_xkb_v1(&base, NULL, 0, &need, NULL) == TAM_KEYMAP_OK);
	char *valid = malloc(need + 3u);
	CHECK(valid != NULL);
	if (valid == NULL)
		return;
	size_t written = 0;
	CHECK(tam_keymap_to_xkb_v1(&base, valid, need + 1u, &written, NULL) ==
		TAM_KEYMAP_OK);

	/* Non-NUL-terminated exact-size buffer (ASan catches any OOB read). */
	char *exact = malloc(written);
	CHECK(exact != NULL);
	if (exact != NULL) {
		memcpy(exact, valid, written);
		struct tam_keymap parsed;
		CHECK(tam_keymap_from_xkb_v1(&parsed, exact, written, NULL) ==
			TAM_KEYMAP_OK);
		CHECK(memcmp(&base, &parsed, sizeof(base)) == 0);
		free(exact);
	}

	/* NULL / empty / oversized / double-NUL / embedded-NUL inputs. */
	CHECK(tam_keymap_from_xkb_v1(NULL, valid, written, NULL) == TAM_KEYMAP_INVALID);
	check_reject_unchanged(NULL, 0, &sentinel);
	check_reject_unchanged(NULL, 10, &sentinel);
	check_reject_unchanged("", 0, &sentinel);
	check_reject_unchanged("", 1, &sentinel);
	check_reject_unchanged(valid, TAM_KEYMAP_XKB_V1_MAX_SIZE + 1u, &sentinel);
	check_reject_unchanged(valid, (size_t)-1, &sentinel);

	valid[written] = '\0';
	valid[written + 1u] = '\0';
	check_reject_unchanged(valid, written + 2u, &sentinel);

	/* Trailing garbage byte. */
	valid[written] = '\n';
	check_reject_unchanged(valid, written + 1u, &sentinel);
	valid[written] = ' ';
	check_reject_unchanged(valid, written + 1u, &sentinel);
	valid[written] = '\0';

	/* Embedded NUL. */
	char *mut = malloc(written + 1u);
	CHECK(mut != NULL);
	if (mut != NULL) {
		memcpy(mut, valid, written + 1u);
		mut[written / 2u] = '\0';
		check_reject_unchanged(mut, written, &sentinel);

		/* Truncated at several cut points. */
		static const size_t cuts[] = { 1u, 12u, 13u, 100u, 1000u };
		for (size_t i = 0; i < sizeof(cuts) / sizeof(cuts[0]); i++) {
			if (cuts[i] < written)
				check_reject_unchanged(valid, cuts[i], &sentinel);
		}
		check_reject_unchanged(valid, written - 1u, &sentinel);
		check_reject_unchanged(valid, written - 4u, &sentinel);

		/* Single-byte mutations across keycodes, types, compat, symbols,
		 * and modifier_map. */
		size_t offsets[] = {
			0u, 40u, written / 4u, written / 2u,
			(written * 3u) / 4u, written - 20u, written - 2u
		};
		for (size_t i = 0; i < sizeof(offsets) / sizeof(offsets[0]); i++) {
			memcpy(mut, valid, written + 1u);
			mut[offsets[i]] = (mut[offsets[i]] == 'X') ? 'Y' : 'X';
			check_reject_unchanged(mut, written, &sentinel);
		}
		free(mut);
	}

	/* Foreign XKB keymaps and unknown layout / option names. */
	static const char foreign[] =
		"xkb_keymap {\n"
		"xkb_keycodes \"evdev\" { minimum = 8; maximum = 255; };\n"
		"xkb_types \"complete\" {};\n"
		"xkb_compat \"complete\" {};\n"
		"xkb_symbols \"pc+us+inet(evdev)\" {\n"
		"\tname[group1]=\"English (US)\";\n"
		"};\n"
		"};\n";
	check_reject_unchanged(foreign, sizeof(foreign) - 1u, &sentinel);

	static const char bad_layout[] =
		"xkb_keymap {\n"
		"xkb_symbols \"tam_compiled\" {\n"
		"\tname[group1]=\"mars\";\n"
		"\n"
		"};\n"
		"};\n";
	check_reject_unchanged(bad_layout, sizeof(bad_layout) - 1u, &sentinel);

	static const char bad_opt[] =
		"xkb_keymap {\n"
		"xkb_symbols \"tam_compiled+bogus:opt\" {\n"
		"\tname[group1]=\"us\";\n"
		"\n"
		"};\n"
		"};\n";
	check_reject_unchanged(bad_opt, sizeof(bad_opt) - 1u, &sentinel);

	free(valid);
}

static tam_keysym_t sequence_symbol(const char *token)
{
	if (strcmp(token, "NoSymbol") == 0)
		return TAM_KEYSYM_NO_SYMBOL;
	if (strncmp(token, "U+", 2) == 0)
		return 0x01000000u | (tam_keysym_t)strtoul(token + 2, NULL, 16);
	tam_keysym_t sym = tam_keysym_from_name(token, false);
	CHECK(sym != TAM_KEYSYM_NO_SYMBOL);
	return sym;
}

/* Mark first, one to three keys after Compose. */
static void test_compose_latin(void)
{
	static const struct { const char *keys; uint32_t cp; } rules[] = {
		{ "/s", 0xdf }, { "/S", 0x1e9e }, { "ss", 0xdf }, { "/a", 0xe6 },
		{ "/e", 0x153 }, { "/l", 0x142 }, { "(g", 0x11f }, { "=o", 0x151 },
		{ ",a", 0x105 }, { ";s", 0x219 }, { ".i", 0x131 }, { "&d", 0xf0 },
		{ "'^a", 0x1ea5 }, { "!+U", 0x1ef0 }, { "<\"u", 0x1da },
		{ "\",", 0x201e }, { "(c)", 0xa9 }, { "---", 0x2014 },
	};
	for (size_t i = 0; i < sizeof(rules) / sizeof(rules[0]); i++) {
		struct tam_compose c;
		uint32_t cp;
		tam_compose_init(&c);
		enum tam_compose_status st = tam_compose_feed(&c, TAM_KEYSYM_Multi_key, &cp);
		for (const char *k = rules[i].keys; *k != '\0'; k++) {
			CHECK(st == TAM_COMPOSE_PENDING);
			st = tam_compose_feed(&c, (tam_keysym_t)*k, &cp);
		}
		CHECK(st == TAM_COMPOSE_COMPLETED && cp == rules[i].cp);
	}
}

/* Decode the one scalar of a built-in result. */
static uint32_t one_scalar(const char *s, size_t len)
{
	const unsigned char *p = (const unsigned char *)s;
	size_t n = p[0] < 0x80 ? 1 : p[0] < 0xe0 ? 2 : p[0] < 0xf0 ? 3 : 4;
	if (n != len)
		return 0;
	uint32_t cp = n == 1 ? p[0] : p[0] & (0x7fu >> n);
	for (size_t i = 1; i < n; i++)
		cp = (cp << 6) | (p[i] & 0x3fu);
	return cp;
}

static void check_text_agrees(struct tam_compose_text *c, tam_keysym_t sym,
	enum tam_compose_status want, uint32_t cp)
{
	const char *text = "stale";
	size_t len = 99;
	enum tam_compose_status st = tam_compose_text_feed(c, sym, &text, &len);
	CHECK(st == want);
	CHECK(tam_compose_text_active(c) == (st == TAM_COMPOSE_PENDING));
	if (st == TAM_COMPOSE_COMPLETED)
		CHECK(text != NULL && one_scalar(text, len) == cp);
	else
		CHECK(text == NULL && len == 0);
}

/* Feed `keys` as ASCII keysyms after `first`; return the last status. */
static enum tam_compose_status type_text(struct tam_compose_text *c,
	tam_keysym_t first, const char *keys, const char **text, size_t *len)
{
	enum tam_compose_status st = tam_compose_text_feed(c, first, text, len);
	for (; *keys != '\0'; keys++) {
		CHECK(st == TAM_COMPOSE_PENDING);
		st = tam_compose_text_feed(c, (tam_keysym_t)*keys, text, len);
	}
	return st;
}

#define RULE(s, t, r) { .syms = (s), .count = sizeof(s) / sizeof((s)[0]), \
	.text = (t), .len = sizeof(t) - 1u, .replace = (r) }

static void test_compose_user_rules(void)
{
	static const tam_keysym_t hash[] = { '#', '#' };
	static const tam_keysym_t longest[] = { ':', 'f', 'a', 'm', 'i', 'l', 'y', ':' };
	static const tam_keysym_t dead[] = { TAM_KEYSYM_dead_acute, '#' };
	static const tam_keysym_t explicit_key[] = { TAM_KEYSYM_Multi_key, '#', '!' };
	static const char family[] =
		"\xf0\x9f\x91\xa8\xe2\x80\x8d\xf0\x9f\x91\xa9\xe2\x80\x8d"
		"\xf0\x9f\x91\xa7\xe2\x80\x8d\xf0\x9f\x91\xa6";
	const struct tam_compose_user_rule user[] = {
		RULE(hash, "section", false), RULE(longest, family, false),
		RULE(dead, "sharp", true), RULE(explicit_key, "bang", false),
	};
	struct tam_compose_rules rules;
	struct tam_compose_rules_error err;
	CHECK(tam_compose_rules_init(&rules, user, 4, &err) == 0);
	CHECK(err.code == TAM_COMPOSE_RULES_OK);

	struct tam_compose_text a, b;
	const char *text = NULL;
	size_t len = 0;
	tam_compose_text_init(&a, &rules);
	tam_compose_text_init(&b, &rules);

	/* A family emoji comes out whole from the longest rule. */
	CHECK(type_text(&a, TAM_KEYSYM_Multi_key, ":family:", &text, &len) ==
		TAM_COMPOSE_COMPLETED);
	CHECK(len == sizeof(family) - 1u && memcmp(text, family, len) == 0);

	/* Two inputs typed in turn do not mix. */
	CHECK(tam_compose_text_feed(&a, TAM_KEYSYM_Multi_key, &text, &len) ==
		TAM_COMPOSE_PENDING);
	CHECK(tam_compose_text_feed(&b, TAM_KEYSYM_dead_acute, &text, &len) ==
		TAM_COMPOSE_PENDING);
	CHECK(tam_compose_text_feed(&a, '#', &text, &len) == TAM_COMPOSE_PENDING);
	CHECK(tam_compose_text_feed(&b, 'e', &text, &len) == TAM_COMPOSE_COMPLETED);
	CHECK(len == 2 && memcmp(text, "\xc3\xa9", 2) == 0);
	CHECK(tam_compose_text_feed(&a, '#', &text, &len) == TAM_COMPOSE_COMPLETED);
	CHECK(len == 7 && memcmp(text, "section", 7) == 0);

	/* A rule starting with a dead key gets no Compose key. */
	CHECK(type_text(&a, TAM_KEYSYM_dead_acute, "#", &text, &len) ==
		TAM_COMPOSE_COMPLETED && len == 5);
	CHECK(tam_compose_text_feed(&a, '#', NULL, NULL) == TAM_COMPOSE_IDLE);
}

static void check_refused(const struct tam_compose_user_rule *user, size_t n,
	enum tam_compose_rules_code code)
{
	struct tam_compose_rules rules = { .count = 1234 };
	struct tam_compose_rules_error err;
	CHECK(tam_compose_rules_init(&rules, user, n, &err) == -1);
	if (err.code != code)
		fprintf(stderr, "want code %d, got %d\n", code, err.code);
	CHECK(err.code == code);
	CHECK(rules.count == 1234);
}

static void test_compose_rule_clashes(void)
{
	static const tam_keysym_t same[] = { '\'', 'e' };
	static const tam_keysym_t shorter[] = { '-', '-' };
	static const tam_keysym_t longer[] = { '\'', 'e', '\'' };
	static const tam_keysym_t free_a[] = { '#', '#' };
	static const tam_keysym_t free_b[] = { '#', '#', '#' };
	static const tam_keysym_t lone[] = { TAM_KEYSYM_dead_acute };
	static const tam_keysym_t silent[] = { '#', TAM_KEYSYM_Left };
	static const tam_keysym_t restart[] = { '#', TAM_KEYSYM_Multi_key };
	static const tam_keysym_t nine[] = { '1', '2', '3', '4', '5', '6', '7', '8', '9' };

	struct tam_compose_user_rule one[] = { RULE(same, "x", false) };
	check_refused(one, 1, TAM_COMPOSE_RULES_BUILTIN_SAME);
	one[0] = (struct tam_compose_user_rule)RULE(shorter, "x", false);
	check_refused(one, 1, TAM_COMPOSE_RULES_BUILTIN_PREFIX);
	one[0] = (struct tam_compose_user_rule)RULE(longer, "x", false);
	check_refused(one, 1, TAM_COMPOSE_RULES_BUILTIN_PREFIX);
	one[0] = (struct tam_compose_user_rule)RULE(lone, "x", false);
	check_refused(one, 1, TAM_COMPOSE_RULES_BAD_LENGTH);
	one[0] = (struct tam_compose_user_rule)RULE(nine, "x", false);
	check_refused(one, 1, TAM_COMPOSE_RULES_BAD_LENGTH);
	one[0] = (struct tam_compose_user_rule)RULE(silent, "x", false);
	check_refused(one, 1, TAM_COMPOSE_RULES_BAD_SYMBOL);
	one[0] = (struct tam_compose_user_rule)RULE(restart, "x", false);
	check_refused(one, 1, TAM_COMPOSE_RULES_BAD_SYMBOL);
	one[0] = (struct tam_compose_user_rule)RULE(free_a, "", false);
	check_refused(one, 1, TAM_COMPOSE_RULES_BAD_TEXT);
	one[0] = (struct tam_compose_user_rule)RULE(free_a, "a\0b", false);
	check_refused(one, 1, TAM_COMPOSE_RULES_BAD_TEXT);
	one[0] = (struct tam_compose_user_rule)RULE(free_a, "\xed\xa0\x80", false);
	check_refused(one, 1, TAM_COMPOSE_RULES_BAD_TEXT);
	one[0] = (struct tam_compose_user_rule)RULE(free_a, "\xe2\x80", false);
	check_refused(one, 1, TAM_COMPOSE_RULES_BAD_TEXT);

	struct tam_compose_user_rule two[] = {
		RULE(free_a, "x", true), RULE(free_a, "y", true) };
	check_refused(two, 2, TAM_COMPOSE_RULES_USER_SAME);
	two[1] = (struct tam_compose_user_rule)RULE(free_b, "y", true);
	check_refused(two, 2, TAM_COMPOSE_RULES_USER_PREFIX);
	check_refused(two, TAM_COMPOSE_USER_RULES_MAX + 1u,
		TAM_COMPOSE_RULES_TOO_MANY);
	check_refused(NULL, 1, TAM_COMPOSE_RULES_INVALID);

	/* With replace, every built-in the rule collides with is hidden. */
	struct tam_compose_user_rule r[] = { RULE(shorter, "dashes", true) };
	struct tam_compose_rules rules;
	struct tam_compose_text c;
	const char *text = NULL;
	size_t len = 0;
	CHECK(tam_compose_rules_init(&rules, r, 1, NULL) == 0);
	tam_compose_text_init(&c, &rules);
	CHECK(type_text(&c, TAM_KEYSYM_Multi_key, "--", &text, &len) ==
		TAM_COMPOSE_COMPLETED && len == 6);
	r[0] = (struct tam_compose_user_rule)RULE(longer, "long", true);
	CHECK(tam_compose_rules_init(&rules, r, 1, NULL) == 0);
	CHECK(type_text(&c, TAM_KEYSYM_Multi_key, "'e", &text, &len) ==
		TAM_COMPOSE_PENDING);
	CHECK(tam_compose_text_feed(&c, '\'', &text, &len) ==
		TAM_COMPOSE_COMPLETED && len == 4);
}

/* Replay tests/data/compose-sequences.txt: every rule and every prefix, with
 * cancellation, repeated Compose, missing symbols and reset. */
static void test_compose_sequences(void)
{
	static const char *const names[] = {
		"idle", "pending", "completed", "cancelled"
	};
	FILE *f = fopen("tests/data/compose-sequences.txt", "r");
	CHECK(f != NULL);
	if (f == NULL)
		return;
	char line[512];
	int lines = 0;
	while (fgets(line, sizeof(line), f) != NULL) {
		line[strcspn(line, "\n")] = '\0';
		if (line[0] == '#' || line[0] == '\0')
			continue;
		char *want = strstr(line, " : ");
		CHECK(want != NULL);
		if (want == NULL)
			continue;
		*want = '\0';
		want += 3;
		lines++;

		struct tam_compose c;
		struct tam_compose_text bare, empty;
		struct tam_compose_rules none;
		tam_compose_text_init(&bare, NULL);
		CHECK(tam_compose_rules_init(&none, NULL, 0, NULL) == 0);
		tam_compose_text_init(&empty, &none);
		char got[512];
		size_t len = 0;
		got[0] = '\0';
		tam_compose_init(&c);
		CHECK(!tam_compose_active(&c));
		for (char *t = strtok(line, " "); t != NULL; t = strtok(NULL, " ")) {
			const char *sep = len > 0 ? " " : "";
			if (strcmp(t, "reset") == 0) {
				tam_compose_reset(&c);
				tam_compose_text_reset(&bare);
				tam_compose_text_reset(&empty);
				CHECK(!tam_compose_active(&c));
				len += (size_t)snprintf(got + len, sizeof(got) - len,
					"%sreset", sep);
				continue;
			}
			uint32_t cp = 0xffffffffu;
			enum tam_compose_status st =
				tam_compose_feed(&c, sequence_symbol(t), &cp);
			check_text_agrees(&bare, sequence_symbol(t), st, cp);
			check_text_agrees(&empty, sequence_symbol(t), st, cp);
			CHECK(tam_compose_active(&c) == (st == TAM_COMPOSE_PENDING));
			CHECK((cp != 0) == (st == TAM_COMPOSE_COMPLETED));
			len += (size_t)snprintf(got + len, sizeof(got) - len,
				"%s%s", sep, names[st]);
			if (st == TAM_COMPOSE_COMPLETED)
				len += (size_t)snprintf(got + len,
					sizeof(got) - len, "=U+%04X", cp);
		}
		if (strcmp(got, want) != 0) {
			fprintf(stderr, "FAIL sequence %d: want %s, got %s\n",
				lines, want, got);
			failed++;
		}
	}
	CHECK(ferror(f) == 0);
	CHECK(lines > 400);
	fclose(f);
}

static void test_compose_contexts(void)
{
	struct tam_compose a, b;
	uint32_t cp = 0;
	tam_compose_init(&a);
	tam_compose_init(&b);

	/* Two contexts interleave without sharing a pending accent. */
	CHECK(tam_compose_feed(&a, TAM_KEYSYM_dead_acute, &cp) == TAM_COMPOSE_PENDING);
	CHECK(tam_compose_feed(&b, 'e', &cp) == TAM_COMPOSE_IDLE);
	CHECK(tam_compose_feed(&b, TAM_KEYSYM_Multi_key, &cp) == TAM_COMPOSE_PENDING);
	CHECK(tam_compose_feed(&b, '"', &cp) == TAM_COMPOSE_PENDING);
	CHECK(tam_compose_feed(&a, 'e', &cp) == TAM_COMPOSE_COMPLETED && cp == 0xe9u);
	CHECK(tam_compose_active(&b));
	CHECK(tam_compose_feed(&b, 'u', &cp) == TAM_COMPOSE_COMPLETED && cp == 0xfcu);

	/* An apostrophe is not a dead acute, nor is the character whose code
	 * equals that keysym. */
	CHECK(tam_compose_feed(&a, '\'', &cp) == TAM_COMPOSE_IDLE);
	CHECK(tam_compose_feed(&a, 0x0100fe51u, &cp) == TAM_COMPOSE_IDLE);
	CHECK(tam_compose_feed(&a, TAM_KEYSYM_Multi_key, &cp) == TAM_COMPOSE_PENDING);
	CHECK(tam_compose_feed(&a, TAM_KEYSYM_dead_acute, &cp) == TAM_COMPOSE_CANCELLED);

	/* Keys without a character are idle alone and cancel a sequence. */
	CHECK(tam_compose_feed(&a, TAM_KEYSYM_Left, &cp) == TAM_COMPOSE_IDLE);
	CHECK(tam_compose_feed(&a, TAM_KEYSYM_dead_tilde, NULL) == TAM_COMPOSE_PENDING);
	CHECK(tam_compose_feed(&a, TAM_KEYSYM_Return, NULL) == TAM_COMPOSE_CANCELLED);
	CHECK(tam_compose_feed(&a, TAM_KEYSYM_dead_tilde, NULL) == TAM_COMPOSE_PENDING);
	CHECK(tam_compose_feed(&a, TAM_KEYSYM_Left, NULL) == TAM_COMPOSE_CANCELLED);
	CHECK(tam_compose_feed(&a, 'n', &cp) == TAM_COMPOSE_IDLE && cp == 0);
}

int main(void)
{
	test_keysym_roundtrip();
	test_builtin_layouts();
	test_state_machine();
	test_xkb_v1_export();
	test_xkb_v1_roundtrip();
	test_compose_latin();
	test_compose_sequences();
	test_compose_contexts();
	test_compose_user_rules();
	test_compose_rule_clashes();
	if (failed != 0) {
		fprintf(stderr, "test_keymap: %d failures\n", failed);
		return 1;
	}
	puts("test_keymap: ok");
	return 0;
}
