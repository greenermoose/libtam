/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Pure XKB_V1 text serializer and reader for Wayland wl_keyboard.keymap
 * memfd handoff. Zero heap allocations; writes directly into caller buffer
 * (or measures exact byte length when buf == NULL) and verifies read-back
 * in streaming compare mode. */
#include "tam_keymap_internal.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

struct xkb_buf {
	char *data;
	size_t cap;
	size_t len;
	const char *cmp;
	size_t cmp_len;
	bool mismatch;
};

static void xb_puts(struct xkb_buf *b, const char *s)
{
	size_t n = strlen(s);
	if (b->cmp != NULL) {
		if (!b->mismatch) {
			if (b->len > b->cmp_len || n > b->cmp_len - b->len ||
			    memcmp(b->cmp + b->len, s, n) != 0)
				b->mismatch = true;
		}
		b->len += n;
		return;
	}
	if (b->data != NULL && b->len < b->cap) {
		size_t avail = b->cap - b->len - 1u;
		size_t copy = n < avail ? n : avail;
		if (copy > 0)
			memcpy(b->data + b->len, s, copy);
		b->data[b->len + copy] = '\0';
	}
	b->len += n;
}

static void xb_printf(struct xkb_buf *b, const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	if (b->cmp != NULL) {
		if (b->mismatch) {
			va_end(ap);
			return;
		}
		char tmp[512];
		int n = vsnprintf(tmp, sizeof(tmp), fmt, ap);
		va_end(ap);
		if (n < 0 || (size_t)n >= sizeof(tmp)) {
			b->mismatch = true;
			return;
		}
		size_t u = (size_t)n;
		if (b->len > b->cmp_len || u > b->cmp_len - b->len ||
		    memcmp(b->cmp + b->len, tmp, u) != 0)
			b->mismatch = true;
		b->len += u;
		return;
	}
	int n;
	if (b->data != NULL && b->len < b->cap) {
		n = vsnprintf(b->data + b->len, b->cap - b->len, fmt, ap);
	} else {
		char scratch[1];
		n = vsnprintf(scratch, 0, fmt, ap);
	}
	va_end(ap);
	if (n > 0)
		b->len += (size_t)n;
}

struct ev_xkb_key {
	uint32_t evdev;
	const char *tag;
};

/* Standard evdev keycodes (XKB keycode = evdev + 8). */
static const struct ev_xkb_key xkb_keys[] = {
	{ TAM_EV_ESC, "ESC" },
	{ TAM_EV_1, "AE01" }, { TAM_EV_2, "AE02" }, { TAM_EV_3, "AE03" },
	{ TAM_EV_4, "AE04" }, { TAM_EV_5, "AE05" }, { TAM_EV_6, "AE06" },
	{ TAM_EV_7, "AE07" }, { TAM_EV_8, "AE08" }, { TAM_EV_9, "AE09" },
	{ TAM_EV_0, "AE10" }, { TAM_EV_MINUS, "AE11" }, { TAM_EV_EQUAL, "AE12" },
	{ TAM_EV_BACKSPACE, "BKSP" }, { TAM_EV_TAB, "TAB" },
	{ TAM_EV_Q, "AD01" }, { TAM_EV_W, "AD02" }, { TAM_EV_E, "AD03" },
	{ TAM_EV_R, "AD04" }, { TAM_EV_T, "AD05" }, { TAM_EV_Y, "AD06" },
	{ TAM_EV_U, "AD07" }, { TAM_EV_I, "AD08" }, { TAM_EV_O, "AD09" },
	{ TAM_EV_P, "AD10" }, { TAM_EV_LEFTBRACE, "AD11" },
	{ TAM_EV_RIGHTBRACE, "AD12" }, { TAM_EV_ENTER, "RTRN" },
	{ TAM_EV_LEFTCTRL, "LCTL" },
	{ TAM_EV_A, "AC01" }, { TAM_EV_S, "AC02" }, { TAM_EV_D, "AC03" },
	{ TAM_EV_F, "AC04" }, { TAM_EV_G, "AC05" }, { TAM_EV_H, "AC06" },
	{ TAM_EV_J, "AC07" }, { TAM_EV_K, "AC08" }, { TAM_EV_L, "AC09" },
	{ TAM_EV_SEMICOLON, "AC10" }, { TAM_EV_APOSTROPHE, "AC11" },
	{ TAM_EV_GRAVE, "TLDE" }, { TAM_EV_LEFTSHIFT, "LFSH" },
	{ TAM_EV_BACKSLASH, "BKSL" },
	{ TAM_EV_Z, "AB01" }, { TAM_EV_X, "AB02" }, { TAM_EV_C, "AB03" },
	{ TAM_EV_V, "AB04" }, { TAM_EV_B, "AB05" }, { TAM_EV_N, "AB06" },
	{ TAM_EV_M, "AB07" }, { TAM_EV_COMMA, "AB08" }, { TAM_EV_DOT, "AB09" },
	{ TAM_EV_SLASH, "AB10" }, { TAM_EV_RIGHTSHIFT, "RTSH" },
	{ TAM_EV_KPASTERISK, "KPMU" }, { TAM_EV_LEFTALT, "LALT" },
	{ TAM_EV_SPACE, "SPCE" }, { TAM_EV_CAPSLOCK, "CAPS" },
	{ TAM_EV_F1, "FK01" }, { TAM_EV_F2, "FK02" }, { TAM_EV_F3, "FK03" },
	{ TAM_EV_F4, "FK04" }, { TAM_EV_F5, "FK05" }, { TAM_EV_F6, "FK06" },
	{ TAM_EV_F7, "FK07" }, { TAM_EV_F8, "FK08" }, { TAM_EV_F9, "FK09" },
	{ TAM_EV_F10, "FK10" }, { TAM_EV_NUMLOCK, "NMLK" },
	{ TAM_EV_SCROLLLOCK, "SCLK" },
	{ TAM_EV_KP7, "KP7" }, { TAM_EV_KP8, "KP8" }, { TAM_EV_KP9, "KP9" },
	{ TAM_EV_KPMINUS, "KPSU" },
	{ TAM_EV_KP4, "KP4" }, { TAM_EV_KP5, "KP5" }, { TAM_EV_KP6, "KP6" },
	{ TAM_EV_KPPLUS, "KPAD" },
	{ TAM_EV_KP1, "KP1" }, { TAM_EV_KP2, "KP2" }, { TAM_EV_KP3, "KP3" },
	{ TAM_EV_KP0, "KP0" }, { TAM_EV_KPDOT, "KPDL" },
	{ TAM_EV_102ND, "LSGT" }, { TAM_EV_F11, "FK11" }, { TAM_EV_F12, "FK12" },
	{ TAM_EV_KPENTER, "KPEN" }, { TAM_EV_RIGHTCTRL, "RCTL" },
	{ TAM_EV_KPSLASH, "KPDV" }, { TAM_EV_SYSRQ, "PRSC" },
	{ TAM_EV_RIGHTALT, "RALT" },
	{ TAM_EV_HOME, "HOME" }, { TAM_EV_UP, "UP" }, { TAM_EV_PAGEUP, "PGUP" },
	{ TAM_EV_LEFT, "LEFT" }, { TAM_EV_RIGHT, "RGHT" }, { TAM_EV_END, "END" },
	{ TAM_EV_DOWN, "DOWN" }, { TAM_EV_PAGEDOWN, "PGDN" },
	{ TAM_EV_INSERT, "INS" }, { TAM_EV_DELETE, "DELE" },
	{ TAM_EV_MUTE, "MUTE" }, { TAM_EV_VOLUMEDOWN, "VOL-" },
	{ TAM_EV_VOLUMEUP, "VOL+" }, { TAM_EV_POWER, "POWR" },
	{ TAM_EV_PAUSE, "PAUS" },
	{ TAM_EV_LEFTMETA, "LWIN" }, { TAM_EV_RIGHTMETA, "RWIN" },
	{ TAM_EV_COMPOSE, "COMP" },
	{ TAM_EV_CALC, "I148" }, { TAM_EV_EJECTCD, "I169" },
	{ TAM_EV_EJECTCLOSECD, "I170" }, { TAM_EV_NEXTSONG, "I171" },
	{ TAM_EV_PLAYPAUSE, "I172" }, { TAM_EV_PREVIOUSSONG, "I173" },
	{ TAM_EV_STOPCD, "I174" },
	{ TAM_EV_F13, "FK13" }, { TAM_EV_F13 + 1, "FK14" },
	{ TAM_EV_F13 + 2, "FK15" }, { TAM_EV_F13 + 3, "FK16" },
	{ TAM_EV_F13 + 4, "FK17" }, { TAM_EV_F13 + 5, "FK18" },
	{ TAM_EV_F13 + 6, "FK19" }, { TAM_EV_F13 + 7, "FK20" },
	{ TAM_EV_F13 + 8, "FK21" }, { TAM_EV_F13 + 9, "FK22" },
	{ TAM_EV_F13 + 10, "FK23" }, { TAM_EV_F24, "FK24" },
	{ TAM_EV_PLAYCD, "I208" }, { TAM_EV_PAUSECD, "I209" },
	{ TAM_EV_BRIGHTNESSDOWN, "I232" }, { TAM_EV_BRIGHTNESSUP, "I233" },
	{ TAM_EV_KBDILLUMTOGGLE, "I236" }, { TAM_EV_KBDILLUMDOWN, "I237" },
	{ TAM_EV_KBDILLUMUP, "I238" }, { TAM_EV_MICMUTE, "I256" },
};

/* Layout character keys in canonical XKB tag order. */
static const struct ev_xkb_key char_keys[] = {
	{ TAM_EV_GRAVE, "TLDE" },
	{ TAM_EV_1, "AE01" }, { TAM_EV_2, "AE02" }, { TAM_EV_3, "AE03" },
	{ TAM_EV_4, "AE04" }, { TAM_EV_5, "AE05" }, { TAM_EV_6, "AE06" },
	{ TAM_EV_7, "AE07" }, { TAM_EV_8, "AE08" }, { TAM_EV_9, "AE09" },
	{ TAM_EV_0, "AE10" }, { TAM_EV_MINUS, "AE11" }, { TAM_EV_EQUAL, "AE12" },
	{ TAM_EV_Q, "AD01" }, { TAM_EV_W, "AD02" }, { TAM_EV_E, "AD03" },
	{ TAM_EV_R, "AD04" }, { TAM_EV_T, "AD05" }, { TAM_EV_Y, "AD06" },
	{ TAM_EV_U, "AD07" }, { TAM_EV_I, "AD08" }, { TAM_EV_O, "AD09" },
	{ TAM_EV_P, "AD10" }, { TAM_EV_LEFTBRACE, "AD11" },
	{ TAM_EV_RIGHTBRACE, "AD12" }, { TAM_EV_BACKSLASH, "BKSL" },
	{ TAM_EV_A, "AC01" }, { TAM_EV_S, "AC02" }, { TAM_EV_D, "AC03" },
	{ TAM_EV_F, "AC04" }, { TAM_EV_G, "AC05" }, { TAM_EV_H, "AC06" },
	{ TAM_EV_J, "AC07" }, { TAM_EV_K, "AC08" }, { TAM_EV_L, "AC09" },
	{ TAM_EV_SEMICOLON, "AC10" }, { TAM_EV_APOSTROPHE, "AC11" },
	{ TAM_EV_102ND, "LSGT" },
	{ TAM_EV_Z, "AB01" }, { TAM_EV_X, "AB02" }, { TAM_EV_C, "AB03" },
	{ TAM_EV_V, "AB04" }, { TAM_EV_B, "AB05" }, { TAM_EV_N, "AB06" },
	{ TAM_EV_M, "AB07" }, { TAM_EV_COMMA, "AB08" }, { TAM_EV_DOT, "AB09" },
	{ TAM_EV_SLASH, "AB10" }, { TAM_EV_SPACE, "SPCE" },
};

static void sym_name_or_nosym(tam_keysym_t sym, char *out, size_t sz)
{
	if (sym == TAM_KEYSYM_NO_SYMBOL || tam_keysym_to_name(sym, out, sz) < 0)
		snprintf(out, sz, "NoSymbol");
}

static void emit_keycodes(struct xkb_buf *b)
{
	xb_puts(b, "xkb_keycodes \"evdev+aliases(qwerty)\" {\n"
	           "\tminimum = 8;\n"
	           "\tmaximum = 264;\n");
	for (size_t i = 0; i < sizeof(xkb_keys) / sizeof(xkb_keys[0]); i++) {
		xb_printf(b, "\t<%s> = %u;\n", xkb_keys[i].tag, xkb_keys[i].evdev + 8u);
	}
	xb_puts(b, "\tindicator 1 = \"Caps Lock\";\n"
	           "\tindicator 2 = \"Num Lock\";\n"
	           "\tindicator 3 = \"Scroll Lock\";\n"
	           "};\n\n");
}

static void emit_types(struct xkb_buf *b)
{
	xb_puts(b,
		"xkb_types \"complete\" {\n"
		"\tvirtual_modifiers NumLock,Alt,LevelThree,Super;\n\n"
		"\ttype \"ONE_LEVEL\" {\n"
		"\t\tmodifiers= none;\n"
		"\t\tlevel_name[Level1]= \"Any\";\n"
		"\t};\n"
		"\ttype \"TWO_LEVEL\" {\n"
		"\t\tmodifiers= Shift+Lock;\n"
		"\t\tmap[Shift]= Level2;\n"
		"\t\tmap[Shift+Lock]= Level2;\n"
		"\t\tlevel_name[Level1]= \"Base\";\n"
		"\t\tlevel_name[Level2]= \"Shift\";\n"
		"\t};\n"
		"\ttype \"ALPHABETIC\" {\n"
		"\t\tmodifiers= Shift+Lock;\n"
		"\t\tmap[Shift]= Level2;\n"
		"\t\tmap[Lock]= Level2;\n"
		"\t\tlevel_name[Level1]= \"Base\";\n"
		"\t\tlevel_name[Level2]= \"Caps\";\n"
		"\t};\n"
		"\ttype \"KEYPAD\" {\n"
		"\t\tmodifiers= Shift+Mod2;\n"
		"\t\tmap[Shift]= Level2;\n"
		"\t\tmap[Mod2]= Level2;\n"
		"\t\tlevel_name[Level1]= \"Base\";\n"
		"\t\tlevel_name[Level2]= \"Number\";\n"
		"\t};\n"
		"\ttype \"FOUR_LEVEL\" {\n"
		"\t\tmodifiers= Shift+Lock+Mod5;\n"
		"\t\tmap[Shift]= Level2;\n"
		"\t\tmap[Shift+Lock]= Level2;\n"
		"\t\tmap[Mod5]= Level3;\n"
		"\t\tmap[Lock+Mod5]= Level3;\n"
		"\t\tmap[Shift+Mod5]= Level4;\n"
		"\t\tmap[Shift+Lock+Mod5]= Level4;\n"
		"\t\tlevel_name[Level1]= \"Base\";\n"
		"\t\tlevel_name[Level2]= \"Shift\";\n"
		"\t\tlevel_name[Level3]= \"Alt Base\";\n"
		"\t\tlevel_name[Level4]= \"Shift Alt\";\n"
		"\t};\n"
		"\ttype \"FOUR_LEVEL_ALPHABETIC\" {\n"
		"\t\tmodifiers= Shift+Lock+Mod5;\n"
		"\t\tmap[Shift]= Level2;\n"
		"\t\tmap[Lock]= Level2;\n"
		"\t\tmap[Mod5]= Level3;\n"
		"\t\tmap[Shift+Mod5]= Level4;\n"
		"\t\tmap[Lock+Mod5]= Level4;\n"
		"\t\tmap[Shift+Lock+Mod5]= Level3;\n"
		"\t\tlevel_name[Level1]= \"Base\";\n"
		"\t\tlevel_name[Level2]= \"Shift\";\n"
		"\t\tlevel_name[Level3]= \"Alt Base\";\n"
		"\t\tlevel_name[Level4]= \"Shift Alt\";\n"
		"\t};\n"
		"\ttype \"FOUR_LEVEL_SEMIALPHABETIC\" {\n"
		"\t\tmodifiers= Shift+Lock+Mod5;\n"
		"\t\tmap[Shift]= Level2;\n"
		"\t\tmap[Lock]= Level2;\n"
		"\t\tmap[Mod5]= Level3;\n"
		"\t\tmap[Lock+Mod5]= Level3;\n"
		"\t\tmap[Shift+Mod5]= Level4;\n"
		"\t\tmap[Shift+Lock+Mod5]= Level4;\n"
		"\t\tlevel_name[Level1]= \"Base\";\n"
		"\t\tlevel_name[Level2]= \"Shift\";\n"
		"\t\tlevel_name[Level3]= \"Alt Base\";\n"
		"\t\tlevel_name[Level4]= \"Shift Alt\";\n"
		"\t};\n"
		"\ttype \"CTRL+ALT\" {\n"
		"\t\tmodifiers= Shift+Control+Mod1+Mod5;\n"
		"\t\tmap[Shift]= Level2;\n"
		"\t\tpreserve[Shift]= Shift;\n"
		"\t\tmap[Mod5]= Level3;\n"
		"\t\tmap[Shift+Mod5]= Level4;\n"
		"\t\tpreserve[Shift+Mod5]= Shift;\n"
		"\t\tmap[Control+Mod1]= Level5;\n"
		"\t\tlevel_name[Level1]= \"Base\";\n"
		"\t\tlevel_name[Level2]= \"Shift\";\n"
		"\t\tlevel_name[Level3]= \"Alt Base\";\n"
		"\t\tlevel_name[Level4]= \"Shift Alt\";\n"
		"\t\tlevel_name[Level5]= \"Ctrl+Alt\";\n"
		"\t};\n"
		"};\n\n");
}

static void emit_compat(struct xkb_buf *b)
{
	xb_puts(b,
		"xkb_compat \"complete\" {\n"
		"\tvirtual_modifiers NumLock,Alt,LevelThree,Super;\n\n"
		"\tinterpret.useModMapMods= AnyLevel;\n"
		"\tinterpret.repeat= False;\n"
		"\tinterpret Caps_Lock+AnyOfOrNone(all) {\n"
		"\t\taction= LockMods(modifiers=Lock);\n"
		"\t};\n"
		"\tinterpret Num_Lock+AnyOf(all) {\n"
		"\t\tvirtualModifier= NumLock;\n"
		"\t\taction= LockMods(modifiers=NumLock);\n"
		"\t};\n"
		"\tinterpret ISO_Level3_Shift+AnyOf(all) {\n"
		"\t\tvirtualModifier= LevelThree;\n"
		"\t\tuseModMapMods= level1;\n"
		"\t\taction= SetMods(modifiers=LevelThree,clearLocks);\n"
		"\t};\n"
		"\tinterpret Alt_L+AnyOf(all) {\n"
		"\t\tvirtualModifier= Alt;\n"
		"\t\taction= SetMods(modifiers=modMapMods,clearLocks);\n"
		"\t};\n"
		"\tinterpret Alt_R+AnyOf(all) {\n"
		"\t\tvirtualModifier= Alt;\n"
		"\t\taction= SetMods(modifiers=modMapMods,clearLocks);\n"
		"\t};\n"
		"\tinterpret Super_L+AnyOf(all) {\n"
		"\t\tvirtualModifier= Super;\n"
		"\t\taction= SetMods(modifiers=modMapMods,clearLocks);\n"
		"\t};\n"
		"\tinterpret Super_R+AnyOf(all) {\n"
		"\t\tvirtualModifier= Super;\n"
		"\t\taction= SetMods(modifiers=modMapMods,clearLocks);\n"
		"\t};\n"
		"\tinterpret ISO_Next_Group+AnyOfOrNone(all) {\n"
		"\t\taction= LockGroup(group=+1);\n"
		"\t};\n"
		"\tinterpret Any+AnyOf(all) {\n"
		"\t\taction= SetMods(modifiers=modMapMods,clearLocks);\n"
		"\t};\n");
	for (unsigned i = 1; i <= 12; i++) {
		xb_printf(b,
			"\tinterpret XF86Switch_VT_%u+AnyOfOrNone(all) {\n"
			"\t\trepeat= True;\n"
			"\t\taction= SwitchScreen(screen=%u,!same);\n"
			"\t};\n", i, i);
	}
	xb_puts(b,
		"\tindicator \"Caps Lock\" {\n"
		"\t\twhichModState= locked;\n"
		"\t\tmodifiers= Lock;\n"
		"\t};\n"
		"\tindicator \"Num Lock\" {\n"
		"\t\twhichModState= locked;\n"
		"\t\tmodifiers= NumLock;\n"
		"\t};\n"
		"\tindicator \"Scroll Lock\" {\n"
		"\t\twhichModState= locked;\n"
		"\t\tmodifiers= Mod3;\n"
		"\t};\n"
		"};\n\n");
}

static void emit_char_key(struct xkb_buf *b, const struct tam_keymap *km,
	uint32_t evdev, const char *tag)
{
	xb_printf(b, "\tkey <%s> {\n", tag);
	for (uint32_t g = 0; g < km->group_count; g++) {
		uint32_t li = km->group_layout_idx[g];
		const struct tam_kbd_layout *l = &tam_km_layouts[li];
		tam_keysym_t s0 = tam_km_entry_to_sym(l->map[evdev][0]);
		tam_keysym_t s1 = tam_km_entry_to_sym(l->map[evdev][1]);
		tam_keysym_t s2 = tam_km_entry_to_sym(l->map[evdev][2]);
		tam_keysym_t s3 = tam_km_entry_to_sym(l->map[evdev][3]);

		bool has_l34 = l->has_altgr &&
			(s2 != TAM_KEYSYM_NO_SYMBOL || s3 != TAM_KEYSYM_NO_SYMBOL);
		bool is_alpha = tam_km_is_caps_pair(s0, s1);

		const char *type;
		if (has_l34)
			type = is_alpha ? "FOUR_LEVEL_ALPHABETIC" : "FOUR_LEVEL";
		else
			type = is_alpha ? "ALPHABETIC" : "TWO_LEVEL";

		char n0[40], n1[40], n2[40], n3[40];
		sym_name_or_nosym(s0, n0, sizeof(n0));
		sym_name_or_nosym(s1 != TAM_KEYSYM_NO_SYMBOL ? s1 : s0, n1, sizeof(n1));

		if (has_l34) {
			/* Fill unmapped level 4 from level 3 to match tam_keymap_state. */
			bool l34_alpha = tam_km_is_caps_pair(s2, s3);
			if (is_alpha && !l34_alpha)
				type = "FOUR_LEVEL_SEMIALPHABETIC";
			sym_name_or_nosym(s2 != TAM_KEYSYM_NO_SYMBOL ? s2 : s0,
				n2, sizeof(n2));
			sym_name_or_nosym(s3 != TAM_KEYSYM_NO_SYMBOL ? s3 :
				(s2 != TAM_KEYSYM_NO_SYMBOL ? s2 : s1),
				n3, sizeof(n3));
			xb_printf(b,
				"\t\ttype[group%u]= \"%s\",\n"
				"\t\tsymbols[Group%u]= [ %s, %s, %s, %s ]%s\n",
				g + 1u, type, g + 1u, n0, n1, n2, n3,
				(g + 1u < km->group_count) ? "," : "");
		} else {
			xb_printf(b,
				"\t\ttype[group%u]= \"%s\",\n"
				"\t\tsymbols[Group%u]= [ %s, %s ]%s\n",
				g + 1u, type, g + 1u, n0, n1,
				(g + 1u < km->group_count) ? "," : "");
		}
	}
	xb_puts(b, "\t};\n");
}

static void emit_symbols(struct xkb_buf *b, const struct tam_keymap *km)
{
	xb_puts(b, "xkb_symbols \"tam_compiled");
	if (km->options & TAM_KEYMAP_OPT_GRP_ALT_SHIFT)
		xb_puts(b, "+grp:alt_shift_toggle");
	if (km->options & TAM_KEYMAP_OPT_GRP_CTRL_SHIFT)
		xb_puts(b, "+grp:ctrl_shift_toggle");
	if (km->options & TAM_KEYMAP_OPT_GRP_WIN_SPACE)
		xb_puts(b, "+grp:win_space_toggle");
	if (km->options & TAM_KEYMAP_OPT_SHIFT_BOTH_CAPS)
		xb_puts(b, "+shift:both_capslock_cancel");
	xb_puts(b, "\" {\n");
	for (uint32_t g = 0; g < km->group_count; g++) {
		xb_printf(b, "\tname[group%u]=\"%s\";\n", g + 1u, km->group_names[g]);
	}
	xb_puts(b, "\n");

	/* Layout character keys */
	for (size_t i = 0; i < sizeof(char_keys) / sizeof(char_keys[0]); i++) {
		emit_char_key(b, km, char_keys[i].evdev, char_keys[i].tag);
	}

	/* Fixed control, editing, navigation, and keypad keys */
	uint32_t opts = km->options;
	const char *esc_sym = (opts & TAM_KEYMAP_OPT_CAPS_SWAPESCAPE)
		? "Caps_Lock" : "Escape";
	xb_printf(b, "\tkey <ESC>  { [ %s ] };\n", esc_sym);
	xb_puts(b,
		"\tkey <BKSP> { [ BackSpace ] };\n"
		"\tkey <TAB>  { type= \"TWO_LEVEL\", [ Tab, ISO_Left_Tab ] };\n"
		"\tkey <RTRN> { [ Return ] };\n"
		"\tkey <PRSC> { [ Print ] };\n"
		"\tkey <SCLK> { [ Scroll_Lock ] };\n"
		"\tkey <PAUS> { [ Pause ] };\n"
		"\tkey <INS>  { [ Insert ] };\n"
		"\tkey <HOME> { [ Home ] };\n"
		"\tkey <PGUP> { [ Prior ] };\n"
		"\tkey <DELE> { [ Delete ] };\n"
		"\tkey <END>  { [ End ] };\n"
		"\tkey <PGDN> { [ Next ] };\n"
		"\tkey <UP>   { [ Up ] };\n"
		"\tkey <LEFT> { [ Left ] };\n"
		"\tkey <DOWN> { [ Down ] };\n"
		"\tkey <RGHT> { [ Right ] };\n"
		"\tkey <NMLK> { [ Num_Lock ] };\n"
		"\tkey <KPDV> { [ KP_Divide ] };\n"
		"\tkey <KPMU> { [ KP_Multiply ] };\n"
		"\tkey <KPSU> { [ KP_Subtract ] };\n"
		"\tkey <KPAD> { [ KP_Add ] };\n"
		"\tkey <KPEN> { [ KP_Enter ] };\n"
		"\tkey <KP7>  { type= \"KEYPAD\", [ KP_Home, KP_7 ] };\n"
		"\tkey <KP8>  { type= \"KEYPAD\", [ KP_Up, KP_8 ] };\n"
		"\tkey <KP9>  { type= \"KEYPAD\", [ KP_Prior, KP_9 ] };\n"
		"\tkey <KP4>  { type= \"KEYPAD\", [ KP_Left, KP_4 ] };\n"
		"\tkey <KP5>  { type= \"KEYPAD\", [ KP_Begin, KP_5 ] };\n"
		"\tkey <KP6>  { type= \"KEYPAD\", [ KP_Right, KP_6 ] };\n"
		"\tkey <KP1>  { type= \"KEYPAD\", [ KP_End, KP_1 ] };\n"
		"\tkey <KP2>  { type= \"KEYPAD\", [ KP_Down, KP_2 ] };\n"
		"\tkey <KP3>  { type= \"KEYPAD\", [ KP_Next, KP_3 ] };\n"
		"\tkey <KP0>  { type= \"KEYPAD\", [ KP_Insert, KP_0 ] };\n"
		"\tkey <KPDL> { type= \"KEYPAD\", [ KP_Delete, KP_Decimal ] };\n");

	/* F1..F12 with Ctrl+Alt -> XF86Switch_VT_1..12 */
	for (unsigned i = 1; i <= 12; i++) {
		xb_printf(b,
			"\tkey <FK%02u> { type= \"CTRL+ALT\", "
			"[ F%u, F%u, F%u, F%u, XF86Switch_VT_%u ] };\n",
			i, i, i, i, i, i);
	}
	for (unsigned i = 13; i <= 24; i++) {
		xb_printf(b, "\tkey <FK%02u> { [ F%u ] };\n", i, i);
	}

	/* Media / laptop keys */
	xb_puts(b,
		"\tkey <MUTE> { [ XF86AudioMute ] };\n"
		"\tkey <VOL-> { [ XF86AudioLowerVolume ] };\n"
		"\tkey <VOL+> { [ XF86AudioRaiseVolume ] };\n"
		"\tkey <POWR> { [ XF86PowerOff ] };\n"
		"\tkey <I148> { [ XF86Calculator ] };\n"
		"\tkey <I169> { [ XF86Eject ] };\n"
		"\tkey <I170> { [ XF86Eject ] };\n"
		"\tkey <I171> { [ XF86AudioNext ] };\n"
		"\tkey <I172> { type= \"TWO_LEVEL\", [ XF86AudioPlay, XF86AudioPause ] };\n"
		"\tkey <I173> { [ XF86AudioPrev ] };\n"
		"\tkey <I174> { type= \"TWO_LEVEL\", [ XF86AudioStop, XF86Eject ] };\n"
		"\tkey <I208> { [ XF86AudioPlay ] };\n"
		"\tkey <I209> { [ XF86AudioPause ] };\n"
		"\tkey <I232> { [ XF86MonBrightnessDown ] };\n"
		"\tkey <I233> { [ XF86MonBrightnessUp ] };\n"
		"\tkey <I236> { [ XF86KbdLightOnOff ] };\n"
		"\tkey <I237> { [ XF86KbdBrightnessDown ] };\n"
		"\tkey <I238> { [ XF86KbdBrightnessUp ] };\n"
		"\tkey <I256> { [ XF86AudioMicMute ] };\n");

	/* Modifiers and option-sensitive keys */
	xb_puts(b,
		"\tkey <LFSH> { [ Shift_L ] };\n"
		"\tkey <RTSH> { [ Shift_R ] };\n"
		"\tkey <LCTL> { [ Control_L ] };\n"
		"\tkey <RCTL> { [ Control_R ] };\n"
		"\tkey <LALT> { [ Alt_L ] };\n");

	/* CAPS */
	if (opts & TAM_KEYMAP_OPT_COMPOSE_CAPS)
		xb_puts(b, "\tkey <CAPS> { [ Multi_key ] };\n");
	else if (opts & TAM_KEYMAP_OPT_CAPS_CTRL)
		xb_puts(b, "\tkey <CAPS> { [ Control_L ] };\n");
	else if (opts & (TAM_KEYMAP_OPT_CAPS_ESCAPE | TAM_KEYMAP_OPT_CAPS_SWAPESCAPE))
		xb_puts(b, "\tkey <CAPS> { [ Escape ] };\n");
	else if (opts & TAM_KEYMAP_OPT_CAPS_NONE)
		xb_puts(b, "\tkey <CAPS> { [ NoSymbol ] };\n");
	else if (opts & TAM_KEYMAP_OPT_GRP_CAPS)
		xb_puts(b, "\tkey <CAPS> { [ ISO_Next_Group ] };\n");
	else
		xb_puts(b, "\tkey <CAPS> { [ Caps_Lock ] };\n");

	/* RALT (per-group AltGr if any group uses AltGr and compose:ralt is not set) */
	bool any_altgr = false;
	for (uint32_t g = 0; g < km->group_count; g++) {
		if (tam_km_layouts[km->group_layout_idx[g]].has_altgr)
			any_altgr = true;
	}
	if (opts & TAM_KEYMAP_OPT_COMPOSE_RALT) {
		xb_puts(b, "\tkey <RALT> { [ Multi_key ] };\n");
	} else if (any_altgr) {
		xb_puts(b, "\tkey <RALT> {\n");
		for (uint32_t g = 0; g < km->group_count; g++) {
			bool ag = tam_km_layouts[km->group_layout_idx[g]].has_altgr;
			xb_printf(b, "\t\tsymbols[Group%u]= [ %s ]%s\n", g + 1u,
				ag ? "ISO_Level3_Shift" : "Alt_R",
				(g + 1u < km->group_count) ? "," : "");
		}
		xb_puts(b, "\t};\n");
	} else {
		xb_puts(b, "\tkey <RALT> { [ Alt_R ] };\n");
	}

	/* LWIN, RWIN, COMP */
	xb_printf(b, "\tkey <LWIN> { [ %s ] };\n",
		(opts & TAM_KEYMAP_OPT_COMPOSE_LWIN) ? "Multi_key" : "Super_L");
	xb_printf(b, "\tkey <RWIN> { [ %s ] };\n",
		(opts & TAM_KEYMAP_OPT_COMPOSE_RWIN) ? "Multi_key" : "Super_R");
	xb_printf(b, "\tkey <COMP> { [ %s ] };\n",
		(opts & TAM_KEYMAP_OPT_COMPOSE_MENU) ? "Multi_key" : "Menu");

	/* Modifier maps */
	xb_puts(b,
		"\tmodifier_map Shift   { <LFSH>, <RTSH> };\n");
	if (opts & TAM_KEYMAP_OPT_CAPS_SWAPESCAPE)
		xb_puts(b, "\tmodifier_map Lock    { <ESC> };\n");
	else if (!(opts & (TAM_KEYMAP_OPT_COMPOSE_CAPS | TAM_KEYMAP_OPT_CAPS_CTRL |
	                   TAM_KEYMAP_OPT_CAPS_ESCAPE | TAM_KEYMAP_OPT_CAPS_NONE |
	                   TAM_KEYMAP_OPT_GRP_CAPS)))
		xb_puts(b, "\tmodifier_map Lock    { <CAPS> };\n");

	if (opts & TAM_KEYMAP_OPT_CAPS_CTRL)
		xb_puts(b, "\tmodifier_map Control { <LCTL>, <RCTL>, <CAPS> };\n");
	else
		xb_puts(b, "\tmodifier_map Control { <LCTL>, <RCTL> };\n");

	if ((opts & TAM_KEYMAP_OPT_COMPOSE_RALT) || any_altgr)
		xb_puts(b, "\tmodifier_map Mod1    { <LALT> };\n");
	else
		xb_puts(b, "\tmodifier_map Mod1    { <LALT>, <RALT> };\n");

	xb_puts(b, "\tmodifier_map Mod2    { <NMLK> };\n");

	if (!(opts & TAM_KEYMAP_OPT_COMPOSE_LWIN) && !(opts & TAM_KEYMAP_OPT_COMPOSE_RWIN))
		xb_puts(b, "\tmodifier_map Mod4    { <LWIN>, <RWIN> };\n");
	else if (!(opts & TAM_KEYMAP_OPT_COMPOSE_LWIN))
		xb_puts(b, "\tmodifier_map Mod4    { <LWIN> };\n");
	else if (!(opts & TAM_KEYMAP_OPT_COMPOSE_RWIN))
		xb_puts(b, "\tmodifier_map Mod4    { <RWIN> };\n");

	if (any_altgr && !(opts & TAM_KEYMAP_OPT_COMPOSE_RALT))
		xb_puts(b, "\tmodifier_map Mod5    { <RALT> };\n");

	xb_puts(b, "};\n");
}

static void emit_keymap(struct xkb_buf *xb, const struct tam_keymap *km)
{
	xb_puts(xb, "xkb_keymap {\n");
	emit_keycodes(xb);
	emit_types(xb);
	emit_compat(xb);
	emit_symbols(xb, km);
	xb_puts(xb, "};\n");
}

enum tam_keymap_result tam_keymap_to_xkb_v1(const struct tam_keymap *km,
	char *buf, size_t cap, size_t *out_len, struct tam_keymap_error *err)
{
	if (km == NULL || km->group_count == 0) {
		tam_km_set_err(err, TAM_KEYMAP_INVALID, "invalid or empty keymap");
		return TAM_KEYMAP_INVALID;
	}
	if (err != NULL) {
		err->code = TAM_KEYMAP_OK;
		err->message[0] = '\0';
	}

	struct xkb_buf xb = { .data = buf, .cap = cap, .len = 0 };
	if (buf != NULL && cap > 0)
		buf[0] = '\0';

	emit_keymap(&xb, km);

	if (out_len != NULL)
		*out_len = xb.len;

	if (buf == NULL)
		return TAM_KEYMAP_OK;

	if (xb.len + 1u > cap) {
		tam_km_set_err(err, TAM_KEYMAP_TOO_SMALL,
			"buffer too small for XKB_V1 keymap");
		return TAM_KEYMAP_TOO_SMALL;
	}
	buf[xb.len] = '\0';
	return TAM_KEYMAP_OK;
}

static bool append_csv_n(char *dst, size_t cap, size_t *pos,
	const char *tok, size_t tok_len)
{
	if (tok_len == 0)
		return false;
	size_t need = (*pos > 0 ? 1u : 0u) + tok_len + 1u;
	if (need > cap - *pos)
		return false;
	if (*pos > 0)
		dst[(*pos)++] = ',';
	memcpy(dst + *pos, tok, tok_len);
	*pos += tok_len;
	dst[*pos] = '\0';
	return true;
}

static bool append_csv(char *dst, size_t cap, size_t *pos, const char *tok)
{
	return append_csv_n(dst, cap, pos, tok, strlen(tok));
}

static bool line_eq(const char *line, size_t line_len, const char *lit)
{
	size_t n = strlen(lit);
	return line_len == n && memcmp(line, lit, n) == 0;
}

static bool next_line(const char **p, const char *end,
	const char **line, size_t *line_len)
{
	if (*p >= end)
		return false;
	const char *nl = memchr(*p, '\n', (size_t)(end - *p));
	if (nl == NULL)
		return false;
	*line = *p;
	*line_len = (size_t)(nl - *p);
	*p = nl + 1;
	return true;
}

enum tam_keymap_result tam_keymap_from_xkb_v1(struct tam_keymap *out,
	const char *text, size_t len, struct tam_keymap_error *err)
{
	if (out == NULL) {
		tam_km_set_err(err, TAM_KEYMAP_INVALID, "null output keymap");
		return TAM_KEYMAP_INVALID;
	}
	if (err != NULL) {
		err->code = TAM_KEYMAP_OK;
		err->message[0] = '\0';
	}
	if (text == NULL || len == 0) {
		tam_km_set_err(err, TAM_KEYMAP_INVALID, "empty XKB_V1 keymap");
		return TAM_KEYMAP_INVALID;
	}
	if (len > TAM_KEYMAP_XKB_V1_MAX_SIZE) {
		tam_km_set_err(err, TAM_KEYMAP_INVALID,
			"XKB_V1 keymap exceeds maximum size");
		return TAM_KEYMAP_INVALID;
	}

	/* Allow a single trailing NUL byte (Wayland wl_keyboard.keymap memfd). */
	if (text[len - 1u] == '\0')
		len--;
	if (len == 0 || memchr(text, '\0', len) != NULL) {
		tam_km_set_err(err, TAM_KEYMAP_INVALID,
			"empty or NUL-containing XKB_V1 keymap");
		return TAM_KEYMAP_INVALID;
	}

	static const char hdr[] = "xkb_keymap {\n";
	static const char ftr[] = "\n};\n";
	if (len < sizeof(hdr) - 1u + sizeof(ftr) - 1u ||
	    memcmp(text, hdr, sizeof(hdr) - 1u) != 0 ||
	    memcmp(text + len - (sizeof(ftr) - 1u), ftr, sizeof(ftr) - 1u) != 0) {
		tam_km_set_err(err, TAM_KEYMAP_INVALID,
			"unrecognized XKB_V1 keymap framing");
		return TAM_KEYMAP_INVALID;
	}

	const char *p = text;
	const char *end = text + len;
	const char *line = NULL;
	size_t line_len = 0;

	char layouts_csv[160];
	size_t layouts_pos = 0;
	layouts_csv[0] = '\0';

	char options_csv[320];
	size_t options_pos = 0;
	options_csv[0] = '\0';

	/* 1. Locate xkb_symbols "tam_compiled[+opt...]" { */
	static const char sym_pfx[] = "xkb_symbols \"tam_compiled";
	static const char sym_sfx[] = "\" {";
	const size_t sym_pfx_len = sizeof(sym_pfx) - 1u;
	const size_t sym_sfx_len = sizeof(sym_sfx) - 1u;
	bool found_symbols = false;

	while (next_line(&p, end, &line, &line_len)) {
		if (line_len >= sym_pfx_len + sym_sfx_len &&
		    memcmp(line, sym_pfx, sym_pfx_len) == 0 &&
		    memcmp(line + line_len - sym_sfx_len, sym_sfx, sym_sfx_len) == 0) {
			const char *mid = line + sym_pfx_len;
			size_t mid_len = line_len - sym_pfx_len - sym_sfx_len;
			if (mid_len > 0) {
				if (mid[0] != '+') {
					tam_km_set_err(err, TAM_KEYMAP_INVALID,
						"malformed xkb_symbols header");
					return TAM_KEYMAP_INVALID;
				}
				const char *q = mid + 1;
				const char *qend = mid + mid_len;
				while (q < qend) {
					const char *plus = memchr(q, '+', (size_t)(qend - q));
					size_t tlen = plus ? (size_t)(plus - q) : (size_t)(qend - q);
					if (tlen == 0 ||
					    memchr(q, ',', tlen) != NULL ||
					    memchr(q, '"', tlen) != NULL ||
					    !append_csv_n(options_csv, sizeof(options_csv),
					                  &options_pos, q, tlen)) {
						tam_km_set_err(err, TAM_KEYMAP_INVALID,
							"invalid option in xkb_symbols header");
						return TAM_KEYMAP_INVALID;
					}
					q = plus ? plus + 1 : qend;
				}
			}
			found_symbols = true;
			break;
		}
	}
	if (!found_symbols) {
		tam_km_set_err(err, TAM_KEYMAP_INVALID,
			"unsupported or foreign XKB_V1 keymap");
		return TAM_KEYMAP_INVALID;
	}

	/* 2. Parse consecutive name[groupN]="<layout>"; lines. */
	uint32_t ngroups = 0;
	while (next_line(&p, end, &line, &line_len)) {
		if (line_len == 0)
			break;
		if (ngroups >= TAM_KEYMAP_MAX_GROUPS) {
			tam_km_set_err(err, TAM_KEYMAP_INVALID,
				"too many layout groups in XKB_V1 keymap");
			return TAM_KEYMAP_INVALID;
		}
		char pfx[20];
		int pfx_n = snprintf(pfx, sizeof(pfx), "\tname[group%u]=\"", ngroups + 1u);
		if (pfx_n <= 0 || line_len <= (size_t)pfx_n + 2u ||
		    memcmp(line, pfx, (size_t)pfx_n) != 0 ||
		    memcmp(line + line_len - 2u, "\";", 2u) != 0) {
			tam_km_set_err(err, TAM_KEYMAP_INVALID,
				"malformed group name in XKB_V1 keymap");
			return TAM_KEYMAP_INVALID;
		}
		const char *name = line + (size_t)pfx_n;
		size_t name_len = line_len - (size_t)pfx_n - 2u;
		if (name_len == 0 || name_len >= 32u ||
		    memchr(name, '"', name_len) != NULL ||
		    memchr(name, ',', name_len) != NULL ||
		    !append_csv_n(layouts_csv, sizeof(layouts_csv),
		                  &layouts_pos, name, name_len)) {
			tam_km_set_err(err, TAM_KEYMAP_INVALID,
				"invalid group name in XKB_V1 keymap");
			return TAM_KEYMAP_INVALID;
		}
		ngroups++;
	}
	if (ngroups == 0) {
		tam_km_set_err(err, TAM_KEYMAP_INVALID,
			"no layout groups in XKB_V1 keymap");
		return TAM_KEYMAP_INVALID;
	}

	/* 3. Recover key-mapped options from option-sensitive key lines. */
	bool opt_swapescape = false;
	bool opt_compose_caps = false;
	bool opt_caps_ctrl = false;
	bool opt_caps_escape = false;
	bool opt_caps_none = false;
	bool opt_grp_caps = false;
	bool opt_compose_ralt = false;
	bool opt_compose_lwin = false;
	bool opt_compose_rwin = false;
	bool opt_compose_menu = false;

	while (next_line(&p, end, &line, &line_len)) {
		if (line_eq(line, line_len, "};"))
			break;
		if (line_eq(line, line_len, "\tkey <ESC>  { [ Caps_Lock ] };"))
			opt_swapescape = true;
		else if (line_eq(line, line_len, "\tkey <CAPS> { [ Multi_key ] };"))
			opt_compose_caps = true;
		else if (line_eq(line, line_len, "\tkey <CAPS> { [ Control_L ] };"))
			opt_caps_ctrl = true;
		else if (line_eq(line, line_len, "\tkey <CAPS> { [ Escape ] };"))
			opt_caps_escape = true;
		else if (line_eq(line, line_len, "\tkey <CAPS> { [ NoSymbol ] };"))
			opt_caps_none = true;
		else if (line_eq(line, line_len, "\tkey <CAPS> { [ ISO_Next_Group ] };"))
			opt_grp_caps = true;
		else if (line_eq(line, line_len, "\tkey <RALT> { [ Multi_key ] };"))
			opt_compose_ralt = true;
		else if (line_eq(line, line_len, "\tkey <LWIN> { [ Multi_key ] };"))
			opt_compose_lwin = true;
		else if (line_eq(line, line_len, "\tkey <RWIN> { [ Multi_key ] };"))
			opt_compose_rwin = true;
		else if (line_eq(line, line_len, "\tkey <COMP> { [ Multi_key ] };"))
			opt_compose_menu = true;
	}

	bool ok = true;
	if (opt_swapescape)
		ok = ok && append_csv(options_csv, sizeof(options_csv), &options_pos, "caps:swapescape");
	else if (opt_caps_escape)
		ok = ok && append_csv(options_csv, sizeof(options_csv), &options_pos, "caps:escape");
	if (opt_compose_caps)
		ok = ok && append_csv(options_csv, sizeof(options_csv), &options_pos, "compose:caps");
	if (opt_caps_ctrl)
		ok = ok && append_csv(options_csv, sizeof(options_csv), &options_pos, "caps:ctrl_modifier");
	if (opt_caps_none)
		ok = ok && append_csv(options_csv, sizeof(options_csv), &options_pos, "caps:none");
	if (opt_grp_caps)
		ok = ok && append_csv(options_csv, sizeof(options_csv), &options_pos, "grp:caps_toggle");
	if (opt_compose_ralt)
		ok = ok && append_csv(options_csv, sizeof(options_csv), &options_pos, "compose:ralt");
	if (opt_compose_lwin)
		ok = ok && append_csv(options_csv, sizeof(options_csv), &options_pos, "compose:lwin");
	if (opt_compose_rwin)
		ok = ok && append_csv(options_csv, sizeof(options_csv), &options_pos, "compose:rwin");
	if (opt_compose_menu)
		ok = ok && append_csv(options_csv, sizeof(options_csv), &options_pos, "compose:menu");
	if (!ok) {
		tam_km_set_err(err, TAM_KEYMAP_INVALID,
			"too many options in XKB_V1 keymap");
		return TAM_KEYMAP_INVALID;
	}

	/* 4. Compile the recovered layouts and options into a temporary map. */
	struct tam_keymap tmp;
	struct tam_keymap_spec spec = {
		.layouts = layouts_csv,
		.variants = NULL,
		.options = options_pos > 0 ? options_csv : NULL
	};
	enum tam_keymap_result rc = tam_keymap_compile(&tmp, &spec, err);
	if (rc != TAM_KEYMAP_OK)
		return rc;

	/* 5. Re-emit and accept only an exact byte-for-byte match. */
	struct xkb_buf xb = {
		.data = NULL,
		.cap = 0,
		.len = 0,
		.cmp = text,
		.cmp_len = len,
		.mismatch = false
	};
	emit_keymap(&xb, &tmp);
	if (xb.mismatch || xb.len != len) {
		tam_km_set_err(err, TAM_KEYMAP_INVALID,
			"XKB_V1 keymap does not match compiled output");
		return TAM_KEYMAP_INVALID;
	}

	*out = tmp;
	return TAM_KEYMAP_OK;
}
