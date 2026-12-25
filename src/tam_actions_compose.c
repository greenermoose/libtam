/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Turn loaded Compose actions into a libtam-keymap rule set. */
#include "tam_actions_internal.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>

static bool wanted(const struct tam_action_entry *e)
{
	return !e->disabled && e->kind == TAM_ACTION_TEXT &&
	       strcmp(e->context, "compose") == 0;
}

static enum tam_action_diag_code diag_code(enum tam_compose_rules_code code)
{
	switch (code) {
	case TAM_COMPOSE_RULES_BUILTIN_SAME:
	case TAM_COMPOSE_RULES_USER_SAME:
		return TAM_ACTION_ERR_TRIGGER_CONFLICT;
	case TAM_COMPOSE_RULES_BUILTIN_PREFIX:
	case TAM_COMPOSE_RULES_USER_PREFIX:
		return TAM_ACTION_ERR_AMBIGUOUS_PREFIX;
	case TAM_COMPOSE_RULES_TOO_MANY:
	case TAM_COMPOSE_RULES_BAD_LENGTH:
	case TAM_COMPOSE_RULES_BAD_TEXT:
		return TAM_ACTION_ERR_LIMIT_EXCEEDED;
	default:
		return TAM_ACTION_ERR_SYNTAX;
	}
}

static const char *reason(enum tam_compose_rules_code code)
{
	switch (code) {
	case TAM_COMPOSE_RULES_BUILTIN_SAME:
		return "compose rule already built in; add 'replace'";
	case TAM_COMPOSE_RULES_BUILTIN_PREFIX:
		return "compose rule overlaps a built-in rule; add 'replace'";
	case TAM_COMPOSE_RULES_USER_SAME:
		return "compose rule defined twice";
	case TAM_COMPOSE_RULES_USER_PREFIX:
		return "compose rule overlaps another";
	case TAM_COMPOSE_RULES_BAD_SYMBOL:
		return "compose symbol can never be typed";
	case TAM_COMPOSE_RULES_TOO_MANY:
		return "too many compose rules";
	default:
		return "compose rule or text out of bounds";
	}
}

int tam_actions_compose_load(const tam_actions_t *set,
	struct tam_actions_compose *out, struct tam_action_diag_list *diags)
{
	if (set == NULL || out == NULL) {
		errno = EINVAL;
		return -1;
	}

	size_t n = 0;
	for (size_t i = 0; i < set->count; i++) {
		const struct tam_action_entry *e = &set->entries[i];
		for (size_t t = 0; wanted(e) && t < e->trigger_count; t++)
			n += e->triggers[t].kind == TAM_ACTION_TRIGGER_COMPOSE;
	}

	struct tam_compose_user_rule *user = NULL;
	const struct tam_action_trigger **from = NULL;
	if (n > 0) {
		user = calloc(n, sizeof(*user));
		from = calloc(n, sizeof(*from));
		if (user == NULL || from == NULL) {
			free(user);
			free(from);
			errno = ENOMEM;
			return -1;
		}
	}

	size_t k = 0;
	for (size_t i = 0; i < set->count; i++) {
		const struct tam_action_entry *e = &set->entries[i];
		for (size_t t = 0; wanted(e) && t < e->trigger_count; t++) {
			const struct tam_action_trigger *tr = &e->triggers[t];
			if (tr->kind != TAM_ACTION_TRIGGER_COMPOSE)
				continue;
			user[k] = (struct tam_compose_user_rule){
				.syms = tr->compose.syms,
				.count = tr->compose.count,
				.replace = tr->replace,
				.text = e->text,
				.len = e->text_len,
			};
			from[k++] = tr;
		}
	}

	struct tam_compose_rules rules;
	struct tam_compose_rules_error err;
	if (tam_compose_rules_init(&rules, user, n, &err) != 0) {
		const struct tam_action_trigger *bad = n > 0 ? from[err.rule] : NULL;
		const struct tam_action_trigger *other =
			err.code == TAM_COMPOSE_RULES_USER_SAME ||
			err.code == TAM_COMPOSE_RULES_USER_PREFIX
				? from[err.other] : NULL;
		if (diags != NULL && bad != NULL)
			tam_act_diag_add(diags, TAM_ACTION_DIAG_ERROR,
				diag_code(err.code), bad->file, bad->line,
				other != NULL ? other->file : NULL,
				other != NULL ? other->line : 0,
				"%s", reason(err.code));
		free(user);
		free(from);
		errno = EINVAL;
		return -1;
	}

	free(from);
	out->rules = rules;
	out->user = user;
	return 0;
}

void tam_actions_compose_free(struct tam_actions_compose *c)
{
	if (c == NULL)
		return;
	free(c->user);
	memset(c, 0, sizeof(*c));
}
