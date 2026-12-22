/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Compiled keymap builder, layout/option resolver, and level/reverse lookup.
 * Pure, zero heap allocations. */
#include "tam_keymap_internal.h"

#include <stdio.h>
#include <string.h>

void tam_km_set_err(struct tam_keymap_error *err, enum tam_keymap_result code,
	const char *msg)
{
	if (err == NULL)
		return;
	err->code = code;
	if (msg != NULL)
		snprintf(err->message, sizeof(err->message), "%s", msg);
	else
		err->message[0] = '\0';
}

size_t tam_keymap_builtin_count(void)
{
	return tam_km_layout_count;
}

const char *tam_keymap_builtin_name(size_t index)
{
	if (index >= tam_km_layout_count)
		return NULL;
	return tam_km_layouts[index].name;
}

static int find_layout_idx(const char *name)
{
	if (name == NULL || name[0] == '\0')
		return -1;
	for (size_t i = 0; i < tam_km_layout_count; i++) {
		if (strcmp(tam_km_layouts[i].name, name) == 0)
			return (int)i;
	}
	/* Common XKB country-code alias: "gb" -> "uk" */
	if (strcmp(name, "gb") == 0) {
		for (size_t i = 0; i < tam_km_layout_count; i++) {
			if (strcmp(tam_km_layouts[i].name, "uk") == 0)
				return (int)i;
		}
	}
	return -1;
}

static size_t split_csv_item(const char *s, size_t idx, char *buf, size_t cap)
{
	if (s == NULL || s[0] == '\0' || cap == 0) {
		if (cap > 0)
			buf[0] = '\0';
		return 0;
	}
	size_t cur = 0;
	const char *p = s;
	while (cur < idx) {
		const char *comma = strchr(p, ',');
		if (comma == NULL) {
			buf[0] = '\0';
			return 0;
		}
		p = comma + 1;
		cur++;
	}
	while (*p == ' ' || *p == '\t')
		p++;
	const char *end = strchr(p, ',');
	size_t len = end ? (size_t)(end - p) : strlen(p);
	while (len > 0 && (p[len - 1] == ' ' || p[len - 1] == '\t'))
		len--;
	if (len >= cap)
		len = cap - 1;
	memcpy(buf, p, len);
	buf[len] = '\0';
	return len;
}

static size_t count_csv_items(const char *s)
{
	if (s == NULL || s[0] == '\0')
		return 0;
	size_t n = 1;
	for (const char *p = s; *p != '\0'; p++) {
		if (*p == ',')
			n++;
	}
	return n;
}

static int parse_option(const char *opt, uint32_t *flags)
{
	if (opt[0] == '\0')
		return 0;
	if (strcmp(opt, "compose:ralt") == 0)
		*flags |= TAM_KEYMAP_OPT_COMPOSE_RALT;
	else if (strcmp(opt, "compose:lwin") == 0)
		*flags |= TAM_KEYMAP_OPT_COMPOSE_LWIN;
	else if (strcmp(opt, "compose:rwin") == 0)
		*flags |= TAM_KEYMAP_OPT_COMPOSE_RWIN;
	else if (strcmp(opt, "compose:menu") == 0)
		*flags |= TAM_KEYMAP_OPT_COMPOSE_MENU;
	else if (strcmp(opt, "compose:caps") == 0)
		*flags |= TAM_KEYMAP_OPT_COMPOSE_CAPS;
	else if (strcmp(opt, "caps:ctrl_modifier") == 0 ||
	         strcmp(opt, "ctrl:nocaps") == 0)
		*flags |= TAM_KEYMAP_OPT_CAPS_CTRL;
	else if (strcmp(opt, "caps:escape") == 0)
		*flags |= TAM_KEYMAP_OPT_CAPS_ESCAPE;
	else if (strcmp(opt, "caps:swapescape") == 0)
		*flags |= TAM_KEYMAP_OPT_CAPS_SWAPESCAPE;
	else if (strcmp(opt, "caps:none") == 0)
		*flags |= TAM_KEYMAP_OPT_CAPS_NONE;
	else if (strcmp(opt, "grp:alt_shift_toggle") == 0)
		*flags |= TAM_KEYMAP_OPT_GRP_ALT_SHIFT;
	else if (strcmp(opt, "grp:ctrl_shift_toggle") == 0)
		*flags |= TAM_KEYMAP_OPT_GRP_CTRL_SHIFT;
	else if (strcmp(opt, "grp:caps_toggle") == 0)
		*flags |= TAM_KEYMAP_OPT_GRP_CAPS;
	else if (strcmp(opt, "grp:win_space_toggle") == 0)
		*flags |= TAM_KEYMAP_OPT_GRP_WIN_SPACE;
	else if (strcmp(opt, "shift:both_capslock_cancel") == 0)
		*flags |= TAM_KEYMAP_OPT_SHIFT_BOTH_CAPS;
	else
		return -1;
	return 0;
}

enum tam_keymap_result tam_keymap_compile(struct tam_keymap *out,
	const struct tam_keymap_spec *spec, struct tam_keymap_error *err)
{
	if (out == NULL) {
		tam_km_set_err(err, TAM_KEYMAP_INVALID, "null output keymap");
		return TAM_KEYMAP_INVALID;
	}
	memset(out, 0, sizeof(*out));
	if (err != NULL) {
		err->code = TAM_KEYMAP_OK;
		err->message[0] = '\0';
	}

	const char *layouts_str = (spec && spec->layouts && spec->layouts[0])
		? spec->layouts : "us";
	const char *variants_str = (spec && spec->variants) ? spec->variants : "";
	const char *options_str = (spec && spec->options) ? spec->options : "";

	size_t ngroups = count_csv_items(layouts_str);
	if (ngroups == 0)
		ngroups = 1;
	if (ngroups > TAM_KEYMAP_MAX_GROUPS) {
		tam_km_set_err(err, TAM_KEYMAP_INVALID,
			"too many keyboard layouts (max 4)");
		return TAM_KEYMAP_INVALID;
	}

	for (size_t g = 0; g < ngroups; g++) {
		char lay[32];
		char var[32];
		split_csv_item(layouts_str, g, lay, sizeof(lay));
		split_csv_item(variants_str, g, var, sizeof(var));
		if (lay[0] == '\0')
			snprintf(lay, sizeof(lay), "us");

		int idx = -1;
		if (var[0] != '\0') {
			/* Try "<layout>-<variant>" first (e.g. "us" + "intl" -> "us-intl"),
			 * then "<variant>" alone (e.g. "us" + "dvorak" -> "dvorak"). */
			char combined[64];
			snprintf(combined, sizeof(combined), "%s-%s", lay, var);
			idx = find_layout_idx(combined);
			if (idx < 0)
				idx = find_layout_idx(var);
		} else {
			idx = find_layout_idx(lay);
		}
		if (idx < 0) {
			char msg[160];
			if (var[0] != '\0')
				snprintf(msg, sizeof(msg),
					"unknown compiled layout '%s(%s)'", lay, var);
			else
				snprintf(msg, sizeof(msg),
					"unknown compiled layout '%s'", lay);
			tam_km_set_err(err, TAM_KEYMAP_UNKNOWN_LAYOUT, msg);
			return TAM_KEYMAP_UNKNOWN_LAYOUT;
		}
		out->group_layout_idx[g] = (uint32_t)idx;
		snprintf(out->group_names[g], sizeof(out->group_names[g]),
			"%s", tam_km_layouts[idx].name);
	}
	out->group_count = (uint32_t)ngroups;

	size_t nopts = count_csv_items(options_str);
	for (size_t i = 0; i < nopts; i++) {
		char opt[64];
		split_csv_item(options_str, i, opt, sizeof(opt));
		if (opt[0] == '\0')
			continue;
		if (parse_option(opt, &out->options) != 0) {
			char msg[160];
			snprintf(msg, sizeof(msg), "unknown keymap option '%s'", opt);
			tam_km_set_err(err, TAM_KEYMAP_UNKNOWN_OPTION, msg);
			return TAM_KEYMAP_UNKNOWN_OPTION;
		}
	}

	return TAM_KEYMAP_OK;
}

uint32_t tam_keymap_num_groups(const struct tam_keymap *km)
{
	return km ? km->group_count : 0u;
}

const char *tam_keymap_group_name(const struct tam_keymap *km, uint32_t group)
{
	if (km == NULL || km->group_count == 0)
		return "";
	if (group >= km->group_count)
		group = 0;
	return km->group_names[group];
}

tam_keysym_t tam_km_special_sym(const struct tam_keymap *km, uint32_t group,
	uint32_t evdev_code, uint32_t level)
{
	uint32_t opts = km ? km->options : 0u;
	bool has_altgr = false;
	if (km && km->group_count > 0) {
		uint32_t g = group < km->group_count ? group : 0u;
		uint32_t li = km->group_layout_idx[g];
		if (li < tam_km_layout_count)
			has_altgr = tam_km_layouts[li].has_altgr;
	}

	switch (evdev_code) {
	case TAM_EV_ESC:
		if (opts & TAM_KEYMAP_OPT_CAPS_SWAPESCAPE)
			return TAM_KEYSYM_Caps_Lock;
		return TAM_KEYSYM_Escape;
	case TAM_EV_BACKSPACE: return TAM_KEYSYM_BackSpace;
	case TAM_EV_TAB:
		return (level == 1u) ? TAM_KEYSYM_ISO_Left_Tab : TAM_KEYSYM_Tab;
	case TAM_EV_ENTER:     return TAM_KEYSYM_Return;
	case TAM_EV_LEFTCTRL:  return TAM_KEYSYM_Control_L;
	case TAM_EV_RIGHTCTRL: return TAM_KEYSYM_Control_R;
	case TAM_EV_LEFTSHIFT: return TAM_KEYSYM_Shift_L;
	case TAM_EV_RIGHTSHIFT: return TAM_KEYSYM_Shift_R;
	case TAM_EV_LEFTALT:   return TAM_KEYSYM_Alt_L;
	case TAM_EV_RIGHTALT:
		if (opts & TAM_KEYMAP_OPT_COMPOSE_RALT)
			return TAM_KEYSYM_Multi_key;
		return has_altgr ? TAM_KEYSYM_ISO_Level3_Shift : TAM_KEYSYM_Alt_R;
	case TAM_EV_CAPSLOCK:
		if (opts & TAM_KEYMAP_OPT_COMPOSE_CAPS)
			return TAM_KEYSYM_Multi_key;
		if (opts & TAM_KEYMAP_OPT_CAPS_CTRL)
			return TAM_KEYSYM_Control_L;
		if (opts & (TAM_KEYMAP_OPT_CAPS_ESCAPE | TAM_KEYMAP_OPT_CAPS_SWAPESCAPE))
			return TAM_KEYSYM_Escape;
		if (opts & TAM_KEYMAP_OPT_CAPS_NONE)
			return TAM_KEYSYM_NO_SYMBOL;
		if (opts & TAM_KEYMAP_OPT_GRP_CAPS)
			return TAM_KEYSYM_ISO_Next_Group;
		return TAM_KEYSYM_Caps_Lock;
	case TAM_EV_LEFTMETA:
		if (opts & TAM_KEYMAP_OPT_COMPOSE_LWIN)
			return TAM_KEYSYM_Multi_key;
		return TAM_KEYSYM_Super_L;
	case TAM_EV_RIGHTMETA:
		if (opts & TAM_KEYMAP_OPT_COMPOSE_RWIN)
			return TAM_KEYSYM_Multi_key;
		return TAM_KEYSYM_Super_R;
	case TAM_EV_COMPOSE:
		if (opts & TAM_KEYMAP_OPT_COMPOSE_MENU)
			return TAM_KEYSYM_Multi_key;
		return TAM_KEYSYM_Menu;
	case TAM_EV_NUMLOCK:    return TAM_KEYSYM_Num_Lock;
	case TAM_EV_SCROLLLOCK: return TAM_KEYSYM_Scroll_Lock;
	case TAM_EV_SYSRQ:      return TAM_KEYSYM_Print;
	case TAM_EV_PAUSE:      return TAM_KEYSYM_Pause;
	case TAM_EV_HOME:       return TAM_KEYSYM_Home;
	case TAM_EV_UP:         return TAM_KEYSYM_Up;
	case TAM_EV_PAGEUP:     return TAM_KEYSYM_Prior;
	case TAM_EV_LEFT:       return TAM_KEYSYM_Left;
	case TAM_EV_RIGHT:      return TAM_KEYSYM_Right;
	case TAM_EV_END:        return TAM_KEYSYM_End;
	case TAM_EV_DOWN:       return TAM_KEYSYM_Down;
	case TAM_EV_PAGEDOWN:   return TAM_KEYSYM_Next;
	case TAM_EV_INSERT:     return TAM_KEYSYM_Insert;
	case TAM_EV_DELETE:     return TAM_KEYSYM_Delete;

	/* Keypad */
	case TAM_EV_KPSLASH:    return TAM_KEYSYM_KP_Divide;
	case TAM_EV_KPASTERISK: return TAM_KEYSYM_KP_Multiply;
	case TAM_EV_KPMINUS:    return TAM_KEYSYM_KP_Subtract;
	case TAM_EV_KPPLUS:     return TAM_KEYSYM_KP_Add;
	case TAM_EV_KPENTER:    return TAM_KEYSYM_KP_Enter;
	case TAM_EV_KP7: return (level == 1u) ? TAM_KEYSYM_KP_7 : TAM_KEYSYM_KP_Home;
	case TAM_EV_KP8: return (level == 1u) ? TAM_KEYSYM_KP_8 : TAM_KEYSYM_KP_Up;
	case TAM_EV_KP9: return (level == 1u) ? TAM_KEYSYM_KP_9 : TAM_KEYSYM_KP_Prior;
	case TAM_EV_KP4: return (level == 1u) ? TAM_KEYSYM_KP_4 : TAM_KEYSYM_KP_Left;
	case TAM_EV_KP5: return (level == 1u) ? TAM_KEYSYM_KP_5 : TAM_KEYSYM_KP_Begin;
	case TAM_EV_KP6: return (level == 1u) ? TAM_KEYSYM_KP_6 : TAM_KEYSYM_KP_Right;
	case TAM_EV_KP1: return (level == 1u) ? TAM_KEYSYM_KP_1 : TAM_KEYSYM_KP_End;
	case TAM_EV_KP2: return (level == 1u) ? TAM_KEYSYM_KP_2 : TAM_KEYSYM_KP_Down;
	case TAM_EV_KP3: return (level == 1u) ? TAM_KEYSYM_KP_3 : TAM_KEYSYM_KP_Next;
	case TAM_EV_KP0: return (level == 1u) ? TAM_KEYSYM_KP_0 : TAM_KEYSYM_KP_Insert;
	case TAM_EV_KPDOT:
		return (level == 1u) ? TAM_KEYSYM_KP_Decimal : TAM_KEYSYM_KP_Delete;

	/* Media / laptop keys */
	case TAM_EV_MUTE:            return TAM_KEYSYM_XF86AudioMute;
	case TAM_EV_VOLUMEDOWN:      return TAM_KEYSYM_XF86AudioLowerVolume;
	case TAM_EV_VOLUMEUP:        return TAM_KEYSYM_XF86AudioRaiseVolume;
	case TAM_EV_POWER:           return TAM_KEYSYM_XF86PowerOff;
	case TAM_EV_CALC:            return TAM_KEYSYM_XF86Calculator;
	case TAM_EV_EJECTCD:
	case TAM_EV_EJECTCLOSECD:    return TAM_KEYSYM_XF86Eject;
	case TAM_EV_NEXTSONG:        return TAM_KEYSYM_XF86AudioNext;
	case TAM_EV_PLAYPAUSE:
		return (level == 1u) ? TAM_KEYSYM_XF86AudioPause : TAM_KEYSYM_XF86AudioPlay;
	case TAM_EV_PREVIOUSSONG:    return TAM_KEYSYM_XF86AudioPrev;
	case TAM_EV_STOPCD:
		return (level == 1u) ? TAM_KEYSYM_XF86Eject : TAM_KEYSYM_XF86AudioStop;
	case TAM_EV_PLAYCD:          return TAM_KEYSYM_XF86AudioPlay;
	case TAM_EV_PAUSECD:         return TAM_KEYSYM_XF86AudioPause;
	case TAM_EV_BRIGHTNESSDOWN:  return TAM_KEYSYM_XF86MonBrightnessDown;
	case TAM_EV_BRIGHTNESSUP:    return TAM_KEYSYM_XF86MonBrightnessUp;
	case TAM_EV_KBDILLUMTOGGLE:  return TAM_KEYSYM_XF86KbdLightOnOff;
	case TAM_EV_KBDILLUMDOWN:    return TAM_KEYSYM_XF86KbdBrightnessDown;
	case TAM_EV_KBDILLUMUP:      return TAM_KEYSYM_XF86KbdBrightnessUp;
	case TAM_EV_MICMUTE:         return TAM_KEYSYM_XF86AudioMicMute;
	case TAM_EV_TOUCHPAD_TOGGLE: return TAM_KEYSYM_XF86TouchpadToggle;
	case TAM_EV_TOUCHPAD_ON:     return TAM_KEYSYM_XF86TouchpadOn;
	case TAM_EV_TOUCHPAD_OFF:    return TAM_KEYSYM_XF86TouchpadOff;
	default:
		break;
	}

	/* Function keys F1..F24 */
	if (evdev_code >= TAM_EV_F1 && evdev_code <= TAM_EV_F10)
		return TAM_KEYSYM_F1 + (evdev_code - TAM_EV_F1);
	if (evdev_code == TAM_EV_F11)
		return TAM_KEYSYM_F11;
	if (evdev_code == TAM_EV_F12)
		return TAM_KEYSYM_F12;
	if (evdev_code >= TAM_EV_F13 && evdev_code <= TAM_EV_F24)
		return (TAM_KEYSYM_F12 + 1u) + (evdev_code - TAM_EV_F13);

	return TAM_KEYSYM_NO_SYMBOL;
}

tam_keysym_t tam_keymap_key_sym_by_level(const struct tam_keymap *km,
	uint32_t evdev_code, uint32_t group, uint32_t level)
{
	if (km == NULL || km->group_count == 0 || level >= 4u)
		return TAM_KEYSYM_NO_SYMBOL;

	tam_keysym_t special = tam_km_special_sym(km, group, evdev_code, level);
	if (special != TAM_KEYSYM_NO_SYMBOL)
		return special;

	/* CAPSLOCK with caps:none is explicitly unmapped */
	if (evdev_code == TAM_EV_CAPSLOCK && (km->options & TAM_KEYMAP_OPT_CAPS_NONE))
		return TAM_KEYSYM_NO_SYMBOL;

	if (evdev_code >= TAM_KM_LAYOUT_KEYS)
		return TAM_KEYSYM_NO_SYMBOL;

	uint32_t g = group < km->group_count ? group : 0u;
	uint32_t li = km->group_layout_idx[g];
	if (li >= tam_km_layout_count)
		return TAM_KEYSYM_NO_SYMBOL;

	uint32_t raw = tam_km_layouts[li].map[evdev_code][level];
	return tam_km_entry_to_sym(raw);
}

uint32_t tam_keymap_find_keycode(const struct tam_keymap *km, uint32_t group,
	tam_keysym_t sym)
{
	if (km == NULL || km->group_count == 0 || sym == TAM_KEYSYM_NO_SYMBOL)
		return 0u;
	tam_keysym_t want = tam_keysym_to_lower(sym);

	for (uint32_t code = 1u; code < TAM_KEYMAP_EVDEV_MAX; code++) {
		tam_keysym_t s = tam_keymap_key_sym_by_level(km, code, group, 0u);
		if (s != TAM_KEYSYM_NO_SYMBOL && tam_keysym_to_lower(s) == want)
			return code;
	}
	return 0u;
}
