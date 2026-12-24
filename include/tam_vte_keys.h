/* From evdev key codes to the bytes a program reads: our own keyboard
 * state, compiled-in layouts (with AltGr, dead keys, and compose), and
 * legacy xterm + kitty keyboard protocol encoding.
 * arch/key-path.md describes the whole path. */
#ifndef TAM_VTE_KEYS_H
#define TAM_VTE_KEYS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <tam_keymap.h>

#include "tam_vte_evdev.h"

enum {
	TAM_VTE_MOD_SHIFT = 1,
	TAM_VTE_MOD_ALT = 2,
	TAM_VTE_MOD_CTRL = 4,
	TAM_VTE_MOD_META = 8,
	TAM_VTE_MOD_ALTGR = 16
};

/* XKB's fixed real-modifier bits, as wl_keyboard.modifiers reports them. */
#define TAM_VTE_XKB_SHIFT (1u << 0)
#define TAM_VTE_XKB_LOCK  (1u << 1)
#define TAM_VTE_XKB_CTRL  (1u << 2)
#define TAM_VTE_XKB_MOD1  (1u << 3)
#define TAM_VTE_XKB_MOD2  (1u << 4)
#define TAM_VTE_XKB_MOD4  (1u << 6)
#define TAM_VTE_XKB_MOD5  (1u << 7)

#define TAM_VTE_KEY_SEQ_MAX 64

/* High bit marks a non-character symbol (dead key or Compose trigger). */
#define TAM_VTE_KEY_DEAD_BIT  0x80000000u
#define TAM_VTE_COMPOSE_START (TAM_VTE_KEY_DEAD_BIT | 0u)

enum tam_vte_dead_key {
	TAM_VTE_DEAD_ACUTE = 1,
	TAM_VTE_DEAD_GRAVE,
	TAM_VTE_DEAD_CIRCUMFLEX,
	TAM_VTE_DEAD_TILDE,
	TAM_VTE_DEAD_DIAERESIS,
	TAM_VTE_DEAD_CEDILLA,
	TAM_VTE_DEAD_RING,
	TAM_VTE_DEAD_COUNT
};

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

struct tam_vte_layout {
	const char *name;
	bool has_altgr;
	/* Levels: [0]=base, [1]=Shift, [2]=AltGr, [3]=AltGr+Shift. */
	uint32_t map[TAM_VTE_KEY_COUNT][4];
};

enum tam_vte_compose_status {
	TAM_VTE_COMPOSE_IDLE = 0,
	TAM_VTE_COMPOSE_PENDING,
	TAM_VTE_COMPOSE_DONE,
	TAM_VTE_COMPOSE_CANCELLED
};

struct tam_vte_compose {
	struct tam_compose state;
};

/* Generated layout tables (build/layouts_gen.c). */
extern const struct tam_vte_layout tam_vte_layouts[];
extern const size_t tam_vte_layout_count_val;

struct tam_vte_kbd {
	uint8_t down[TAM_VTE_KEY_COUNT / 8];
	uint32_t depressed;
	bool have_mods;
	bool caps, num;
	const struct tam_vte_layout *layout;
};

void tam_vte_kbd_init(struct tam_vte_kbd *k);
void tam_vte_kbd_set_layout(struct tam_vte_kbd *k, const struct tam_vte_layout *layout);
void tam_vte_kbd_key(struct tam_vte_kbd *k, uint32_t code, bool pressed);
/* Focus arrives with the keys already held. */
void tam_vte_kbd_enter(struct tam_vte_kbd *k, const uint32_t *codes, size_t n);
void tam_vte_kbd_leave(struct tam_vte_kbd *k);
/* Modifier and lock states from wl_keyboard.modifiers. */
void tam_vte_kbd_modifiers(struct tam_vte_kbd *k, uint32_t depressed, uint32_t locked);
/* Lock states come from the compositor, since they change while another
 * window has the keyboard. */
void tam_vte_kbd_locks(struct tam_vte_kbd *k, uint32_t locked);
/* TAM_VTE_MOD_* from the keys held now. */
unsigned tam_vte_kbd_mods(const struct tam_vte_kbd *k);
bool tam_vte_key_is_modifier(uint32_t code);

/* Compiled-in layout lookup. */
const struct tam_vte_layout *tam_vte_layout_default(void);
const struct tam_vte_layout *tam_vte_layout_find(const char *name);
size_t tam_vte_layout_count(void);
const struct tam_vte_layout *tam_vte_layout_at(size_t index);

/* Look up the symbol (Unicode codepoint or TAM_VTE_KEY_DEAD_BIT | dead_id, or 0)
 * for an evdev key under mods (Shift, AltGr) and Caps Lock.
 * NULL layout uses the default US layout. */
uint32_t tam_vte_layout_lookup(const struct tam_vte_layout *layout, uint32_t code,
	unsigned mods, bool caps);

/* Name of a dead-key symbol ("dead_acute", ...), or NULL if not a dead key. */
const char *tam_vte_dead_key_name(uint32_t sym);

/* The US layout: the character a key types, or 0 for keys that type
 * none. Caps Lock shifts letters only. */
uint32_t tam_vte_keymap_us(uint32_t code, bool shift, bool caps);

/* Dead-key and Compose sequence state machine. */
void tam_vte_compose_init(struct tam_vte_compose *c);
void tam_vte_compose_reset(struct tam_vte_compose *c);
bool tam_vte_compose_active(const struct tam_vte_compose *c);
enum tam_vte_compose_status tam_vte_compose_feed(struct tam_vte_compose *c, uint32_t sym,
	uint32_t *out_cp);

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
