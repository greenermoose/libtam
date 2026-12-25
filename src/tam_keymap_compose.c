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

/* --- Whole-string results and user rules --- */

#define BUILTIN_COUNT (sizeof(compose_rules) / sizeof(compose_rules[0]))

_Static_assert(BUILTIN_COUNT <= TAM_COMPOSE_HIDDEN_WORDS * 64u,
	"raise TAM_COMPOSE_HIDDEN_WORDS");

/* A user rule in table symbols. Returns its length, or 0 with `code` set. */
static uint8_t user_sequence(const struct tam_compose_user_rule *r,
	uint32_t seq[TAM_COMPOSE_TEXT_SEQ_MAX], enum tam_compose_rules_code *code)
{
	*code = TAM_COMPOSE_RULES_BAD_LENGTH;
	if (r->syms == NULL || r->count == 0 || r->count > TAM_COMPOSE_USER_MAX)
		return 0;
	uint8_t len = 0;
	if ((table_symbol(r->syms[0]) & TRIGGER_BIT) == 0)
		seq[len++] = TRIGGER(Multi_key);
	for (uint8_t i = 0; i < r->count; i++) {
		uint32_t s = table_symbol(r->syms[i]);
		/* 0 has no character; a later Multi_key starts over. */
		if (s == 0 || (i > 0 && r->syms[i] == TAM_KEYSYM_Multi_key)) {
			*code = TAM_COMPOSE_RULES_BAD_SYMBOL;
			return 0;
		}
		seq[len++] = s;
	}
	/* A sequence of one key would have to complete as it starts. */
	if (len < 2)
		return 0;
	*code = TAM_COMPOSE_RULES_OK;
	return len;
}

/* Strict UTF-8 without NUL. */
static bool valid_text(const char *text, size_t len)
{
	const unsigned char *p = (const unsigned char *)text;
	if (text == NULL || len == 0 || len > TAM_COMPOSE_TEXT_MAX)
		return false;
	for (size_t i = 0; i < len;) {
		unsigned char b = p[i];
		uint32_t cp, min;
		size_t need;
		if (b == 0)
			return false;
		if (b < 0x80u) {
			i++;
			continue;
		}
		if ((b & 0xe0u) == 0xc0u) {
			need = 1; cp = b & 0x1fu; min = 0x80u;
		} else if ((b & 0xf0u) == 0xe0u) {
			need = 2; cp = b & 0x0fu; min = 0x800u;
		} else if ((b & 0xf8u) == 0xf0u) {
			need = 3; cp = b & 0x07u; min = 0x10000u;
		} else {
			return false;
		}
		if (len - i <= need)
			return false;
		for (size_t k = 1; k <= need; k++) {
			if ((p[i + k] & 0xc0u) != 0x80u)
				return false;
			cp = (cp << 6) | (p[i + k] & 0x3fu);
		}
		if (cp < min || cp > 0x10ffffu || (cp >= 0xd800u && cp <= 0xdfffu))
			return false;
		i += need + 1;
	}
	return true;
}

/* True when one sequence equals or begins the other. */
static bool collides(const uint32_t *a, uint8_t alen, const uint32_t *b,
	uint8_t blen)
{
	uint8_t n = alen < blen ? alen : blen;
	return memcmp(a, b, n * sizeof(*a)) == 0;
}

int tam_compose_rules_init(struct tam_compose_rules *out,
	const struct tam_compose_user_rule *user, size_t count,
	struct tam_compose_rules_error *err)
{
	struct tam_compose_rules set = { .user = user, .count = count };
	struct tam_compose_rules_error e = { .code = TAM_COMPOSE_RULES_OK };

	if (out == NULL || (user == NULL && count > 0)) {
		e.code = TAM_COMPOSE_RULES_INVALID;
		goto fail;
	}
	if (count > TAM_COMPOSE_USER_RULES_MAX) {
		e.code = TAM_COMPOSE_RULES_TOO_MANY;
		goto fail;
	}
	for (size_t i = 0; i < count; i++) {
		uint32_t seq[TAM_COMPOSE_TEXT_SEQ_MAX];
		e.rule = i;
		uint8_t len = user_sequence(&user[i], seq, &e.code);
		if (len == 0)
			goto fail;
		if (!valid_text(user[i].text, user[i].len)) {
			e.code = TAM_COMPOSE_RULES_BAD_TEXT;
			goto fail;
		}
		for (size_t j = 0; j < i; j++) {
			uint32_t other[TAM_COMPOSE_TEXT_SEQ_MAX];
			enum tam_compose_rules_code ignored;
			uint8_t olen = user_sequence(&user[j], other, &ignored);
			if (!collides(seq, len, other, olen))
				continue;
			e.code = len == olen ? TAM_COMPOSE_RULES_USER_SAME
				: TAM_COMPOSE_RULES_USER_PREFIX;
			e.other = j;
			goto fail;
		}
		for (size_t b = 0; b < BUILTIN_COUNT; b++) {
			const struct compose_rule *r = &compose_rules[b];
			if (!collides(seq, len, r->seq, r->len))
				continue;
			if (!user[i].replace) {
				e.code = len == r->len ? TAM_COMPOSE_RULES_BUILTIN_SAME
					: TAM_COMPOSE_RULES_BUILTIN_PREFIX;
				goto fail;
			}
			set.hidden[b / 64] |= (uint64_t)1 << (b % 64);
		}
	}
	*out = set;
	if (err != NULL)
		*err = (struct tam_compose_rules_error){ 0 };
	return 0;

fail:
	if (err != NULL)
		*err = e;
	return -1;
}

void tam_compose_text_init(struct tam_compose_text *c,
	const struct tam_compose_rules *rules)
{
	memset(c, 0, sizeof(*c));
	c->rules = rules;
}

void tam_compose_text_reset(struct tam_compose_text *c)
{
	c->len = 0;
}

bool tam_compose_text_active(const struct tam_compose_text *c)
{
	return c->len > 0;
}

static void encode_utf8(uint32_t cp, char out[5])
{
	size_t n = 0;
	if (cp < 0x80u) {
		out[n++] = (char)cp;
	} else if (cp < 0x800u) {
		out[n++] = (char)(0xc0u | (cp >> 6));
		out[n++] = (char)(0x80u | (cp & 0x3fu));
	} else if (cp < 0x10000u) {
		out[n++] = (char)(0xe0u | (cp >> 12));
		out[n++] = (char)(0x80u | ((cp >> 6) & 0x3fu));
		out[n++] = (char)(0x80u | (cp & 0x3fu));
	} else {
		out[n++] = (char)(0xf0u | (cp >> 18));
		out[n++] = (char)(0x80u | ((cp >> 12) & 0x3fu));
		out[n++] = (char)(0x80u | ((cp >> 6) & 0x3fu));
		out[n++] = (char)(0x80u | (cp & 0x3fu));
	}
	out[n] = '\0';
}

enum tam_compose_status tam_compose_text_feed(struct tam_compose_text *c,
	tam_keysym_t sym, const char **out_text, size_t *out_len)
{
	if (out_text != NULL)
		*out_text = NULL;
	if (out_len != NULL)
		*out_len = 0;
	if (sym == TAM_KEYSYM_NO_SYMBOL)
		return c->len > 0 ? TAM_COMPOSE_PENDING : TAM_COMPOSE_IDLE;

	uint32_t s = table_symbol(sym);
	if (c->len == 0 || sym == TAM_KEYSYM_Multi_key) {
		if ((s & TRIGGER_BIT) == 0)
			return TAM_COMPOSE_IDLE;
		c->seq[0] = s;
		c->len = 1;
		return TAM_COMPOSE_PENDING;
	}
	if (c->len >= TAM_COMPOSE_TEXT_SEQ_MAX) {
		tam_compose_text_reset(c);
		return TAM_COMPOSE_CANCELLED;
	}
	c->seq[c->len++] = s;

	/* The rules are prefix-free, so the first match decides. */
	const struct tam_compose_rules *set = c->rules;
	for (size_t i = 0; set != NULL && i < set->count; i++) {
		uint32_t seq[TAM_COMPOSE_TEXT_SEQ_MAX];
		enum tam_compose_rules_code code;
		uint8_t len = user_sequence(&set->user[i], seq, &code);
		if (len < c->len || !collides(seq, len, c->seq, c->len))
			continue;
		if (len > c->len)
			return TAM_COMPOSE_PENDING;
		if (out_text != NULL)
			*out_text = set->user[i].text;
		if (out_len != NULL)
			*out_len = set->user[i].len;
		tam_compose_text_reset(c);
		return TAM_COMPOSE_COMPLETED;
	}
	for (size_t b = 0; b < BUILTIN_COUNT; b++) {
		const struct compose_rule *r = &compose_rules[b];
		if (r->len < c->len || !collides(r->seq, r->len, c->seq, c->len))
			continue;
		if (set != NULL && (set->hidden[b / 64] >> (b % 64) & 1u) != 0)
			continue;
		if (r->len > c->len)
			return TAM_COMPOSE_PENDING;
		encode_utf8(r->result, c->builtin);
		if (out_text != NULL)
			*out_text = c->builtin;
		if (out_len != NULL)
			*out_len = strlen(c->builtin);
		tam_compose_text_reset(c);
		return TAM_COMPOSE_COMPLETED;
	}
	tam_compose_text_reset(c);
	return TAM_COMPOSE_CANCELLED;
}
