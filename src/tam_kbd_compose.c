/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Compose fed with keyboard symbols. Its own archive member, so that
 * programs which only track keys do not link the Compose rules. */
#include "tam_keymap_internal.h"

enum tam_compose_status tam_kbd_compose_feed(struct tam_compose *c,
	uint32_t sym, uint32_t *out_cp)
{
	tam_keysym_t keysym = sym == TAM_KBD_COMPOSE ? TAM_KEYSYM_Multi_key :
		(sym & TAM_KBD_DEAD_BIT) != 0 ? tam_km_entry_to_sym(sym) :
		sym == 0 ? TAM_KEYSYM_NO_SYMBOL :
		0x01000000u | sym; /* the keysym form of any code point */
	return tam_compose_feed(c, keysym, out_cp);
}
