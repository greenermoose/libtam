/* Dead-key and Compose sequences, matched by libtam-keymap.
 *
 * The rules live in libtam (tam_compose(3)). This file only translates our
 * layout symbols, a Unicode codepoint or TAM_VTE_KEY_DEAD_BIT | id, to keysyms. */
#include "tam_vte_keys.h"

static tam_keysym_t keysym(uint32_t sym)
{
	static const tam_keysym_t dead[TAM_VTE_DEAD_COUNT] = {
		[0] = TAM_KEYSYM_Multi_key, /* TAM_VTE_COMPOSE_START */
		[TAM_VTE_DEAD_ACUTE] = TAM_KEYSYM_dead_acute,
		[TAM_VTE_DEAD_GRAVE] = TAM_KEYSYM_dead_grave,
		[TAM_VTE_DEAD_CIRCUMFLEX] = TAM_KEYSYM_dead_circumflex,
		[TAM_VTE_DEAD_TILDE] = TAM_KEYSYM_dead_tilde,
		[TAM_VTE_DEAD_DIAERESIS] = TAM_KEYSYM_dead_diaeresis,
		[TAM_VTE_DEAD_CEDILLA] = TAM_KEYSYM_dead_cedilla,
		[TAM_VTE_DEAD_RING] = TAM_KEYSYM_dead_abovering,
	};
	if (sym == 0)
		return TAM_KEYSYM_NO_SYMBOL;
	if ((sym & TAM_VTE_KEY_DEAD_BIT) != 0) {
		uint32_t id = sym & ~TAM_VTE_KEY_DEAD_BIT;
		return id < TAM_VTE_DEAD_COUNT ? dead[id] : TAM_KEYSYM_NO_SYMBOL;
	}
	return 0x01000000u | sym; /* the keysym form of any codepoint */
}

void tam_vte_compose_init(struct tam_vte_compose *c)
{
	tam_compose_init(&c->state);
}

void tam_vte_compose_reset(struct tam_vte_compose *c)
{
	tam_compose_reset(&c->state);
}

bool tam_vte_compose_active(const struct tam_vte_compose *c)
{
	return tam_compose_active(&c->state);
}

enum tam_vte_compose_status tam_vte_compose_feed(struct tam_vte_compose *c, uint32_t sym,
	uint32_t *out_cp)
{
	switch (tam_compose_feed(&c->state, keysym(sym), out_cp)) {
	case TAM_COMPOSE_PENDING: return TAM_VTE_COMPOSE_PENDING;
	case TAM_COMPOSE_COMPLETED: return TAM_VTE_COMPOSE_DONE;
	case TAM_COMPOSE_CANCELLED: return TAM_VTE_COMPOSE_CANCELLED;
	case TAM_COMPOSE_IDLE: break;
	}
	return TAM_VTE_COMPOSE_IDLE;
}
