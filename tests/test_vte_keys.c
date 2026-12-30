/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The key path inside the terminal: evdev codes, keyboard state, the US
 * layout, the bytes sent, and a round trip through libtam's tam_key, the
 * decoder our own programs read keys with. */
#include <stdio.h>
#include <string.h>

#include <tam_key.h>

#include "check.h"
#include "tam_vte_keys.h"

#if defined(__has_include)
#if __has_include(<linux/input-event-codes.h>)
#include <linux/input-event-codes.h>
#define HAVE_KERNEL_CODES 1
#endif
#endif

/* The character a US layout gives a key. */
static uint32_t us_char(uint32_t code, bool shift, bool caps)
{
	return tam_kbd_layout_lookup(NULL, code, shift ? TAM_KBD_SHIFT : 0u, caps);
}

static const struct tam_vte_key_modes plain = { false, false, false, false, 0, NULL };

static int sends_ev(uint32_t code, unsigned mods, enum tam_vte_key_event ev,
	const struct tam_vte_key_modes *m, const char *want, size_t want_len)
{
	char out[TAM_VTE_KEY_SEQ_MAX];
	size_t n = tam_vte_key_encode_event(code, mods, ev, m, out);
	if (n != want_len || memcmp(out, want, n) != 0) {
		fprintf(stderr, "  key %u mods %u ev %d: got %zu bytes:", code,
			mods, (int)ev, n);
		for (size_t i = 0; i < n; i++)
			fprintf(stderr, " %02x", (unsigned char)out[i]);
		fputc('\n', stderr);
		return 0;
	}
	return 1;
}
#define SENDS_EV(code, mods, ev, m, s) \
	CHECK(sends_ev(code, mods, ev, m, s, sizeof(s) - 1))

/* Self-contained kitty keyboard protocol decoder for round-trip checks. */
struct kitty_decoded {
	uint32_t key;
	uint32_t shifted;
	unsigned mods;      /* 0-based kitty modifier bitmask */
	unsigned ev;        /* 1 = press, 2 = repeat, 3 = release */
	uint32_t text;
	char final;
};

static bool kitty_decode(const char *s, size_t n, struct kitty_decoded *d)
{
	memset(d, 0, sizeof(*d));
	d->ev = 1;
	if (n < 3 || s[0] != '\033' || s[1] != '[')
		return false;
	d->final = s[n - 1];
	size_t i = 2, end = n - 1;
	int field = 0, sub = 0;
	uint32_t vals[3][3] = { { 0 } };
	bool has[3][3] = { { false } };
	while (i < end) {
		char c = s[i++];
		if (c == ';') {
			field++;
			sub = 0;
			if (field >= 3)
				return false;
		} else if (c == ':') {
			sub++;
			if (sub >= 3)
				return false;
		} else if (c >= '0' && c <= '9') {
			vals[field][sub] = vals[field][sub] * 10u + (uint32_t)(c - '0');
			has[field][sub] = true;
		} else {
			return false;
		}
	}
	d->key = vals[0][0];
	d->shifted = has[0][1] ? vals[0][1] : 0;
	if (has[1][0] && vals[1][0] >= 1)
		d->mods = vals[1][0] - 1u;
	if (has[1][1])
		d->ev = vals[1][1];
	if (has[2][0])
		d->text = vals[2][0];
	return true;
}

static bool kitty_rt(uint32_t code, unsigned mods, enum tam_vte_key_event ev,
	const struct tam_vte_key_modes *m, struct kitty_decoded *out_d)
{
	char seq[TAM_VTE_KEY_SEQ_MAX];
	size_t n = tam_vte_key_encode_event(code, mods, ev, m, seq);
	return kitty_decode(seq, n, out_d);
}

static int sends(uint32_t code, unsigned mods, const struct tam_vte_key_modes *m,
	const char *want, size_t want_len)
{
	char out[TAM_VTE_KEY_SEQ_MAX];
	size_t n = tam_vte_key_encode(code, mods, m, out);
	if (n != want_len || memcmp(out, want, n) != 0) {
		fprintf(stderr, "  key %u mods %u: got %zu bytes:", code, mods, n);
		for (size_t i = 0; i < n; i++)
			fprintf(stderr, " %02x", (unsigned char)out[i]);
		fputc('\n', stderr);
		return 0;
	}
	return 1;
}
#define SENDS(code, mods, m, s) CHECK(sends(code, mods, m, s, sizeof(s) - 1))

/* Encode, then decode with tam_key; compare the event. */
static int round_trip(uint32_t code, unsigned mods, tam_key_type_t type,
	uint32_t cp, unsigned want_mods)
{
	char out[TAM_VTE_KEY_SEQ_MAX];
	size_t n = tam_vte_key_encode(code, mods, &plain, out);
	tam_key_parser_t p;
	tam_key_event_t ev;
	tam_key_init(&p);
	tam_key_feed(&p, out, n);
	int r = tam_key_next(&p, &ev);
	if (r == 0 && tam_key_timeout(&p, &ev) == 1)
		r = 1; /* a lone ESC */
	int ok = r == 1 && ev.type == type && ev.mods == want_mods &&
		(type != TAM_KEY_CHAR || ev.codepoint == cp) &&
		tam_key_pending(&p) == 0;
	if (!ok)
		fprintf(stderr, "  round trip of key %u mods %u: type %d cp %u "
			"mods %u\n", code, mods, ev.type, ev.codepoint, ev.mods);
	return ok;
}

/* A window and a terminal give a program the same event for a key press. The
 * terminal cannot say some of them; those are the ones left out here. */
static void test_window_events(void)
{
	static const unsigned held[] = { 0, TAM_VTE_KEY_LEFTSHIFT, TAM_VTE_KEY_LEFTCTRL,
		TAM_VTE_KEY_LEFTALT, TAM_VTE_KEY_CAPSLOCK };
	int same = 0;
	for (size_t l = 0; l < tam_kbd_layout_count(); l++)
	for (size_t h = 0; h < sizeof(held) / sizeof(held[0]); h++)
	for (uint32_t code = 1; code < TAM_KBD_KEYS; code++) {
		struct tam_kbd k;
		tam_kbd_init(&k);
		tam_kbd_set_layout(&k, tam_kbd_layout_at(l));
		if (held[h] == TAM_VTE_KEY_CAPSLOCK)
			tam_kbd_locks(&k, TAM_KEYMAP_MOD_LOCK);
		else if (held[h] != 0)
			tam_kbd_key(&k, held[h], true);
		unsigned mods = tam_kbd_mods(&k);
		struct tam_vte_key_modes m = plain;
		m.layout = k.layout;
		m.caps_lock = k.caps;
		char bytes[TAM_VTE_KEY_SEQ_MAX];
		size_t n = tam_vte_key_encode(code, mods, &m, bytes);
		tam_key_event_t term = { 0 }, win;
		tam_key_parser_t p;
		tam_key_init(&p);
		bool typed = n > 0 && tam_key_feed(&p, bytes, n) == (int)n &&
			(tam_key_next(&p, &term) == 1 || tam_key_timeout(&p, &term) == 1);
		bool pressed = tam_kbd_event(&k, code, &win);
		if (!typed) {
			CHECK(!pressed || win.mods != 0 || code == TAM_VTE_KEY_KP5);
			continue;
		}
		CHECK(pressed);
		if ((mods & TAM_KBD_CTRL) != 0 && (win.type != TAM_KEY_CHAR ||
				win.codepoint < 'a' || win.codepoint > 'z' ||
				strchr("hijm", (int)win.codepoint) != NULL))
			continue; /* one byte stands for two keys */
		if (win.type == TAM_KEY_ESC && win.mods == TAM_MOD_ALT)
			continue; /* two Escapes */
		if (win.type == TAM_KEY_ENTER || win.type == TAM_KEY_BACKSPACE ||
				win.type == TAM_KEY_ESC)
			term.mods |= win.mods & TAM_MOD_SHIFT;
		if (term.type != win.type || term.codepoint != win.codepoint ||
				term.mods != win.mods)
			fprintf(stderr, "  %s key %u held %u: terminal %d U+%04X %u, "
				"window %d U+%04X %u\n", k.layout->name, code, held[h],
				(int)term.type, (unsigned)term.codepoint, term.mods,
				(int)win.type, (unsigned)win.codepoint, win.mods);
		CHECK(term.type == win.type && term.codepoint == win.codepoint &&
			term.mods == win.mods);
		same++;
	}
	CHECK(same > 1500);

	/* What only a window can tell apart, as key names write it. */
	static const struct { const char *name; uint32_t code; bool shift; } apart[] = {
		{ "Ctrl+I", TAM_VTE_KEY_I, false }, { "Ctrl+M", TAM_VTE_KEY_M, false },
		{ "Ctrl+H", TAM_VTE_KEY_H, false }, { "Ctrl+Shift+N", TAM_VTE_KEY_N, true },
		{ "Ctrl+=", TAM_VTE_KEY_EQUAL, false }, { "Ctrl++", TAM_VTE_KEY_EQUAL, true },
		{ "Ctrl+0", TAM_VTE_KEY_0, false }, { "Ctrl+Space", TAM_VTE_KEY_SPACE, false },
		{ "Ctrl+Shift+Left", TAM_VTE_KEY_LEFT, true },
	};
	for (size_t i = 0; i < sizeof(apart) / sizeof(apart[0]); i++) {
		struct tam_kbd k;
		tam_key_event_t want, got;
		tam_kbd_init(&k);
		tam_kbd_key(&k, TAM_VTE_KEY_LEFTCTRL, true);
		if (apart[i].shift) tam_kbd_key(&k, TAM_VTE_KEY_LEFTSHIFT, true);
		CHECK(tam_key_name_parse(apart[i].name, &want) &&
			tam_kbd_event(&k, apart[i].code, &got));
		CHECK(got.type == want.type && got.codepoint == want.codepoint &&
			got.mods == want.mods);
	}
	struct tam_kbd k;
	tam_key_event_t ev;
	tam_kbd_init(&k);
	CHECK(!tam_kbd_event(&k, TAM_VTE_KEY_LEFTSHIFT, &ev));
	CHECK(tam_kbd_event(&k, TAM_VTE_KEY_KP8, &ev) && ev.type == TAM_KEY_UP);
	tam_kbd_locks(&k, TAM_KEYMAP_MOD_MOD2);
	CHECK(tam_kbd_event(&k, TAM_VTE_KEY_KP8, &ev) && ev.codepoint == '8');
	tam_kbd_key(&k, TAM_VTE_KEY_LEFTMETA, true);
	CHECK(!tam_kbd_event(&k, TAM_VTE_KEY_G, &ev));
}

int main(void)
{
	test_window_events();
#ifdef HAVE_KERNEL_CODES
	/* Our copy of the evdev numbers matches the kernel's. */
	CHECK(TAM_VTE_KEY_ESC == KEY_ESC && TAM_VTE_KEY_A == KEY_A && TAM_VTE_KEY_Z == KEY_Z);
	CHECK(TAM_VTE_KEY_ENTER == KEY_ENTER && TAM_VTE_KEY_SPACE == KEY_SPACE);
	CHECK(TAM_VTE_KEY_LEFTSHIFT == KEY_LEFTSHIFT && TAM_VTE_KEY_RIGHTALT == KEY_RIGHTALT);
	CHECK(TAM_VTE_KEY_F11 == KEY_F11 && TAM_VTE_KEY_F12 == KEY_F12);
	CHECK(TAM_VTE_KEY_KPENTER == KEY_KPENTER && TAM_VTE_KEY_KPDOT == KEY_KPDOT);
	CHECK(TAM_VTE_KEY_HOME == KEY_HOME && TAM_VTE_KEY_DELETE == KEY_DELETE);
	CHECK(TAM_VTE_KEY_LEFTMETA == KEY_LEFTMETA && TAM_VTE_KEY_COMPOSE == KEY_COMPOSE);
	CHECK(TAM_VTE_KEY_102ND == KEY_102ND && TAM_VTE_KEY_GRAVE == KEY_GRAVE);
#else
	printf("test_keys: no kernel headers; evdev cross-check skipped\n");
#endif

	/* Keyboard state. */
	struct tam_vte_kbd k;
	tam_vte_kbd_init(&k);
	tam_vte_kbd_key(&k, TAM_VTE_KEY_LEFTSHIFT, true);
	tam_vte_kbd_key(&k, TAM_VTE_KEY_RIGHTCTRL, true);
	CHECK(tam_vte_kbd_mods(&k) == (TAM_VTE_MOD_SHIFT | TAM_VTE_MOD_CTRL));
	tam_vte_kbd_key(&k, TAM_VTE_KEY_LEFTSHIFT, false);
	CHECK(tam_vte_kbd_mods(&k) == TAM_VTE_MOD_CTRL);
	tam_vte_kbd_leave(&k);
	CHECK(tam_vte_kbd_mods(&k) == 0);
	uint32_t held[] = { TAM_VTE_KEY_LEFTALT, TAM_VTE_KEY_A, 9999 };
	tam_vte_kbd_enter(&k, held, 3);
	CHECK(tam_vte_kbd_mods(&k) == TAM_VTE_MOD_ALT);
	tam_vte_kbd_locks(&k, TAM_VTE_XKB_LOCK);
	CHECK(k.caps && !k.num);
	tam_vte_kbd_locks(&k, TAM_VTE_XKB_MOD2);
	CHECK(!k.caps && k.num);

	/* Compositor depressed modifiers (synthetic shortcuts such as
	 * Hyprland send_key_state or wtype without physical modifier keys). */
	tam_vte_kbd_init(&k);
	tam_vte_kbd_modifiers(&k, TAM_VTE_XKB_CTRL | TAM_VTE_XKB_SHIFT, 0);
	CHECK(tam_vte_kbd_mods(&k) == (TAM_VTE_MOD_CTRL | TAM_VTE_MOD_SHIFT));
	/* Synthetic chord overrides physically held Meta so Meta+V / Meta+R
	 * do not leak Meta into the injected paste chord. */
	tam_vte_kbd_key(&k, TAM_VTE_KEY_LEFTMETA, true);
	tam_vte_kbd_modifiers(&k, TAM_VTE_XKB_SHIFT, 0);
	CHECK(tam_vte_kbd_mods(&k) == TAM_VTE_MOD_SHIFT);
	tam_vte_kbd_set_layout(&k, tam_vte_layout_find("us-intl"));
	tam_vte_kbd_key(&k, TAM_VTE_KEY_RIGHTALT, true);
	tam_vte_kbd_modifiers(&k, TAM_VTE_XKB_MOD1 | TAM_VTE_XKB_MOD4, 0);
	CHECK(tam_vte_kbd_mods(&k) == (TAM_VTE_MOD_ALTGR | TAM_VTE_MOD_META));
	tam_vte_kbd_modifiers(&k, TAM_VTE_XKB_CTRL | TAM_VTE_XKB_SHIFT, 0);
	CHECK(tam_vte_kbd_mods(&k) == (TAM_VTE_MOD_CTRL | TAM_VTE_MOD_SHIFT));
	tam_vte_kbd_modifiers(&k, TAM_VTE_XKB_MOD5 | TAM_VTE_XKB_MOD4, 0);
	CHECK(tam_vte_kbd_mods(&k) == (TAM_VTE_MOD_ALTGR | TAM_VTE_MOD_META));
	tam_vte_kbd_modifiers(&k, 0, TAM_VTE_XKB_LOCK);
	CHECK(tam_vte_kbd_mods(&k) == 0 && k.caps && !k.num);
	tam_vte_kbd_leave(&k);
	CHECK(tam_vte_kbd_mods(&k) == 0 && !k.have_mods);

	/* The layout. */
	CHECK(us_char(TAM_VTE_KEY_A, false, false) == 'a');
	CHECK(us_char(TAM_VTE_KEY_A, true, false) == 'A');
	CHECK(us_char(TAM_VTE_KEY_A, false, true) == 'A');
	CHECK(us_char(TAM_VTE_KEY_A, true, true) == 'a');
	CHECK(us_char(TAM_VTE_KEY_1, false, true) == '1');
	CHECK(us_char(TAM_VTE_KEY_1, true, false) == '!');
	CHECK(us_char(TAM_VTE_KEY_SLASH, true, false) == '?');
	CHECK(us_char(TAM_VTE_KEY_F1, false, false) == 0);

	/* The bytes. */
	struct tam_vte_key_modes app = { true, false, false, false, 0, NULL };
	struct tam_vte_key_modes num = { false, false, true, false, 0, NULL };
	struct tam_vte_key_modes caps = { false, false, false, true, 0, NULL };
	SENDS(TAM_VTE_KEY_A, 0, &plain, "a");
	SENDS(TAM_VTE_KEY_A, TAM_VTE_MOD_SHIFT, &plain, "A");
	SENDS(TAM_VTE_KEY_A, 0, &caps, "A");
	SENDS(TAM_VTE_KEY_A, TAM_VTE_MOD_CTRL, &plain, "\001");
	SENDS(TAM_VTE_KEY_A, TAM_VTE_MOD_CTRL | TAM_VTE_MOD_SHIFT, &plain, "\001");
	SENDS(TAM_VTE_KEY_A, TAM_VTE_MOD_ALT, &plain, "\033a");
	SENDS(TAM_VTE_KEY_A, TAM_VTE_MOD_ALT | TAM_VTE_MOD_CTRL, &plain, "\033\001");
	SENDS(TAM_VTE_KEY_A, TAM_VTE_MOD_META, &plain, "a");
	SENDS(TAM_VTE_KEY_SPACE, TAM_VTE_MOD_CTRL, &plain, "\0");
	SENDS(TAM_VTE_KEY_LEFTBRACE, TAM_VTE_MOD_CTRL, &plain, "\033");
	SENDS(TAM_VTE_KEY_SLASH, TAM_VTE_MOD_CTRL, &plain, "\037");
	SENDS(TAM_VTE_KEY_UP, 0, &plain, "\033[A");
	SENDS(TAM_VTE_KEY_UP, 0, &app, "\033OA");
	SENDS(TAM_VTE_KEY_UP, TAM_VTE_MOD_CTRL, &app, "\033[1;5A");
	SENDS(TAM_VTE_KEY_LEFT, TAM_VTE_MOD_SHIFT | TAM_VTE_MOD_ALT, &plain, "\033[1;4D");
	SENDS(TAM_VTE_KEY_HOME, 0, &plain, "\033[H");
	SENDS(TAM_VTE_KEY_END, TAM_VTE_MOD_META, &plain, "\033[1;9F");
	SENDS(TAM_VTE_KEY_F1, 0, &plain, "\033OP");
	SENDS(TAM_VTE_KEY_F1, TAM_VTE_MOD_CTRL, &plain, "\033[1;5P");
	SENDS(TAM_VTE_KEY_F5, TAM_VTE_MOD_SHIFT, &plain, "\033[15;2~");
	SENDS(TAM_VTE_KEY_F12, 0, &plain, "\033[24~");
	SENDS(TAM_VTE_KEY_DELETE, 0, &plain, "\033[3~");
	SENDS(TAM_VTE_KEY_PAGEUP, TAM_VTE_MOD_CTRL, &plain, "\033[5;5~");
	SENDS(TAM_VTE_KEY_BACKSPACE, 0, &plain, "\177");
	SENDS(TAM_VTE_KEY_BACKSPACE, TAM_VTE_MOD_CTRL, &plain, "\b");
	SENDS(TAM_VTE_KEY_BACKSPACE, TAM_VTE_MOD_ALT, &plain, "\033\177");
	SENDS(TAM_VTE_KEY_ENTER, 0, &plain, "\r");
	SENDS(TAM_VTE_KEY_KPENTER, TAM_VTE_MOD_ALT, &plain, "\033\r");
	SENDS(TAM_VTE_KEY_TAB, 0, &plain, "\t");
	SENDS(TAM_VTE_KEY_TAB, TAM_VTE_MOD_SHIFT, &plain, "\033[Z");
	SENDS(TAM_VTE_KEY_ESC, 0, &plain, "\033");
	SENDS(TAM_VTE_KEY_KP8, 0, &plain, "\033[A");
	SENDS(TAM_VTE_KEY_KP8, 0, &num, "8");
	SENDS(TAM_VTE_KEY_KP5, 0, &plain, "\033[E");
	SENDS(TAM_VTE_KEY_KPPLUS, 0, &plain, "+");
	SENDS(TAM_VTE_KEY_LEFTSHIFT, 0, &plain, "");
	SENDS(TAM_VTE_KEY_CAPSLOCK, 0, &plain, "");

	/* What our programs see. */
	CHECK(round_trip(TAM_VTE_KEY_A, 0, TAM_KEY_CHAR, 'a', 0));
	CHECK(round_trip(TAM_VTE_KEY_A, TAM_VTE_MOD_ALT, TAM_KEY_CHAR, 'a', TAM_MOD_ALT));
	CHECK(round_trip(TAM_VTE_KEY_C, TAM_VTE_MOD_CTRL, TAM_KEY_CHAR, 'c', TAM_MOD_CTRL));
	CHECK(round_trip(TAM_VTE_KEY_UP, 0, TAM_KEY_UP, 0, 0));
	CHECK(round_trip(TAM_VTE_KEY_UP, TAM_VTE_MOD_CTRL | TAM_VTE_MOD_SHIFT, TAM_KEY_UP, 0,
		TAM_MOD_CTRL | TAM_MOD_SHIFT));
	CHECK(round_trip(TAM_VTE_KEY_DELETE, TAM_VTE_MOD_ALT, TAM_KEY_DELETE, 0, TAM_MOD_ALT));
	CHECK(round_trip(TAM_VTE_KEY_F1, 0, TAM_KEY_F1, 0, 0));
	CHECK(round_trip(TAM_VTE_KEY_F12, TAM_VTE_MOD_SHIFT, TAM_KEY_F12, 0, TAM_MOD_SHIFT));
	CHECK(round_trip(TAM_VTE_KEY_PAGEDOWN, 0, TAM_KEY_PAGE_DOWN, 0, 0));
	CHECK(round_trip(TAM_VTE_KEY_BACKSPACE, 0, TAM_KEY_BACKSPACE, 0, 0));
	CHECK(round_trip(TAM_VTE_KEY_ENTER, 0, TAM_KEY_ENTER, 0, 0));
	CHECK(round_trip(TAM_VTE_KEY_TAB, TAM_VTE_MOD_SHIFT, TAM_KEY_TAB, 0, TAM_MOD_SHIFT));
	CHECK(round_trip(TAM_VTE_KEY_ESC, 0, TAM_KEY_ESC, 0, 0));

	/* What the legacy encoding loses: these presses reach the program as
	 * a different key. The kitty keyboard protocol (P2) fixes them. */
	CHECK(round_trip(TAM_VTE_KEY_H, TAM_VTE_MOD_CTRL, TAM_KEY_BACKSPACE, 0, 0));
	CHECK(round_trip(TAM_VTE_KEY_I, TAM_VTE_MOD_CTRL, TAM_KEY_TAB, 0, 0));
	CHECK(round_trip(TAM_VTE_KEY_M, TAM_VTE_MOD_CTRL, TAM_KEY_ENTER, 0, 0));
	CHECK(round_trip(TAM_VTE_KEY_A, TAM_VTE_MOD_SHIFT, TAM_KEY_CHAR, 'A', 0));
	CHECK(round_trip(TAM_VTE_KEY_A, TAM_VTE_MOD_CTRL | TAM_VTE_MOD_SHIFT, TAM_KEY_CHAR, 'a',
		TAM_MOD_CTRL));
	CHECK(round_trip(TAM_VTE_KEY_BACKSPACE, TAM_VTE_MOD_CTRL, TAM_KEY_BACKSPACE, 0, 0));

	/* Kitty keyboard protocol (0.1.0): flag 1 (disambiguate). */
	struct tam_vte_key_modes k_dis = { false, false, false, false,
		TAM_VTE_KITTY_DISAMBIGUATE, NULL };
	SENDS(TAM_VTE_KEY_H, TAM_VTE_MOD_CTRL, &k_dis, "\033[104;5u");
	SENDS(TAM_VTE_KEY_I, TAM_VTE_MOD_CTRL, &k_dis, "\033[105;5u");
	SENDS(TAM_VTE_KEY_M, TAM_VTE_MOD_CTRL, &k_dis, "\033[109;5u");
	SENDS(TAM_VTE_KEY_A, TAM_VTE_MOD_CTRL, &k_dis, "\033[97;5u");
	SENDS(TAM_VTE_KEY_A, TAM_VTE_MOD_CTRL | TAM_VTE_MOD_SHIFT, &k_dis, "\033[97;6u");
	SENDS(TAM_VTE_KEY_BACKSPACE, TAM_VTE_MOD_CTRL, &k_dis, "\033[127;5u");
	SENDS(TAM_VTE_KEY_LEFTBRACE, TAM_VTE_MOD_CTRL, &k_dis, "\033[91;5u");
	SENDS(TAM_VTE_KEY_ESC, 0, &k_dis, "\033[27u");
	SENDS(TAM_VTE_KEY_A, TAM_VTE_MOD_META, &k_dis, "\033[97;9u");
	SENDS(TAM_VTE_KEY_TAB, TAM_VTE_MOD_SHIFT, &k_dis, "\033[9;2u");
	SENDS(TAM_VTE_KEY_ENTER, TAM_VTE_MOD_SHIFT, &k_dis, "\033[13;2u");
	/* Plain text and unmodified Enter/Tab/Backspace stay legacy under flag 1. */
	SENDS(TAM_VTE_KEY_A, 0, &k_dis, "a");
	SENDS(TAM_VTE_KEY_A, TAM_VTE_MOD_SHIFT, &k_dis, "A");
	SENDS(TAM_VTE_KEY_ENTER, 0, &k_dis, "\r");
	SENDS(TAM_VTE_KEY_TAB, 0, &k_dis, "\t");
	SENDS(TAM_VTE_KEY_BACKSPACE, 0, &k_dis, "\177");
	/* F1-F4 and cursor keys under disambiguate (F3 avoids CPR collision). */
	struct tam_vte_key_modes k_dis_app = { true, false, false, false,
		TAM_VTE_KITTY_DISAMBIGUATE, NULL };
	SENDS(TAM_VTE_KEY_UP, 0, &k_dis_app, "\033[A");
	SENDS(TAM_VTE_KEY_F1, 0, &k_dis, "\033[P");
	SENDS(TAM_VTE_KEY_F2, 0, &k_dis, "\033[Q");
	SENDS(TAM_VTE_KEY_F3, 0, &k_dis, "\033[13~");
	SENDS(TAM_VTE_KEY_F3, TAM_VTE_MOD_SHIFT, &k_dis, "\033[13;2~");
	SENDS(TAM_VTE_KEY_F4, 0, &k_dis, "\033[S");
	/* Keypad keys get distinct PUA codes under disambiguate. */
	struct tam_vte_key_modes k_dis_num = { false, false, true, false,
		TAM_VTE_KITTY_DISAMBIGUATE, NULL };
	SENDS(TAM_VTE_KEY_KP5, 0, &k_dis_num, "\033[57404;129u");
	SENDS(TAM_VTE_KEY_KP8, 0, &k_dis, "\033[57419u");
	SENDS(TAM_VTE_KEY_KPENTER, 0, &k_dis, "\033[57414u");

	/* Round-trip check: every legacy loss is now distinct. */
	struct kitty_decoded d1, d2;
	CHECK(kitty_rt(TAM_VTE_KEY_H, TAM_VTE_MOD_CTRL, TAM_VTE_KEY_PRESS, &k_dis, &d1) &&
		d1.final == 'u' && d1.key == 'h' && d1.mods == TAM_VTE_MOD_CTRL);
	CHECK(kitty_rt(TAM_VTE_KEY_BACKSPACE, TAM_VTE_MOD_CTRL, TAM_VTE_KEY_PRESS, &k_dis, &d2) &&
		d2.final == 'u' && d2.key == 127 && d2.mods == TAM_VTE_MOD_CTRL);
	CHECK(d1.key != d2.key);
	CHECK(kitty_rt(TAM_VTE_KEY_I, TAM_VTE_MOD_CTRL, TAM_VTE_KEY_PRESS, &k_dis, &d1) &&
		d1.key == 'i' && d1.mods == TAM_VTE_MOD_CTRL);
	CHECK(kitty_rt(TAM_VTE_KEY_M, TAM_VTE_MOD_CTRL, TAM_VTE_KEY_PRESS, &k_dis, &d1) &&
		d1.key == 'm' && d1.mods == TAM_VTE_MOD_CTRL);
	CHECK(kitty_rt(TAM_VTE_KEY_A, TAM_VTE_MOD_CTRL | TAM_VTE_MOD_SHIFT, TAM_VTE_KEY_PRESS,
		&k_dis, &d1) && d1.key == 'a' &&
		d1.mods == (TAM_VTE_MOD_CTRL | TAM_VTE_MOD_SHIFT));
	CHECK(kitty_rt(TAM_VTE_KEY_LEFTBRACE, TAM_VTE_MOD_CTRL, TAM_VTE_KEY_PRESS, &k_dis, &d1) &&
		kitty_rt(TAM_VTE_KEY_ESC, 0, TAM_VTE_KEY_PRESS, &k_dis, &d2) &&
		d1.key == '[' && d2.key == 27 && d1.key != d2.key);

	/* Flag 2: event types (press, repeat, release). */
	struct tam_vte_key_modes k_ev = { false, false, false, false,
		TAM_VTE_KITTY_DISAMBIGUATE | TAM_VTE_KITTY_EVENTS, NULL };
	SENDS_EV(TAM_VTE_KEY_A, TAM_VTE_MOD_CTRL, TAM_VTE_KEY_REPEAT, &k_ev, "\033[97;5:2u");
	SENDS_EV(TAM_VTE_KEY_A, TAM_VTE_MOD_CTRL, TAM_VTE_KEY_RELEASE, &k_ev, "\033[97;5:3u");
	SENDS_EV(TAM_VTE_KEY_UP, 0, TAM_VTE_KEY_RELEASE, &k_ev, "\033[1;1:3A");
	SENDS_EV(TAM_VTE_KEY_DELETE, 0, TAM_VTE_KEY_REPEAT, &k_ev, "\033[3;1:2~");
	SENDS_EV(TAM_VTE_KEY_ESC, 0, TAM_VTE_KEY_RELEASE, &k_ev, "\033[27;1:3u");
	/* Plain text release without ALL_KEYS sends nothing. */
	SENDS_EV(TAM_VTE_KEY_A, 0, TAM_VTE_KEY_RELEASE, &k_ev, "");
	SENDS_EV(TAM_VTE_KEY_ENTER, 0, TAM_VTE_KEY_RELEASE, &k_ev, "");

	/* Flag 4: alternate (shifted) keys. */
	struct tam_vte_key_modes k_alt = { false, false, false, false,
		TAM_VTE_KITTY_DISAMBIGUATE | TAM_VTE_KITTY_ALTERNATE, NULL };
	SENDS(TAM_VTE_KEY_A, TAM_VTE_MOD_CTRL | TAM_VTE_MOD_SHIFT, &k_alt, "\033[97:65;6u");
	SENDS(TAM_VTE_KEY_1, TAM_VTE_MOD_CTRL | TAM_VTE_MOD_SHIFT, &k_alt, "\033[49:33;6u");
	SENDS(TAM_VTE_KEY_A, TAM_VTE_MOD_CTRL, &k_alt, "\033[97;5u");
	SENDS(TAM_VTE_KEY_SPACE, TAM_VTE_MOD_CTRL | TAM_VTE_MOD_SHIFT, &k_alt, "\033[32;6u");

	/* Flag 8: all keys as escape codes (text, Enter/Tab/BS, modifiers). */
	struct tam_vte_key_modes k_all = { false, false, false, false,
		TAM_VTE_KITTY_ALL_KEYS | TAM_VTE_KITTY_EVENTS, NULL };
	SENDS_EV(TAM_VTE_KEY_A, 0, TAM_VTE_KEY_PRESS, &k_all, "\033[97u");
	SENDS_EV(TAM_VTE_KEY_A, 0, TAM_VTE_KEY_RELEASE, &k_all, "\033[97;1:3u");
	SENDS_EV(TAM_VTE_KEY_A, TAM_VTE_MOD_SHIFT, TAM_VTE_KEY_PRESS, &k_all, "\033[97;2u");
	SENDS_EV(TAM_VTE_KEY_ENTER, 0, TAM_VTE_KEY_PRESS, &k_all, "\033[13u");
	SENDS_EV(TAM_VTE_KEY_TAB, 0, TAM_VTE_KEY_PRESS, &k_all, "\033[9u");
	SENDS_EV(TAM_VTE_KEY_BACKSPACE, 0, TAM_VTE_KEY_PRESS, &k_all, "\033[127u");
	SENDS_EV(TAM_VTE_KEY_LEFTSHIFT, TAM_VTE_MOD_SHIFT, TAM_VTE_KEY_PRESS, &k_all,
		"\033[57441;2u");
	SENDS_EV(TAM_VTE_KEY_LEFTSHIFT, 0, TAM_VTE_KEY_RELEASE, &k_all, "\033[57441;1:3u");
	SENDS_EV(TAM_VTE_KEY_LEFTSHIFT, TAM_VTE_MOD_SHIFT, TAM_VTE_KEY_REPEAT, &k_all, "");
	SENDS_EV(TAM_VTE_KEY_CAPSLOCK, 0, TAM_VTE_KEY_PRESS, &k_all, "\033[57358u");

	/* Flag 16: associated text (with all 5 flags active). */
	struct tam_vte_key_modes k_full = { false, false, false, false,
		TAM_VTE_KITTY_MASK, NULL };
	struct tam_vte_key_modes k_full_caps = { false, false, false, true,
		TAM_VTE_KITTY_MASK, NULL };
	struct tam_vte_key_modes k_full_num = { false, false, true, false,
		TAM_VTE_KITTY_MASK, NULL };
	SENDS_EV(TAM_VTE_KEY_A, 0, TAM_VTE_KEY_PRESS, &k_full, "\033[97;;97u");
	SENDS_EV(TAM_VTE_KEY_A, TAM_VTE_MOD_SHIFT, TAM_VTE_KEY_PRESS, &k_full,
		"\033[97:65;2;65u");
	SENDS_EV(TAM_VTE_KEY_A, 0, TAM_VTE_KEY_PRESS, &k_full_caps, "\033[97;65;65u");
	SENDS_EV(TAM_VTE_KEY_A, 0, TAM_VTE_KEY_REPEAT, &k_full, "\033[97;1:2;97u");
	SENDS_EV(TAM_VTE_KEY_A, 0, TAM_VTE_KEY_RELEASE, &k_full, "\033[97;1:3u");
	SENDS_EV(TAM_VTE_KEY_A, TAM_VTE_MOD_CTRL, TAM_VTE_KEY_PRESS, &k_full, "\033[97;5u");
	SENDS_EV(TAM_VTE_KEY_KP5, 0, TAM_VTE_KEY_PRESS, &k_full_num, "\033[57404;129;53u");
	CHECK(kitty_rt(TAM_VTE_KEY_A, TAM_VTE_MOD_SHIFT, TAM_VTE_KEY_PRESS, &k_full, &d1) &&
		d1.key == 'a' && d1.shifted == 'A' && d1.mods == TAM_VTE_MOD_SHIFT &&
		d1.ev == TAM_VTE_KEY_PRESS && d1.text == 'A');

	/* Key trace (--keys, 0.1.1): evdev names, layout char, formatting,
	 * truncation safety, and byte-for-byte match with pty output. */
	CHECK(strcmp(tam_vte_evdev_name(TAM_VTE_KEY_ESC), "KEY_ESC") == 0);
	CHECK(strcmp(tam_vte_evdev_name(TAM_VTE_KEY_C), "KEY_C") == 0);
	CHECK(strcmp(tam_vte_evdev_name(TAM_VTE_KEY_LEFTCTRL), "KEY_LEFTCTRL") == 0);
	CHECK(strcmp(tam_vte_evdev_name(TAM_VTE_KEY_COMPOSE), "KEY_COMPOSE") == 0);
	CHECK(tam_vte_evdev_name(0) == NULL);
	CHECK(tam_vte_evdev_name(TAM_VTE_KEY_COUNT) == NULL);
	CHECK(tam_vte_evdev_name(9999) == NULL);

	CHECK(tam_vte_key_char(TAM_VTE_KEY_A, 0, &plain) == 'a');
	CHECK(tam_vte_key_char(TAM_VTE_KEY_A, TAM_VTE_MOD_SHIFT, &plain) == 'A');
	CHECK(tam_vte_key_char(TAM_VTE_KEY_KP5, 0, &num) == '5');
	CHECK(tam_vte_key_char(TAM_VTE_KEY_KP5, 0, &plain) == 0);
	CHECK(tam_vte_key_char(TAM_VTE_KEY_UP, 0, &plain) == 0);

	{
		char line[256];
		char seq[TAM_VTE_KEY_SEQ_MAX];
		size_t n;

		n = tam_vte_key_encode_event(TAM_VTE_KEY_C, TAM_VTE_MOD_CTRL, TAM_VTE_KEY_PRESS,
			&plain, seq);
		tam_vte_key_trace_format(line, sizeof(line), TAM_VTE_KEY_C, TAM_VTE_MOD_CTRL,
			TAM_VTE_KEY_PRESS, &plain, seq, n, NULL);
		CHECK(strcmp(line,
			"46 KEY_C press mods=Ctrl locks=- char='c' pty=\"\\x03\" [03]") == 0);

		n = tam_vte_key_encode_event(TAM_VTE_KEY_H, TAM_VTE_MOD_CTRL, TAM_VTE_KEY_PRESS,
			&k_dis, seq);
		tam_vte_key_trace_format(line, sizeof(line), TAM_VTE_KEY_H, TAM_VTE_MOD_CTRL,
			TAM_VTE_KEY_PRESS, &k_dis, seq, n, NULL);
		CHECK(strcmp(line,
			"35 KEY_H press mods=Ctrl locks=- char='h' kitty=1 "
			"pty=\"ESC[104;5u\" [1b 5b 31 30 34 3b 35 75]") == 0);

		n = tam_vte_key_encode_event(TAM_VTE_KEY_LEFTCTRL, TAM_VTE_MOD_CTRL,
			TAM_VTE_KEY_PRESS, &plain, seq);
		tam_vte_key_trace_format(line, sizeof(line), TAM_VTE_KEY_LEFTCTRL,
			TAM_VTE_MOD_CTRL, TAM_VTE_KEY_PRESS, &plain, seq, n, NULL);
		CHECK(strcmp(line,
			"29 KEY_LEFTCTRL press mods=Ctrl locks=- char=- pty=(none)") == 0);

		tam_vte_key_trace_format(line, sizeof(line), TAM_VTE_KEY_C,
			TAM_VTE_MOD_CTRL | TAM_VTE_MOD_SHIFT, TAM_VTE_KEY_PRESS, &plain,
			NULL, 0, "copy");
		CHECK(strcmp(line,
			"46 KEY_C press mods=Shift+Ctrl locks=- char='C' "
			"pty=(none) [copy]") == 0);

		struct tam_vte_key_modes both_locks = { false, false, true, true,
			TAM_VTE_KITTY_DISAMBIGUATE | TAM_VTE_KITTY_EVENTS, NULL };
		n = tam_vte_key_encode_event(TAM_VTE_KEY_A, TAM_VTE_MOD_ALT, TAM_VTE_KEY_RELEASE,
			&both_locks, seq);
		tam_vte_key_trace_format(line, sizeof(line), TAM_VTE_KEY_A, TAM_VTE_MOD_ALT,
			TAM_VTE_KEY_RELEASE, &both_locks, seq, n, NULL);
		CHECK(strstr(line, "30 KEY_A release mods=Alt locks=Caps+Num char='A' kitty=3") != NULL);

		/* Unknown evdev code and small-buffer truncation safety. */
		tam_vte_key_trace_format(line, sizeof(line), 200, 0, TAM_VTE_KEY_PRESS,
			&plain, NULL, 0, NULL);
		CHECK(strcmp(line,
			"200 UNKNOWN press mods=- locks=- char=- pty=(none)") == 0);
		char tiny[12];
		size_t wlen = tam_vte_key_trace_format(tiny, sizeof(tiny), TAM_VTE_KEY_A,
			0, TAM_VTE_KEY_PRESS, &plain, "a", 1, NULL);
		CHECK(wlen == 11 && tiny[11] == '\0');
		CHECK(tam_vte_key_trace_format(tiny, 0, TAM_VTE_KEY_A, 0, TAM_VTE_KEY_PRESS,
			&plain, "a", 1, NULL) == 0);

		/* Acceptance: hex bytes in --keys trace match exact pty bytes. */
		const struct {
			uint32_t code;
			unsigned mods;
			enum tam_vte_key_event ev;
			const struct tam_vte_key_modes *m;
		} cases[] = {
			{ TAM_VTE_KEY_A, 0, TAM_VTE_KEY_PRESS, &plain },
			{ TAM_VTE_KEY_C, TAM_VTE_MOD_CTRL, TAM_VTE_KEY_PRESS, &plain },
			{ TAM_VTE_KEY_UP, TAM_VTE_MOD_CTRL, TAM_VTE_KEY_PRESS, &plain },
			{ TAM_VTE_KEY_BACKSPACE, TAM_VTE_MOD_ALT, TAM_VTE_KEY_PRESS, &plain },
			{ TAM_VTE_KEY_H, TAM_VTE_MOD_CTRL, TAM_VTE_KEY_PRESS, &k_dis },
			{ TAM_VTE_KEY_A, TAM_VTE_MOD_SHIFT, TAM_VTE_KEY_PRESS, &k_full },
			{ TAM_VTE_KEY_A, TAM_VTE_MOD_CTRL, TAM_VTE_KEY_REPEAT, &k_ev },
			{ TAM_VTE_KEY_A, TAM_VTE_MOD_CTRL, TAM_VTE_KEY_RELEASE, &k_ev },
			{ TAM_VTE_KEY_KP5, 0, TAM_VTE_KEY_PRESS, &k_full_num },
		};
		for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
			n = tam_vte_key_encode_event(cases[i].code, cases[i].mods,
				cases[i].ev, cases[i].m, seq);
			tam_vte_key_trace_format(line, sizeof(line), cases[i].code,
				cases[i].mods, cases[i].ev, cases[i].m,
				seq, n, NULL);
			const char *lb = strrchr(line, '[');
			const char *rb = strrchr(line, ']');
			CHECK(lb != NULL && rb != NULL && rb > lb);
			unsigned char parsed[TAM_VTE_KEY_SEQ_MAX];
			size_t pn = 0;
			const char *p = lb + 1;
			while (p < rb && pn < sizeof(parsed)) {
				unsigned val = 0;
				int consumed = 0;
				if (sscanf(p, "%2x%n", &val, &consumed) != 1 ||
				    consumed != 2)
					break;
				parsed[pn++] = (unsigned char)val;
				p += consumed;
				if (p < rb && *p == ' ')
					p++;
			}
			CHECK(pn == n && memcmp(parsed, seq, n) == 0);
		}
	}

	/* Compiled-in layouts, AltGr, UTF-8, dead keys, and Compose (0.1.2). */
	{
		CHECK(tam_vte_layout_count() == 7);
		const struct tam_vte_layout *l_us = tam_vte_layout_find("us");
		const struct tam_vte_layout *l_intl = tam_vte_layout_find("us-intl");
		const struct tam_vte_layout *l_dvorak = tam_vte_layout_find("dvorak");
		const struct tam_vte_layout *l_colemak = tam_vte_layout_find("colemak");
		const struct tam_vte_layout *l_uk = tam_vte_layout_find("uk");
		const struct tam_vte_layout *l_de = tam_vte_layout_find("de");
		const struct tam_vte_layout *l_fr = tam_vte_layout_find("fr");
		CHECK(l_us != NULL && l_us == tam_vte_layout_default());
		CHECK(l_intl != NULL && l_dvorak != NULL && l_colemak != NULL);
		CHECK(l_uk != NULL && l_de != NULL && l_fr != NULL);
		CHECK(tam_vte_layout_find("nonexistent") == NULL);
		CHECK(tam_vte_layout_find("") == NULL);
		CHECK(tam_vte_layout_find(NULL) == NULL);

		/* RightAlt is Alt on us/dvorak, AltGr on us-intl/colemak/uk/de/fr. */
		struct tam_vte_kbd ks;
		tam_vte_kbd_init(&ks);
		tam_vte_kbd_key(&ks, TAM_VTE_KEY_RIGHTALT, true);
		CHECK(tam_vte_kbd_mods(&ks) == TAM_VTE_MOD_ALT);
		tam_vte_kbd_set_layout(&ks, l_intl);
		CHECK(tam_vte_kbd_mods(&ks) == TAM_VTE_MOD_ALTGR);
		tam_vte_kbd_key(&ks, TAM_VTE_KEY_LEFTALT, true);
		CHECK(tam_vte_kbd_mods(&ks) == (TAM_VTE_MOD_ALT | TAM_VTE_MOD_ALTGR));
		tam_vte_kbd_set_layout(&ks, l_dvorak);
		CHECK(tam_vte_kbd_mods(&ks) == TAM_VTE_MOD_ALT);
		tam_vte_kbd_leave(&ks);

		/* Layout lookups across all 7 layouts (base, Shift, AltGr, Caps). */
		/* us-intl */
		CHECK(tam_vte_layout_lookup(l_intl, TAM_VTE_KEY_E, TAM_VTE_MOD_ALTGR, false) == 0x00e9u); /* é */
		CHECK(tam_vte_layout_lookup(l_intl, TAM_VTE_KEY_E, TAM_VTE_MOD_ALTGR | TAM_VTE_MOD_SHIFT, false) == 0x00c9u); /* É */
		CHECK(tam_vte_layout_lookup(l_intl, TAM_VTE_KEY_E, TAM_VTE_MOD_ALTGR, true) == 0x00c9u); /* CapsLock + AltGr */
		CHECK(tam_vte_layout_lookup(l_intl, TAM_VTE_KEY_5, TAM_VTE_MOD_ALTGR, false) == 0x20acu); /* € */
		CHECK(tam_vte_layout_lookup(l_intl, TAM_VTE_KEY_APOSTROPHE, 0, false) ==
			(TAM_VTE_KEY_DEAD_BIT | TAM_VTE_DEAD_ACUTE));
		CHECK(tam_vte_layout_lookup(l_intl, TAM_VTE_KEY_APOSTROPHE, TAM_VTE_MOD_SHIFT, false) ==
			(TAM_VTE_KEY_DEAD_BIT | TAM_VTE_DEAD_DIAERESIS));
		CHECK(strcmp(tam_vte_dead_key_name(TAM_VTE_KEY_DEAD_BIT | TAM_VTE_DEAD_ACUTE),
			"dead_acute") == 0);
		CHECK(tam_vte_dead_key_name('a') == NULL);

		/* dvorak */
		CHECK(tam_vte_layout_lookup(l_dvorak, TAM_VTE_KEY_S, 0, false) == 'o');
		CHECK(tam_vte_layout_lookup(l_dvorak, TAM_VTE_KEY_D, TAM_VTE_MOD_SHIFT, false) == 'E');
		CHECK(tam_vte_layout_lookup(l_dvorak, TAM_VTE_KEY_Q, 0, false) == '\'');

		/* colemak */
		CHECK(tam_vte_layout_lookup(l_colemak, TAM_VTE_KEY_E, 0, false) == 'f');
		CHECK(tam_vte_layout_lookup(l_colemak, TAM_VTE_KEY_K, 0, false) == 'e');
		CHECK(tam_vte_layout_lookup(l_colemak, TAM_VTE_KEY_K, TAM_VTE_MOD_ALTGR, false) == 0x00e9u); /* é */
		CHECK(tam_vte_layout_lookup(l_colemak, TAM_VTE_KEY_MINUS, TAM_VTE_MOD_ALTGR | TAM_VTE_MOD_SHIFT, false) == 0x2014u); /* — */

		/* uk */
		CHECK(tam_vte_layout_lookup(l_uk, TAM_VTE_KEY_3, TAM_VTE_MOD_SHIFT, false) == 0x00a3u); /* £ */
		CHECK(tam_vte_layout_lookup(l_uk, TAM_VTE_KEY_2, TAM_VTE_MOD_SHIFT, false) == '"');
		CHECK(tam_vte_layout_lookup(l_uk, TAM_VTE_KEY_APOSTROPHE, TAM_VTE_MOD_SHIFT, false) == '@');
		CHECK(tam_vte_layout_lookup(l_uk, TAM_VTE_KEY_102ND, 0, false) == '\\');

		/* de */
		CHECK(tam_vte_layout_lookup(l_de, TAM_VTE_KEY_Y, 0, false) == 'z');
		CHECK(tam_vte_layout_lookup(l_de, TAM_VTE_KEY_Z, 0, false) == 'y');
		CHECK(tam_vte_layout_lookup(l_de, TAM_VTE_KEY_MINUS, 0, false) == 0x00dfu); /* ß */
		CHECK(tam_vte_layout_lookup(l_de, TAM_VTE_KEY_APOSTROPHE, 0, false) == 0x00e4u); /* ä */
		CHECK(tam_vte_layout_lookup(l_de, TAM_VTE_KEY_APOSTROPHE, 0, true) == 0x00c4u); /* Ä via Caps */
		CHECK(tam_vte_layout_lookup(l_de, TAM_VTE_KEY_Q, TAM_VTE_MOD_ALTGR, false) == '@');
		CHECK(tam_vte_layout_lookup(l_de, TAM_VTE_KEY_102ND, TAM_VTE_MOD_ALTGR, false) == '|');

		/* fr */
		CHECK(tam_vte_layout_lookup(l_fr, TAM_VTE_KEY_Q, 0, false) == 'a');
		CHECK(tam_vte_layout_lookup(l_fr, TAM_VTE_KEY_W, 0, false) == 'z');
		CHECK(tam_vte_layout_lookup(l_fr, TAM_VTE_KEY_2, 0, false) == 0x00e9u); /* é */
		CHECK(tam_vte_layout_lookup(l_fr, TAM_VTE_KEY_2, 0, true) == 0x00e9u); /* Caps doesn't turn é into 2 */
		CHECK(tam_vte_layout_lookup(l_fr, TAM_VTE_KEY_E, TAM_VTE_MOD_ALTGR, false) == 0x20acu); /* € */

		/* UTF-8 encoding in legacy and Kitty modes. */
		struct tam_vte_key_modes m_intl = { false, false, false, false, 0, l_intl };
		struct tam_vte_key_modes m_intl_kdis = { false, false, false, false,
			TAM_VTE_KITTY_DISAMBIGUATE, l_intl };
		struct tam_vte_key_modes m_intl_kfull = { false, false, false, false,
			TAM_VTE_KITTY_MASK, l_intl };
		SENDS(TAM_VTE_KEY_E, TAM_VTE_MOD_ALTGR, &m_intl, "\xc3\xa9");          /* é */
		SENDS(TAM_VTE_KEY_5, TAM_VTE_MOD_ALTGR, &m_intl, "\xe2\x82\xac");      /* € */
		SENDS(TAM_VTE_KEY_E, TAM_VTE_MOD_ALTGR | TAM_VTE_MOD_ALT, &m_intl, "\033\xc3\xa9");
		SENDS(TAM_VTE_KEY_APOSTROPHE, 0, &m_intl, "");                     /* dead key emits nothing directly */
		SENDS(TAM_VTE_KEY_E, TAM_VTE_MOD_ALTGR, &m_intl_kdis, "\xc3\xa9");      /* plain UTF-8 under disambig */
		SENDS_EV(TAM_VTE_KEY_E, TAM_VTE_MOD_ALTGR, TAM_VTE_KEY_PRESS, &m_intl_kfull,
			"\033[101;;233u");                                    /* CSI u with é text */

		/* Dead-key state machine. */
		struct tam_vte_compose comp;
		uint32_t out_cp = 0;
		tam_vte_compose_init(&comp);
		CHECK(!tam_vte_compose_active(&comp));
		CHECK(tam_vte_compose_feed(&comp, 'a', &out_cp) == TAM_VTE_COMPOSE_IDLE);
		CHECK(tam_vte_compose_feed(&comp, TAM_VTE_KEY_DEAD_BIT | TAM_VTE_DEAD_ACUTE, &out_cp) ==
			TAM_VTE_COMPOSE_PENDING);
		CHECK(tam_vte_compose_active(&comp));
		CHECK(tam_vte_compose_feed(&comp, 'e', &out_cp) == TAM_VTE_COMPOSE_DONE &&
			out_cp == 0x00e9u); /* é */
		CHECK(!tam_vte_compose_active(&comp));
		/* Dead key + space -> fallback ASCII; dead + dead -> spacing accent. */
		CHECK(tam_vte_compose_feed(&comp, TAM_VTE_KEY_DEAD_BIT | TAM_VTE_DEAD_ACUTE, &out_cp) ==
			TAM_VTE_COMPOSE_PENDING);
		CHECK(tam_vte_compose_feed(&comp, ' ', &out_cp) == TAM_VTE_COMPOSE_DONE &&
			out_cp == '\'');
		CHECK(tam_vte_compose_feed(&comp, TAM_VTE_KEY_DEAD_BIT | TAM_VTE_DEAD_ACUTE, &out_cp) ==
			TAM_VTE_COMPOSE_PENDING);
		CHECK(tam_vte_compose_feed(&comp, TAM_VTE_KEY_DEAD_BIT | TAM_VTE_DEAD_ACUTE, &out_cp) ==
			TAM_VTE_COMPOSE_DONE && out_cp == 0x00b4u); /* ´ */
		/* Dead tilde + n -> ñ; dead diaeresis + U -> Ü; mismatch cancels. */
		CHECK(tam_vte_compose_feed(&comp, TAM_VTE_KEY_DEAD_BIT | TAM_VTE_DEAD_TILDE, &out_cp) ==
			TAM_VTE_COMPOSE_PENDING);
		CHECK(tam_vte_compose_feed(&comp, 'n', &out_cp) == TAM_VTE_COMPOSE_DONE &&
			out_cp == 0x00f1u); /* ñ */
		CHECK(tam_vte_compose_feed(&comp, TAM_VTE_KEY_DEAD_BIT | TAM_VTE_DEAD_DIAERESIS, &out_cp) ==
			TAM_VTE_COMPOSE_PENDING);
		CHECK(tam_vte_compose_feed(&comp, 'U', &out_cp) == TAM_VTE_COMPOSE_DONE &&
			out_cp == 0x00dcu); /* Ü */
		CHECK(tam_vte_compose_feed(&comp, TAM_VTE_KEY_DEAD_BIT | TAM_VTE_DEAD_ACUTE, &out_cp) ==
			TAM_VTE_COMPOSE_PENDING);
		CHECK(tam_vte_compose_feed(&comp, 'x', &out_cp) == TAM_VTE_COMPOSE_CANCELLED);
		CHECK(!tam_vte_compose_active(&comp));

		/* Multi-key Compose sequences (2-key and 3-key). */
		CHECK(tam_vte_compose_feed(&comp, TAM_VTE_COMPOSE_START, &out_cp) == TAM_VTE_COMPOSE_PENDING);
		CHECK(tam_vte_compose_feed(&comp, 'c', &out_cp) == TAM_VTE_COMPOSE_PENDING);
		CHECK(tam_vte_compose_feed(&comp, '=', &out_cp) == TAM_VTE_COMPOSE_DONE &&
			out_cp == 0x20acu); /* € */
		CHECK(tam_vte_compose_feed(&comp, TAM_VTE_COMPOSE_START, &out_cp) == TAM_VTE_COMPOSE_PENDING);
		CHECK(tam_vte_compose_feed(&comp, '-', &out_cp) == TAM_VTE_COMPOSE_PENDING);
		CHECK(tam_vte_compose_feed(&comp, '-', &out_cp) == TAM_VTE_COMPOSE_PENDING);
		CHECK(tam_vte_compose_feed(&comp, '-', &out_cp) == TAM_VTE_COMPOSE_DONE &&
			out_cp == 0x2014u); /* — */
		CHECK(tam_vte_compose_feed(&comp, TAM_VTE_COMPOSE_START, &out_cp) == TAM_VTE_COMPOSE_PENDING);
		CHECK(tam_vte_compose_feed(&comp, '(', &out_cp) == TAM_VTE_COMPOSE_PENDING);
		CHECK(tam_vte_compose_feed(&comp, 'c', &out_cp) == TAM_VTE_COMPOSE_PENDING);
		CHECK(tam_vte_compose_feed(&comp, ')', &out_cp) == TAM_VTE_COMPOSE_DONE &&
			out_cp == 0x00a9u); /* © */
		/* Compose mismatch cancels cleanly. */
		CHECK(tam_vte_compose_feed(&comp, TAM_VTE_COMPOSE_START, &out_cp) == TAM_VTE_COMPOSE_PENDING);
		CHECK(tam_vte_compose_feed(&comp, 'q', &out_cp) == TAM_VTE_COMPOSE_CANCELLED);
		CHECK(!tam_vte_compose_active(&comp));

		/* tam_vte_key_encode_text encodes composed codepoints as UTF-8. */
		char seq[TAM_VTE_KEY_SEQ_MAX];
		CHECK(tam_vte_key_encode_text(0x2014u, seq) == 3 &&
			memcmp(seq, "\xe2\x80\x94", 3) == 0);

		/* --keys trace shows AltGr and dead keys cleanly. */
		char line[256];
		size_t n = tam_vte_key_encode_event(TAM_VTE_KEY_E, TAM_VTE_MOD_ALTGR,
			TAM_VTE_KEY_PRESS, &m_intl, seq);
		tam_vte_key_trace_format(line, sizeof(line), TAM_VTE_KEY_E, TAM_VTE_MOD_ALTGR,
			TAM_VTE_KEY_PRESS, &m_intl, seq, n, NULL);
		CHECK(strstr(line, "mods=AltGr") != NULL);
		CHECK(strstr(line, "char=U+00E9") != NULL);
		CHECK(strstr(line, "[c3 a9]") != NULL);

		tam_vte_key_trace_format(line, sizeof(line), TAM_VTE_KEY_APOSTROPHE, 0,
			TAM_VTE_KEY_PRESS, &m_intl, NULL, 0, "dead_acute");
		CHECK(strstr(line, "char=dead_acute") != NULL);
		CHECK(strstr(line, "[dead_acute]") != NULL);

		/* --keys IME trace formatting (text-input-v3). */
		tam_vte_key_trace_ime(line, sizeof(line), "commit", "\xe3\x81\x82", 3, 0, 0);
		CHECK(strstr(line, "ime commit pty=") != NULL);
		CHECK(strstr(line, "[e3 81 82]") != NULL);
		tam_vte_key_trace_ime(line, sizeof(line), "preedit", "nihao", 5, 0, 5);
		CHECK(strcmp(line, "ime preedit cursor=0..5 text=\"nihao\"") == 0);
		tam_vte_key_trace_ime(line, sizeof(line), "preedit", NULL, 0, 0, 0);
		CHECK(strcmp(line, "ime preedit (clear)") == 0);
	}

	CHECK_DONE("test_keys");
}
