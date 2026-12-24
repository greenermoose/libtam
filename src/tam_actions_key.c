/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Key and chord parsing, normalization, tam-macro parity, and safety checks.
 * Zero heap allocations; no libxkbcommon dependency. */
#include "tam_actions_internal.h"

#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct punct_map {
	char ch;
	const char *name;
	tam_keysym_t sym;
};

static const struct punct_map punct_table[] = {
	{ '/',  "slash",        0x002fu },
	{ '.',  "period",       0x002eu },
	{ ',',  "comma",        0x002cu },
	{ '-',  "minus",        0x002du },
	{ '=',  "equal",        0x003du },
	{ ';',  "semicolon",    0x003bu },
	{ '\'', "apostrophe",   0x0027u },
	{ '[',  "bracketleft",  0x005bu },
	{ ']',  "bracketright", 0x005du },
	{ '\\', "backslash",    0x005cu },
	{ '`',  "grave",        0x0060u },
	{ ' ',  "space",        0x0020u },
	{ '+',  "plus",         0x002bu },
	{ '*',  "asterisk",     0x002au },
	{ ':',  "colon",        0x003au },
	{ '<',  "less",         0x003cu },
	{ '>',  "greater",      0x003eu },
	{ '?',  "question",     0x003fu },
	{ '!',  "exclam",       0x0021u },
	{ '@',  "at",           0x0040u },
	{ '#',  "numbersign",   0x0023u },
	{ '$',  "dollar",       0x0024u },
	{ '%',  "percent",      0x0025u },
	{ '^',  "asciicircum",  0x005eu },
	{ '&',  "ampersand",    0x0026u },
	{ '(',  "parenleft",    0x0028u },
	{ ')',  "parenright",   0x0029u },
	{ '_',  "underscore",   0x005fu },
	{ '{',  "braceleft",    0x007bu },
	{ '}',  "braceright",   0x007du },
	{ '|',  "bar",          0x007cu },
	{ '~',  "asciitilde",   0x007eu },
	{ '"',  "quotedbl",     0x0022u }
};

struct key_alias {
	const char *alias;
	const char *canonical;
	tam_keysym_t sym;
};

static const struct key_alias key_aliases[] = {
	{ "ENTER",     "Return",   TAM_KEYSYM_Return },
	{ "ESC",       "Escape",   TAM_KEYSYM_Escape },
	{ "PAGEUP",    "Prior",    TAM_KEYSYM_Prior },
	{ "PAGE_UP",   "Prior",    TAM_KEYSYM_Prior },
	{ "PAGEDOWN",  "Next",     TAM_KEYSYM_Next },
	{ "PAGE_DOWN", "Next",     TAM_KEYSYM_Next },
	{ "SYSRQ",     "Sys_Req",  TAM_ACTIONS_KEYSYM_SYS_REQ },
	{ "SYS_REQ",   "Sys_Req",  TAM_ACTIONS_KEYSYM_SYS_REQ }
};

static bool ci_eq(const char *a, const char *b)
{
	while (*a != '\0' && *b != '\0') {
		if (tolower((unsigned char)*a) != tolower((unsigned char)*b))
			return false;
		a++;
		b++;
	}
	return *a == '\0' && *b == '\0';
}

static bool ci_eq_n(const char *a, size_t n, const char *b)
{
	size_t i;
	for (i = 0; i < n; i++) {
		if (b[i] == '\0')
			return false;
		if (tolower((unsigned char)a[i]) != tolower((unsigned char)b[i]))
			return false;
	}
	return b[n] == '\0';
}

static bool is_modifier_keysym(tam_keysym_t sym)
{
	switch (sym) {
	case TAM_KEYSYM_Shift_L:
	case TAM_KEYSYM_Shift_R:
	case TAM_KEYSYM_Control_L:
	case TAM_KEYSYM_Control_R:
	case TAM_KEYSYM_Meta_L:
	case TAM_KEYSYM_Meta_R:
	case TAM_KEYSYM_Alt_L:
	case TAM_KEYSYM_Alt_R:
	case TAM_KEYSYM_Super_L:
	case TAM_KEYSYM_Super_R:
	case TAM_KEYSYM_Hyper_L:
	case TAM_KEYSYM_Hyper_R:
		return true;
	default:
		return false;
	}
}

static bool parse_code_spec(const char *s, size_t len, uint32_t *out_code)
{
	size_t i;
	unsigned long val = 0;

	if (len < 6 || len > 8)
		return false;
	if (!ci_eq_n(s, 5, "code:"))
		return false;
	for (i = 5; i < len; i++) {
		if (s[i] < '0' || s[i] > '9')
			return false;
		val = val * 10ul + (unsigned long)(s[i] - '0');
	}
	if (val < 9ul || val > 255ul)
		return false;
	*out_code = (uint32_t)val;
	return true;
}

/* Parse a primary key token (no modifiers).
 * If `fold_ascii_letter` is true, ASCII A..Z folds to a..z for chord identity. */
static int parse_primary_key(const char *raw, size_t len,
	bool fold_ascii_letter, tam_keysym_t *out_sym, uint32_t *out_code)
{
	char buf[65];
	size_t i;
	uint32_t code = 0;
	tam_keysym_t sym;

	*out_sym = TAM_KEYSYM_NO_SYMBOL;
	*out_code = 0;

	if (raw == NULL || len == 0) {
		errno = EINVAL;
		return -1;
	}

	/* Exact single ASCII punctuation or space (including " "). */
	if (len == 1) {
		unsigned char c = (unsigned char)raw[0];
		for (i = 0; i < sizeof(punct_table) / sizeof(punct_table[0]); i++) {
			if (punct_table[i].ch == (char)c) {
				*out_sym = punct_table[i].sym;
				return 0;
			}
		}
		if ((c >= '0' && c <= '9') ||
		    (c >= 'a' && c <= 'z') ||
		    (c >= 'A' && c <= 'Z')) {
			if (fold_ascii_letter && c >= 'A' && c <= 'Z')
				c = (unsigned char)(c + 32u);
			*out_sym = (tam_keysym_t)c;
			return 0;
		}
		errno = EINVAL;
		return -1;
	}

	/* Trim surrounding spaces for non-single-space tokens (tam-macro parity). */
	while (len > 0 && (*raw == ' ' || *raw == '\t')) {
		raw++;
		len--;
	}
	while (len > 0 && (raw[len - 1] == ' ' || raw[len - 1] == '\t'))
		len--;
	if (len == 0 || len > 64) {
		errno = EINVAL;
		return -1;
	}

	/* Re-check single character after trimming. */
	if (len == 1) {
		return parse_primary_key(raw, 1, fold_ascii_letter,
			out_sym, out_code);
	}

	/* Physical keycode: code:9..255 */
	if (parse_code_spec(raw, len, &code)) {
		*out_code = code;
		return 0;
	}

	/* Identifier characters only for named keys (rejects shell metachars). */
	for (i = 0; i < len; i++) {
		unsigned char c = (unsigned char)raw[i];
		if (!((c >= 'A' && c <= 'Z') ||
		      (c >= 'a' && c <= 'z') ||
		      (c >= '0' && c <= '9') ||
		      c == '_')) {
			errno = EINVAL;
			return -1;
		}
		buf[i] = (char)c;
	}
	buf[len] = '\0';

	/* Aliases (Enter, Esc, PageUp, PageDown, SysRq, ...). */
	for (i = 0; i < sizeof(key_aliases) / sizeof(key_aliases[0]); i++) {
		if (ci_eq(buf, key_aliases[i].alias)) {
			*out_sym = key_aliases[i].sym;
			return 0;
		}
	}

	sym = tam_keysym_from_name(buf, true);
	if (sym == TAM_KEYSYM_NO_SYMBOL || is_modifier_keysym(sym)) {
		errno = EINVAL;
		return -1;
	}
	if (fold_ascii_letter && sym >= 'A' && sym <= 'Z')
		sym += 32u;

	*out_sym = sym;
	return 0;
}

static uint32_t parse_mod_token(const char *s, size_t len)
{
	if (ci_eq_n(s, len, "Meta"))
		return TAM_ACTION_MOD_META;
	if (ci_eq_n(s, len, "Ctrl"))
		return TAM_ACTION_MOD_CTRL;
	if (ci_eq_n(s, len, "Alt"))
		return TAM_ACTION_MOD_ALT;
	if (ci_eq_n(s, len, "Shift"))
		return TAM_ACTION_MOD_SHIFT;
	return 0;
}

int tam_actions_parse_key(const char *spec, struct tam_action_key *out)
{
	size_t len;
	const char *p;
	const char *end;
	uint32_t mods = 0;
	tam_keysym_t sym = TAM_KEYSYM_NO_SYMBOL;
	uint32_t code = 0;

	if (spec == NULL || out == NULL) {
		errno = EINVAL;
		return -1;
	}
	len = strlen(spec);
	if (len == 0) {
		errno = EINVAL;
		return -1;
	}

	/* Single key "+" alone. */
	if (len == 1 && spec[0] == '+') {
		out->mods = 0;
		out->keysym = TAM_KEYSYM_plus;
		out->keycode = 0;
		return 0;
	}

	p = spec;
	end = spec + len;

	/* Split modifier prefixes separated by '+'.
	 * Handle trailing '+' as the primary key (e.g. "Ctrl++" or "Meta+Alt++"). */
	while (p < end) {
		const char *plus = memchr(p, '+', (size_t)(end - p));
		if (plus == NULL) {
			/* Remainder is primary key. */
			if (parse_primary_key(p, (size_t)(end - p), true,
			    &sym, &code) != 0)
				return -1;
			break;
		}
		if (plus == p) {
			/* Leading '+' with nothing before it. */
			errno = EINVAL;
			return -1;
		}
		uint32_t m = parse_mod_token(p, (size_t)(plus - p));
		if (m == 0 || (mods & m) != 0) {
			errno = EINVAL;
			return -1;
		}
		mods |= m;
		p = plus + 1;
		if (p == end) {
			/* Trailing '+' with no primary key after modifier. */
			errno = EINVAL;
			return -1;
		}
		if (p + 1 == end && *p == '+') {
			/* Modifier(s) followed by literal '+' key (e.g. "Ctrl++"). */
			sym = TAM_KEYSYM_plus;
			break;
		}
	}

	if (sym == TAM_KEYSYM_NO_SYMBOL && code == 0) {
		errno = EINVAL;
		return -1;
	}

	out->mods = mods;
	out->keysym = sym;
	out->keycode = code;
	return 0;
}

int tam_actions_format_key(const struct tam_action_key *key,
	char *buf, size_t cap)
{
	char keybuf[64];
	int n;

	if (key == NULL || buf == NULL || cap == 0) {
		errno = EINVAL;
		return -1;
	}

	if (key->keycode != 0) {
		if (key->keycode < 9u || key->keycode > 255u) {
			errno = EINVAL;
			return -1;
		}
		n = snprintf(keybuf, sizeof(keybuf), "code:%u", key->keycode);
		if (n < 0 || (size_t)n >= sizeof(keybuf)) {
			errno = EINVAL;
			return -1;
		}
	} else if (key->keysym == TAM_ACTIONS_KEYSYM_SYS_REQ) {
		snprintf(keybuf, sizeof(keybuf), "Sys_Req");
	} else if (tam_keysym_to_name(key->keysym, keybuf, sizeof(keybuf)) < 0) {
		errno = EINVAL;
		return -1;
	}

	n = snprintf(buf, cap, "%s%s%s%s%s",
		(key->mods & TAM_ACTION_MOD_META)  ? "Meta+"  : "",
		(key->mods & TAM_ACTION_MOD_CTRL)  ? "Ctrl+"  : "",
		(key->mods & TAM_ACTION_MOD_ALT)   ? "Alt+"   : "",
		(key->mods & TAM_ACTION_MOD_SHIFT) ? "Shift+" : "",
		keybuf);
	if (n < 0 || (size_t)n >= cap) {
		errno = ERANGE;
		return -1;
	}
	return n;
}

int tam_actions_key_identity(const char *key, char *buf, size_t cap)
{
	tam_keysym_t sym = TAM_KEYSYM_NO_SYMBOL;
	uint32_t code = 0;
	int n;

	if (key == NULL || buf == NULL || cap == 0) {
		errno = EINVAL;
		return -1;
	}

	if (parse_primary_key(key, strlen(key), false, &sym, &code) != 0)
		return -1;

	if (code != 0) {
		n = snprintf(buf, cap, "code:%u", code);
		if (n < 0 || (size_t)n >= cap) {
			errno = ERANGE;
			return -1;
		}
		return n;
	}

	if (sym == TAM_ACTIONS_KEYSYM_SYS_REQ) {
		n = snprintf(buf, cap, "Sys_Req");
		if (n < 0 || (size_t)n >= cap) {
			errno = ERANGE;
			return -1;
		}
		return n;
	}

	n = tam_keysym_to_name(sym, buf, cap);
	if (n < 0) {
		errno = ERANGE;
		return -1;
	}
	return n;
}

int tam_actions_parse_compose_sym(const char *tok, tam_keysym_t *out)
{
	size_t len;
	size_t i;
	tam_keysym_t sym;

	if (tok == NULL || out == NULL) {
		errno = EINVAL;
		return -1;
	}
	len = strlen(tok);
	if (len == 0) {
		errno = EINVAL;
		return -1;
	}

	/* Single printable ASCII character (case-sensitive). */
	if (len == 1) {
		unsigned char c = (unsigned char)tok[0];
		if (c >= 0x21u && c <= 0x7eu) {
			*out = (tam_keysym_t)c;
			return 0;
		}
		errno = EINVAL;
		return -1;
	}

	/* Named keysym (case-sensitive first, then dead_*, then aliases). */
	sym = tam_keysym_from_name(tok, false);
	if (sym != TAM_KEYSYM_NO_SYMBOL) {
		*out = sym;
		return 0;
	}

	/* Check aliases (e.g. Enter, Esc, SysRq). */
	for (i = 0; i < sizeof(key_aliases) / sizeof(key_aliases[0]); i++) {
		if (ci_eq(tok, key_aliases[i].alias)) {
			*out = key_aliases[i].sym;
			return 0;
		}
	}

	/* Single non-ASCII UTF-8 codepoint. */
	{
		const unsigned char *u = (const unsigned char *)tok;
		uint32_t cp = 0;
		size_t need = 0;

		if ((u[0] & 0xe0u) == 0xc0u && len == 2) {
			cp = ((uint32_t)(u[0] & 0x1fu) << 6) |
			     (uint32_t)(u[1] & 0x3fu);
			need = (cp >= 0x80u && (u[1] & 0xc0u) == 0x80u) ? 2 : 0;
		} else if ((u[0] & 0xf0u) == 0xe0u && len == 3) {
			cp = ((uint32_t)(u[0] & 0x0fu) << 12) |
			     ((uint32_t)(u[1] & 0x3fu) << 6) |
			     (uint32_t)(u[2] & 0x3fu);
			need = (cp >= 0x800u && !(cp >= 0xd800u && cp <= 0xdfffu) &&
			        (u[1] & 0xc0u) == 0x80u &&
			        (u[2] & 0xc0u) == 0x80u) ? 3 : 0;
		} else if ((u[0] & 0xf8u) == 0xf0u && len == 4) {
			cp = ((uint32_t)(u[0] & 0x07u) << 18) |
			     ((uint32_t)(u[1] & 0x3fu) << 12) |
			     ((uint32_t)(u[2] & 0x3fu) << 6) |
			     (uint32_t)(u[3] & 0x3fu);
			need = (cp >= 0x10000u && cp <= 0x10ffffu &&
			        (u[1] & 0xc0u) == 0x80u &&
			        (u[2] & 0xc0u) == 0x80u &&
			        (u[3] & 0xc0u) == 0x80u) ? 4 : 0;
		}
		if (need == len) {
			if (cp >= 0xa0u && cp <= 0xffu)
				*out = (tam_keysym_t)cp;
			else
				*out = 0x01000000u | cp;
			return 0;
		}
	}

	errno = EINVAL;
	return -1;
}

int tam_act_format_compose_sym(tam_keysym_t sym, char *buf, size_t cap)
{
	if (sym == TAM_ACTIONS_KEYSYM_SYS_REQ) {
		int n = snprintf(buf, cap, "Sys_Req");
		return (n >= 0 && (size_t)n < cap) ? n : -1;
	}
	return tam_keysym_to_name(sym, buf, cap);
}

bool tam_act_key_eq(const struct tam_action_key *a,
	const struct tam_action_key *b)
{
	if (a->mods != b->mods)
		return false;
	if (a->keycode != 0 || b->keycode != 0)
		return a->keycode == b->keycode;
	return a->keysym == b->keysym;
}

bool tam_act_key_too_many_mods(const struct tam_action_key *key)
{
	unsigned int count = 0;
	uint32_t m = key->mods;

	while (m != 0) {
		count += (m & 1u);
		m >>= 1;
	}
	return count > 2u;
}

bool tam_act_key_is_reserved(const char *context,
	const struct tam_action_key *key)
{
	tam_keysym_t sym = key->keysym;
	uint32_t mods = key->mods;
	bool is_desktop = (context != NULL && strcmp(context, "desktop") == 0);

	if (key->keycode != 0)
		return false;

	/* XF86Switch_VT_1..12 */
	if (sym >= TAM_KEYSYM_XF86Switch_VT_1 &&
	    sym <= TAM_KEYSYM_XF86Switch_VT_12)
		return true;

	/* Alt+Left, Alt+Right, Alt+F1..F12, Ctrl+Alt+F1..F12 */
	if (mods == TAM_ACTION_MOD_ALT) {
		if (sym == TAM_KEYSYM_Left || sym == TAM_KEYSYM_Right)
			return true;
		if (sym >= TAM_KEYSYM_F1 && sym <= TAM_KEYSYM_F12)
			return true;
		/* Emergency / SysRq / Print */
		if (sym == TAM_ACTIONS_KEYSYM_SYS_REQ ||
		    sym == TAM_KEYSYM_Print)
			return true;
		/* Terminal CSI/OSC escape prefixes: Alt+[, Alt+] */
		if (sym == 0x005bu || sym == 0x005du)
			return true;
	}

	if (mods == (TAM_ACTION_MOD_CTRL | TAM_ACTION_MOD_ALT)) {
		if (sym >= TAM_KEYSYM_F1 && sym <= TAM_KEYSYM_F12)
			return true;
		if (sym == TAM_KEYSYM_Delete)
			return true;
	}

	/* Legacy ASCII Ctrl collisions in terminal, prompt, and app contexts */
	if (!is_desktop && mods == TAM_ACTION_MOD_CTRL) {
		if (sym == 'h' || sym == 'i' || sym == 'j' ||
		    sym == 'm' || sym == 0x005bu)
			return true;
	}

	return false;
}

bool tam_act_key_is_meta_in_app(const char *context,
	const struct tam_action_key *key)
{
	if ((key->mods & TAM_ACTION_MOD_META) == 0)
		return false;
	if (context == NULL)
		return true;
	if (strcmp(context, "desktop") == 0)
		return false;
	if (strcmp(context, "editor") == 0 &&
	    (key->mods & TAM_ACTION_MOD_ALT) != 0)
		return false;
	return true;
}
