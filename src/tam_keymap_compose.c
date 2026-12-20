/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Dead-key and Compose sequence matcher over the table compiled from
 * layouts/compose. Its own archive member: programs that only need keymaps
 * do not link the rules. Zero heap allocations; all state is the caller's. */
#include "tam_keymap.h"

#include <string.h>

/* Table symbols are Unicode scalars, or a keysym with this bit set for the
 * keys that start a sequence. The bit keeps dead_acute (0xfe51) apart from
 * the character U+FE51. */
#define TRIGGER_BIT 0x80000000u
#define TRIGGER(name) (TRIGGER_BIT | TAM_KEYSYM_##name)

struct compose_rule {
	uint8_t len;
	uint32_t seq[TAM_COMPOSE_MAX];
	uint32_t result;
};

#include "compose_rules_gen.h"

static uint32_t table_symbol(tam_keysym_t sym)
{
	switch (sym) {
	case TAM_KEYSYM_Multi_key:
	case TAM_KEYSYM_dead_grave:
	case TAM_KEYSYM_dead_acute:
	case TAM_KEYSYM_dead_circumflex:
	case TAM_KEYSYM_dead_tilde:
	case TAM_KEYSYM_dead_diaeresis:
	case TAM_KEYSYM_dead_abovering:
	case TAM_KEYSYM_dead_cedilla:
		return TRIGGER_BIT | sym;
	default:
		return tam_keysym_to_utf32(sym);
	}
}

static bool matches(const struct compose_rule *r, const struct tam_compose *c)
{
	if (r->len < c->len)
		return false;
	for (uint8_t i = 0; i < c->len; i++) {
		if (r->seq[i] != c->seq[i])
			return false;
	}
	return true;
}

void tam_compose_init(struct tam_compose *c)
{
	memset(c, 0, sizeof(*c));
}

void tam_compose_reset(struct tam_compose *c)
{
	c->len = 0;
}

bool tam_compose_active(const struct tam_compose *c)
{
	return c->len > 0;
}

enum tam_compose_status tam_compose_feed(struct tam_compose *c,
	tam_keysym_t sym, uint32_t *out_cp)
{
	if (out_cp != NULL)
		*out_cp = 0;
	if (sym == TAM_KEYSYM_NO_SYMBOL)
		return c->len > 0 ? TAM_COMPOSE_PENDING : TAM_COMPOSE_IDLE;

	uint32_t s = table_symbol(sym);
	/* Compose always starts over, even inside a sequence. */
	if (c->len == 0 || sym == TAM_KEYSYM_Multi_key) {
		if ((s & TRIGGER_BIT) == 0)
			return TAM_COMPOSE_IDLE;
		c->seq[0] = s;
		c->len = 1;
		return TAM_COMPOSE_PENDING;
	}

	/* No rule is a prefix of another, so a pending sequence is always
	 * shorter than the longest rule and there is room for one more. */
	if (c->len < TAM_COMPOSE_MAX) {
		c->seq[c->len++] = s;
		for (size_t i = 0; i < sizeof(compose_rules) / sizeof(compose_rules[0]); i++) {
			const struct compose_rule *r = &compose_rules[i];
			if (!matches(r, c))
				continue;
			if (r->len > c->len)
				return TAM_COMPOSE_PENDING;
			if (out_cp != NULL)
				*out_cp = r->result;
			tam_compose_reset(c);
			return TAM_COMPOSE_COMPLETED;
		}
	}
	tam_compose_reset(c);
	return TAM_COMPOSE_CANCELLED;
}
