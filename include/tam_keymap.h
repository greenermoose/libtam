/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Experimental build-time compiled keymaps, XKB-compatible modifier/latch/lock/
 * group state machine, keysym lookup, Compose/dead-key matching, and XKB_V1
 * text export (not frozen at 1.0).
 *
 * Self-contained C17 header: no libxkbcommon or Linux kernel header leaks.
 * Zero steady-state heap allocations on key/state/keysym paths. */
#ifndef TAM_KEYMAP_H
#define TAM_KEYMAP_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef uint32_t tam_keysym_t;

#define TAM_KEYSYM_NO_SYMBOL 0x00000000u

/* Standard X11/XKB keysym values (binary-identical to xkbcommon). */
#define TAM_KEYSYM_space               0x0020u
#define TAM_KEYSYM_plus                0x002bu
#define TAM_KEYSYM_comma               0x002cu
#define TAM_KEYSYM_minus               0x002du
#define TAM_KEYSYM_period              0x002eu
#define TAM_KEYSYM_slash               0x002fu

#define TAM_KEYSYM_ISO_Level3_Shift    0xfe03u
#define TAM_KEYSYM_ISO_Next_Group      0xfe08u
#define TAM_KEYSYM_ISO_Left_Tab        0xfe20u

#define TAM_KEYSYM_dead_grave          0xfe50u
#define TAM_KEYSYM_dead_acute          0xfe51u
#define TAM_KEYSYM_dead_circumflex     0xfe52u
#define TAM_KEYSYM_dead_tilde          0xfe53u
#define TAM_KEYSYM_dead_diaeresis      0xfe57u
#define TAM_KEYSYM_dead_abovering      0xfe58u
#define TAM_KEYSYM_dead_cedilla        0xfe5bu

#define TAM_KEYSYM_BackSpace           0xff08u
#define TAM_KEYSYM_Tab                 0xff09u
#define TAM_KEYSYM_Return              0xff0du
#define TAM_KEYSYM_Pause               0xff13u
#define TAM_KEYSYM_Scroll_Lock         0xff14u
#define TAM_KEYSYM_Escape              0xff1bu
#define TAM_KEYSYM_Multi_key           0xff20u
#define TAM_KEYSYM_Home                0xff50u
#define TAM_KEYSYM_Left                0xff51u
#define TAM_KEYSYM_Up                  0xff52u
#define TAM_KEYSYM_Right               0xff53u
#define TAM_KEYSYM_Down                0xff54u
#define TAM_KEYSYM_Prior               0xff55u
#define TAM_KEYSYM_Next                0xff56u
#define TAM_KEYSYM_End                 0xff57u
#define TAM_KEYSYM_Print               0xff61u
#define TAM_KEYSYM_Insert              0xff63u
#define TAM_KEYSYM_Menu                0xff67u
#define TAM_KEYSYM_Num_Lock            0xff7fu
#define TAM_KEYSYM_KP_Enter            0xff8du
#define TAM_KEYSYM_KP_Home             0xff95u
#define TAM_KEYSYM_KP_Left             0xff96u
#define TAM_KEYSYM_KP_Up               0xff97u
#define TAM_KEYSYM_KP_Right            0xff98u
#define TAM_KEYSYM_KP_Down             0xff99u
#define TAM_KEYSYM_KP_Prior            0xff9au
#define TAM_KEYSYM_KP_Next             0xff9bu
#define TAM_KEYSYM_KP_End              0xff9cu
#define TAM_KEYSYM_KP_Begin            0xff9du
#define TAM_KEYSYM_KP_Insert           0xff9eu
#define TAM_KEYSYM_KP_Delete           0xff9fu
#define TAM_KEYSYM_KP_Multiply         0xffaau
#define TAM_KEYSYM_KP_Add              0xffabu
#define TAM_KEYSYM_KP_Subtract         0xffadu
#define TAM_KEYSYM_KP_Decimal          0xffaeu
#define TAM_KEYSYM_KP_Divide           0xffafu
#define TAM_KEYSYM_KP_0                0xffb0u
#define TAM_KEYSYM_KP_1                0xffb1u
#define TAM_KEYSYM_KP_2                0xffb2u
#define TAM_KEYSYM_KP_3                0xffb3u
#define TAM_KEYSYM_KP_4                0xffb4u
#define TAM_KEYSYM_KP_5                0xffb5u
#define TAM_KEYSYM_KP_6                0xffb6u
#define TAM_KEYSYM_KP_7                0xffb7u
#define TAM_KEYSYM_KP_8                0xffb8u
#define TAM_KEYSYM_KP_9                0xffb9u
#define TAM_KEYSYM_F1                  0xffbeu
#define TAM_KEYSYM_F2                  0xffbfu
#define TAM_KEYSYM_F3                  0xffc0u
#define TAM_KEYSYM_F4                  0xffc1u
#define TAM_KEYSYM_F5                  0xffc2u
#define TAM_KEYSYM_F6                  0xffc3u
#define TAM_KEYSYM_F7                  0xffc4u
#define TAM_KEYSYM_F8                  0xffc5u
#define TAM_KEYSYM_F9                  0xffc6u
#define TAM_KEYSYM_F10                 0xffc7u
#define TAM_KEYSYM_F11                 0xffc8u
#define TAM_KEYSYM_F12                 0xffc9u
#define TAM_KEYSYM_Shift_L             0xffe1u
#define TAM_KEYSYM_Shift_R             0xffe2u
#define TAM_KEYSYM_Control_L           0xffe3u
#define TAM_KEYSYM_Control_R           0xffe4u
#define TAM_KEYSYM_Caps_Lock           0xffe5u
#define TAM_KEYSYM_Shift_Lock          0xffe6u
#define TAM_KEYSYM_Meta_L              0xffe7u
#define TAM_KEYSYM_Meta_R              0xffe8u
#define TAM_KEYSYM_Alt_L               0xffe9u
#define TAM_KEYSYM_Alt_R               0xffeau
#define TAM_KEYSYM_Super_L             0xffebu
#define TAM_KEYSYM_Super_R             0xffecu
#define TAM_KEYSYM_Hyper_L             0xffedu
#define TAM_KEYSYM_Hyper_R             0xffeeu
#define TAM_KEYSYM_Delete              0xffffu

#define TAM_KEYSYM_XF86Switch_VT_1     0x1008fe01u
#define TAM_KEYSYM_XF86Switch_VT_12    0x1008fe0cu
#define TAM_KEYSYM_XF86MonBrightnessUp 0x1008ff02u
#define TAM_KEYSYM_XF86MonBrightnessDown 0x1008ff03u
#define TAM_KEYSYM_XF86KbdLightOnOff   0x1008ff04u
#define TAM_KEYSYM_XF86KbdBrightnessUp 0x1008ff05u
#define TAM_KEYSYM_XF86KbdBrightnessDown 0x1008ff06u
#define TAM_KEYSYM_XF86AudioLowerVolume 0x1008ff11u
#define TAM_KEYSYM_XF86AudioMute       0x1008ff12u
#define TAM_KEYSYM_XF86AudioRaiseVolume 0x1008ff13u
#define TAM_KEYSYM_XF86AudioPlay       0x1008ff14u
#define TAM_KEYSYM_XF86AudioStop       0x1008ff15u
#define TAM_KEYSYM_XF86AudioPrev       0x1008ff16u
#define TAM_KEYSYM_XF86AudioNext       0x1008ff17u
#define TAM_KEYSYM_XF86Calculator      0x1008ff1du
#define TAM_KEYSYM_XF86PowerOff        0x1008ff2au
#define TAM_KEYSYM_XF86Eject           0x1008ff2cu
#define TAM_KEYSYM_XF86AudioPause      0x1008ff31u
#define TAM_KEYSYM_XF86TouchpadToggle  0x1008ffa9u
#define TAM_KEYSYM_XF86TouchpadOn      0x1008ffaau
#define TAM_KEYSYM_XF86TouchpadOff     0x1008ffabu
#define TAM_KEYSYM_XF86AudioMicMute    0x1008ffb2u

#define TAM_KEYMAP_MAX_GROUPS 4u
#define TAM_KEYMAP_EVDEV_MAX  544u

/* XKB fixed real-modifier bit positions (matching wl_keyboard.modifiers). */
enum tam_keymap_mod {
	TAM_KEYMAP_MOD_SHIFT = 1u << 0,
	TAM_KEYMAP_MOD_LOCK  = 1u << 1,
	TAM_KEYMAP_MOD_CTRL  = 1u << 2,
	TAM_KEYMAP_MOD_MOD1  = 1u << 3, /* Alt */
	TAM_KEYMAP_MOD_MOD2  = 1u << 4, /* Num Lock */
	TAM_KEYMAP_MOD_MOD3  = 1u << 5,
	TAM_KEYMAP_MOD_MOD4  = 1u << 6, /* Super / Meta */
	TAM_KEYMAP_MOD_MOD5  = 1u << 7  /* AltGr / ISO_Level3_Shift */
};

/* XKB LED bits (matching wlr_keyboard_led). */
enum tam_keymap_led {
	TAM_KEYMAP_LED_NUM    = 1u << 0,
	TAM_KEYMAP_LED_CAPS   = 1u << 1,
	TAM_KEYMAP_LED_SCROLL = 1u << 2
};

/* Bitmask returned by tam_keymap_state_key() indicating changed fields. */
enum tam_keymap_state_change {
	TAM_KEYMAP_CHG_DEPRESSED = 1u << 0,
	TAM_KEYMAP_CHG_LATCHED   = 1u << 1,
	TAM_KEYMAP_CHG_LOCKED    = 1u << 2,
	TAM_KEYMAP_CHG_GROUP     = 1u << 3,
	TAM_KEYMAP_CHG_LEDS      = 1u << 4
};

/* Supported kb_options flags. */
enum tam_keymap_option {
	TAM_KEYMAP_OPT_COMPOSE_RALT     = 1u << 0,
	TAM_KEYMAP_OPT_COMPOSE_LWIN     = 1u << 1,
	TAM_KEYMAP_OPT_COMPOSE_RWIN     = 1u << 2,
	TAM_KEYMAP_OPT_COMPOSE_MENU     = 1u << 3,
	TAM_KEYMAP_OPT_COMPOSE_CAPS     = 1u << 4,
	TAM_KEYMAP_OPT_CAPS_CTRL        = 1u << 5,
	TAM_KEYMAP_OPT_CAPS_ESCAPE      = 1u << 6,
	TAM_KEYMAP_OPT_CAPS_SWAPESCAPE  = 1u << 7,
	TAM_KEYMAP_OPT_CAPS_NONE        = 1u << 8,
	TAM_KEYMAP_OPT_GRP_ALT_SHIFT    = 1u << 9,
	TAM_KEYMAP_OPT_GRP_CTRL_SHIFT   = 1u << 10,
	TAM_KEYMAP_OPT_GRP_CAPS         = 1u << 11,
	TAM_KEYMAP_OPT_GRP_WIN_SPACE    = 1u << 12,
	TAM_KEYMAP_OPT_SHIFT_BOTH_CAPS  = 1u << 13
};

enum tam_keymap_result {
	TAM_KEYMAP_OK = 0,
	TAM_KEYMAP_INVALID,
	TAM_KEYMAP_UNKNOWN_LAYOUT,
	TAM_KEYMAP_UNKNOWN_OPTION,
	TAM_KEYMAP_TOO_SMALL
};

struct tam_keymap_error {
	enum tam_keymap_result code;
	char message[160];
};

struct tam_keymap_spec {
	const char *layouts;  /* comma-separated, e.g. "us" or "us,de"; NULL/"" => "us" */
	const char *variants; /* optional comma-separated, e.g. "intl" */
	const char *options;  /* optional comma-separated, e.g. "compose:ralt" */
};

/* Compiled keymap value struct (fixed capacity, zero heap pointers). */
struct tam_keymap {
	uint32_t group_count;
	uint32_t group_layout_idx[TAM_KEYMAP_MAX_GROUPS];
	char group_names[TAM_KEYMAP_MAX_GROUPS][32];
	uint32_t options;
};

/* XKB-compatible modifier/latch/lock/group/LED state machine (stack-safe). */
struct tam_keymap_state {
	uint32_t depressed;
	uint32_t latched;
	uint32_t locked;
	uint32_t group;
	uint32_t leds;
	uint64_t down[4]; /* pressed bitmap for evdev keycodes 0..255 */
};

/* --- Keysym lookup and case conversion (zero heap allocations) --- */

tam_keysym_t tam_keysym_from_name(const char *name, bool case_insensitive);
int tam_keysym_to_name(tam_keysym_t sym, char *buf, size_t buf_size);
tam_keysym_t tam_keysym_to_lower(tam_keysym_t sym);
tam_keysym_t tam_keysym_to_upper(tam_keysym_t sym);
uint32_t tam_keysym_to_utf32(tam_keysym_t sym);

/* --- Built-in layout catalog --- */

size_t tam_keymap_builtin_count(void);
const char *tam_keymap_builtin_name(size_t index);

/* --- Keymap compilation and queries --- */

enum tam_keymap_result tam_keymap_compile(struct tam_keymap *out,
	const struct tam_keymap_spec *spec, struct tam_keymap_error *err);

uint32_t tam_keymap_num_groups(const struct tam_keymap *km);
const char *tam_keymap_group_name(const struct tam_keymap *km, uint32_t group);

/* Level 0..3 keysym for an evdev keycode in the given group.
 * Level 0 = base, 1 = Shift, 2 = AltGr, 3 = AltGr+Shift. */
tam_keysym_t tam_keymap_key_sym_by_level(const struct tam_keymap *km,
	uint32_t evdev_code, uint32_t group, uint32_t level);

/* Reverse lookup: find an evdev keycode whose level-0 keysym in `group`
 * matches `sym` (case-insensitively). Returns 0 if not found. */
uint32_t tam_keymap_find_keycode(const struct tam_keymap *km, uint32_t group,
	tam_keysym_t sym);

/* --- Modifier / latch / lock / group / LED state machine --- */

void tam_keymap_state_init(struct tam_keymap_state *st);

/* Update state for an evdev key press/release.
 * Returns a bitmask of enum tam_keymap_state_change. */
uint32_t tam_keymap_state_key(struct tam_keymap_state *st,
	const struct tam_keymap *km, uint32_t evdev_code, bool pressed);

/* Synchronize modifier/lock/group state explicitly (e.g., numlock_by_default
 * or next_layout). Updates LEDs accordingly. */
void tam_keymap_state_set_mask(struct tam_keymap_state *st,
	const struct tam_keymap *km, uint32_t depressed, uint32_t latched,
	uint32_t locked, uint32_t group);

/* Effective depressed | latched modifier mask (for shortcut matching). */
uint32_t tam_keymap_state_effective_mods(const struct tam_keymap_state *st);

/* Resolve the effective keysym for an evdev keycode under current state
 * (including Shift, CapsLock, AltGr, NumLock keypad, Shift+Tab, and
 * Ctrl+Alt+F1..F12 -> XF86Switch_VT_1..12). */
tam_keysym_t tam_keymap_state_key_sym(const struct tam_keymap_state *st,
	const struct tam_keymap *km, uint32_t evdev_code);

/* --- XKB_V1 text exporter and reader (for Wayland wl_keyboard.keymap) --- */

/* Maximum accepted byte length for tam_keymap_from_xkb_v1() (including any
 * single trailing NUL byte from a Wayland wl_keyboard.keymap buffer). */
#define TAM_KEYMAP_XKB_V1_MAX_SIZE 65536u

/* Serialize `km` to a complete, NUL-terminated XKB_V1 text keymap.
 * If `buf == NULL`, writes the required byte count (excluding NUL) to
 * `*out_len` and returns TAM_KEYMAP_OK.
 * If `cap` is too small (need *out_len + 1), returns TAM_KEYMAP_TOO_SMALL
 * with `*out_len` set to the required length. */
enum tam_keymap_result tam_keymap_to_xkb_v1(const struct tam_keymap *km,
	char *buf, size_t cap, size_t *out_len, struct tam_keymap_error *err);

/* Parse and verify an XKB_V1 text keymap written by tam_keymap_to_xkb_v1().
 * Treats `text` (`len` bytes) as untrusted input: rejects NULL, empty,
 * oversized (> TAM_KEYMAP_XKB_V1_MAX_SIZE), embedded NUL bytes, truncated,
 * or foreign keymaps. A single trailing NUL byte (as in Wayland memfd
 * keymap buffers) is permitted. Compiles the recovered layouts and options
 * and accepts only an exact byte-for-byte match against tam_keymap_to_xkb_v1().
 * On failure, `out` is left unchanged. */
enum tam_keymap_result tam_keymap_from_xkb_v1(struct tam_keymap *out,
	const char *text, size_t len, struct tam_keymap_error *err);

/* --- Compose and dead-key sequences --- */

#define TAM_COMPOSE_MAX 4u /* symbols in the longest sequence */

enum tam_compose_status {
	TAM_COMPOSE_IDLE = 0,  /* no sequence; the key keeps its usual meaning */
	TAM_COMPOSE_PENDING,   /* the sequence needs another key */
	TAM_COMPOSE_COMPLETED, /* *out_cp holds the composed character */
	TAM_COMPOSE_CANCELLED  /* no rule matches; the sequence is dropped */
};

/* One input context's pending sequence. The rules are shared and constant.
 * Give every independent input (entry, terminal, seat) its own. */
struct tam_compose {
	uint32_t seq[TAM_COMPOSE_MAX];
	uint8_t len;
};

void tam_compose_init(struct tam_compose *c);
void tam_compose_reset(struct tam_compose *c);
bool tam_compose_active(const struct tam_compose *c);

/* Feed the keysym of one key press. Multi_key or a dead key starts a
 * sequence, and Multi_key starts over inside one. TAM_KEYSYM_NO_SYMBOL changes
 * nothing. Any other keysym that no rule accepts, with or without a
 * character, cancels a pending sequence: do not feed modifiers. `out_cp` may
 * be NULL; it is 0 unless the sequence completed. The caller decides whether
 * to use or drop the key that cancelled. */
enum tam_compose_status tam_compose_feed(struct tam_compose *c,
	tam_keysym_t sym, uint32_t *out_cp);

/* --- Compose producing whole strings, with user rules --- */

#define TAM_COMPOSE_USER_MAX       8u     /* symbols in a user rule */
#define TAM_COMPOSE_TEXT_SEQ_MAX   9u     /* with the implied Multi_key */
#define TAM_COMPOSE_TEXT_MAX       40000u /* bytes of one result */
#define TAM_COMPOSE_USER_RULES_MAX 4096u
#define TAM_COMPOSE_HIDDEN_WORDS   16u

/* One user rule. `syms` follows the Compose key unless it begins with
 * Multi_key or a supported dead key. `text` is `len` bytes of UTF-8 without
 * NUL. `replace` hides every built-in rule equal to this one, a prefix of it
 * or extending it; without it such a rule is refused. */
struct tam_compose_user_rule {
	const tam_keysym_t *syms;
	uint8_t count;
	bool replace;
	const char *text;
	size_t len;
};

/* A checked rule set. It borrows `user` and everything `user` points to. */
struct tam_compose_rules {
	const struct tam_compose_user_rule *user;
	size_t count;
	uint64_t hidden[TAM_COMPOSE_HIDDEN_WORDS]; /* replaced built-ins */
};

enum tam_compose_rules_code {
	TAM_COMPOSE_RULES_OK = 0,
	TAM_COMPOSE_RULES_INVALID,        /* NULL argument */
	TAM_COMPOSE_RULES_TOO_MANY,       /* more than USER_RULES_MAX */
	TAM_COMPOSE_RULES_BAD_LENGTH,     /* too few or too many symbols */
	TAM_COMPOSE_RULES_BAD_SYMBOL,     /* the matcher can never receive it */
	TAM_COMPOSE_RULES_BAD_TEXT,       /* empty, too long, NUL or not UTF-8 */
	TAM_COMPOSE_RULES_BUILTIN_SAME,   /* equals a built-in rule */
	TAM_COMPOSE_RULES_BUILTIN_PREFIX, /* prefix of one, or extends one */
	TAM_COMPOSE_RULES_USER_SAME,      /* equals another user rule */
	TAM_COMPOSE_RULES_USER_PREFIX     /* prefix of one, or extends one */
};

struct tam_compose_rules_error {
	enum tam_compose_rules_code code;
	size_t rule;  /* index of the refused user rule */
	size_t other; /* for USER_SAME and USER_PREFIX, the earlier rule */
};

/* Check `user` and build `out`. `replace` applies to built-in rules only:
 * two user rules may never collide. Returns 0, or -1 with `out` unchanged.
 * `err` may be NULL. */
int tam_compose_rules_init(struct tam_compose_rules *out,
	const struct tam_compose_user_rule *user, size_t count,
	struct tam_compose_rules_error *err);

/* One input context's pending sequence for the string-producing call. */
struct tam_compose_text {
	const struct tam_compose_rules *rules; /* NULL: built-in rules only */
	uint32_t seq[TAM_COMPOSE_TEXT_SEQ_MAX];
	uint8_t len;
	char builtin[5]; /* UTF-8 of the last built-in result */
};

void tam_compose_text_init(struct tam_compose_text *c,
	const struct tam_compose_rules *rules);
void tam_compose_text_reset(struct tam_compose_text *c);
bool tam_compose_text_active(const struct tam_compose_text *c);

/* As tam_compose_feed(), with a string result. On COMPLETED, *out_text is
 * NUL-terminated only for built-in rules, so use *out_len. It stays valid
 * until the next feed of `c` (built-in) or while the rule's text does.
 * Otherwise *out_text is NULL and *out_len is 0. Either may be NULL. */
enum tam_compose_status tam_compose_text_feed(struct tam_compose_text *c,
	tam_keysym_t sym, const char **out_text, size_t *out_len);

#ifdef __cplusplus
}
#endif

#endif /* TAM_KEYMAP_H */
