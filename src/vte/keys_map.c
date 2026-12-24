/* Keyboard state and compiled-in layout lookup.
 *
 * The compositor also sends an XKB keymap, but this code does not read it:
 * the evdev code is the ground truth, and the layout is ours. Held
 * modifiers are tracked from our own key events; lock states come from
 * the compositor's modifier event (see keys.h). */
#include "tam_vte_keys.h"

#include <string.h>

static bool is_caps_pair(uint32_t lo, uint32_t hi)
{
	if (lo >= 'a' && lo <= 'z' && hi == lo - 32u)
		return true;
	if (((lo >= 0x00e0u && lo <= 0x00f6u) ||
	     (lo >= 0x00f8u && lo <= 0x00feu)) &&
	    hi == lo - 0x20u)
		return true;
	if (lo == 0x0153u && hi == 0x0152u) /* œ / Œ */
		return true;
	return false;
}

const struct tam_vte_layout *tam_vte_layout_default(void)
{
	return &tam_vte_layouts[0];
}

const struct tam_vte_layout *tam_vte_layout_find(const char *name)
{
	if (name == NULL || name[0] == '\0')
		return NULL;
	for (size_t i = 0; i < tam_vte_layout_count_val; i++) {
		if (strcmp(tam_vte_layouts[i].name, name) == 0)
			return &tam_vte_layouts[i];
	}
	return NULL;
}

size_t tam_vte_layout_count(void)
{
	return tam_vte_layout_count_val;
}

const struct tam_vte_layout *tam_vte_layout_at(size_t index)
{
	if (index >= tam_vte_layout_count_val)
		return NULL;
	return &tam_vte_layouts[index];
}

const char *tam_vte_dead_key_name(uint32_t sym)
{
	if ((sym & TAM_VTE_KEY_DEAD_BIT) == 0)
		return NULL;
	switch (sym & ~TAM_VTE_KEY_DEAD_BIT) {
	case TAM_VTE_DEAD_ACUTE:      return "dead_acute";
	case TAM_VTE_DEAD_GRAVE:      return "dead_grave";
	case TAM_VTE_DEAD_CIRCUMFLEX: return "dead_circumflex";
	case TAM_VTE_DEAD_TILDE:      return "dead_tilde";
	case TAM_VTE_DEAD_DIAERESIS:  return "dead_diaeresis";
	case TAM_VTE_DEAD_CEDILLA:    return "dead_cedilla";
	case TAM_VTE_DEAD_RING:       return "dead_ring";
	default:                 return NULL;
	}
}

void tam_vte_kbd_init(struct tam_vte_kbd *k)
{
	memset(k, 0, sizeof(*k));
	k->layout = tam_vte_layout_default();
}

void tam_vte_kbd_set_layout(struct tam_vte_kbd *k, const struct tam_vte_layout *layout)
{
	k->layout = layout != NULL ? layout : tam_vte_layout_default();
}

void tam_vte_kbd_key(struct tam_vte_kbd *k, uint32_t code, bool pressed)
{
	if (code >= TAM_VTE_KEY_COUNT)
		return;
	if (pressed)
		k->down[code / 8] |= (uint8_t)(1u << (code % 8));
	else
		k->down[code / 8] &= (uint8_t)~(1u << (code % 8));
}

void tam_vte_kbd_enter(struct tam_vte_kbd *k, const uint32_t *codes, size_t n)
{
	memset(k->down, 0, sizeof(k->down));
	k->depressed = 0;
	k->have_mods = false;
	for (size_t i = 0; i < n; i++)
		tam_vte_kbd_key(k, codes[i], true);
}

void tam_vte_kbd_leave(struct tam_vte_kbd *k)
{
	memset(k->down, 0, sizeof(k->down));
	k->depressed = 0;
	k->have_mods = false;
}

void tam_vte_kbd_modifiers(struct tam_vte_kbd *k, uint32_t depressed, uint32_t locked)
{
	k->depressed = depressed;
	k->have_mods = true;
	tam_vte_kbd_locks(k, locked);
}

void tam_vte_kbd_locks(struct tam_vte_kbd *k, uint32_t locked)
{
	k->caps = (locked & TAM_VTE_XKB_LOCK) != 0;
	k->num = (locked & TAM_VTE_XKB_MOD2) != 0;
}

static bool held(const struct tam_vte_kbd *k, uint32_t code)
{
	return (k->down[code / 8] >> (code % 8)) & 1u;
}

unsigned tam_vte_kbd_mods(const struct tam_vte_kbd *k)
{
	unsigned m = 0;
	bool has_altgr = k->layout != NULL && k->layout->has_altgr;
	if (k->have_mods) {
		if (k->depressed & TAM_VTE_XKB_SHIFT)
			m |= TAM_VTE_MOD_SHIFT;
		if (k->depressed & TAM_VTE_XKB_CTRL)
			m |= TAM_VTE_MOD_CTRL;
		if (k->depressed & TAM_VTE_XKB_MOD4)
			m |= TAM_VTE_MOD_META;
		/* Right Alt can stand in for AltGr when the compositor reports Alt.
		 * A held key alone must not override a synthetic modifier mask. */
		if (has_altgr &&
		    ((k->depressed & TAM_VTE_XKB_MOD5) ||
		     ((k->depressed & TAM_VTE_XKB_MOD1) && held(k, TAM_VTE_KEY_RIGHTALT)))) {
			m |= TAM_VTE_MOD_ALTGR;
			if ((k->depressed & TAM_VTE_XKB_MOD1) &&
			    (!held(k, TAM_VTE_KEY_RIGHTALT) || held(k, TAM_VTE_KEY_LEFTALT)))
				m |= TAM_VTE_MOD_ALT;
		} else if (k->depressed & TAM_VTE_XKB_MOD1) {
			m |= TAM_VTE_MOD_ALT;
		}
		return m;
	}
	if (held(k, TAM_VTE_KEY_LEFTSHIFT) || held(k, TAM_VTE_KEY_RIGHTSHIFT))
		m |= TAM_VTE_MOD_SHIFT;
	if (held(k, TAM_VTE_KEY_LEFTALT))
		m |= TAM_VTE_MOD_ALT;
	if (held(k, TAM_VTE_KEY_RIGHTALT))
		m |= has_altgr ? TAM_VTE_MOD_ALTGR : TAM_VTE_MOD_ALT;
	if (held(k, TAM_VTE_KEY_LEFTCTRL) || held(k, TAM_VTE_KEY_RIGHTCTRL))
		m |= TAM_VTE_MOD_CTRL;
	if (held(k, TAM_VTE_KEY_LEFTMETA) || held(k, TAM_VTE_KEY_RIGHTMETA))
		m |= TAM_VTE_MOD_META;
	return m;
}

bool tam_vte_key_is_modifier(uint32_t code)
{
	switch (code) {
	case TAM_VTE_KEY_LEFTSHIFT: case TAM_VTE_KEY_RIGHTSHIFT:
	case TAM_VTE_KEY_LEFTCTRL: case TAM_VTE_KEY_RIGHTCTRL:
	case TAM_VTE_KEY_LEFTALT: case TAM_VTE_KEY_RIGHTALT:
	case TAM_VTE_KEY_LEFTMETA: case TAM_VTE_KEY_RIGHTMETA:
	case TAM_VTE_KEY_CAPSLOCK: case TAM_VTE_KEY_NUMLOCK: case TAM_VTE_KEY_SCROLLLOCK:
		return true;
	default:
		return false;
	}
}

uint32_t tam_vte_layout_lookup(const struct tam_vte_layout *layout, uint32_t code,
	unsigned mods, bool caps)
{
	if (code >= TAM_VTE_KEY_COUNT)
		return 0;
	const struct tam_vte_layout *l = layout != NULL ? layout : tam_vte_layout_default();
	unsigned base = (mods & TAM_VTE_MOD_ALTGR) ? 2u : 0u;
	bool shift = (mods & TAM_VTE_MOD_SHIFT) != 0;
	uint32_t lo = l->map[code][base];
	uint32_t hi = l->map[code][base + 1u];
	if (caps && is_caps_pair(lo, hi))
		shift = !shift;
	return shift ? hi : lo;
}

uint32_t tam_vte_keymap_us(uint32_t code, bool shift, bool caps)
{
	return tam_vte_layout_lookup(tam_vte_layout_default(), code,
		shift ? TAM_VTE_MOD_SHIFT : 0u, caps);
}
