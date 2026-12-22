/* SPDX-License-Identifier: GPL-3.0-or-later */
/* XKB-compatible modifier, latch, lock, group, and LED state machine.
 * Pure, zero heap allocations, stack-safe. */
#include "tam_keymap_internal.h"

#include <string.h>

static void set_down(struct tam_keymap_state *st, uint32_t code, bool pressed)
{
	if (code >= 256u)
		return;
	uint32_t w = code / 64u;
	uint64_t m = UINT64_C(1) << (code % 64u);
	if (pressed)
		st->down[w] |= m;
	else
		st->down[w] &= ~m;
}

static bool is_down(const struct tam_keymap_state *st, uint32_t code)
{
	if (code >= 256u)
		return false;
	return ((st->down[code / 64u] >> (code % 64u)) & UINT64_C(1)) != 0u;
}

static uint32_t compute_leds(uint32_t locked)
{
	uint32_t leds = 0u;
	if (locked & TAM_KEYMAP_MOD_MOD2)
		leds |= TAM_KEYMAP_LED_NUM;
	if (locked & TAM_KEYMAP_MOD_LOCK)
		leds |= TAM_KEYMAP_LED_CAPS;
	return leds;
}

/* Recompute depressed modifier bitmask from the held physical keys under `km`. */
static uint32_t recompute_depressed(const struct tam_keymap_state *st,
	const struct tam_keymap *km)
{
	uint32_t dep = 0u;
	uint32_t g = (km && km->group_count > 0 && st->group < km->group_count)
		? st->group : 0u;

	static const uint32_t mod_candidates[] = {
		TAM_EV_LEFTSHIFT, TAM_EV_RIGHTSHIFT,
		TAM_EV_LEFTCTRL,  TAM_EV_RIGHTCTRL,
		TAM_EV_LEFTALT,   TAM_EV_RIGHTALT,
		TAM_EV_LEFTMETA,  TAM_EV_RIGHTMETA,
		TAM_EV_CAPSLOCK,
	};

	for (size_t i = 0; i < sizeof(mod_candidates) / sizeof(mod_candidates[0]); i++) {
		uint32_t code = mod_candidates[i];
		if (!is_down(st, code))
			continue;
		tam_keysym_t sym = tam_km_special_sym(km, g, code, 0u);
		switch (sym) {
		case TAM_KEYSYM_Shift_L:
		case TAM_KEYSYM_Shift_R:
			dep |= TAM_KEYMAP_MOD_SHIFT;
			break;
		case TAM_KEYSYM_Control_L:
		case TAM_KEYSYM_Control_R:
			dep |= TAM_KEYMAP_MOD_CTRL;
			break;
		case TAM_KEYSYM_Alt_L:
		case TAM_KEYSYM_Alt_R:
			dep |= TAM_KEYMAP_MOD_MOD1;
			break;
		case TAM_KEYSYM_Super_L:
		case TAM_KEYSYM_Super_R:
			dep |= TAM_KEYMAP_MOD_MOD4;
			break;
		case TAM_KEYSYM_ISO_Level3_Shift:
			dep |= TAM_KEYMAP_MOD_MOD5;
			break;
		default:
			break;
		}
	}
	return dep;
}

void tam_keymap_state_init(struct tam_keymap_state *st)
{
	if (st == NULL)
		return;
	memset(st, 0, sizeof(*st));
}

void tam_keymap_state_set_mask(struct tam_keymap_state *st,
	const struct tam_keymap *km, uint32_t depressed, uint32_t latched,
	uint32_t locked, uint32_t group)
{
	if (st == NULL)
		return;
	uint32_t ng = (km && km->group_count > 0) ? km->group_count : 1u;
	st->depressed = depressed;
	st->latched = latched;
	st->locked = locked;
	st->group = group % ng;
	st->leds = compute_leds(st->locked);
}

uint32_t tam_keymap_state_effective_mods(const struct tam_keymap_state *st)
{
	if (st == NULL)
		return 0u;
	return st->depressed | st->latched;
}

uint32_t tam_keymap_state_key(struct tam_keymap_state *st,
	const struct tam_keymap *km, uint32_t evdev_code, bool pressed)
{
	if (st == NULL || km == NULL || km->group_count == 0)
		return 0u;

	uint32_t prev_dep = st->depressed;
	uint32_t prev_lat = st->latched;
	uint32_t prev_loc = st->locked;
	uint32_t prev_grp = st->group;
	uint32_t prev_led = st->leds;

	set_down(st, evdev_code, pressed);

	tam_keysym_t sym = tam_km_special_sym(km, st->group, evdev_code, 0u);

	if (pressed) {
		if (sym == TAM_KEYSYM_Caps_Lock) {
			st->locked ^= TAM_KEYMAP_MOD_LOCK;
		} else if (sym == TAM_KEYSYM_Num_Lock) {
			st->locked ^= TAM_KEYMAP_MOD_MOD2;
		} else if (sym == TAM_KEYSYM_Scroll_Lock) {
			st->leds ^= TAM_KEYMAP_LED_SCROLL;
		} else if (sym == TAM_KEYSYM_ISO_Next_Group) {
			st->group = (st->group + 1u) % km->group_count;
		}

		/* Both Shifts turn Caps Lock on; one Shift alone turns it off. */
		if ((km->options & TAM_KEYMAP_OPT_SHIFT_BOTH_CAPS) &&
		    (evdev_code == TAM_EV_LEFTSHIFT || evdev_code == TAM_EV_RIGHTSHIFT)) {
			bool other = is_down(st, evdev_code == TAM_EV_LEFTSHIFT ?
				TAM_EV_RIGHTSHIFT : TAM_EV_LEFTSHIFT);
			if (other != ((st->locked & TAM_KEYMAP_MOD_LOCK) != 0u))
				st->locked ^= TAM_KEYMAP_MOD_LOCK;
		}

		/* Group-toggle chord options */
		if (km->group_count > 1u) {
			bool toggle = false;
			if ((km->options & TAM_KEYMAP_OPT_GRP_ALT_SHIFT) &&
			    ((evdev_code == TAM_EV_LEFTSHIFT || evdev_code == TAM_EV_RIGHTSHIFT) &&
			     (prev_dep & TAM_KEYMAP_MOD_MOD1)))
				toggle = true;
			if ((km->options & TAM_KEYMAP_OPT_GRP_ALT_SHIFT) &&
			    ((evdev_code == TAM_EV_LEFTALT || evdev_code == TAM_EV_RIGHTALT) &&
			     (prev_dep & TAM_KEYMAP_MOD_SHIFT)))
				toggle = true;
			if ((km->options & TAM_KEYMAP_OPT_GRP_CTRL_SHIFT) &&
			    ((evdev_code == TAM_EV_LEFTSHIFT || evdev_code == TAM_EV_RIGHTSHIFT) &&
			     (prev_dep & TAM_KEYMAP_MOD_CTRL)))
				toggle = true;
			if ((km->options & TAM_KEYMAP_OPT_GRP_CTRL_SHIFT) &&
			    ((evdev_code == TAM_EV_LEFTCTRL || evdev_code == TAM_EV_RIGHTCTRL) &&
			     (prev_dep & TAM_KEYMAP_MOD_SHIFT)))
				toggle = true;
			if ((km->options & TAM_KEYMAP_OPT_GRP_WIN_SPACE) &&
			    evdev_code == TAM_EV_SPACE &&
			    (prev_dep & TAM_KEYMAP_MOD_MOD4))
				toggle = true;
			if (toggle)
				st->group = (st->group + 1u) % km->group_count;
		}
	}

	st->depressed = recompute_depressed(st, km);

	/* Recompute Num/Caps LEDs from locked while preserving Scroll Lock bit. */
	uint32_t scroll = st->leds & TAM_KEYMAP_LED_SCROLL;
	st->leds = compute_leds(st->locked) | scroll;

	uint32_t changed = 0u;
	if (st->depressed != prev_dep)
		changed |= TAM_KEYMAP_CHG_DEPRESSED;
	if (st->latched != prev_lat)
		changed |= TAM_KEYMAP_CHG_LATCHED;
	if (st->locked != prev_loc)
		changed |= TAM_KEYMAP_CHG_LOCKED;
	if (st->group != prev_grp)
		changed |= TAM_KEYMAP_CHG_GROUP;
	if (st->leds != prev_led)
		changed |= TAM_KEYMAP_CHG_LEDS;
	return changed;
}

tam_keysym_t tam_keymap_state_key_sym(const struct tam_keymap_state *st,
	const struct tam_keymap *km, uint32_t evdev_code)
{
	if (st == NULL || km == NULL || km->group_count == 0)
		return TAM_KEYSYM_NO_SYMBOL;

	uint32_t eff = st->depressed | st->latched;
	bool shift = (eff & TAM_KEYMAP_MOD_SHIFT) != 0u;
	bool ctrl = (eff & TAM_KEYMAP_MOD_CTRL) != 0u;
	bool alt = (eff & TAM_KEYMAP_MOD_MOD1) != 0u;
	bool altgr = (eff & TAM_KEYMAP_MOD_MOD5) != 0u;
	bool caps = (st->locked & TAM_KEYMAP_MOD_LOCK) != 0u;
	bool num = (st->locked & TAM_KEYMAP_MOD_MOD2) != 0u;

	/* Ctrl+Alt+F1..F12 -> XF86Switch_VT_1..12 */
	if (ctrl && alt) {
		if (evdev_code >= TAM_EV_F1 && evdev_code <= TAM_EV_F10)
			return TAM_KEYSYM_XF86Switch_VT_1 + (evdev_code - TAM_EV_F1);
		if (evdev_code == TAM_EV_F11)
			return TAM_KEYSYM_XF86Switch_VT_1 + 10u;
		if (evdev_code == TAM_EV_F12)
			return TAM_KEYSYM_XF86Switch_VT_1 + 11u;
	}

	/* Keypad digits/decimal: NumLock XOR Shift selects numeric level 1 */
	if (evdev_code >= TAM_EV_KP7 && evdev_code <= TAM_EV_KPDOT &&
	    evdev_code != TAM_EV_KPMINUS && evdev_code != TAM_EV_KPPLUS) {
		uint32_t lvl = (num != shift) ? 1u : 0u;
		return tam_km_special_sym(km, st->group, evdev_code, lvl);
	}

	/* Tab + Shift -> ISO_Left_Tab; media Shift alternates */
	if (evdev_code == TAM_EV_TAB ||
	    evdev_code == TAM_EV_PLAYPAUSE ||
	    evdev_code == TAM_EV_STOPCD) {
		return tam_km_special_sym(km, st->group, evdev_code, shift ? 1u : 0u);
	}

	/* Other fixed/modifier/nav/function/media keys */
	tam_keysym_t special = tam_km_special_sym(km, st->group, evdev_code, 0u);
	if (special != TAM_KEYSYM_NO_SYMBOL)
		return special;

	if (evdev_code == TAM_EV_CAPSLOCK && (km->options & TAM_KEYMAP_OPT_CAPS_NONE))
		return TAM_KEYSYM_NO_SYMBOL;

	/* Character layout key */
	uint32_t g = st->group < km->group_count ? st->group : 0u;
	uint32_t li = km->group_layout_idx[g];
	if (li >= tam_km_layout_count || evdev_code >= TAM_KM_LAYOUT_KEYS)
		return TAM_KEYSYM_NO_SYMBOL;

	const struct tam_km_layout *l = &tam_km_layouts[li];
	uint32_t base = (altgr && l->has_altgr) ? 2u : 0u;
	tam_keysym_t lo = tam_km_entry_to_sym(l->map[evdev_code][base]);
	tam_keysym_t hi = tam_km_entry_to_sym(l->map[evdev_code][base + 1u]);

	/* If AltGr levels are unmapped on this key, fall back to base/Shift. */
	if (base == 2u && lo == TAM_KEYSYM_NO_SYMBOL && hi == TAM_KEYSYM_NO_SYMBOL) {
		lo = tam_km_entry_to_sym(l->map[evdev_code][0]);
		hi = tam_km_entry_to_sym(l->map[evdev_code][1]);
	}

	bool eff_shift = shift;
	if (caps && tam_km_is_caps_pair(lo, hi))
		eff_shift = !eff_shift;

	tam_keysym_t out = eff_shift ? hi : lo;
	if (out == TAM_KEYSYM_NO_SYMBOL)
		out = lo;
	return out;
}
