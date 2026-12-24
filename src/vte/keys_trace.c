/* Key-event tracing (tam-last --keys): evdev code names, layout character
 * lookup, and deterministic one-line formatting shared by stderr logs and the
 * bottom overlay bar. */
#include "tam_vte_keys.h"

#include <stdio.h>

static const char *const evdev_names[TAM_VTE_KEY_COUNT] = {
	[TAM_VTE_KEY_ESC] = "KEY_ESC",
	[TAM_VTE_KEY_1] = "KEY_1", [TAM_VTE_KEY_2] = "KEY_2", [TAM_VTE_KEY_3] = "KEY_3",
	[TAM_VTE_KEY_4] = "KEY_4", [TAM_VTE_KEY_5] = "KEY_5", [TAM_VTE_KEY_6] = "KEY_6",
	[TAM_VTE_KEY_7] = "KEY_7", [TAM_VTE_KEY_8] = "KEY_8", [TAM_VTE_KEY_9] = "KEY_9",
	[TAM_VTE_KEY_0] = "KEY_0",
	[TAM_VTE_KEY_MINUS] = "KEY_MINUS", [TAM_VTE_KEY_EQUAL] = "KEY_EQUAL",
	[TAM_VTE_KEY_BACKSPACE] = "KEY_BACKSPACE", [TAM_VTE_KEY_TAB] = "KEY_TAB",
	[TAM_VTE_KEY_Q] = "KEY_Q", [TAM_VTE_KEY_W] = "KEY_W", [TAM_VTE_KEY_E] = "KEY_E",
	[TAM_VTE_KEY_R] = "KEY_R", [TAM_VTE_KEY_T] = "KEY_T", [TAM_VTE_KEY_Y] = "KEY_Y",
	[TAM_VTE_KEY_U] = "KEY_U", [TAM_VTE_KEY_I] = "KEY_I", [TAM_VTE_KEY_O] = "KEY_O",
	[TAM_VTE_KEY_P] = "KEY_P",
	[TAM_VTE_KEY_LEFTBRACE] = "KEY_LEFTBRACE",
	[TAM_VTE_KEY_RIGHTBRACE] = "KEY_RIGHTBRACE",
	[TAM_VTE_KEY_ENTER] = "KEY_ENTER", [TAM_VTE_KEY_LEFTCTRL] = "KEY_LEFTCTRL",
	[TAM_VTE_KEY_A] = "KEY_A", [TAM_VTE_KEY_S] = "KEY_S", [TAM_VTE_KEY_D] = "KEY_D",
	[TAM_VTE_KEY_F] = "KEY_F", [TAM_VTE_KEY_G] = "KEY_G", [TAM_VTE_KEY_H] = "KEY_H",
	[TAM_VTE_KEY_J] = "KEY_J", [TAM_VTE_KEY_K] = "KEY_K", [TAM_VTE_KEY_L] = "KEY_L",
	[TAM_VTE_KEY_SEMICOLON] = "KEY_SEMICOLON",
	[TAM_VTE_KEY_APOSTROPHE] = "KEY_APOSTROPHE",
	[TAM_VTE_KEY_GRAVE] = "KEY_GRAVE",
	[TAM_VTE_KEY_LEFTSHIFT] = "KEY_LEFTSHIFT",
	[TAM_VTE_KEY_BACKSLASH] = "KEY_BACKSLASH",
	[TAM_VTE_KEY_Z] = "KEY_Z", [TAM_VTE_KEY_X] = "KEY_X", [TAM_VTE_KEY_C] = "KEY_C",
	[TAM_VTE_KEY_V] = "KEY_V", [TAM_VTE_KEY_B] = "KEY_B", [TAM_VTE_KEY_N] = "KEY_N",
	[TAM_VTE_KEY_M] = "KEY_M",
	[TAM_VTE_KEY_COMMA] = "KEY_COMMA", [TAM_VTE_KEY_DOT] = "KEY_DOT",
	[TAM_VTE_KEY_SLASH] = "KEY_SLASH",
	[TAM_VTE_KEY_RIGHTSHIFT] = "KEY_RIGHTSHIFT",
	[TAM_VTE_KEY_KPASTERISK] = "KEY_KPASTERISK",
	[TAM_VTE_KEY_LEFTALT] = "KEY_LEFTALT", [TAM_VTE_KEY_SPACE] = "KEY_SPACE",
	[TAM_VTE_KEY_CAPSLOCK] = "KEY_CAPSLOCK",
	[TAM_VTE_KEY_F1] = "KEY_F1", [TAM_VTE_KEY_F2] = "KEY_F2",
	[TAM_VTE_KEY_F3] = "KEY_F3", [TAM_VTE_KEY_F4] = "KEY_F4",
	[TAM_VTE_KEY_F5] = "KEY_F5", [TAM_VTE_KEY_F6] = "KEY_F6",
	[TAM_VTE_KEY_F7] = "KEY_F7", [TAM_VTE_KEY_F8] = "KEY_F8",
	[TAM_VTE_KEY_F9] = "KEY_F9", [TAM_VTE_KEY_F10] = "KEY_F10",
	[TAM_VTE_KEY_NUMLOCK] = "KEY_NUMLOCK",
	[TAM_VTE_KEY_SCROLLLOCK] = "KEY_SCROLLLOCK",
	[TAM_VTE_KEY_KP7] = "KEY_KP7", [TAM_VTE_KEY_KP8] = "KEY_KP8",
	[TAM_VTE_KEY_KP9] = "KEY_KP9", [TAM_VTE_KEY_KPMINUS] = "KEY_KPMINUS",
	[TAM_VTE_KEY_KP4] = "KEY_KP4", [TAM_VTE_KEY_KP5] = "KEY_KP5",
	[TAM_VTE_KEY_KP6] = "KEY_KP6", [TAM_VTE_KEY_KPPLUS] = "KEY_KPPLUS",
	[TAM_VTE_KEY_KP1] = "KEY_KP1", [TAM_VTE_KEY_KP2] = "KEY_KP2",
	[TAM_VTE_KEY_KP3] = "KEY_KP3", [TAM_VTE_KEY_KP0] = "KEY_KP0",
	[TAM_VTE_KEY_KPDOT] = "KEY_KPDOT",
	[TAM_VTE_KEY_102ND] = "KEY_102ND",
	[TAM_VTE_KEY_F11] = "KEY_F11", [TAM_VTE_KEY_F12] = "KEY_F12",
	[TAM_VTE_KEY_KPENTER] = "KEY_KPENTER",
	[TAM_VTE_KEY_RIGHTCTRL] = "KEY_RIGHTCTRL",
	[TAM_VTE_KEY_KPSLASH] = "KEY_KPSLASH",
	[TAM_VTE_KEY_SYSRQ] = "KEY_SYSRQ", [TAM_VTE_KEY_RIGHTALT] = "KEY_RIGHTALT",
	[TAM_VTE_KEY_HOME] = "KEY_HOME", [TAM_VTE_KEY_UP] = "KEY_UP",
	[TAM_VTE_KEY_PAGEUP] = "KEY_PAGEUP", [TAM_VTE_KEY_LEFT] = "KEY_LEFT",
	[TAM_VTE_KEY_RIGHT] = "KEY_RIGHT", [TAM_VTE_KEY_END] = "KEY_END",
	[TAM_VTE_KEY_DOWN] = "KEY_DOWN", [TAM_VTE_KEY_PAGEDOWN] = "KEY_PAGEDOWN",
	[TAM_VTE_KEY_INSERT] = "KEY_INSERT", [TAM_VTE_KEY_DELETE] = "KEY_DELETE",
	[TAM_VTE_KEY_LEFTMETA] = "KEY_LEFTMETA",
	[TAM_VTE_KEY_RIGHTMETA] = "KEY_RIGHTMETA",
	[TAM_VTE_KEY_COMPOSE] = "KEY_COMPOSE",
};

const char *tam_vte_evdev_name(uint32_t code)
{
	if (code >= TAM_VTE_KEY_COUNT)
		return NULL;
	return evdev_names[code];
}

uint32_t tam_vte_key_char(uint32_t code, unsigned mods,
	const struct tam_vte_key_modes *m)
{
	if (m != NULL && m->num_lock) {
		switch (code) {
		case TAM_VTE_KEY_KP0: return '0';
		case TAM_VTE_KEY_KP1: return '1';
		case TAM_VTE_KEY_KP2: return '2';
		case TAM_VTE_KEY_KP3: return '3';
		case TAM_VTE_KEY_KP4: return '4';
		case TAM_VTE_KEY_KP5: return '5';
		case TAM_VTE_KEY_KP6: return '6';
		case TAM_VTE_KEY_KP7: return '7';
		case TAM_VTE_KEY_KP8: return '8';
		case TAM_VTE_KEY_KP9: return '9';
		case TAM_VTE_KEY_KPDOT: return '.';
		default: break;
		}
	}
	return tam_vte_layout_lookup(m != NULL ? m->layout : NULL, code, mods,
		m != NULL && m->caps_lock);
}

struct strbuf {
	char *buf;
	size_t cap;
	size_t len;
};

static void sb_putc(struct strbuf *s, char c)
{
	if (s->len + 1 < s->cap)
		s->buf[s->len++] = c;
}

static void sb_puts(struct strbuf *s, const char *str)
{
	while (*str != '\0')
		sb_putc(s, *str++);
}

static void sb_uint(struct strbuf *s, uint32_t v)
{
	char tmp[16];
	int n = snprintf(tmp, sizeof(tmp), "%u", v);
	if (n > 0)
		sb_puts(s, tmp);
}

static void sb_hex2(struct strbuf *s, unsigned char b)
{
	static const char hex[] = "0123456789abcdef";
	sb_putc(s, hex[(b >> 4) & 0xf]);
	sb_putc(s, hex[b & 0xf]);
}

static void sb_int(struct strbuf *s, int32_t v)
{
	char tmp[16];
	int n = snprintf(tmp, sizeof(tmp), "%d", v);
	if (n > 0)
		sb_puts(s, tmp);
}

static void sb_escaped(struct strbuf *s, const char *bytes, size_t len)
{
	sb_putc(s, '"');
	for (size_t i = 0; i < len; i++) {
		unsigned char b = (unsigned char)bytes[i];
		if (b == 0x1b) {
			sb_puts(s, "ESC");
		} else if (b == '\r') {
			sb_puts(s, "\\r");
		} else if (b == '\n') {
			sb_puts(s, "\\n");
		} else if (b == '\t') {
			sb_puts(s, "\\t");
		} else if (b == '"') {
			sb_puts(s, "\\\"");
		} else if (b == '\\') {
			sb_puts(s, "\\\\");
		} else if (b >= 0x20 && b <= 0x7e) {
			sb_putc(s, (char)b);
		} else {
			sb_puts(s, "\\x");
			sb_hex2(s, b);
		}
	}
	sb_putc(s, '"');
}

static void sb_hex_list(struct strbuf *s, const char *bytes, size_t len)
{
	sb_putc(s, '[');
	for (size_t i = 0; i < len; i++) {
		if (i > 0)
			sb_putc(s, ' ');
		sb_hex2(s, (unsigned char)bytes[i]);
	}
	sb_putc(s, ']');
}

static const char *event_name(enum tam_vte_key_event ev)
{
	switch (ev) {
	case TAM_VTE_KEY_PRESS:   return "press";
	case TAM_VTE_KEY_REPEAT:  return "repeat";
	case TAM_VTE_KEY_RELEASE: return "release";
	default:             return "unknown";
	}
}

size_t tam_vte_key_trace_format(char *buf, size_t cap, uint32_t code,
	unsigned mods, enum tam_vte_key_event ev, const struct tam_vte_key_modes *m,
	const char *pty_bytes, size_t pty_len, const char *note)
{
	if (cap == 0)
		return 0;

	struct strbuf s = { buf, cap, 0 };
	const char *name = tam_vte_evdev_name(code);

	sb_uint(&s, code);
	sb_putc(&s, ' ');
	sb_puts(&s, name != NULL ? name : "UNKNOWN");
	sb_putc(&s, ' ');
	sb_puts(&s, event_name(ev));

	/* Held modifiers. */
	sb_puts(&s, " mods=");
	static const struct { unsigned bit; const char *name; } mod_list[] = {
		{ TAM_VTE_MOD_SHIFT, "Shift" },
		{ TAM_VTE_MOD_ALT,   "Alt" },
		{ TAM_VTE_MOD_CTRL,  "Ctrl" },
		{ TAM_VTE_MOD_META,  "Meta" },
		{ TAM_VTE_MOD_ALTGR, "AltGr" },
	};
	bool any = false;
	for (size_t i = 0; i < sizeof(mod_list) / sizeof(mod_list[0]); i++) {
		if (mods & mod_list[i].bit) {
			if (any)
				sb_putc(&s, '+');
			sb_puts(&s, mod_list[i].name);
			any = true;
		}
	}
	if (!any)
		sb_putc(&s, '-');

	/* Locks. */
	sb_puts(&s, " locks=");
	bool caps = m != NULL && m->caps_lock;
	bool num = m != NULL && m->num_lock;
	if (caps && num)
		sb_puts(&s, "Caps+Num");
	else if (caps)
		sb_puts(&s, "Caps");
	else if (num)
		sb_puts(&s, "Num");
	else
		sb_putc(&s, '-');

	/* Layout character or dead key. */
	sb_puts(&s, " char=");
	uint32_t ch = tam_vte_key_char(code, mods, m);
	const char *dname = tam_vte_dead_key_name(ch);
	if (ch == 0) {
		sb_putc(&s, '-');
	} else if (dname != NULL) {
		sb_puts(&s, dname);
	} else if (ch == '\'') {
		sb_puts(&s, "'\\''");
	} else if (ch == '\\') {
		sb_puts(&s, "'\\\\'");
	} else if (ch >= 0x20 && ch <= 0x7e) {
		sb_putc(&s, '\'');
		sb_putc(&s, (char)ch);
		sb_putc(&s, '\'');
	} else {
		char tmp[16];
		snprintf(tmp, sizeof(tmp), "U+%04X", ch);
		sb_puts(&s, tmp);
	}

	/* Kitty flags when active. */
	unsigned kflags = m != NULL ? (m->kitty_flags & TAM_VTE_KITTY_MASK) : 0;
	if (kflags != 0) {
		sb_puts(&s, " kitty=");
		sb_uint(&s, kflags);
	}

	/* Exact bytes written to the pty. */
	sb_puts(&s, " pty=");
	if (pty_bytes != NULL && pty_len > 0) {
		sb_escaped(&s, pty_bytes, pty_len);
		sb_putc(&s, ' ');
		sb_hex_list(&s, pty_bytes, pty_len);
	} else {
		sb_puts(&s, "(none)");
	}

	if (note != NULL && note[0] != '\0') {
		sb_puts(&s, " [");
		sb_puts(&s, note);
		sb_putc(&s, ']');
	}

	s.buf[s.len] = '\0';
	return s.len;
}

size_t tam_vte_key_trace_ime(char *buf, size_t cap, const char *kind,
	const char *text, size_t len, int32_t cursor_begin, int32_t cursor_end)
{
	if (cap == 0)
		return 0;

	struct strbuf s = { buf, cap, 0 };
	sb_puts(&s, "ime ");
	sb_puts(&s, kind != NULL ? kind : "event");

	if (kind != NULL && kind[0] == 'p') {
		if (text == NULL || len == 0) {
			sb_puts(&s, " (clear)");
		} else {
			sb_puts(&s, " cursor=");
			sb_int(&s, cursor_begin);
			sb_puts(&s, "..");
			sb_int(&s, cursor_end);
			sb_puts(&s, " text=");
			sb_escaped(&s, text, len);
		}
	} else {
		sb_puts(&s, " pty=");
		if (text != NULL && len > 0) {
			sb_escaped(&s, text, len);
			sb_putc(&s, ' ');
			sb_hex_list(&s, text, len);
		} else {
			sb_puts(&s, "(none)");
		}
	}

	s.buf[s.len] = '\0';
	return s.len;
}
