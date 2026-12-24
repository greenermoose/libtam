/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Line-oriented parser for Tamlinux keyboard action files (KB07). */
#include "tam_actions_internal.h"

#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char *xstrndup(const char *s, size_t n)
{
	char *p = malloc(n + 1);
	if (p == NULL)
		return NULL;
	if (n > 0)
		memcpy(p, s, n);
	p[n] = '\0';
	return p;
}

static char *xstrdup(const char *s)
{
	return xstrndup(s, strlen(s));
}

static void free_trig_buf(struct tam_act_trig_buf *t)
{
	free(t->file);
	free(t->token);
	memset(t, 0, sizeof(*t));
}

void tam_act_entry_buf_free(struct tam_act_entry_buf *e)
{
	size_t i;
	if (e == NULL)
		return;
	free(e->id);
	free(e->title);
	free(e->context);
	free(e->file);
	free(e->text);
	for (i = 0; i < e->trigger_count; i++)
		free_trig_buf(&e->triggers[i]);
	free(e->triggers);
	for (i = 0; i < e->argc; i++)
		free(e->argv[i]);
	free(e->argv);
	memset(e, 0, sizeof(*e));
}

void tam_act_unbind_free(struct tam_act_unbind *u)
{
	if (u == NULL)
		return;
	free(u->context);
	free(u->file);
	free(u->token);
	memset(u, 0, sizeof(*u));
}

void tam_act_parsed_file_free(struct tam_act_parsed_file *pf)
{
	size_t i;
	if (pf == NULL)
		return;
	free(pf->path);
	for (i = 0; i < pf->entry_count; i++)
		tam_act_entry_buf_free(&pf->entries[i]);
	free(pf->entries);
	for (i = 0; i < pf->unbind_count; i++)
		tam_act_unbind_free(&pf->unbinds[i]);
	free(pf->unbinds);
	memset(pf, 0, sizeof(*pf));
}

static bool is_horiz_space(char c)
{
	return c == ' ' || c == '\t';
}

static void skip_hspaces(const char **p, const char *end)
{
	while (*p < end && is_horiz_space(**p))
		(*p)++;
}

static bool next_word(const char **p, const char *end,
	const char **w_start, size_t *w_len)
{
	skip_hspaces(p, end);
	if (*p >= end)
		return false;
	*w_start = *p;
	while (*p < end && !is_horiz_space(**p))
		(*p)++;
	*w_len = (size_t)(*p - *w_start);
	return true;
}

static bool word_eq(const char *w, size_t len, const char *lit)
{
	return strlen(lit) == len && memcmp(w, lit, len) == 0;
}

static bool is_valid_marker(const char *s, size_t len)
{
	size_t i;
	if (len == 0 || len > 64)
		return false;
	for (i = 0; i < len; i++) {
		unsigned char c = (unsigned char)s[i];
		if (!((c >= 'A' && c <= 'Z') ||
		      (c >= 'a' && c <= 'z') ||
		      (c >= '0' && c <= '9') ||
		      c == '_' || c == '.' || c == '-'))
			return false;
	}
	return true;
}

static bool has_ascii_ctrl(const char *s, size_t len)
{
	size_t i;
	for (i = 0; i < len; i++) {
		unsigned char c = (unsigned char)s[i];
		if (c < 0x20u || c == 0x7fu)
			return true;
	}
	return false;
}

static bool is_extension_field(const char *kw, size_t len)
{
	const char *dot;
	size_t i;

	if (len < 5 || kw[0] != 'x' || kw[1] != '-')
		return false;
	dot = memchr(kw + 2, '.', len - 2);
	if (dot == NULL || dot == kw + 2 || dot == kw + len - 1)
		return false;
	for (i = 2; i < len; i++) {
		unsigned char c = (unsigned char)kw[i];
		if (!((c >= 'a' && c <= 'z') ||
		      (c >= '0' && c <= '9') ||
		      c == '-' || c == '_' || c == '.'))
			return false;
	}
	return true;
}

/* Validate template variables: only ${date}, ${time}, tabstops ${0}, ${1},
 * ${1:default}, and choices ${2|a,b|} are allowed. */
static bool validate_template_vars(const char *body, size_t len,
	char *bad_var, size_t bad_cap)
{
	size_t i = 0;
	while (i + 2 < len) {
		if (body[i] == '$' && body[i + 1] == '{') {
			size_t start = i + 2;
			size_t j = start;
			size_t vlen;
			while (j < len && body[j] != '}')
				j++;
			if (j < len && body[j] == '}') {
				vlen = j - start;
				if (vlen > 0) {
					/* Tabstop / choice / mirror: starts with digits */
					size_t d = 0;
					while (d < vlen &&
					       body[start + d] >= '0' &&
					       body[start + d] <= '9')
						d++;
					if (d > 0 && (d == vlen ||
					    body[start + d] == ':' ||
					    body[start + d] == '|')) {
						i = j + 1;
						continue;
					}
					if ((vlen == 4 && memcmp(body + start, "date", 4) == 0) ||
					    (vlen == 4 && memcmp(body + start, "time", 4) == 0)) {
						i = j + 1;
						continue;
					}
					/* Unknown variable name */
					if (bad_var != NULL && bad_cap > 0) {
						size_t copy = vlen < bad_cap - 1 ? vlen : bad_cap - 1;
						memcpy(bad_var, body + start, copy);
						bad_var[copy] = '\0';
					}
					return false;
				}
			}
		}
		i++;
	}
	return true;
}

static int parse_command_argv(const char *p, const char *end,
	char ***argv_out, size_t *argc_out)
{
	char **argv = NULL;
	size_t argc = 0;
	size_t cap = 0;

	while (p < end) {
		skip_hspaces(&p, end);
		if (p >= end)
			break;

		char *tok = NULL;
		size_t tlen = 0;
		size_t tcap = 0;

		if (*p == '"') {
			p++;
			bool closed = false;
			while (p < end) {
				char c = *p++;
				if (c == '"') {
					closed = true;
					break;
				}
				if (c == '\\') {
					if (p >= end || (*p != '"' && *p != '\\')) {
						free(tok);
						goto fail;
					}
					c = *p++;
				}
				if (tlen + 2 > tcap) {
					size_t ncap = tcap == 0 ? 32 : tcap * 2;
					char *nt = realloc(tok, ncap);
					if (nt == NULL) {
						free(tok);
						errno = ENOMEM;
						goto fail;
					}
					tok = nt;
					tcap = ncap;
				}
				tok[tlen++] = c;
			}
			if (!closed) {
				free(tok);
				errno = EINVAL;
				goto fail;
			}
			if (p < end && !is_horiz_space(*p)) {
				free(tok);
				errno = EINVAL;
				goto fail;
			}
			if (tok == NULL) {
				tok = xstrdup("");
				if (tok == NULL) {
					errno = ENOMEM;
					goto fail;
				}
			} else {
				tok[tlen] = '\0';
			}
		} else {
			const char *start = p;
			while (p < end && !is_horiz_space(*p)) {
				if (*p == '"') {
					errno = EINVAL;
					goto fail;
				}
				p++;
			}
			tok = xstrndup(start, (size_t)(p - start));
			if (tok == NULL) {
				errno = ENOMEM;
				goto fail;
			}
		}

		if (argc + 2 > cap) {
			size_t ncap = cap == 0 ? 8 : cap * 2;
			char **na = realloc(argv, ncap * sizeof(*na));
			if (na == NULL) {
				free(tok);
				errno = ENOMEM;
				goto fail;
			}
			argv = na;
			cap = ncap;
		}
		argv[argc++] = tok;
		argv[argc] = NULL;
	}

	if (argc == 0) {
		errno = EINVAL;
		goto fail;
	}

	*argv_out = argv;
	*argc_out = argc;
	return 0;

fail:
	for (size_t i = 0; i < argc; i++)
		free(argv[i]);
	free(argv);
	return -1;
}

static int append_trigger(struct tam_act_entry_buf *e,
	const struct tam_act_trig_buf *t)
{
	if (e->trigger_count == e->trigger_cap) {
		size_t ncap = e->trigger_cap == 0 ? 4 : e->trigger_cap * 2;
		struct tam_act_trig_buf *nt = realloc(e->triggers, ncap * sizeof(*nt));
		if (nt == NULL)
			return -1;
		e->triggers = nt;
		e->trigger_cap = ncap;
	}
	e->triggers[e->trigger_count++] = *t;
	return 0;
}

static int append_entry(struct tam_act_parsed_file *pf,
	struct tam_act_entry_buf *e)
{
	if (pf->entry_count == pf->entry_cap) {
		size_t ncap = pf->entry_cap == 0 ? 8 : pf->entry_cap * 2;
		struct tam_act_entry_buf *ne = realloc(pf->entries, ncap * sizeof(*ne));
		if (ne == NULL)
			return -1;
		pf->entries = ne;
		pf->entry_cap = ncap;
	}
	pf->entries[pf->entry_count++] = *e;
	memset(e, 0, sizeof(*e));
	return 0;
}

static int append_unbind(struct tam_act_parsed_file *pf,
	struct tam_act_unbind *u)
{
	if (pf->unbind_count == pf->unbind_cap) {
		size_t ncap = pf->unbind_cap == 0 ? 4 : pf->unbind_cap * 2;
		struct tam_act_unbind *nu = realloc(pf->unbinds, ncap * sizeof(*nu));
		if (nu == NULL)
			return -1;
		pf->unbinds = nu;
		pf->unbind_cap = ncap;
	}
	pf->unbinds[pf->unbind_count++] = *u;
	memset(u, 0, sizeof(*u));
	return 0;
}

static char *make_bind_title(const char *cmd, size_t len)
{
	char *t = xstrndup(cmd, len);
	size_t i;
	if (t == NULL)
		return NULL;
	for (i = 0; i < len; i++) {
		if (t[i] == '-')
			t[i] = ' ';
	}
	for (i = 0; i < len; i++) {
		if (t[i] >= 'a' && t[i] <= 'z') {
			t[i] = (char)(t[i] - 32);
			break;
		}
		if (t[i] >= 'A' && t[i] <= 'Z')
			break;
	}
	return t;
}

static int parse_version_line(const char *p, const char *end,
	uint32_t *major_out, uint32_t *minor_out)
{
	const char *w;
	size_t wlen;
	const char *extra;
	size_t elen;
	unsigned long maj = 0;
	unsigned long min = 0;
	size_t i = 0;

	if (!next_word(&p, end, &w, &wlen))
		return -1;
	if (next_word(&p, end, &extra, &elen))
		return -1;
	if (wlen == 0)
		return -1;

	while (i < wlen && w[i] >= '0' && w[i] <= '9') {
		maj = maj * 10ul + (unsigned long)(w[i] - '0');
		if (maj > 1000000ul)
			return -1;
		i++;
	}
	if (i == 0)
		return -1;
	if (i < wlen) {
		size_t mstart;
		if (w[i] != '.')
			return -1;
		i++;
		mstart = i;
		while (i < wlen && w[i] >= '0' && w[i] <= '9') {
			min = min * 10ul + (unsigned long)(w[i] - '0');
			if (min > 1000000ul)
				return -1;
			i++;
		}
		if (i == mstart || i != wlen)
			return -1;
	}
	*major_out = (uint32_t)maj;
	*minor_out = (uint32_t)min;
	return 0;
}

static void check_chord_safety(const char *path, uint32_t line,
	const char *context, enum tam_action_kind kind,
	const struct tam_action_key *key,
	struct tam_action_diag_list *diags)
{
	if (tam_act_key_is_reserved(context, key)) {
		tam_act_diag_add(diags, TAM_ACTION_DIAG_ERROR,
			TAM_ACTION_ERR_RESERVED_KEY, path, line, NULL, 0,
			"chord uses a reserved system or terminal key");
		return;
	}
	if (tam_act_key_is_meta_in_app(context, key) ||
	    ((key->mods & TAM_ACTION_MOD_META) != 0 &&
	     strcmp(context, "editor") == 0 &&
	     kind != TAM_ACTION_TEXT && kind != TAM_ACTION_TEMPLATE)) {
		tam_act_diag_add(diags, TAM_ACTION_DIAG_ERROR,
			TAM_ACTION_ERR_META_IN_APP, path, line, NULL, 0,
			"Meta chords belong to desktop or editor macros");
		return;
	}
	if (tam_act_key_too_many_mods(key)) {
		tam_act_diag_add(diags, TAM_ACTION_DIAG_WARN,
			TAM_ACTION_WARN_TOO_MANY_MODIFIERS, path, line, NULL, 0,
			"chord uses more than two modifiers");
	}
}

static int finalize_action(struct tam_act_parsed_file *pf,
	struct tam_act_entry_buf *cur, bool has_payload,
	struct tam_action_diag_list *diags)
{
	size_t i;

	if (cur->context == NULL) {
		tam_act_diag_add(diags, TAM_ACTION_DIAG_ERROR,
			TAM_ACTION_ERR_MISSING_CONTEXT,
			pf->path, cur->line, NULL, 0,
			"action '%s' is missing required context", cur->id);
		tam_act_entry_buf_free(cur);
		return 0;
	}
	if (!has_payload) {
		tam_act_diag_add(diags, TAM_ACTION_DIAG_ERROR,
			TAM_ACTION_ERR_MISSING_ACTION,
			pf->path, cur->line, NULL, 0,
			"action '%s' has no payload", cur->id);
		tam_act_entry_buf_free(cur);
		return 0;
	}
	if (cur->title == NULL) {
		cur->title = xstrdup(cur->id);
		if (cur->title == NULL) {
			tam_act_entry_buf_free(cur);
			return -1;
		}
	}

	for (i = 0; i < cur->trigger_count; i++) {
		struct tam_act_trig_buf *t = &cur->triggers[i];
		if (t->kind == TAM_ACTION_TRIGGER_TOKEN) {
			if (strcmp(cur->context, "editor") != 0 ||
			    (cur->kind != TAM_ACTION_TEXT &&
			     cur->kind != TAM_ACTION_TEMPLATE)) {
				tam_act_diag_add(diags, TAM_ACTION_DIAG_ERROR,
					TAM_ACTION_ERR_TOKEN_REQUIRES_TEXT,
					pf->path, t->line, NULL, 0,
					"token trigger requires editor context and text or template payload");
			}
		} else if (t->kind == TAM_ACTION_TRIGGER_COMPOSE) {
			if (cur->kind != TAM_ACTION_TEXT) {
				tam_act_diag_add(diags, TAM_ACTION_DIAG_ERROR,
					TAM_ACTION_ERR_COMPOSE_REQUIRES_TEXT,
					pf->path, t->line, NULL, 0,
					"compose trigger requires text payload");
			}
		} else if (t->kind == TAM_ACTION_TRIGGER_CHORD) {
			check_chord_safety(pf->path, t->line,
				cur->context, cur->kind, &t->chord, diags);
		}
	}

	if (append_entry(pf, cur) != 0) {
		tam_act_entry_buf_free(cur);
		return -1;
	}
	return 0;
}

#if defined(__GNUC__) || defined(__clang__)
#define TAM_ACT_NOINLINE __attribute__((noinline))
#else
#define TAM_ACT_NOINLINE
#endif

static TAM_ACT_NOINLINE int parse_bind_line(struct tam_act_parsed_file *out, uint32_t file_idx,
	uint32_t line_no, const char *c, const char *lend,
	struct tam_action_diag_list *diags)
{
	const char *ctxw, *keyw, *cmdw, *optw, *extraw;
	size_t ctxl, keyl, cmdl, optl, extral;
	bool is_replace = false;
	char ctxbuf[128];
	char keybuf[128];
	char idbuf[128];
	int idn;
	struct tam_action_key parsed_key;
	struct tam_act_entry_buf be;
	struct tam_act_trig_buf bt;

	if (!next_word(&c, lend, &ctxw, &ctxl) ||
	    !next_word(&c, lend, &keyw, &keyl) ||
	    !next_word(&c, lend, &cmdw, &cmdl)) {
		tam_act_diag_add(diags, TAM_ACTION_DIAG_ERROR,
			TAM_ACTION_ERR_SYNTAX, out->path, line_no,
			NULL, 0, "bind requires context, chord, and command");
		return 0;
	}
	if (next_word(&c, lend, &optw, &optl)) {
		if (!word_eq(optw, optl, "replace") ||
		    next_word(&c, lend, &extraw, &extral)) {
			tam_act_diag_add(diags, TAM_ACTION_DIAG_ERROR,
				TAM_ACTION_ERR_SYNTAX, out->path, line_no,
				NULL, 0, "unexpected token on bind line");
			return 0;
		}
		is_replace = true;
	}
	if (ctxl >= sizeof(ctxbuf) || !tam_act_valid_context(ctxw, ctxl)) {
		tam_act_diag_add(diags, TAM_ACTION_DIAG_ERROR,
			TAM_ACTION_ERR_SYNTAX, out->path, line_no,
			NULL, 0, "invalid context in bind");
		return 0;
	}
	memcpy(ctxbuf, ctxw, ctxl);
	ctxbuf[ctxl] = '\0';

	if (keyl >= sizeof(keybuf)) {
		tam_act_diag_add(diags, TAM_ACTION_DIAG_ERROR,
			TAM_ACTION_ERR_SYNTAX, out->path, line_no,
			NULL, 0, "invalid chord in bind");
		return 0;
	}
	memcpy(keybuf, keyw, keyl);
	keybuf[keyl] = '\0';
	if (tam_actions_parse_key(keybuf, &parsed_key) != 0) {
		tam_act_diag_add(diags, TAM_ACTION_DIAG_ERROR,
			TAM_ACTION_ERR_SYNTAX, out->path, line_no,
			NULL, 0, "unknown key '%s' in bind", keybuf);
		return 0;
	}
	if (!tam_act_valid_id(cmdw, cmdl)) {
		tam_act_diag_add(diags, TAM_ACTION_DIAG_ERROR,
			TAM_ACTION_ERR_SYNTAX, out->path, line_no,
			NULL, 0, "invalid command name in bind");
		return 0;
	}
	idn = snprintf(idbuf, sizeof(idbuf), "%.*s.%.*s",
		(int)ctxl, ctxw, (int)cmdl, cmdw);
	if (idn < 0 || (size_t)idn > TAM_ACTIONS_MAX_ID) {
		tam_act_diag_add(diags, TAM_ACTION_DIAG_ERROR,
			TAM_ACTION_ERR_LIMIT_EXCEEDED, out->path, line_no,
			NULL, 0, "derived bind ID exceeds %u bytes",
			TAM_ACTIONS_MAX_ID);
		return 0;
	}

	check_chord_safety(out->path, line_no, ctxbuf,
		TAM_ACTION_COMMAND, &parsed_key, diags);

	memset(&be, 0, sizeof(be));
	memset(&bt, 0, sizeof(bt));
	be.id = xstrdup(idbuf);
	be.title = make_bind_title(cmdw, cmdl);
	be.context = xstrdup(ctxbuf);
	be.file = xstrdup(out->path);
	be.line = line_no;
	be.file_idx = file_idx;
	be.kind = TAM_ACTION_COMMAND;
	be.from_bind = true;
	be.argv = calloc(2, sizeof(char *));
	if (be.argv != NULL) {
		be.argv[0] = xstrndup(cmdw, cmdl);
		be.argc = 1;
	}
	bt.kind = TAM_ACTION_TRIGGER_CHORD;
	bt.replace = is_replace;
	bt.file = xstrdup(out->path);
	bt.line = line_no;
	bt.file_idx = file_idx;
	bt.chord = parsed_key;
	if (be.id == NULL || be.title == NULL || be.context == NULL ||
	    be.file == NULL || be.argv == NULL || be.argv[0] == NULL ||
	    bt.file == NULL || append_trigger(&be, &bt) != 0 ||
	    append_entry(out, &be) != 0) {
		free_trig_buf(&bt);
		tam_act_entry_buf_free(&be);
		return -1;
	}
	return 0;
}

static TAM_ACT_NOINLINE int parse_unbind_line(struct tam_act_parsed_file *out, uint32_t file_idx,
	uint32_t line_no, const char *c, const char *lend,
	struct tam_action_diag_list *diags)
{
	const char *ctxw, *kindw;
	size_t ctxl, kindl;
	struct tam_act_unbind u;
	memset(&u, 0, sizeof(u));

	if (!next_word(&c, lend, &ctxw, &ctxl) ||
	    !next_word(&c, lend, &kindw, &kindl)) {
		tam_act_diag_add(diags, TAM_ACTION_DIAG_ERROR,
			TAM_ACTION_ERR_SYNTAX, out->path, line_no,
			NULL, 0, "unbind requires context, kind, and trigger");
		return 0;
	}
	if (!tam_act_valid_context(ctxw, ctxl)) {
		tam_act_diag_add(diags, TAM_ACTION_DIAG_ERROR,
			TAM_ACTION_ERR_SYNTAX, out->path, line_no,
			NULL, 0, "invalid context in unbind");
		return 0;
	}
	u.context = xstrndup(ctxw, ctxl);
	u.file = xstrdup(out->path);
	u.line = line_no;
	u.file_idx = file_idx;
	if (u.context == NULL || u.file == NULL) {
		tam_act_unbind_free(&u);
		return -1;
	}
	if (word_eq(kindw, kindl, "chord")) {
		const char *tw, *ext;
		size_t tl, extl;
		char kb[128];
		u.kind = TAM_ACTION_TRIGGER_CHORD;
		if (!next_word(&c, lend, &tw, &tl) ||
		    next_word(&c, lend, &ext, &extl) ||
		    tl >= sizeof(kb)) {
			tam_act_diag_add(diags, TAM_ACTION_DIAG_ERROR,
				TAM_ACTION_ERR_SYNTAX, out->path, line_no,
				NULL, 0, "invalid chord in unbind");
			tam_act_unbind_free(&u);
			return 0;
		}
		memcpy(kb, tw, tl);
		kb[tl] = '\0';
		if (tam_actions_parse_key(kb, &u.chord) != 0) {
			tam_act_diag_add(diags, TAM_ACTION_DIAG_ERROR,
				TAM_ACTION_ERR_SYNTAX, out->path, line_no,
				NULL, 0, "unknown key in unbind");
			tam_act_unbind_free(&u);
			return 0;
		}
	} else if (word_eq(kindw, kindl, "token")) {
		const char *tw, *ext;
		size_t tl, extl;
		u.kind = TAM_ACTION_TRIGGER_TOKEN;
		if (!next_word(&c, lend, &tw, &tl) ||
		    next_word(&c, lend, &ext, &extl) ||
		    tl == 0 || tl > TAM_ACTIONS_MAX_TOKEN) {
			tam_act_diag_add(diags, TAM_ACTION_DIAG_ERROR,
				TAM_ACTION_ERR_SYNTAX, out->path, line_no,
				NULL, 0, "invalid token in unbind");
			tam_act_unbind_free(&u);
			return 0;
		}
		u.token = xstrndup(tw, tl);
		if (u.token == NULL) {
			tam_act_unbind_free(&u);
			return -1;
		}
	} else if (word_eq(kindw, kindl, "sequence")) {
		const char *tw;
		size_t tl;
		bool ok = true;
		u.kind = TAM_ACTION_TRIGGER_SEQUENCE;
		while (next_word(&c, lend, &tw, &tl)) {
			char kb[128];
			if (u.sequence.count >= TAM_ACTIONS_MAX_STEPS ||
			    tl >= sizeof(kb)) {
				ok = false;
				break;
			}
			memcpy(kb, tw, tl);
			kb[tl] = '\0';
			if (tam_actions_parse_key(kb,
			    &u.sequence.steps[u.sequence.count]) != 0) {
				ok = false;
				break;
			}
			u.sequence.count++;
		}
		if (!ok || u.sequence.count == 0) {
			tam_act_diag_add(diags, TAM_ACTION_DIAG_ERROR,
				TAM_ACTION_ERR_SYNTAX, out->path, line_no,
				NULL, 0, "invalid sequence in unbind");
			tam_act_unbind_free(&u);
			return 0;
		}
	} else if (word_eq(kindw, kindl, "compose")) {
		const char *tw;
		size_t tl;
		bool ok = true;
		u.kind = TAM_ACTION_TRIGGER_COMPOSE;
		while (next_word(&c, lend, &tw, &tl)) {
			char sb[128];
			if (u.compose.count >= TAM_ACTIONS_MAX_STEPS ||
			    tl >= sizeof(sb)) {
				ok = false;
				break;
			}
			memcpy(sb, tw, tl);
			sb[tl] = '\0';
			if (tam_actions_parse_compose_sym(sb,
			    &u.compose.syms[u.compose.count]) != 0) {
				ok = false;
				break;
			}
			u.compose.count++;
		}
		if (!ok || u.compose.count < TAM_ACTIONS_MIN_COMPOSE_STEPS) {
			tam_act_diag_add(diags, TAM_ACTION_DIAG_ERROR,
				TAM_ACTION_ERR_SYNTAX, out->path, line_no,
				NULL, 0, "invalid compose in unbind");
			tam_act_unbind_free(&u);
			return 0;
		}
	} else {
		tam_act_diag_add(diags, TAM_ACTION_DIAG_ERROR,
			TAM_ACTION_ERR_SYNTAX, out->path, line_no,
			NULL, 0, "unknown trigger kind in unbind");
		tam_act_unbind_free(&u);
		return 0;
	}
	if (append_unbind(out, &u) != 0) {
		tam_act_unbind_free(&u);
		return -1;
	}
	return 0;
}

static TAM_ACT_NOINLINE int parse_trigger_field(struct tam_act_parsed_file *out,
	struct tam_act_entry_buf *cur, uint32_t file_idx, uint32_t line_no,
	const char *kw, size_t kwlen, const char *c, const char *lend,
	struct tam_action_diag_list *diags)
{
	struct tam_act_trig_buf t;
	memset(&t, 0, sizeof(t));
	t.line = line_no;
	t.file_idx = file_idx;

	if (word_eq(kw, kwlen, "chord")) {
		const char *keyw, *optw, *extw;
		size_t keyl, optl, extl;
		char kb[128];
		t.kind = TAM_ACTION_TRIGGER_CHORD;

		if (!next_word(&c, lend, &keyw, &keyl) || keyl >= sizeof(kb)) {
			tam_act_diag_add(diags, TAM_ACTION_DIAG_ERROR,
				TAM_ACTION_ERR_SYNTAX, out->path, line_no, NULL, 0,
				"invalid chord");
			return 0;
		}
		if (next_word(&c, lend, &optw, &optl)) {
			if (!word_eq(optw, optl, "replace") ||
			    next_word(&c, lend, &extw, &extl)) {
				tam_act_diag_add(diags, TAM_ACTION_DIAG_ERROR,
					TAM_ACTION_ERR_SYNTAX, out->path, line_no, NULL, 0,
					"unexpected token after chord");
				return 0;
			}
			t.replace = true;
		}
		memcpy(kb, keyw, keyl);
		kb[keyl] = '\0';
		if (tam_actions_parse_key(kb, &t.chord) != 0) {
			tam_act_diag_add(diags, TAM_ACTION_DIAG_ERROR,
				TAM_ACTION_ERR_SYNTAX, out->path, line_no, NULL, 0,
				"unknown chord key '%s'", kb);
			return 0;
		}
	} else if (word_eq(kw, kwlen, "sequence")) {
		const char *words[TAM_ACTIONS_MAX_STEPS + 2];
		size_t wlens[TAM_ACTIONS_MAX_STEPS + 2];
		size_t nwords = 0;
		const char *w;
		size_t wl;
		t.kind = TAM_ACTION_TRIGGER_SEQUENCE;

		while (next_word(&c, lend, &w, &wl)) {
			if (nwords < TAM_ACTIONS_MAX_STEPS + 2) {
				words[nwords] = w;
				wlens[nwords] = wl;
			}
			nwords++;
		}
		if (nwords > 1 && nwords <= TAM_ACTIONS_MAX_STEPS + 1 &&
		    word_eq(words[nwords - 1], wlens[nwords - 1], "replace")) {
			t.replace = true;
			nwords--;
		}
		if (nwords == 0) {
			tam_act_diag_add(diags, TAM_ACTION_DIAG_ERROR,
				TAM_ACTION_ERR_SYNTAX, out->path, line_no, NULL, 0,
				"empty sequence trigger");
			return 0;
		}
		if (nwords > TAM_ACTIONS_MAX_STEPS) {
			tam_act_diag_add(diags, TAM_ACTION_DIAG_ERROR,
				TAM_ACTION_ERR_LIMIT_EXCEEDED, out->path, line_no, NULL, 0,
				"sequence exceeds %u steps", TAM_ACTIONS_MAX_STEPS);
			return 0;
		}
		for (size_t i = 0; i < nwords; i++) {
			char kb[128];
			if (wlens[i] >= sizeof(kb)) {
				tam_act_diag_add(diags, TAM_ACTION_DIAG_ERROR,
					TAM_ACTION_ERR_SYNTAX, out->path, line_no, NULL, 0,
					"invalid step in sequence");
				return 0;
			}
			memcpy(kb, words[i], wlens[i]);
			kb[wlens[i]] = '\0';
			if (tam_actions_parse_key(kb, &t.sequence.steps[i]) != 0) {
				tam_act_diag_add(diags, TAM_ACTION_DIAG_ERROR,
					TAM_ACTION_ERR_SYNTAX, out->path, line_no, NULL, 0,
					"invalid step in sequence");
				return 0;
			}
		}
		t.sequence.count = (uint8_t)nwords;
	} else if (word_eq(kw, kwlen, "compose")) {
		const char *words[TAM_ACTIONS_MAX_STEPS + 2];
		size_t wlens[TAM_ACTIONS_MAX_STEPS + 2];
		size_t nwords = 0;
		const char *w;
		size_t wl;
		t.kind = TAM_ACTION_TRIGGER_COMPOSE;

		while (next_word(&c, lend, &w, &wl)) {
			if (nwords < TAM_ACTIONS_MAX_STEPS + 2) {
				words[nwords] = w;
				wlens[nwords] = wl;
			}
			nwords++;
		}
		if (nwords > 1 && nwords <= TAM_ACTIONS_MAX_STEPS + 1 &&
		    word_eq(words[nwords - 1], wlens[nwords - 1], "replace")) {
			t.replace = true;
			nwords--;
		}
		if (nwords < TAM_ACTIONS_MIN_COMPOSE_STEPS) {
			tam_act_diag_add(diags, TAM_ACTION_DIAG_ERROR,
				TAM_ACTION_ERR_SYNTAX, out->path, line_no, NULL, 0,
				"compose requires at least %u symbols",
				TAM_ACTIONS_MIN_COMPOSE_STEPS);
			return 0;
		}
		if (nwords > TAM_ACTIONS_MAX_STEPS) {
			tam_act_diag_add(diags, TAM_ACTION_DIAG_ERROR,
				TAM_ACTION_ERR_LIMIT_EXCEEDED, out->path, line_no, NULL, 0,
				"compose exceeds %u symbols", TAM_ACTIONS_MAX_STEPS);
			return 0;
		}
		for (size_t i = 0; i < nwords; i++) {
			char sb[128];
			if (wlens[i] >= sizeof(sb)) {
				tam_act_diag_add(diags, TAM_ACTION_DIAG_ERROR,
					TAM_ACTION_ERR_SYNTAX, out->path, line_no, NULL, 0,
					"invalid symbol in compose trigger");
				return 0;
			}
			memcpy(sb, words[i], wlens[i]);
			sb[wlens[i]] = '\0';
			if (tam_actions_parse_compose_sym(sb, &t.compose.syms[i]) != 0) {
				tam_act_diag_add(diags, TAM_ACTION_DIAG_ERROR,
					TAM_ACTION_ERR_SYNTAX, out->path, line_no, NULL, 0,
					"invalid symbol in compose trigger");
				return 0;
			}
		}
		t.compose.count = (uint8_t)nwords;
	} else {
		const char *tw, *optw, *extw;
		size_t tl, optl, extl;
		t.kind = TAM_ACTION_TRIGGER_TOKEN;

		if (!next_word(&c, lend, &tw, &tl)) {
			tam_act_diag_add(diags, TAM_ACTION_DIAG_ERROR,
				TAM_ACTION_ERR_SYNTAX, out->path, line_no, NULL, 0,
				"missing token value");
			return 0;
		}
		if (next_word(&c, lend, &optw, &optl)) {
			if (!word_eq(optw, optl, "replace") ||
			    next_word(&c, lend, &extw, &extl)) {
				tam_act_diag_add(diags, TAM_ACTION_DIAG_ERROR,
					TAM_ACTION_ERR_SYNTAX, out->path, line_no, NULL, 0,
					"unexpected token after token trigger");
				return 0;
			}
			t.replace = true;
		}
		if (tl > TAM_ACTIONS_MAX_TOKEN) {
			tam_act_diag_add(diags, TAM_ACTION_DIAG_ERROR,
				TAM_ACTION_ERR_LIMIT_EXCEEDED, out->path, line_no, NULL, 0,
				"token exceeds %u bytes", TAM_ACTIONS_MAX_TOKEN);
			return 0;
		}
		if (has_ascii_ctrl(tw, tl)) {
			tam_act_diag_add(diags, TAM_ACTION_DIAG_ERROR,
				TAM_ACTION_ERR_SYNTAX, out->path, line_no, NULL, 0,
				"token contains control characters");
			return 0;
		}
		t.token = xstrndup(tw, tl);
		if (t.token == NULL)
			return -1;
	}

	t.file = xstrdup(out->path);
	if (t.file == NULL || append_trigger(cur, &t) != 0) {
		free_trig_buf(&t);
		return -1;
	}
	return 0;
}

int tam_act_parse_file(const char *path, uint32_t file_idx,
	const char *data, size_t len,
	struct tam_act_parsed_file *out,
	struct tam_action_diag_list *diags)
{
	const char *p;
	const char *end;
	uint32_t line_no = 0;
	bool saw_version = false;
	bool in_action = false;
	bool has_payload = false;
	bool in_heredoc = false;
	bool heredoc_is_template = false;
	uint32_t heredoc_start_line = 0;
	char heredoc_marker[65];
	size_t heredoc_marker_len = 0;
	char *heredoc_buf = NULL;
	size_t heredoc_len = 0;
	size_t heredoc_cap = 0;
	struct tam_act_entry_buf cur;

	memset(out, 0, sizeof(*out));
	memset(&cur, 0, sizeof(cur));
	out->file_idx = file_idx;
	out->path = xstrdup(path != NULL ? path : "<memory>");
	if (out->path == NULL)
		goto oom;

	if (len > TAM_ACTIONS_MAX_FILE_SIZE) {
		tam_act_diag_add(diags, TAM_ACTION_DIAG_ERROR,
			TAM_ACTION_ERR_LIMIT_EXCEEDED, out->path, 1, NULL, 0,
			"file size exceeds 1 MiB limit");
		return 0;
	}

	{
		const char *nul = memchr(data, '\0', len);
		if (nul != NULL) {
			uint32_t nline = 1;
			const char *q;
			for (q = data; q < nul; q++) {
				if (*q == '\n')
					nline++;
			}
			tam_act_diag_add(diags, TAM_ACTION_DIAG_ERROR,
				TAM_ACTION_ERR_LIMIT_EXCEEDED, out->path, nline, NULL, 0,
				"NUL byte is not allowed in action files");
			return 0;
		}
	}

	p = data;
	end = data + len;

	while (p < end) {
		const char *lstart = p;
		const char *nl = memchr(p, '\n', (size_t)(end - p));
		const char *lend = nl != NULL ? nl : end;
		p = nl != NULL ? nl + 1 : end;
		line_no++;

		/* Normalize CRLF -> LF */
		if (lend > lstart && lend[-1] == '\r')
			lend--;

		if (in_heredoc) {
			size_t llen = (size_t)(lend - lstart);
			if (llen == heredoc_marker_len &&
			    memcmp(lstart, heredoc_marker, llen) == 0) {
				in_heredoc = false;
				/* Strip the single newline immediately before MARKER */
				if (heredoc_len > 0 && heredoc_buf[heredoc_len - 1] == '\n')
					heredoc_len--;
				if (heredoc_len == 0) {
					free(heredoc_buf);
					heredoc_buf = NULL;
					heredoc_cap = 0;
					tam_act_diag_add(diags, TAM_ACTION_DIAG_ERROR,
						TAM_ACTION_ERR_SYNTAX, out->path,
						heredoc_start_line, NULL, 0,
						"empty heredoc body");
				} else if (heredoc_len > TAM_ACTIONS_MAX_BODY) {
					free(heredoc_buf);
					heredoc_buf = NULL;
					heredoc_cap = 0;
					tam_act_diag_add(diags, TAM_ACTION_DIAG_ERROR,
						TAM_ACTION_ERR_LIMIT_EXCEEDED, out->path,
						heredoc_start_line, NULL, 0,
						"text body exceeds %u bytes",
						TAM_ACTIONS_MAX_BODY);
				} else {
					heredoc_buf[heredoc_len] = '\0';
					if (heredoc_is_template) {
						char bad[64];
						if (!validate_template_vars(heredoc_buf,
						    heredoc_len, bad, sizeof(bad))) {
							tam_act_diag_add(diags,
								TAM_ACTION_DIAG_ERROR,
								TAM_ACTION_ERR_UNKNOWN_VARIABLE,
								out->path, heredoc_start_line,
								NULL, 0,
								"unknown template variable '${%s}'",
								bad);
						}
					}
					cur.kind = heredoc_is_template
						? TAM_ACTION_TEMPLATE : TAM_ACTION_TEXT;
					cur.text = heredoc_buf;
					cur.text_len = heredoc_len;
					has_payload = true;
					heredoc_buf = NULL;
					heredoc_len = 0;
					heredoc_cap = 0;
				}
				continue;
			}
			/* Append line + '\n' to heredoc buffer (bounded) */
			if (heredoc_len <= TAM_ACTIONS_MAX_BODY) {
				size_t need = heredoc_len + llen + 2;
				if (need > heredoc_cap) {
					size_t ncap = heredoc_cap == 0 ? 256 : heredoc_cap * 2;
					while (ncap < need)
						ncap *= 2;
					char *nb = realloc(heredoc_buf, ncap);
					if (nb == NULL)
						goto oom;
					heredoc_buf = nb;
					heredoc_cap = ncap;
				}
				if (llen > 0)
					memcpy(heredoc_buf + heredoc_len, lstart, llen);
				heredoc_len += llen;
				heredoc_buf[heredoc_len++] = '\n';
			} else {
				heredoc_len += llen + 1;
			}
			continue;
		}

		const char *c = lstart;
		skip_hspaces(&c, lend);
		if (c >= lend || *c == '#')
			continue;

		const char *kw;
		size_t kwlen;
		if (!next_word(&c, lend, &kw, &kwlen))
			continue;

		if (!saw_version) {
			if (!word_eq(kw, kwlen, "version")) {
				tam_act_diag_add(diags, TAM_ACTION_DIAG_ERROR,
					TAM_ACTION_ERR_MISSING_VERSION,
					out->path, line_no, NULL, 0,
					"first directive must be 'version'");
				return 0;
			}
			if (parse_version_line(c, lend, &out->major, &out->minor) != 0) {
				tam_act_diag_add(diags, TAM_ACTION_DIAG_ERROR,
					TAM_ACTION_ERR_SYNTAX,
					out->path, line_no, NULL, 0,
					"invalid version directive");
				return 0;
			}
			if (out->major != TAM_ACTIONS_KNOWN_MAJOR) {
				tam_act_diag_add(diags, TAM_ACTION_DIAG_ERROR,
					TAM_ACTION_ERR_UNKNOWN_VERSION,
					out->path, line_no, NULL, 0,
					"unsupported major version %u", out->major);
				return 0;
			}
			saw_version = true;
			continue;
		}

		if (word_eq(kw, kwlen, "version")) {
			tam_act_diag_add(diags, TAM_ACTION_DIAG_ERROR,
				TAM_ACTION_ERR_SYNTAX, out->path, line_no, NULL, 0,
				"duplicate or misplaced version directive");
			continue;
		}

		if (!in_action) {
			if (word_eq(kw, kwlen, "action")) {
				const char *idw;
				size_t idlen;
				const char *opt;
				size_t optlen;
				const char *extra;
				size_t elen;
				bool is_replace = false;

				if (!next_word(&c, lend, &idw, &idlen)) {
					tam_act_diag_add(diags, TAM_ACTION_DIAG_ERROR,
						TAM_ACTION_ERR_SYNTAX, out->path, line_no,
						NULL, 0, "missing action ID");
					continue;
				}
				if (idlen > TAM_ACTIONS_MAX_ID) {
					tam_act_diag_add(diags, TAM_ACTION_DIAG_ERROR,
						TAM_ACTION_ERR_LIMIT_EXCEEDED, out->path, line_no,
						NULL, 0, "action ID exceeds %u bytes",
						TAM_ACTIONS_MAX_ID);
					/* Still enter block to consume up to 'end' cleanly */
				} else if (!tam_act_valid_id(idw, idlen)) {
					tam_act_diag_add(diags, TAM_ACTION_DIAG_ERROR,
						TAM_ACTION_ERR_SYNTAX, out->path, line_no,
						NULL, 0, "invalid action ID");
				}
				if (next_word(&c, lend, &opt, &optlen)) {
					if (!word_eq(opt, optlen, "replace") ||
					    next_word(&c, lend, &extra, &elen)) {
						tam_act_diag_add(diags, TAM_ACTION_DIAG_ERROR,
							TAM_ACTION_ERR_SYNTAX, out->path, line_no,
							NULL, 0, "unexpected token on action header");
					} else {
						is_replace = true;
					}
				}
				memset(&cur, 0, sizeof(cur));
				cur.id = xstrndup(idw, idlen);
				cur.file = xstrdup(out->path);
				if (cur.id == NULL || cur.file == NULL)
					goto oom;
				cur.line = line_no;
				cur.file_idx = file_idx;
				cur.replace = is_replace;
				in_action = true;
				has_payload = false;
			} else if (word_eq(kw, kwlen, "bind")) {
				if (parse_bind_line(out, file_idx, line_no, c, lend, diags) != 0)
					goto oom;
			} else if (word_eq(kw, kwlen, "unbind")) {
				if (parse_unbind_line(out, file_idx, line_no, c, lend, diags) != 0)
					goto oom;
			} else {
				tam_act_diag_add(diags, TAM_ACTION_DIAG_ERROR,
					TAM_ACTION_ERR_SYNTAX, out->path, line_no, NULL, 0,
					"unexpected top-level directive '%.*s'",
					(int)kwlen, kw);
			}
			continue;
		}

		/* Inside action ... end */
		if (word_eq(kw, kwlen, "end")) {
			const char *ext;
			size_t extl;
			if (next_word(&c, lend, &ext, &extl)) {
				tam_act_diag_add(diags, TAM_ACTION_DIAG_ERROR,
					TAM_ACTION_ERR_SYNTAX, out->path, line_no, NULL, 0,
					"unexpected token after 'end'");
			}
			in_action = false;
			if (finalize_action(out, &cur, has_payload, diags) != 0)
				goto oom;
			has_payload = false;
		} else if (word_eq(kw, kwlen, "title")) {
			skip_hspaces(&c, lend);
			const char *tend = lend;
			while (tend > c && is_horiz_space(tend[-1]))
				tend--;
			size_t tlen = (size_t)(tend - c);
			if (tlen == 0 || has_ascii_ctrl(c, tlen)) {
				tam_act_diag_add(diags, TAM_ACTION_DIAG_ERROR,
					TAM_ACTION_ERR_SYNTAX, out->path, line_no, NULL, 0,
					"invalid title");
			} else if (tlen > TAM_ACTIONS_MAX_TITLE) {
				tam_act_diag_add(diags, TAM_ACTION_DIAG_ERROR,
					TAM_ACTION_ERR_LIMIT_EXCEEDED, out->path, line_no, NULL, 0,
					"title exceeds %u bytes", TAM_ACTIONS_MAX_TITLE);
			} else {
				free(cur.title);
				cur.title = xstrndup(c, tlen);
				if (cur.title == NULL)
					goto oom;
				cur.has_explicit_title = true;
			}
		} else if (word_eq(kw, kwlen, "context")) {
			const char *ctxw, *ext;
			size_t ctxl, extl;
			if (!next_word(&c, lend, &ctxw, &ctxl) ||
			    next_word(&c, lend, &ext, &extl) ||
			    !tam_act_valid_context(ctxw, ctxl)) {
				tam_act_diag_add(diags, TAM_ACTION_DIAG_ERROR,
					TAM_ACTION_ERR_SYNTAX, out->path, line_no, NULL, 0,
					"invalid context");
			} else {
				free(cur.context);
				cur.context = xstrndup(ctxw, ctxl);
				if (cur.context == NULL)
					goto oom;
			}
		} else if (word_eq(kw, kwlen, "chord") ||
		           word_eq(kw, kwlen, "sequence") ||
		           word_eq(kw, kwlen, "compose") ||
		           word_eq(kw, kwlen, "token")) {
			if (parse_trigger_field(out, &cur, file_idx, line_no,
			    kw, kwlen, c, lend, diags) != 0)
				goto oom;
		} else if (word_eq(kw, kwlen, "text") || word_eq(kw, kwlen, "template")) {
			bool is_tpl = word_eq(kw, kwlen, "template");
			if (has_payload) {
				tam_act_diag_add(diags, TAM_ACTION_DIAG_ERROR,
					TAM_ACTION_ERR_MULTIPLE_ACTIONS, out->path, line_no,
					NULL, 0, "action declares more than one payload");
				continue;
			}
			skip_hspaces(&c, lend);
			if (c >= lend) {
				tam_act_diag_add(diags, TAM_ACTION_DIAG_ERROR,
					TAM_ACTION_ERR_SYNTAX, out->path, line_no, NULL, 0,
					"empty text/template value");
				continue;
			}
			if (lend - c >= 2 && c[0] == '<' && c[1] == '<') {
				const char *mstart = c + 2;
				const char *mend = lend;
				while (mend > mstart && is_horiz_space(mend[-1]))
					mend--;
				size_t mlen = (size_t)(mend - mstart);
				if (!is_valid_marker(mstart, mlen)) {
					tam_act_diag_add(diags, TAM_ACTION_DIAG_ERROR,
						TAM_ACTION_ERR_SYNTAX, out->path, line_no, NULL, 0,
						"invalid heredoc marker");
					continue;
				}
				memcpy(heredoc_marker, mstart, mlen);
				heredoc_marker[mlen] = '\0';
				heredoc_marker_len = mlen;
				heredoc_start_line = line_no;
				heredoc_is_template = is_tpl;
				heredoc_len = 0;
				in_heredoc = true;
			} else {
				const char *tend = lend;
				while (tend > c && is_horiz_space(tend[-1]))
					tend--;
				size_t tlen = (size_t)(tend - c);
				if (tlen == 0) {
					tam_act_diag_add(diags, TAM_ACTION_DIAG_ERROR,
						TAM_ACTION_ERR_SYNTAX, out->path, line_no, NULL, 0,
						"empty text/template value");
					continue;
				}
				if (tlen > TAM_ACTIONS_MAX_BODY) {
					tam_act_diag_add(diags, TAM_ACTION_DIAG_ERROR,
						TAM_ACTION_ERR_LIMIT_EXCEEDED, out->path, line_no,
						NULL, 0, "text body exceeds %u bytes",
						TAM_ACTIONS_MAX_BODY);
					continue;
				}
				if (is_tpl) {
					char bad[64];
					if (!validate_template_vars(c, tlen, bad, sizeof(bad))) {
						tam_act_diag_add(diags, TAM_ACTION_DIAG_ERROR,
							TAM_ACTION_ERR_UNKNOWN_VARIABLE,
							out->path, line_no, NULL, 0,
							"unknown template variable '${%s}'", bad);
					}
				}
				cur.kind = is_tpl ? TAM_ACTION_TEMPLATE : TAM_ACTION_TEXT;
				cur.text = xstrndup(c, tlen);
				if (cur.text == NULL)
					goto oom;
				cur.text_len = tlen;
				has_payload = true;
			}
		} else if (word_eq(kw, kwlen, "command")) {
			if (has_payload) {
				tam_act_diag_add(diags, TAM_ACTION_DIAG_ERROR,
					TAM_ACTION_ERR_MULTIPLE_ACTIONS, out->path, line_no,
					NULL, 0, "action declares more than one payload");
				continue;
			}
			if (parse_command_argv(c, lend, &cur.argv, &cur.argc) != 0) {
				if (errno == ENOMEM)
					goto oom;
				tam_act_diag_add(diags, TAM_ACTION_DIAG_ERROR,
					TAM_ACTION_ERR_SYNTAX, out->path, line_no, NULL, 0,
					"invalid command line");
				continue;
			}
			cur.kind = TAM_ACTION_COMMAND;
			has_payload = true;
		} else if (word_eq(kw, kwlen, "forward")) {
			const char *keyw, *extw;
			size_t keyl, extl;
			char kb[128];
			if (has_payload) {
				tam_act_diag_add(diags, TAM_ACTION_DIAG_ERROR,
					TAM_ACTION_ERR_MULTIPLE_ACTIONS, out->path, line_no,
					NULL, 0, "action declares more than one payload");
				continue;
			}
			if (!next_word(&c, lend, &keyw, &keyl) ||
			    next_word(&c, lend, &extw, &extl) ||
			    keyl >= sizeof(kb)) {
				tam_act_diag_add(diags, TAM_ACTION_DIAG_ERROR,
					TAM_ACTION_ERR_SYNTAX, out->path, line_no, NULL, 0,
					"invalid forward keyspec");
				continue;
			}
			memcpy(kb, keyw, keyl);
			kb[keyl] = '\0';
			if (tam_actions_parse_key(kb, &cur.forward) != 0) {
				tam_act_diag_add(diags, TAM_ACTION_DIAG_ERROR,
					TAM_ACTION_ERR_SYNTAX, out->path, line_no, NULL, 0,
					"unknown forward key '%s'", kb);
				continue;
			}
			cur.kind = TAM_ACTION_FORWARD;
			has_payload = true;
		} else if (word_eq(kw, kwlen, "disabled")) {
			const char *ext;
			size_t extl;
			if (next_word(&c, lend, &ext, &extl)) {
				tam_act_diag_add(diags, TAM_ACTION_DIAG_ERROR,
					TAM_ACTION_ERR_SYNTAX, out->path, line_no, NULL, 0,
					"unexpected token after 'disabled'");
				continue;
			}
			cur.disabled = true;
		} else if (is_extension_field(kw, kwlen) ||
		           out->minor > TAM_ACTIONS_KNOWN_MINOR) {
			/* Extension field or newer minor version field: accept silently */
		} else {
			tam_act_diag_add(diags, TAM_ACTION_DIAG_ERROR,
				TAM_ACTION_ERR_UNKNOWN_FIELD, out->path, line_no, NULL, 0,
				"unknown field '%.*s'", (int)kwlen, kw);
		}
	}

	if (in_heredoc) {
		free(heredoc_buf);
		tam_act_entry_buf_free(&cur);
		tam_act_diag_add(diags, TAM_ACTION_DIAG_ERROR,
			TAM_ACTION_ERR_UNTERMINATED_BLOCK, out->path,
			heredoc_start_line, NULL, 0,
			"unterminated heredoc block (missing '%s')", heredoc_marker);
		return 0;
	}
	if (in_action) {
		uint32_t start_line = cur.line;
		tam_act_entry_buf_free(&cur);
		tam_act_diag_add(diags, TAM_ACTION_DIAG_ERROR,
			TAM_ACTION_ERR_UNTERMINATED_BLOCK, out->path,
			start_line, NULL, 0,
			"unterminated action block (missing 'end')");
		return 0;
	}
	if (!saw_version) {
		tam_act_diag_add(diags, TAM_ACTION_DIAG_ERROR,
			TAM_ACTION_ERR_MISSING_VERSION, out->path, 1, NULL, 0,
			"missing leading version directive");
		return 0;
	}

	return 0;

oom:
	free(heredoc_buf);
	tam_act_entry_buf_free(&cur);
	tam_act_parsed_file_free(out);
	tam_act_diag_add(diags, TAM_ACTION_DIAG_ERROR, TAM_ACTION_ERR_NOMEM,
		path != NULL ? path : "<memory>", line_no, NULL, 0,
		"out of memory");
	errno = ENOMEM;
	return -1;
}
