/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Typed-token matching and template expansion. Text is data: never run. */
#include "tam_actions_internal.h"

#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_NUMBER 99u

/* --- Tokens --- */

/* The code point ending at s[len], or -1 if those bytes are not UTF-8. */
static long last_codepoint(const char *s, size_t len)
{
	size_t n = 1;
	while (n < 4 && n < len && ((unsigned char)s[len - n] & 0xc0u) == 0x80u)
		n++;
	const unsigned char *p = (const unsigned char *)s + len - n;
	if (n == 1)
		return p[0] < 0x80u ? (long)p[0] : -1;
	unsigned lead = n == 2 ? 0xc0u : n == 3 ? 0xe0u : 0xf0u;
	unsigned mask = n == 2 ? 0xe0u : n == 3 ? 0xf0u : 0xf8u;
	if ((p[0] & mask) != lead)
		return -1;
	long cp = (long)(p[0] & ~mask);
	for (size_t i = 1; i < n; i++)
		cp = (cp << 6) | (p[i] & 0x3fu);
	long min = n == 2 ? 0x80 : n == 3 ? 0x800 : 0x10000;
	if (cp < min || cp > 0x10ffff || (cp >= 0xd800 && cp <= 0xdfff))
		return -1;
	return cp;
}

/* Spaces and ASCII punctuation end a word. Anything else, including other
 * scripts and combining marks, may belong to one, so it blocks a match. */
static bool is_boundary(long cp)
{
	if (cp == ' ' || (cp >= '\t' && cp <= '\r'))
		return true;
	if ((cp >= '!' && cp <= '/') || (cp >= ':' && cp <= '@') ||
	    (cp >= '[' && cp <= '`') || (cp >= '{' && cp <= '~'))
		return true;
	return cp == 0xa0 || cp == 0x1680 || (cp >= 0x2000 && cp <= 0x200a) ||
	       cp == 0x2028 || cp == 0x2029 || cp == 0x202f || cp == 0x205f ||
	       cp == 0x3000;
}

bool tam_actions_lookup_token(const tam_actions_t *set, const char *before,
	size_t len, bool at_start, struct tam_action_token_match *out)
{
	struct tam_action_token_match best = { 0 };

	if (set == NULL || before == NULL || out == NULL)
		return false;
	for (size_t i = 0; i < set->count; i++) {
		const struct tam_action_entry *e = &set->entries[i];
		if (e->disabled || strcmp(e->context, "editor") != 0)
			continue;
		for (size_t t = 0; t < e->trigger_count; t++) {
			const struct tam_action_trigger *tr = &e->triggers[t];
			if (tr->kind != TAM_ACTION_TRIGGER_TOKEN)
				continue;
			size_t n = strlen(tr->token);
			if (n == 0 || n <= best.len || n > len ||
			    memcmp(before + len - n, tr->token, n) != 0)
				continue;
			size_t start = len - n;
			if (start == 0 ? !at_start
			    : !is_boundary(last_codepoint(before, start)))
				continue;
			best = (struct tam_action_token_match){
				.entry = e, .trigger = tr, .start = start, .len = n,
			};
		}
	}
	if (best.entry == NULL)
		return false;
	*out = best;
	return true;
}

/* --- Templates --- */

enum piece_kind {
	PIECE_LITERAL, PIECE_DATE, PIECE_TIME, PIECE_FIELD, PIECE_CURSOR
};

struct piece {
	enum piece_kind kind;
	unsigned number;
	const char *s;   /* literal bytes, default, or choice list */
	size_t len;
	size_t choices;  /* 0 unless a choice field */
	bool defines;    /* carries a default or choices */
};

struct scan {
	struct piece *items;
	size_t count, cap;
	size_t fields;
};

static int fail(struct tam_act_template_error *err,
	enum tam_action_diag_code code, size_t offset, const char *fmt, ...)
{
	va_list ap;
	err->code = code;
	err->offset = offset;
	va_start(ap, fmt);
	(void)vsnprintf(err->message, sizeof(err->message), fmt, ap);
	va_end(ap);
	errno = code == TAM_ACTION_ERR_NOMEM ? ENOMEM : EINVAL;
	return -1;
}

static int push(struct scan *sc, struct piece p,
	struct tam_act_template_error *err)
{
	if (sc->count == sc->cap) {
		size_t cap = sc->cap == 0 ? 16 : sc->cap * 2;
		struct piece *items = realloc(sc->items, cap * sizeof(*items));
		if (items == NULL)
			return fail(err, TAM_ACTION_ERR_NOMEM, 0, "out of memory");
		sc->items = items;
		sc->cap = cap;
	}
	sc->items[sc->count++] = p;
	return 0;
}

static bool has_open(const char *s, size_t len)
{
	for (size_t i = 0; i + 1 < len; i++) {
		if (s[i] == '$' && s[i + 1] == '{')
			return true;
	}
	return false;
}

/* Parse the field at s[*at] ("${"), advancing *at past its closing brace. */
static int scan_field(const char *s, size_t len, size_t *at, struct piece *p,
	struct tam_act_template_error *err)
{
	const size_t open = *at;
	size_t i = open + 2;
	unsigned number = 0;
	size_t digits = 0;

	while (i < len && s[i] >= '0' && s[i] <= '9') {
		number = number * 10u + (unsigned)(s[i] - '0');
		if (number > MAX_NUMBER)
			return fail(err, TAM_ACTION_ERR_LIMIT_EXCEEDED, open,
				"field number exceeds %u", MAX_NUMBER);
		digits++;
		i++;
	}

	if (digits == 0) {
		const char *close = memchr(s + i, '}', len - i);
		if (close == NULL)
			return fail(err, TAM_ACTION_ERR_SYNTAX, open,
				"unterminated '${'");
		size_t n = (size_t)(close - (s + i));
		if (n == 4 && memcmp(s + i, "date", 4) == 0)
			p->kind = PIECE_DATE;
		else if (n == 4 && memcmp(s + i, "time", 4) == 0)
			p->kind = PIECE_TIME;
		else
			return fail(err, TAM_ACTION_ERR_UNKNOWN_VARIABLE, open,
				"unknown template variable '${%.*s}'",
				(int)(n < 64 ? n : 64), s + i);
		*at = i + n + 1;
		return 0;
	}

	p->kind = number == 0 ? PIECE_CURSOR : PIECE_FIELD;
	p->number = number;
	if (i >= len)
		return fail(err, TAM_ACTION_ERR_SYNTAX, open, "unterminated '${'");
	if (s[i] == '}') {
		*at = i + 1;
		return 0;
	}
	if (number == 0)
		return fail(err, TAM_ACTION_ERR_SYNTAX, open,
			"'${0}' takes no default or choices");

	if (s[i] == ':') {
		const char *body = s + i + 1;
		const char *close = memchr(body, '}', len - i - 1);
		if (close == NULL)
			return fail(err, TAM_ACTION_ERR_SYNTAX, open,
				"unterminated '${'");
		p->s = body;
		p->len = (size_t)(close - body);
		if (has_open(p->s, p->len))
			return fail(err, TAM_ACTION_ERR_SYNTAX, open,
				"fields cannot be nested");
		p->defines = true;
		*at = (size_t)(close - s) + 1;
		return 0;
	}

	if (s[i] == '|') {
		size_t start = i + 1;
		size_t item = start;
		for (i = start; i < len && s[i] != '|'; i++) {
			if (s[i] != ',')
				continue;
			if (i == item)
				return fail(err, TAM_ACTION_ERR_SYNTAX, open,
					"empty choice");
			p->choices++;
			item = i + 1;
		}
		if (i + 1 >= len || s[i + 1] != '}')
			return fail(err, TAM_ACTION_ERR_SYNTAX, open,
				"choices must end with '|}'");
		if (i == item)
			return fail(err, TAM_ACTION_ERR_SYNTAX, open, "empty choice");
		p->choices++;
		p->s = s + start;
		p->len = i - start;
		if (p->choices > TAM_ACTIONS_MAX_CHOICES)
			return fail(err, TAM_ACTION_ERR_LIMIT_EXCEEDED, open,
				"more than %u choices", TAM_ACTIONS_MAX_CHOICES);
		if (has_open(p->s, p->len))
			return fail(err, TAM_ACTION_ERR_SYNTAX, open,
				"fields cannot be nested");
		p->defines = true;
		*at = i + 2;
		return 0;
	}

	return fail(err, TAM_ACTION_ERR_SYNTAX, open, "malformed field");
}

static int scan_template(const char *s, size_t len, struct scan *sc,
	struct tam_act_template_error *err)
{
	size_t defined[MAX_NUMBER + 1] = { 0 }; /* item index + 1 */
	bool cursor = false;
	size_t lit = 0;
	size_t i = 0;

	while (i + 1 < len) {
		if (s[i] != '$' || s[i + 1] != '{') {
			i++;
			continue;
		}
		if (i > lit && push(sc, (struct piece){ .kind = PIECE_LITERAL,
		    .s = s + lit, .len = i - lit }, err) != 0)
			return -1;
		const size_t open = i;
		struct piece p = { 0 };
		if (scan_field(s, len, &i, &p, err) != 0)
			return -1;
		if (p.kind == PIECE_CURSOR) {
			if (cursor)
				return fail(err, TAM_ACTION_ERR_SYNTAX, open,
					"'${0}' appears twice");
			cursor = true;
		} else if (p.kind == PIECE_FIELD) {
			if (++sc->fields > TAM_ACTIONS_MAX_FIELDS)
				return fail(err, TAM_ACTION_ERR_LIMIT_EXCEEDED, open,
					"more than %u fields", TAM_ACTIONS_MAX_FIELDS);
			/* Repeating a definition is a mirror; changing it is not. */
			if (p.defines) {
				const struct piece *d = defined[p.number] != 0
					? &sc->items[defined[p.number] - 1] : NULL;
				if (d != NULL && (d->choices != p.choices ||
				    d->len != p.len ||
				    memcmp(d->s, p.s, p.len) != 0))
					return fail(err, TAM_ACTION_ERR_SYNTAX, open,
						"field %u has two different definitions",
						p.number);
				defined[p.number] = sc->count + 1;
			}
		}
		if (push(sc, p, err) != 0)
			return -1;
		lit = i;
	}
	if (len > lit && push(sc, (struct piece){ .kind = PIECE_LITERAL,
	    .s = s + lit, .len = len - lit }, err) != 0)
		return -1;
	return 0;
}

static const struct piece *definition(const struct scan *sc, unsigned number)
{
	for (size_t i = 0; i < sc->count; i++) {
		const struct piece *p = &sc->items[i];
		if (p->kind == PIECE_FIELD && p->number == number && p->defines)
			return p;
	}
	return NULL;
}

/* Initial bytes of a field, and the longest it can become by choosing. */
static void field_value(const struct piece *def, const char **s,
	size_t *len, size_t *longest)
{
	*s = "";
	*len = *longest = 0;
	if (def == NULL)
		return;
	*s = def->s;
	if (def->choices == 0) {
		*len = *longest = def->len;
		return;
	}
	size_t item = 0;
	bool first = true;
	for (size_t i = 0; i <= def->len; i++) {
		if (i < def->len && def->s[i] != ',')
			continue;
		if (first)
			*len = i;
		if (i - item > *longest)
			*longest = i - item;
		first = false;
		item = i + 1;
	}
}

/* One allocation holding the pointer array and the choice strings. */
static char **split_choices(const struct piece *def)
{
	size_t head = def->choices * sizeof(char *);
	char **v = malloc(head + def->len + 1);
	if (v == NULL)
		return NULL;
	char *buf = (char *)v + head;
	memcpy(buf, def->s, def->len);
	buf[def->len] = '\0';
	size_t n = 0;
	v[n++] = buf;
	for (size_t i = 0; i < def->len; i++) {
		if (buf[i] == ',') {
			buf[i] = '\0';
			v[n++] = buf + i + 1;
		}
	}
	return v;
}

/* Length of the result with every choice at its longest. */
static int check_size(const struct scan *sc,
	struct tam_act_template_error *err)
{
	size_t total = 0;
	for (size_t i = 0; i < sc->count; i++) {
		const struct piece *p = &sc->items[i];
		const char *s;
		size_t len, longest = 0;
		if (p->kind == PIECE_LITERAL) {
			longest = p->len;
		} else if (p->kind == PIECE_DATE) {
			longest = 10;
		} else if (p->kind == PIECE_TIME) {
			longest = 5;
		} else if (p->kind == PIECE_FIELD) {
			field_value(definition(sc, p->number), &s, &len, &longest);
		}
		total += longest;
		if (total > TAM_ACTIONS_MAX_BODY)
			return fail(err, TAM_ACTION_ERR_LIMIT_EXCEEDED, 0,
				"expanded template exceeds %u bytes",
				TAM_ACTIONS_MAX_BODY);
	}
	return 0;
}

int tam_act_template_check(const char *body, size_t len,
	struct tam_act_template_error *err)
{
	struct scan sc = { 0 };
	int rc = scan_template(body, len, &sc, err);
	if (rc == 0)
		rc = check_size(&sc, err);
	free(sc.items);
	return rc;
}

static bool clock_ok(const struct tm *t)
{
	return t != NULL && t->tm_year >= -1900 && t->tm_year <= 8099 &&
	       t->tm_mon >= 0 && t->tm_mon <= 11 &&
	       t->tm_mday >= 1 && t->tm_mday <= 31 &&
	       t->tm_hour >= 0 && t->tm_hour <= 23 &&
	       t->tm_min >= 0 && t->tm_min <= 59;
}

static int render(const struct scan *sc, const struct tm *now,
	struct tam_action_expansion *x, struct tam_act_template_error *err)
{
	char **choices[MAX_NUMBER + 1] = { NULL };
	bool cursor = false;

	x->text = malloc(TAM_ACTIONS_MAX_BODY + 1);
	if (sc->fields > 0)
		x->fields = calloc(sc->fields, sizeof(*x->fields));
	if (x->text == NULL || (sc->fields > 0 && x->fields == NULL))
		goto oom;

	/* check_size() has bounded everything appended below. */
	for (size_t i = 0; i < sc->count; i++) {
		const struct piece *p = &sc->items[i];
		char stamp[64];
		const char *s = p->s;
		size_t len = p->len;

		if (p->kind == PIECE_CURSOR) {
			x->cursor = x->len;
			cursor = true;
			continue;
		}
		if (p->kind == PIECE_DATE) {
			(void)snprintf(stamp, sizeof(stamp), "%04d-%02d-%02d",
				now->tm_year + 1900, now->tm_mon + 1, now->tm_mday);
			s = stamp;
			len = 10;
		} else if (p->kind == PIECE_TIME) {
			(void)snprintf(stamp, sizeof(stamp), "%02d:%02d",
				now->tm_hour, now->tm_min);
			s = stamp;
			len = 5;
		} else if (p->kind == PIECE_FIELD) {
			const struct piece *def = definition(sc, p->number);
			size_t longest;
			field_value(def, &s, &len, &longest);
			struct tam_action_field *f = &x->fields[x->field_count++];
			f->number = p->number;
			f->start = x->len;
			f->len = len;
			if (def != NULL && def->choices > 0) {
				if (choices[p->number] == NULL) {
					choices[p->number] = split_choices(def);
					if (choices[p->number] == NULL)
						goto oom;
				}
				f->choices = (const char *const *)choices[p->number];
				f->choice_count = def->choices;
			}
		}
		if (len > 0)
			memcpy(x->text + x->len, s, len);
		x->len += len;
	}
	x->text[x->len] = '\0';
	if (!cursor)
		x->cursor = x->len;
	return 0;

oom:
	return fail(err, TAM_ACTION_ERR_NOMEM, 0, "out of memory");
}

void tam_actions_expansion_free(struct tam_action_expansion *x)
{
	if (x == NULL)
		return;
	/* Mirrors share one choice list: free each once. */
	for (size_t i = 0; i < x->field_count; i++) {
		const char *const *v = x->fields[i].choices;
		if (v == NULL)
			continue;
		for (size_t j = i + 1; j < x->field_count; j++) {
			if (x->fields[j].choices == v)
				x->fields[j].choices = NULL;
		}
		free((void *)v);
	}
	free(x->fields);
	free(x->text);
	memset(x, 0, sizeof(*x));
}

int tam_actions_expand(const struct tam_action_entry *entry,
	const struct tm *now, struct tam_action_expansion *out,
	struct tam_action_diag_list *diags)
{
	if (entry == NULL || out == NULL || !clock_ok(now) ||
	    (entry->kind != TAM_ACTION_TEXT &&
	     entry->kind != TAM_ACTION_TEMPLATE)) {
		errno = EINVAL;
		return -1;
	}

	struct tam_act_template_error err = { 0 };
	struct tam_action_expansion x = { 0 };
	struct scan sc = { 0 };
	int rc;

	if (entry->kind == TAM_ACTION_TEXT) {
		struct piece p = { .kind = PIECE_LITERAL,
			.s = entry->text, .len = entry->text_len };
		rc = push(&sc, p, &err);
	} else {
		rc = scan_template(entry->text, entry->text_len, &sc, &err);
	}
	if (rc == 0)
		rc = check_size(&sc, &err);
	if (rc == 0)
		rc = render(&sc, now, &x, &err);
	free(sc.items);
	if (rc != 0) {
		int saved = errno;
		uint32_t line = entry->text_line;
		for (size_t i = 0; i < err.offset; i++)
			line += entry->text[i] == '\n';
		if (diags != NULL)
			(void)tam_act_diag_add(diags, TAM_ACTION_DIAG_ERROR,
				err.code, entry->file, line, NULL, 0,
				"%s", err.message);
		tam_actions_expansion_free(&x);
		errno = saved;
		return -1;
	}
	*out = x;
	return 0;
}
