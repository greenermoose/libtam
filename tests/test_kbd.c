/* SPDX-License-Identifier: GPL-3.0-or-later */
/* tam_kbd: the session keymap and its groups, modifiers from held keys and
 * from the compositor, the keypad, and Compose fed with key symbols. The
 * layouts themselves are checked through the terminal in test_vte_keys.c. */
#include <string.h>

#include "check.h"
#include "tam_kbd.h"

enum { ESC = 1, K1 = 2, Y = 21, E = 18, ENTER = 28, A = 30, LSHIFT = 42,
	LALT = 56, KP7 = 71, KPMINUS = 74, KPDOT = 83, RALT = 100, LMETA = 125,
	MENU = 127 };

static void compile(struct tam_keymap *km, const char *layouts,
	const char *options)
{
	const struct tam_keymap_spec spec = { .layouts = layouts,
		.options = options };
	CHECK(tam_keymap_compile(km, &spec, NULL) == TAM_KEYMAP_OK);
}

static void test_layouts(void)
{
	CHECK(tam_kbd_layout_count() == tam_keymap_builtin_count());
	CHECK(tam_kbd_layout_default() == tam_kbd_layout_at(0));
	CHECK(strcmp(tam_kbd_layout_default()->name, "us") == 0);
	CHECK(tam_kbd_layout_at(tam_kbd_layout_count()) == NULL);
	CHECK(tam_kbd_layout_find(NULL) == NULL && tam_kbd_layout_find("") == NULL);
	/* Every table entry agrees with the keymap built from the same layout. */
	for (size_t i = 0; i < tam_kbd_layout_count(); i++) {
		const struct tam_kbd_layout *l = tam_kbd_layout_at(i);
		struct tam_keymap km;
		compile(&km, l->name, NULL);
		CHECK(tam_kbd_layout_find(l->name) == l);
		for (uint32_t code = 0; code < TAM_KBD_KEYS; code++)
			for (uint32_t level = 0; level < 4; level++) {
				uint32_t sym = l->map[code][level];
				if (sym != 0 && !(sym & TAM_KBD_DEAD_BIT) && code < 55)
					CHECK(tam_keysym_to_utf32(tam_keymap_key_sym_by_level(
						&km, code, 0, level)) == sym);
			}
	}
}

static void test_session_keymap(void)
{
	struct tam_keymap km;
	struct tam_kbd k;
	compile(&km, "us,de", NULL);
	tam_kbd_init(&k);
	uint32_t serial = k.serial;
	tam_kbd_keymap(&k, &km);
	CHECK(k.serial != serial && tam_kbd_char(&k, Y) == 'y');
	serial = k.serial;
	tam_kbd_keymap(&k, &km); /* the same map again changes nothing */
	CHECK(k.serial == serial);
	tam_kbd_group(&k, 1);
	CHECK(k.serial != serial && tam_kbd_char(&k, Y) == 'z');
	tam_kbd_group(&k, 9); /* out of range: the first group */
	CHECK(tam_kbd_char(&k, Y) == 'y');
	tam_kbd_group(&k, 1);
	tam_kbd_set_layout(&k, NULL); /* forgets the session */
	CHECK(tam_kbd_char(&k, Y) == 'y' && k.group == 0);

	/* A compose: option makes a Compose key of a modifier. */
	CHECK(tam_kbd_char(&k, MENU) == 0);
	compile(&km, "de", "compose:ralt");
	tam_kbd_keymap(&k, &km);
	CHECK(tam_kbd_char(&k, RALT) == TAM_KBD_COMPOSE);
	tam_kbd_key(&k, RALT, true);
	CHECK(tam_kbd_mods(&k) == 0);
	tam_kbd_keymap(&k, NULL);
	CHECK(tam_kbd_mods(&k) == TAM_KBD_ALT); /* US: a plain Alt */
}

static void test_state(void)
{
	struct tam_kbd k;
	tam_kbd_init(&k);
	CHECK(tam_kbd_char(&k, A) == 'a' && tam_kbd_char(&k, K1) == '1');
	CHECK(tam_kbd_char(&k, ENTER) == 0 && tam_kbd_char(&k, ESC) == 0);
	CHECK(tam_kbd_char(&k, 4000) == 0);
	tam_kbd_key(&k, 4000, true); /* outside the table: ignored */
	const uint32_t held[] = { LSHIFT, 4000 };
	tam_kbd_enter(&k, held, 2);
	CHECK(tam_kbd_mods(&k) == TAM_KBD_SHIFT && tam_kbd_char(&k, K1) == '!');
	tam_kbd_leave(&k);
	CHECK(tam_kbd_mods(&k) == 0);
	tam_kbd_locks(&k, TAM_KEYMAP_MOD_LOCK);
	CHECK(tam_kbd_char(&k, A) == 'A' && tam_kbd_char(&k, K1) == '1');

	/* The keypad types digits only with Num Lock; Shift inverts it. */
	tam_kbd_locks(&k, 0);
	CHECK(tam_kbd_char(&k, KP7) == 0 && tam_kbd_char(&k, KPMINUS) == '-');
	tam_kbd_locks(&k, TAM_KEYMAP_MOD_MOD2);
	CHECK(tam_kbd_char(&k, KP7) == '7' && tam_kbd_char(&k, KPDOT) == '.');
	tam_kbd_key(&k, LSHIFT, true);
	CHECK(tam_kbd_char(&k, KP7) == 0);

	/* The compositor's modifiers win over the keys held. */
	tam_kbd_modifiers(&k, TAM_KEYMAP_MOD_CTRL | TAM_KEYMAP_MOD_MOD4, 0);
	CHECK(tam_kbd_mods(&k) == (TAM_KBD_CTRL | TAM_KBD_META));
	tam_kbd_init(&k);
	tam_kbd_set_layout(&k, tam_kbd_layout_find("de"));
	tam_kbd_key(&k, RALT, true);
	CHECK(tam_kbd_mods(&k) == TAM_KBD_ALTGR && tam_kbd_char(&k, E) == 0x20ac);
	tam_kbd_key(&k, LALT, true);
	CHECK(tam_kbd_mods(&k) == (TAM_KBD_ALTGR | TAM_KBD_ALT));
	CHECK(tam_kbd_is_modifier(LMETA) && !tam_kbd_is_modifier(A));
}

static void test_compose(void)
{
	struct tam_compose c;
	uint32_t cp = 0;
	tam_compose_init(&c);
	const uint32_t acute = TAM_KBD_DEAD_BIT | TAM_KBD_DEAD_ACUTE;
	CHECK(tam_kbd_compose_feed(&c, 'e', &cp) == TAM_COMPOSE_IDLE);
	CHECK(tam_kbd_compose_feed(&c, acute, &cp) == TAM_COMPOSE_PENDING);
	CHECK(tam_kbd_compose_feed(&c, 'e', &cp) == TAM_COMPOSE_COMPLETED &&
		cp == 0xe9);
	CHECK(tam_kbd_compose_feed(&c, TAM_KBD_COMPOSE, &cp) == TAM_COMPOSE_PENDING);
	CHECK(tam_kbd_compose_feed(&c, '\'', &cp) == TAM_COMPOSE_PENDING);
	CHECK(tam_kbd_compose_feed(&c, 'e', &cp) == TAM_COMPOSE_COMPLETED &&
		cp == 0xe9);
	CHECK(strcmp(tam_kbd_dead_name(acute), "dead_acute") == 0);
	CHECK(tam_kbd_dead_name('a') == NULL);
	CHECK(tam_kbd_dead_name(TAM_KBD_DEAD_BIT | 99) == NULL);
}

int main(void)
{
	test_layouts();
	test_session_keymap();
	test_state();
	test_compose();
	CHECK_DONE("test_kbd");
}
