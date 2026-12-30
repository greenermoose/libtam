/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Keys held, modifiers, and the symbol a key types.
 *
 * The evdev code and our own layout decide what a key types; the compositor
 * decides which layout and which modifiers and locks are in effect. */
#include "tam_keymap_internal.h"

#include <string.h>

const struct tam_kbd_layout *tam_kbd_layout_default(void)
{
	return &tam_km_layouts[0];
}

const struct tam_kbd_layout *tam_kbd_layout_find(const char *name)
{
	for (size_t i = 0; name != NULL && i < tam_km_layout_count; i++)
		if (strcmp(tam_km_layouts[i].name, name) == 0)
			return &tam_km_layouts[i];
	return NULL;
}

size_t tam_kbd_layout_count(void)
{
	return tam_km_layout_count;
}

const struct tam_kbd_layout *tam_kbd_layout_at(size_t index)
{
	return index < tam_km_layout_count ? &tam_km_layouts[index] : NULL;
}

/* lo and hi are the two cases of one letter, as code points. */
static bool caps_pair(uint32_t lo, uint32_t hi)
{
	return tam_km_is_caps_pair(tam_km_entry_to_sym(lo),
		tam_km_entry_to_sym(hi));
}

const char *tam_kbd_dead_name(uint32_t sym)
{
	if ((sym & TAM_KBD_DEAD_BIT) == 0)
		return NULL;
	switch (sym & ~TAM_KBD_DEAD_BIT) {
	case TAM_KBD_DEAD_ACUTE:      return "dead_acute";
	case TAM_KBD_DEAD_GRAVE:      return "dead_grave";
	case TAM_KBD_DEAD_CIRCUMFLEX: return "dead_circumflex";
	case TAM_KBD_DEAD_TILDE:      return "dead_tilde";
	case TAM_KBD_DEAD_DIAERESIS:  return "dead_diaeresis";
	case TAM_KBD_DEAD_CEDILLA:    return "dead_cedilla";
	case TAM_KBD_DEAD_RING:       return "dead_ring";
	default:                      return NULL;
	}
}

void tam_kbd_init(struct tam_kbd *k)
{
	memset(k, 0, sizeof(*k));
	k->layout = tam_kbd_layout_default();
}

void tam_kbd_set_layout(struct tam_kbd *k, const struct tam_kbd_layout *layout)
{
	k->layout = layout != NULL ? layout : tam_kbd_layout_default();
	memset(&k->keymap, 0, sizeof(k->keymap));
	k->group = 0;
	k->serial++;
}

/* The layout of the keymap's active group. */
static void follow_group(struct tam_kbd *k)
{
	const struct tam_kbd_layout *l = NULL;
	if (k->keymap.group_count != 0)
		l = tam_kbd_layout_find(tam_keymap_group_name(&k->keymap, k->group));
	k->layout = l != NULL ? l : tam_kbd_layout_default();
	k->serial++;
}

void tam_kbd_keymap(struct tam_kbd *k, const struct tam_keymap *km)
{
	static const struct tam_keymap none;
	if (km == NULL || km->group_count == 0)
		km = &none;
	if (memcmp(&k->keymap, km, sizeof(*km)) == 0)
		return;
	k->keymap = *km;
	follow_group(k);
}

void tam_kbd_group(struct tam_kbd *k, uint32_t group)
{
	if (k->group == group)
		return;
	k->group = group;
	if (k->keymap.group_count != 0)
		follow_group(k);
}

/* A key that a compose: option turned into the Compose key. */
static bool compose_key(const struct tam_kbd *k, uint32_t code)
{
	uint32_t group = k->group < k->keymap.group_count ? k->group : 0;
	return tam_keymap_key_sym_by_level(&k->keymap, code, group, 0) ==
		TAM_KEYSYM_Multi_key;
}

void tam_kbd_key(struct tam_kbd *k, uint32_t code, bool pressed)
{
	if (code >= TAM_KBD_KEYS)
		return;
	if (pressed)
		k->down[code / 8] |= (uint8_t)(1u << (code % 8));
	else
		k->down[code / 8] &= (uint8_t)~(1u << (code % 8));
}

void tam_kbd_enter(struct tam_kbd *k, const uint32_t *codes, size_t n)
{
	memset(k->down, 0, sizeof(k->down));
	k->depressed = 0;
	k->have_mods = false;
	for (size_t i = 0; i < n; i++)
		tam_kbd_key(k, codes[i], true);
}

void tam_kbd_leave(struct tam_kbd *k)
{
	memset(k->down, 0, sizeof(k->down));
	k->depressed = 0;
	k->have_mods = false;
}

void tam_kbd_modifiers(struct tam_kbd *k, uint32_t depressed, uint32_t locked)
{
	k->depressed = depressed;
	k->have_mods = true;
	tam_kbd_locks(k, locked);
}

void tam_kbd_locks(struct tam_kbd *k, uint32_t locked)
{
	k->caps = (locked & TAM_KEYMAP_MOD_LOCK) != 0;
	k->num = (locked & TAM_KEYMAP_MOD_MOD2) != 0;
}

static bool held(const struct tam_kbd *k, uint32_t code)
{
	return (k->down[code / 8] >> (code % 8)) & 1u;
}

unsigned tam_kbd_mods(const struct tam_kbd *k)
{
	unsigned m = 0;
	/* A Compose key is not a modifier. */
	bool ralt_composes = compose_key(k, TAM_EV_RIGHTALT);
	bool has_altgr = k->layout != NULL && k->layout->has_altgr && !ralt_composes;
	if (k->have_mods) {
		if (k->depressed & TAM_KEYMAP_MOD_SHIFT)
			m |= TAM_KBD_SHIFT;
		if (k->depressed & TAM_KEYMAP_MOD_CTRL)
			m |= TAM_KBD_CTRL;
		if (k->depressed & TAM_KEYMAP_MOD_MOD4)
			m |= TAM_KBD_META;
		/* Right Alt can stand in for AltGr when the compositor reports Alt.
		 * A held key alone must not override a synthetic modifier mask. */
		if (has_altgr &&
		    ((k->depressed & TAM_KEYMAP_MOD_MOD5) ||
		     ((k->depressed & TAM_KEYMAP_MOD_MOD1) && held(k, TAM_EV_RIGHTALT)))) {
			m |= TAM_KBD_ALTGR;
			if ((k->depressed & TAM_KEYMAP_MOD_MOD1) &&
			    (!held(k, TAM_EV_RIGHTALT) || held(k, TAM_EV_LEFTALT)))
				m |= TAM_KBD_ALT;
		} else if (k->depressed & TAM_KEYMAP_MOD_MOD1) {
			m |= TAM_KBD_ALT;
		}
		return m;
	}
	if (held(k, TAM_EV_LEFTSHIFT) || held(k, TAM_EV_RIGHTSHIFT))
		m |= TAM_KBD_SHIFT;
	if (held(k, TAM_EV_LEFTALT))
		m |= TAM_KBD_ALT;
	if (held(k, TAM_EV_RIGHTALT) && !ralt_composes)
		m |= has_altgr ? TAM_KBD_ALTGR : TAM_KBD_ALT;
	if (held(k, TAM_EV_LEFTCTRL) || held(k, TAM_EV_RIGHTCTRL))
		m |= TAM_KBD_CTRL;
	if ((held(k, TAM_EV_LEFTMETA) && !compose_key(k, TAM_EV_LEFTMETA)) ||
	    (held(k, TAM_EV_RIGHTMETA) && !compose_key(k, TAM_EV_RIGHTMETA)))
		m |= TAM_KBD_META;
	return m;
}

bool tam_kbd_is_modifier(uint32_t code)
{
	switch (code) {
	case TAM_EV_LEFTSHIFT: case TAM_EV_RIGHTSHIFT:
	case TAM_EV_LEFTCTRL: case TAM_EV_RIGHTCTRL:
	case TAM_EV_LEFTALT: case TAM_EV_RIGHTALT:
	case TAM_EV_LEFTMETA: case TAM_EV_RIGHTMETA:
	case TAM_EV_CAPSLOCK: case TAM_EV_NUMLOCK: case TAM_EV_SCROLLLOCK:
		return true;
	default:
		return false;
	}
}

uint32_t tam_kbd_layout_lookup(const struct tam_kbd_layout *layout, uint32_t code,
	unsigned mods, bool caps)
{
	if (code >= TAM_KBD_KEYS)
		return 0;
	const struct tam_kbd_layout *l = layout != NULL ? layout : tam_kbd_layout_default();
	unsigned base = (mods & TAM_KBD_ALTGR) ? 2u : 0u;
	bool shift = (mods & TAM_KBD_SHIFT) != 0;
	uint32_t lo = l->map[code][base];
	uint32_t hi = l->map[code][base + 1u];
	if (caps && caps_pair(lo, hi))
		shift = !shift;
	return shift ? hi : lo;
}

/* The keypad's digits and point type with Num Lock on (Shift inverts it, as
 * keypad_name below says); the layout tables hold only its operators. */
static uint32_t keypad_digit(uint32_t code)
{
	static const char digits[] = "789\0" "456\0" "1230.";
	if (code < TAM_EV_KP7 || code > TAM_EV_KPDOT)
		return 0;
	return (unsigned char)digits[code - TAM_EV_KP7];
}

static uint32_t keypad_char(const struct tam_kbd *k, uint32_t code)
{
	bool numeric = k->num != ((tam_kbd_mods(k) & TAM_KBD_SHIFT) != 0);
	return numeric ? keypad_digit(code) : 0;
}

uint32_t tam_kbd_char(const struct tam_kbd *k, uint32_t code)
{
	if (compose_key(k, code))
		return TAM_KBD_COMPOSE;
	uint32_t cp = keypad_char(k, code);
	return cp ? cp : tam_kbd_layout_lookup(k->layout, code, tam_kbd_mods(k), k->caps);
}

/* Keys that type no character, the keypad's second set included. */
static tam_key_type_t named_key(const struct tam_kbd *k, uint32_t code)
{
	if (code >= TAM_EV_F1 && code <= TAM_EV_F10)
		return (tam_key_type_t)(TAM_KEY_F1 + (code - TAM_EV_F1));
	switch (code) {
	case TAM_EV_F11: return TAM_KEY_F11;
	case TAM_EV_F12: return TAM_KEY_F12;
	case TAM_EV_ENTER: case TAM_EV_KPENTER: return TAM_KEY_ENTER;
	case TAM_EV_TAB: return TAM_KEY_TAB;
	case TAM_EV_BACKSPACE: return TAM_KEY_BACKSPACE;
	case TAM_EV_ESC: return TAM_KEY_ESC;
	case TAM_EV_UP: return TAM_KEY_UP;
	case TAM_EV_DOWN: return TAM_KEY_DOWN;
	case TAM_EV_LEFT: return TAM_KEY_LEFT;
	case TAM_EV_RIGHT: return TAM_KEY_RIGHT;
	case TAM_EV_HOME: return TAM_KEY_HOME;
	case TAM_EV_END: return TAM_KEY_END;
	case TAM_EV_PAGEUP: return TAM_KEY_PAGE_UP;
	case TAM_EV_PAGEDOWN: return TAM_KEY_PAGE_DOWN;
	case TAM_EV_INSERT: return TAM_KEY_INSERT;
	case TAM_EV_DELETE: return TAM_KEY_DELETE;
	default: break;
	}
	if (k->num)
		return TAM_KEY_NONE;
	switch (code) {
	case TAM_EV_KP8: return TAM_KEY_UP;
	case TAM_EV_KP2: return TAM_KEY_DOWN;
	case TAM_EV_KP4: return TAM_KEY_LEFT;
	case TAM_EV_KP6: return TAM_KEY_RIGHT;
	case TAM_EV_KP7: return TAM_KEY_HOME;
	case TAM_EV_KP1: return TAM_KEY_END;
	case TAM_EV_KP9: return TAM_KEY_PAGE_UP;
	case TAM_EV_KP3: return TAM_KEY_PAGE_DOWN;
	case TAM_EV_KP0: return TAM_KEY_INSERT;
	case TAM_EV_KPDOT: return TAM_KEY_DELETE;
	default: return TAM_KEY_NONE;
	}
}

bool tam_kbd_event(const struct tam_kbd *k, uint32_t code, tam_key_event_t *ev)
{
	unsigned held = tam_kbd_mods(k);
	memset(ev, 0, sizeof(*ev));
	if ((held & TAM_KBD_META) != 0 || tam_kbd_is_modifier(code) ||
	    compose_key(k, code))
		return false;
	unsigned shift = (held & TAM_KBD_SHIFT) != 0 ? TAM_MOD_SHIFT : 0;
	unsigned mods = ((held & TAM_KBD_CTRL) != 0 ? TAM_MOD_CTRL : 0) |
		((held & TAM_KBD_ALT) != 0 ? TAM_MOD_ALT : 0);
	tam_key_type_t named = named_key(k, code);
	if (named != TAM_KEY_NONE) {
		ev->type = named;
		ev->mods = mods | shift;
		return true;
	}
	/* Num Lock alone picks between digits and cursor keys, as it does in the
	 * terminal, so that Shift can select with the keypad's arrows. */
	uint32_t cp = k->num ? keypad_digit(code) : 0;
	if (cp == 0)
		cp = tam_kbd_layout_lookup(k->layout, code, held, k->caps);
	if (cp == 0 || (cp & TAM_KBD_DEAD_BIT) != 0)
		return false;
	/* As tam_key_name_parse has it: with Ctrl a letter is small and Shift is
	 * written out. Otherwise the character says that Shift was held. */
	if ((mods & TAM_MOD_CTRL) != 0) {
		if (cp >= 'A' && cp <= 'Z')
			cp += 'a' - 'A';
		if (cp >= 'a' && cp <= 'z')
			mods |= shift;
	}
	ev->type = TAM_KEY_CHAR;
	ev->codepoint = cp;
	ev->mods = mods;
	return true;
}
