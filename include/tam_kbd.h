/* SPDX-License-Identifier: GPL-3.0-or-later */
/* A keyboard as a Wayland or console client sees it (libtam-keymap.a, not
 * frozen at 1.0): which keys are held, and what a key types.
 *
 * Keys are evdev codes. A symbol is a Unicode code point, or for a key that
 * types no character by itself TAM_KBD_DEAD_BIT | id. Zero means the key
 * types nothing. tam_keymap.h has the keymaps and Compose rules beneath. */
#ifndef TAM_KBD_H
#define TAM_KBD_H

#include "tam_key.h"
#include "tam_keymap.h"

#ifdef __cplusplus
extern "C" {
#endif

#define TAM_KBD_KEYS 128u /* codes the layouts cover */

/* Modifiers in effect, from tam_kbd_mods(). */
enum {
	TAM_KBD_SHIFT = 1,
	TAM_KBD_ALT = 2,
	TAM_KBD_CTRL = 4,
	TAM_KBD_META = 8,
	TAM_KBD_ALTGR = 16
};

#define TAM_KBD_DEAD_BIT 0x80000000u
#define TAM_KBD_COMPOSE (TAM_KBD_DEAD_BIT | 0u) /* the Compose key */

enum tam_kbd_dead {
	TAM_KBD_DEAD_ACUTE = 1,
	TAM_KBD_DEAD_GRAVE,
	TAM_KBD_DEAD_CIRCUMFLEX,
	TAM_KBD_DEAD_TILDE,
	TAM_KBD_DEAD_DIAERESIS,
	TAM_KBD_DEAD_CEDILLA,
	TAM_KBD_DEAD_RING,
	TAM_KBD_DEAD_COUNT
};

struct tam_kbd_layout {
	const char *name;
	bool has_altgr;
	/* Levels: [0]=base, [1]=Shift, [2]=AltGr, [3]=AltGr+Shift. */
	uint32_t map[TAM_KBD_KEYS][4];
};

/* The built-in layouts, constant data. US is first and is the default. */
const struct tam_kbd_layout *tam_kbd_layout_default(void);
const struct tam_kbd_layout *tam_kbd_layout_find(const char *name);
size_t tam_kbd_layout_count(void);
const struct tam_kbd_layout *tam_kbd_layout_at(size_t index);
/* The symbol for a key under mods (Shift, AltGr) and Caps Lock, which shifts
 * letters only. A NULL layout means US. */
uint32_t tam_kbd_layout_lookup(const struct tam_kbd_layout *layout,
	uint32_t code, unsigned mods, bool caps);

struct tam_kbd {
	uint8_t down[TAM_KBD_KEYS / 8];
	uint32_t depressed; /* TAM_KEYMAP_MOD_* from the compositor */
	bool have_mods;     /* depressed is valid */
	bool caps, num;
	const struct tam_kbd_layout *layout; /* of the active group */
	struct tam_keymap keymap; /* the session's; no groups: layout alone */
	uint32_t group;
	uint32_t serial; /* changes with the layout or group */
};

void tam_kbd_init(struct tam_kbd *k); /* US */
/* Use one layout and forget any session keymap. NULL means US. */
void tam_kbd_set_layout(struct tam_kbd *k, const struct tam_kbd_layout *layout);
/* The session keymap (NULL or empty: US) and its active group, as
 * wl_keyboard reports them. */
void tam_kbd_keymap(struct tam_kbd *k, const struct tam_keymap *km);
void tam_kbd_group(struct tam_kbd *k, uint32_t group);

void tam_kbd_key(struct tam_kbd *k, uint32_t code, bool pressed);
/* Focus arrives with the keys already held. */
void tam_kbd_enter(struct tam_kbd *k, const uint32_t *codes, size_t n);
void tam_kbd_leave(struct tam_kbd *k);
/* Modifier and lock states from wl_keyboard.modifiers (TAM_KEYMAP_MOD_*).
 * Without them the modifiers come from the keys held. */
void tam_kbd_modifiers(struct tam_kbd *k, uint32_t depressed, uint32_t locked);
/* Lock states alone; they change while another window has the keyboard. */
void tam_kbd_locks(struct tam_kbd *k, uint32_t locked);

unsigned tam_kbd_mods(const struct tam_kbd *k); /* TAM_KBD_* */
/* The symbol a key types now, keypad digits included when Num Lock is on. */
uint32_t tam_kbd_char(const struct tam_kbd *k, uint32_t code);

/* The key press as the event a terminal program gets (tam_key.h), so that a
 * window looks keys up in the same table (tam_tui_actions_press). Keys that a
 * terminal cannot tell apart, such as Tab and Ctrl+I, stay apart here. False
 * for a key that is no key press by itself: a modifier, a dead or Compose
 * key, one that types nothing, and anything with Meta, which belongs to the
 * compositor. */
bool tam_kbd_event(const struct tam_kbd *k, uint32_t code,
	tam_key_event_t *ev);

bool tam_kbd_is_modifier(uint32_t code);
/* "dead_acute" and so on, or NULL if sym is not a dead key. */
const char *tam_kbd_dead_name(uint32_t sym);

/* tam_compose_feed() for a symbol from this header. */
enum tam_compose_status tam_kbd_compose_feed(struct tam_compose *c,
	uint32_t sym, uint32_t *out_cp);

#ifdef __cplusplus
}
#endif

#endif
