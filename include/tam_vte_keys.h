/* From evdev key codes to the bytes a program reads: legacy xterm and
 * kitty keyboard protocol encoding, over the keyboard in tam_kbd.h.
 * arch/key-path.md describes the whole path. */
#ifndef TAM_VTE_KEYS_H
#define TAM_VTE_KEYS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "tam_kbd.h"

#include "tam_vte_evdev.h"

/* The keyboard itself is in tam_kbd.h. These are the names it had here, for
 * the terminals; new code uses the tam_kbd names. */
#define TAM_VTE_MOD_SHIFT TAM_KBD_SHIFT
#define TAM_VTE_MOD_ALT TAM_KBD_ALT
#define TAM_VTE_MOD_CTRL TAM_KBD_CTRL
#define TAM_VTE_MOD_META TAM_KBD_META
#define TAM_VTE_MOD_ALTGR TAM_KBD_ALTGR
#define TAM_VTE_XKB_SHIFT TAM_KEYMAP_MOD_SHIFT
#define TAM_VTE_XKB_LOCK TAM_KEYMAP_MOD_LOCK
#define TAM_VTE_XKB_CTRL TAM_KEYMAP_MOD_CTRL
#define TAM_VTE_XKB_MOD1 TAM_KEYMAP_MOD_MOD1
#define TAM_VTE_XKB_MOD2 TAM_KEYMAP_MOD_MOD2
#define TAM_VTE_XKB_MOD4 TAM_KEYMAP_MOD_MOD4
#define TAM_VTE_XKB_MOD5 TAM_KEYMAP_MOD_MOD5
#define TAM_VTE_KEY_DEAD_BIT TAM_KBD_DEAD_BIT
#define TAM_VTE_COMPOSE_START TAM_KBD_COMPOSE
#define TAM_VTE_DEAD_ACUTE TAM_KBD_DEAD_ACUTE
#define TAM_VTE_DEAD_GRAVE TAM_KBD_DEAD_GRAVE
#define TAM_VTE_DEAD_CIRCUMFLEX TAM_KBD_DEAD_CIRCUMFLEX
#define TAM_VTE_DEAD_TILDE TAM_KBD_DEAD_TILDE
#define TAM_VTE_DEAD_DIAERESIS TAM_KBD_DEAD_DIAERESIS
#define TAM_VTE_DEAD_CEDILLA TAM_KBD_DEAD_CEDILLA
#define TAM_VTE_DEAD_RING TAM_KBD_DEAD_RING
#define TAM_VTE_DEAD_COUNT TAM_KBD_DEAD_COUNT
#define tam_vte_layout tam_kbd_layout
#define tam_vte_layout_default tam_kbd_layout_default
#define tam_vte_layout_find tam_kbd_layout_find
#define tam_vte_layout_count tam_kbd_layout_count
#define tam_vte_layout_at tam_kbd_layout_at
#define tam_vte_layout_lookup tam_kbd_layout_lookup
#define tam_vte_kbd tam_kbd
#define tam_vte_kbd_init tam_kbd_init
#define tam_vte_kbd_set_layout tam_kbd_set_layout
#define tam_vte_kbd_key tam_kbd_key
#define tam_vte_kbd_enter tam_kbd_enter
#define tam_vte_kbd_leave tam_kbd_leave
#define tam_vte_kbd_modifiers tam_kbd_modifiers
#define tam_vte_kbd_locks tam_kbd_locks
#define tam_vte_kbd_mods tam_kbd_mods
#define tam_vte_key_is_modifier tam_kbd_is_modifier
#define tam_vte_dead_key_name tam_kbd_dead_name
#define tam_vte_compose tam_compose
#define tam_vte_compose_init tam_compose_init
#define tam_vte_compose_reset tam_compose_reset
#define tam_vte_compose_active tam_compose_active
#define tam_vte_compose_feed tam_kbd_compose_feed
#define tam_vte_compose_status tam_compose_status
#define TAM_VTE_COMPOSE_IDLE TAM_COMPOSE_IDLE
#define TAM_VTE_COMPOSE_PENDING TAM_COMPOSE_PENDING
#define TAM_VTE_COMPOSE_DONE TAM_COMPOSE_COMPLETED
#define TAM_VTE_COMPOSE_CANCELLED TAM_COMPOSE_CANCELLED

#define TAM_VTE_KEY_SEQ_MAX 64

enum {
	TAM_VTE_KITTY_DISAMBIGUATE = 1u << 0,
	TAM_VTE_KITTY_EVENTS       = 1u << 1,
	TAM_VTE_KITTY_ALTERNATE    = 1u << 2,
	TAM_VTE_KITTY_ALL_KEYS     = 1u << 3,
	TAM_VTE_KITTY_TEXT         = 1u << 4,
	TAM_VTE_KITTY_MASK         = 0x1fu
};

enum tam_vte_key_event {
	TAM_VTE_KEY_PRESS   = 1,
	TAM_VTE_KEY_REPEAT  = 2,
	TAM_VTE_KEY_RELEASE = 3
};

struct tam_vte_key_modes {
	bool app_cursor; /* DECCKM */
	bool app_keypad; /* DECKPAM */
	bool num_lock;
	bool caps_lock;
	unsigned kitty_flags; /* TAM_VTE_KITTY_* bitmask; 0 = legacy xterm */
	const struct tam_vte_layout *layout; /* NULL = default US layout */
};

/* Encode one Unicode scalar value as UTF-8 (1..4 bytes, 0 if invalid). */
size_t tam_vte_utf8_encode(uint32_t cp, char out[4]);

/* Encode a composed/dead-key Unicode character as PTY bytes. */
size_t tam_vte_key_encode_text(uint32_t cp, char out[TAM_VTE_KEY_SEQ_MAX]);

/* The bytes for one key event (press, repeat, or release). Returns their
 * count (0 when the key sends nothing). out has room for TAM_VTE_KEY_SEQ_MAX. */
size_t tam_vte_key_encode_event(uint32_t code, unsigned mods, enum tam_vte_key_event ev,
	const struct tam_vte_key_modes *m, char out[TAM_VTE_KEY_SEQ_MAX]);

/* The bytes for one key press. Returns their count (0 when the key sends
 * nothing). out has room for TAM_VTE_KEY_SEQ_MAX bytes. */
size_t tam_vte_key_encode(uint32_t code, unsigned mods,
	const struct tam_vte_key_modes *m, char out[TAM_VTE_KEY_SEQ_MAX]);

/* Linux evdev name ("KEY_A", "KEY_LEFTCTRL", ...) or NULL if unknown. */
const char *tam_vte_evdev_name(uint32_t code);

/* The character or dead-key symbol a key produces under the current layout,
 * modifiers, and locks (including keypad digits when Num Lock is on), or 0. */
uint32_t tam_vte_key_char(uint32_t code, unsigned mods,
	const struct tam_vte_key_modes *m);

/* Format one key-event trace line for --keys into buf (always NUL-terminated
 * when cap > 0). Returns the number of characters written (excluding NUL). */
size_t tam_vte_key_trace_format(char *buf, size_t cap, uint32_t code,
	unsigned mods, enum tam_vte_key_event ev, const struct tam_vte_key_modes *m,
	const char *pty_bytes, size_t pty_len, const char *note);

/* Format one input-method (text-input-v3) trace line for --keys. */
size_t tam_vte_key_trace_ime(char *buf, size_t cap, const char *kind,
	const char *text, size_t len, int32_t cursor_begin, int32_t cursor_end);

#endif
