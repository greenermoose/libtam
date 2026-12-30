/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Layering, drop-in shadowing, conflict/prefix validation, SHA-256 hashing,
 * and runtime lookup/search for Tamlinux keyboard action files. */
#include "tam_actions_internal.h"
#include "tam.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

const char *tam_actions_diag_code_name(enum tam_action_diag_code code)
{
	switch (code) {
	case TAM_ACTION_OK:                         return "ok";
	case TAM_ACTION_WARN_TOO_MANY_MODIFIERS:    return "too-many-modifiers";
	case TAM_ACTION_ERR_MISSING_VERSION:        return "missing-version";
	case TAM_ACTION_ERR_UNKNOWN_VERSION:        return "unknown-version";
	case TAM_ACTION_ERR_SYNTAX:                 return "syntax-error";
	case TAM_ACTION_ERR_UNKNOWN_FIELD:          return "unknown-field";
	case TAM_ACTION_ERR_UNTERMINATED_BLOCK:     return "unterminated-block";
	case TAM_ACTION_ERR_MISSING_CONTEXT:        return "missing-context";
	case TAM_ACTION_ERR_MISSING_ACTION:         return "missing-action";
	case TAM_ACTION_ERR_MULTIPLE_ACTIONS:       return "multiple-actions";
	case TAM_ACTION_ERR_DUPLICATE_ID:           return "duplicate-id";
	case TAM_ACTION_ERR_TRIGGER_CONFLICT:       return "trigger-conflict";
	case TAM_ACTION_ERR_AMBIGUOUS_PREFIX:       return "ambiguous-prefix";
	case TAM_ACTION_ERR_RESERVED_KEY:           return "reserved-key";
	case TAM_ACTION_ERR_META_IN_APP:            return "meta-in-app";
	case TAM_ACTION_ERR_TOKEN_REQUIRES_TEXT:    return "token-requires-text";
	case TAM_ACTION_ERR_COMPOSE_REQUIRES_TEXT:  return "compose-requires-text";
	case TAM_ACTION_ERR_UNKNOWN_VARIABLE:       return "unknown-variable";
	case TAM_ACTION_ERR_LIMIT_EXCEEDED:         return "limit-exceeded";
	case TAM_ACTION_ERR_IO:                     return "io-error";
	case TAM_ACTION_ERR_NOMEM:                  return "nomem";
	default:                                    return "unknown";
	}
}

void tam_action_diag_list_free(struct tam_action_diag_list *list)
{
	if (list == NULL)
		return;
	free(list->items);
	list->items = NULL;
	list->count = 0;
	list->error_count = 0;
	list->warn_count = 0;
}

int tam_act_diag_add(struct tam_action_diag_list *list,
	enum tam_action_diag_level level, enum tam_action_diag_code code,
	const char *file, uint32_t line,
	const char *other_file, uint32_t other_line,
	const char *fmt, ...)
{
	struct tam_action_diag *items;
	struct tam_action_diag *d;
	va_list ap;

	if (list == NULL)
		return 0;

	items = realloc(list->items, (list->count + 1) * sizeof(*items));
	if (items == NULL)
		return -1;
	list->items = items;
	d = &list->items[list->count++];
	memset(d, 0, sizeof(*d));

	d->level = level;
	d->code = code;
	if (file != NULL)
		snprintf(d->file, sizeof(d->file), "%s", file);
	d->line = line;
	if (other_file != NULL)
		snprintf(d->other_file, sizeof(d->other_file), "%s", other_file);
	d->other_line = other_line;

	if (fmt != NULL) {
		va_start(ap, fmt);
		vsnprintf(d->message, sizeof(d->message), fmt, ap);
		va_end(ap);
	}

	if (level == TAM_ACTION_DIAG_ERROR)
		list->error_count++;
	else
		list->warn_count++;
	return 0;
}

bool tam_act_valid_id(const char *s, size_t len)
{
	size_t i;
	if (s == NULL || len == 0 || len > TAM_ACTIONS_MAX_ID)
		return false;
	if (!((s[0] >= 'a' && s[0] <= 'z') || (s[0] >= '0' && s[0] <= '9')))
		return false;
	for (i = 1; i < len; i++) {
		unsigned char c = (unsigned char)s[i];
		if (!((c >= 'a' && c <= 'z') ||
		      (c >= '0' && c <= '9') ||
		      c == '.' || c == '_' || c == '-'))
			return false;
	}
	return true;
}

bool tam_act_valid_context(const char *s, size_t len)
{
	const char *dot;
	if (s == NULL || len == 0 || len > 96)
		return false;
	if ((len == 7 && memcmp(s, "desktop", 7) == 0) ||
	    (len == 6 && memcmp(s, "editor", 6) == 0) ||
	    (len == 7 && memcmp(s, "compose", 7) == 0) ||
	    (len == 6 && memcmp(s, "prompt", 6) == 0) ||
	    (len == 8 && memcmp(s, "terminal", 8) == 0))
		return true;
	dot = memchr(s, '.', len);
	if (dot == NULL || dot == s || dot == s + len - 1)
		return false;
	/* Only one dot: <app>.<subcontext> */
	if (memchr(dot + 1, '.', (size_t)((s + len) - (dot + 1))) != NULL)
		return false;
	return tam_act_valid_id(s, (size_t)(dot - s)) &&
	       tam_act_valid_id(dot + 1, (size_t)((s + len) - (dot + 1)));
}

/* If `ctx` is `<app>.<subcontext>` where `<subcontext>` != "default",
 * writes `<app>.default` to `buf` and returns true. */
bool tam_act_context_app_default(const char *ctx, char *buf, size_t cap)
{
	const char *dot;
	size_t applen;
	int n;

	if (ctx == NULL)
		return false;
	dot = strchr(ctx, '.');
	if (dot == NULL)
		return false;
	if (strcmp(dot + 1, "default") == 0)
		return false;
	applen = (size_t)(dot - ctx);
	n = snprintf(buf, cap, "%.*s.default", (int)applen, ctx);
	return n > 0 && (size_t)n < cap;
}

static bool is_subcontext_of(const char *sub, const char *def)
{
	char defbuf[128];
	if (!tam_act_context_app_default(sub, defbuf, sizeof(defbuf)))
		return false;
	return strcmp(defbuf, def) == 0;
}

bool tam_act_contexts_overlap(const char *a, const char *b, bool is_chord)
{
	if (strcmp(a, b) == 0)
		return true;
	if (is_chord && (strcmp(a, "desktop") == 0 || strcmp(b, "desktop") == 0))
		return true;
	if (is_subcontext_of(a, b) || is_subcontext_of(b, a))
		return true;
	return false;
}

static const char *path_basename(const char *path)
{
	const char *slash;
	if (path == NULL)
		return "";
	slash = strrchr(path, '/');
	return slash != NULL ? slash + 1 : path;
}

struct eff_source {
	const struct tam_action_source *src;
	const char *base;
	char *loaded_data;
	size_t loaded_len;
};

static int cmp_eff_source(const void *va, const void *vb)
{
	const struct eff_source *a = va;
	const struct eff_source *b = vb;
	return strcmp(a->base, b->base);
}

static int read_file_bounded(const char *path, char **data_out, size_t *len_out)
{
	int fd = open(path, O_RDONLY | O_CLOEXEC);
	struct stat st;
	size_t cap = 4096;
	size_t len = 0;
	char *buf = NULL;

	if (fd < 0)
		return -1;
	if (fstat(fd, &st) == 0 && st.st_size > 0) {
		if ((uint64_t)st.st_size > (uint64_t)TAM_ACTIONS_MAX_FILE_SIZE + 1u) {
			cap = TAM_ACTIONS_MAX_FILE_SIZE + 1u;
		} else {
			cap = (size_t)st.st_size + 1u;
		}
	}
	buf = malloc(cap);
	if (buf == NULL) {
		close(fd);
		errno = ENOMEM;
		return -1;
	}

	for (;;) {
		if (len >= cap) {
			if (cap >= TAM_ACTIONS_MAX_FILE_SIZE + 2u) {
				/* Already exceeded 1 MiB; stop reading and let parser report limit-exceeded */
				break;
			}
			size_t ncap = cap * 2;
			if (ncap > TAM_ACTIONS_MAX_FILE_SIZE + 2u)
				ncap = TAM_ACTIONS_MAX_FILE_SIZE + 2u;
			char *nb = realloc(buf, ncap);
			if (nb == NULL) {
				free(buf);
				close(fd);
				errno = ENOMEM;
				return -1;
			}
			buf = nb;
			cap = ncap;
		}
		ssize_t r = read(fd, buf + len, cap - len);
		if (r < 0) {
			if (errno == EINTR)
				continue;
			free(buf);
			close(fd);
			return -1;
		}
		if (r == 0)
			break;
		len += (size_t)r;
	}
	close(fd);
	*data_out = buf;
	*len_out = len;
	return 0;
}

static bool seq_eq(const struct tam_action_key *a, uint8_t alen,
	const struct tam_action_key *b, uint8_t blen)
{
	uint8_t i;
	if (alen != blen)
		return false;
	for (i = 0; i < alen; i++) {
		if (!tam_act_key_eq(&a[i], &b[i]))
			return false;
	}
	return true;
}

static bool seq_is_proper_prefix(const struct tam_action_key *a, uint8_t alen,
	const struct tam_action_key *b, uint8_t blen)
{
	uint8_t minlen = alen < blen ? alen : blen;
	uint8_t i;
	if (alen == blen)
		return false;
	for (i = 0; i < minlen; i++) {
		if (!tam_act_key_eq(&a[i], &b[i]))
			return false;
	}
	return true;
}

static bool compose_eq(const tam_keysym_t *a, uint8_t alen,
	const tam_keysym_t *b, uint8_t blen)
{
	return alen == blen && memcmp(a, b, alen * sizeof(tam_keysym_t)) == 0;
}

static bool compose_is_proper_prefix(const tam_keysym_t *a, uint8_t alen,
	const tam_keysym_t *b, uint8_t blen)
{
	uint8_t minlen = alen < blen ? alen : blen;
	if (alen == blen)
		return false;
	return memcmp(a, b, minlen * sizeof(tam_keysym_t)) == 0;
}

static bool trig_matches_unbind(const struct tam_act_trig_buf *t,
	const struct tam_act_unbind *u)
{
	if (t->kind != u->kind)
		return false;
	switch (t->kind) {
	case TAM_ACTION_TRIGGER_CHORD:
		return tam_act_key_eq(&t->chord, &u->chord);
	case TAM_ACTION_TRIGGER_SEQUENCE:
		return seq_eq(t->sequence.steps, t->sequence.count,
			u->sequence.steps, u->sequence.count);
	case TAM_ACTION_TRIGGER_COMPOSE:
		return compose_eq(t->compose.syms, t->compose.count,
			u->compose.syms, u->compose.count);
	case TAM_ACTION_TRIGGER_TOKEN:
		return t->token != NULL && u->token != NULL &&
		       strcmp(t->token, u->token) == 0;
	default:
		return false;
	}
}

static bool trig_is_suppressed_in(const struct tam_act_trig_buf *t,
	const char *ctx, const struct tam_act_suppression *sups, size_t nsups)
{
	size_t i;
	for (i = 0; i < nsups; i++) {
		const struct tam_act_suppression *s = &sups[i];
		if (s->kind != t->kind || strcmp(s->context, ctx) != 0)
			continue;
		switch (t->kind) {
		case TAM_ACTION_TRIGGER_CHORD:
			if (tam_act_key_eq(&t->chord, &s->chord))
				return true;
			break;
		case TAM_ACTION_TRIGGER_SEQUENCE:
			if (seq_eq(t->sequence.steps, t->sequence.count,
			    s->sequence.steps, s->sequence.count))
				return true;
			break;
		case TAM_ACTION_TRIGGER_COMPOSE:
			if (compose_eq(t->compose.syms, t->compose.count,
			    s->compose.syms, s->compose.count))
				return true;
			break;
		case TAM_ACTION_TRIGGER_TOKEN:
			if (t->token != NULL && s->token != NULL &&
			    strcmp(t->token, s->token) == 0)
				return true;
			break;
		}
	}
	return false;
}

static bool trigs_equal(const struct tam_act_trig_buf *a,
	const struct tam_act_trig_buf *b)
{
	if (a->kind != b->kind)
		return false;
	switch (a->kind) {
	case TAM_ACTION_TRIGGER_CHORD:
		return tam_act_key_eq(&a->chord, &b->chord);
	case TAM_ACTION_TRIGGER_SEQUENCE:
		return seq_eq(a->sequence.steps, a->sequence.count,
			b->sequence.steps, b->sequence.count);
	case TAM_ACTION_TRIGGER_COMPOSE:
		return compose_eq(a->compose.syms, a->compose.count,
			b->compose.syms, b->compose.count);
	case TAM_ACTION_TRIGGER_TOKEN:
		return a->token != NULL && b->token != NULL &&
		       strcmp(a->token, b->token) == 0;
	default:
		return false;
	}
}

static bool trigs_prefix_conflict(const struct tam_act_trig_buf *a,
	const struct tam_act_trig_buf *b)
{
	if (a->kind != b->kind)
		return false;
	if (a->kind == TAM_ACTION_TRIGGER_SEQUENCE) {
		return seq_is_proper_prefix(a->sequence.steps, a->sequence.count,
			b->sequence.steps, b->sequence.count);
	}
	if (a->kind == TAM_ACTION_TRIGGER_COMPOSE) {
		return compose_is_proper_prefix(a->compose.syms, a->compose.count,
			b->compose.syms, b->compose.count);
	}
	return false;
}

static char *own_str(tam_actions_t *set, const char *s)
{
	char *dup;
	if (s == NULL)
		return NULL;
	dup = strdup(s);
	if (dup == NULL)
		return NULL;
	if (set->owned_str_count == set->owned_str_cap) {
		size_t ncap = set->owned_str_cap == 0 ? 32 : set->owned_str_cap * 2;
		char **ns = realloc(set->owned_strs, ncap * sizeof(*ns));
		if (ns == NULL) {
			free(dup);
			return NULL;
		}
		set->owned_strs = ns;
		set->owned_str_cap = ncap;
	}
	set->owned_strs[set->owned_str_count++] = dup;
	return dup;
}

static char *own_mem(tam_actions_t *set, const char *s, size_t len)
{
	char *dup;
	if (s == NULL)
		return NULL;
	dup = malloc(len + 1);
	if (dup == NULL)
		return NULL;
	if (len > 0)
		memcpy(dup, s, len);
	dup[len] = '\0';
	if (set->owned_str_count == set->owned_str_cap) {
		size_t ncap = set->owned_str_cap == 0 ? 32 : set->owned_str_cap * 2;
		char **ns = realloc(set->owned_strs, ncap * sizeof(*ns));
		if (ns == NULL) {
			free(dup);
			return NULL;
		}
		set->owned_strs = ns;
		set->owned_str_cap = ncap;
	}
	set->owned_strs[set->owned_str_count++] = dup;
	return dup;
}

void tam_actions_free(tam_actions_t *set)
{
	size_t i;
	if (set == NULL)
		return;
	if (set->trig_arrays != NULL) {
		for (i = 0; i < set->count; i++)
			free(set->trig_arrays[i]);
		free(set->trig_arrays);
	}
	if (set->argv_arrays != NULL) {
		for (i = 0; i < set->count; i++)
			free(set->argv_arrays[i]);
		free(set->argv_arrays);
	}
	for (i = 0; i < set->suppression_count; i++) {
		free(set->suppressions[i].context);
		free(set->suppressions[i].token);
	}
	free(set->suppressions);
	for (i = 0; i < set->owned_str_count; i++)
		free(set->owned_strs[i]);
	free(set->owned_strs);
	free(set->entries);
	free(set);
}

static int apply_unbinds(struct tam_act_entry_buf *merged, size_t merged_count,
	const struct tam_act_unbind *unbinds, size_t unbind_count,
	struct tam_act_suppression **sups_out, size_t *nsups_out)
{
	size_t ui, ei, ti;

	for (ui = 0; ui < unbind_count; ui++) {
		const struct tam_act_unbind *u = &unbinds[ui];
		char defbuf[128];
		bool has_def = tam_act_context_app_default(u->context, defbuf, sizeof(defbuf));
		bool exact_removed = false;

		for (ei = 0; ei < merged_count; ei++) {
			struct tam_act_entry_buf *e = &merged[ei];
			if (strcmp(e->context, u->context) != 0)
				continue;
			for (ti = 0; ti < e->trigger_count; ti++) {
				if (!e->triggers[ti].removed &&
				    trig_matches_unbind(&e->triggers[ti], u)) {
					e->triggers[ti].removed = true;
					exact_removed = true;
				}
			}
		}

		if (has_def && !exact_removed) {
			struct tam_act_suppression *ns = realloc(*sups_out,
				(*nsups_out + 1) * sizeof(*ns));
			if (ns == NULL)
				return -1;
			*sups_out = ns;
			struct tam_act_suppression *s = &ns[*nsups_out];
			memset(s, 0, sizeof(*s));
			s->context = strdup(u->context);
			if (s->context == NULL)
				return -1;
			s->kind = u->kind;
			s->chord = u->chord;
			s->sequence = u->sequence;
			s->compose = u->compose;
			if (u->token != NULL) {
				s->token = strdup(u->token);
				if (s->token == NULL) {
					free(s->context);
					return -1;
				}
			}
			(*nsups_out)++;
		}
	}
	return 0;
}

static int load_sources(const struct tam_action_source *sources,
	size_t count, const struct tam_act_cut *cut, tam_actions_t **out,
	struct tam_action_diag_list *diags)
{
	struct eff_source *dropins = NULL;
	size_t dropin_count = 0;
	struct eff_source *eff = NULL;
	size_t eff_count = 0;
	struct tam_act_parsed_file *parsed = NULL;
	struct tam_act_entry_buf *merged = NULL;
	size_t merged_count = 0;
	size_t merged_cap = 0;
	struct tam_act_suppression *sups = NULL;
	size_t nsups = 0;
	tam_actions_t *set = NULL;
	tam_sha256_t sha;
	uint8_t digest[TAM_SHA256_LEN];
	size_t i, j;
	size_t initial_errors = diags != NULL ? diags->error_count : 0;
	struct tam_action_diag_list local_diags;
	struct tam_action_diag_list *dlist = diags;

	memset(&local_diags, 0, sizeof(local_diags));
	if (dlist == NULL)
		dlist = &local_diags;

	if (out == NULL) {
		errno = EINVAL;
		return -1;
	}

	if (count > 0 && sources == NULL) {
		errno = EINVAL;
		return -1;
	}

	/* Step 1: Drop-in shadowing (LOCAL hides SYSTEM with same basename) */
	if (count > 0) {
		dropins = calloc(count, sizeof(*dropins));
		eff = calloc(count, sizeof(*eff));
		if (dropins == NULL || eff == NULL)
			goto oom;
	}

	for (i = 0; i < count; i++) {
		if (sources[i].layer == TAM_ACTION_LAYER_LOCAL) {
			dropins[dropin_count].src = &sources[i];
			dropins[dropin_count].base = path_basename(sources[i].path);
			dropin_count++;
		}
	}
	for (i = 0; i < count; i++) {
		if (sources[i].layer == TAM_ACTION_LAYER_SYSTEM) {
			const char *base = path_basename(sources[i].path);
			bool shadowed = false;
			for (j = 0; j < dropin_count; j++) {
				if (strcmp(dropins[j].base, base) == 0) {
					shadowed = true;
					break;
				}
			}
			if (!shadowed) {
				dropins[dropin_count].src = &sources[i];
				dropins[dropin_count].base = base;
				dropin_count++;
			}
		}
	}
	if (dropin_count > 1)
		qsort(dropins, dropin_count, sizeof(*dropins), cmp_eff_source);

	for (i = 0; i < dropin_count; i++)
		eff[eff_count++] = dropins[i];
	for (i = 0; i < count; i++) {
		if (sources[i].layer == TAM_ACTION_LAYER_USER) {
			eff[eff_count].src = &sources[i];
			eff[eff_count].base = path_basename(sources[i].path);
			eff_count++;
		}
	}

	/* Step 2: Read files (when data == NULL), hash, and parse */
	tam_sha256_init(&sha);
	if (eff_count > 0) {
		parsed = calloc(eff_count, sizeof(*parsed));
		if (parsed == NULL)
			goto oom;
	}

	for (i = 0; i < eff_count; i++) {
		const char *data = eff[i].src->data;
		size_t len = eff[i].src->len;
		const char *path = eff[i].src->path;

		if (data == NULL) {
			if (path == NULL ||
			    read_file_bounded(path, &eff[i].loaded_data, &eff[i].loaded_len) != 0) {
				tam_act_diag_add(dlist, TAM_ACTION_DIAG_ERROR,
					TAM_ACTION_ERR_IO, path != NULL ? path : "<null>", 0,
					NULL, 0, "failed to read file: %s", strerror(errno));
				continue;
			}
			data = eff[i].loaded_data;
			len = eff[i].loaded_len;
		}
		if (len <= TAM_ACTIONS_MAX_FILE_SIZE) {
			tam_sha256_update(&sha, data, len);
			tam_sha256_update(&sha, "\0", 1);
		}

		if (tam_act_parse_file(path, (uint32_t)i, data, len,
		    &parsed[i], dlist) != 0)
			goto fail;
	}
	tam_sha256_final(&sha, digest);

	if (dlist->error_count > initial_errors)
		goto fail;

	/* Step 3: Merge entries and apply unbinds layer by layer */
	for (i = 0; i < eff_count; i++) {
		struct tam_act_parsed_file *pf = &parsed[i];
		size_t ei;

		/* Apply unbinds from this file to already-merged entries first */
		if (apply_unbinds(merged, merged_count, pf->unbinds,
		    pf->unbind_count, &sups, &nsups) != 0)
			goto oom;

		for (ei = 0; ei < pf->entry_count; ei++) {
			struct tam_act_entry_buf *src_e = &pf->entries[ei];
			ssize_t existing_idx = -1;

			for (j = 0; j < merged_count; j++) {
				if (strcmp(merged[j].id, src_e->id) == 0) {
					existing_idx = (ssize_t)j;
					break;
				}
			}

			if (existing_idx >= 0) {
				struct tam_act_entry_buf *ex = &merged[existing_idx];
				if (src_e->from_bind &&
				    strcmp(ex->context, src_e->context) == 0 &&
				    ex->kind == TAM_ACTION_COMMAND &&
				    ex->argc == 1 && src_e->argc == 1 &&
				    strcmp(ex->argv[0], src_e->argv[0]) == 0) {
					/* Merge bind triggers into existing entry */
					size_t ti;
					for (ti = 0; ti < src_e->trigger_count; ti++) {
						if (ex->trigger_count == ex->trigger_cap) {
							size_t ncap = ex->trigger_cap == 0 ? 4 : ex->trigger_cap * 2;
							struct tam_act_trig_buf *nt = realloc(ex->triggers,
								ncap * sizeof(*nt));
							if (nt == NULL)
								goto oom;
							ex->triggers = nt;
							ex->trigger_cap = ncap;
						}
						ex->triggers[ex->trigger_count++] = src_e->triggers[ti];
						memset(&src_e->triggers[ti], 0, sizeof(src_e->triggers[ti]));
					}
					src_e->trigger_count = 0;
				} else if (src_e->replace && ex->file_idx < src_e->file_idx) {
					/* Cross-layer action replacement */
					tam_act_entry_buf_free(ex);
					*ex = *src_e;
					memset(src_e, 0, sizeof(*src_e));
				} else {
					tam_act_diag_add(dlist, TAM_ACTION_DIAG_ERROR,
						TAM_ACTION_ERR_DUPLICATE_ID,
						src_e->file, src_e->line,
						ex->file, ex->line,
						"duplicate action ID '%s'", src_e->id);
				}
			} else {
				if (merged_count == merged_cap) {
					size_t ncap = merged_cap == 0 ? 16 : merged_cap * 2;
					struct tam_act_entry_buf *nm = realloc(merged, ncap * sizeof(*nm));
					if (nm == NULL)
						goto oom;
					merged = nm;
					merged_cap = ncap;
				}
				merged[merged_count++] = *src_e;
				memset(src_e, 0, sizeof(*src_e));
			}
		}

		/* Re-apply unbinds from this file for intra-file unbinds
		 * (e.g., tam-clif.prompt unbinding tam-clif.default Escape in same file) */
		if (apply_unbinds(merged, merged_count, pf->unbinds,
		    pf->unbind_count, &sups, &nsups) != 0)
			goto oom;
	}

	if (dlist->error_count > initial_errors)
		goto fail;

	/* A key set for the whole program leaves no earlier view key. */
	for (i = 0; cut != NULL && i < eff_count; i++) {
		size_t n = strlen(cut->program);
		if (eff[i].src->path == NULL ||
		    strcmp(eff[i].src->path, cut->path) != 0)
			continue;
		for (j = 0; j < merged_count; j++) {
			struct tam_act_entry_buf *e = &merged[j];
			if (strncmp(e->context, cut->program, n) != 0 ||
			    e->context[n] != '.' ||
			    strcmp(e->context + n + 1, "default") == 0)
				continue;
			for (size_t t = 0; t < e->trigger_count; t++) {
				struct tam_act_trig_buf *tb = &e->triggers[t];
				if (tb->kind != TAM_ACTION_TRIGGER_CHORD ||
				    tb->file_idx >= i)
					continue;
				for (size_t k = 0; k < cut->count; k++)
					if (tam_act_key_eq(&tb->chord, &cut->keys[k]))
						tb->removed = true;
			}
		}
	}

	/* Step 4: Cross-entry trigger conflict and ambiguous-prefix validation */
	for (i = 0; i < merged_count; i++) {
		struct tam_act_entry_buf *e1 = &merged[i];
		size_t t1i;
		for (t1i = 0; t1i < e1->trigger_count; t1i++) {
			struct tam_act_trig_buf *t1 = &e1->triggers[t1i];
			if (t1->removed)
				continue;

			/* Check against earlier triggers in same entry and earlier entries */
			for (j = 0; j <= i; j++) {
				struct tam_act_entry_buf *e0 = &merged[j];
				size_t t0_limit = (j == i) ? t1i : e0->trigger_count;
				size_t t0i;

				if (!tam_act_contexts_overlap(e1->context, e0->context,
				    t1->kind == TAM_ACTION_TRIGGER_CHORD))
					continue;

				for (t0i = 0; t0i < t0_limit; t0i++) {
					struct tam_act_trig_buf *t0 = &e0->triggers[t0i];
					if (t0->removed || t0->kind != t1->kind)
						continue;

					/* If e0 is <app>.default and t0 is suppressed in e1->context, skip */
					if (is_subcontext_of(e1->context, e0->context) &&
					    trig_is_suppressed_in(t0, e1->context, sups, nsups))
						continue;

					if (trigs_equal(t1, t0)) {
						bool allowed = false;
						if (t1->replace && t0->file_idx < t1->file_idx) {
							allowed = true;
							if (strcmp(e1->context, e0->context) == 0)
								t0->removed = true;
						} else if (t1->replace && t0->file_idx == t1->file_idx &&
						           is_subcontext_of(e1->context, e0->context)) {
							allowed = true;
						} else if (t0->replace && t0->file_idx == t1->file_idx &&
						           is_subcontext_of(e0->context, e1->context)) {
							/* The same, met in the other order. */
							allowed = true;
						} else if (t0->replace && t1->file_idx < t0->file_idx) {
							/* The replacing trigger belongs to an
							 * earlier entry, such as one a higher
							 * layer added a key to. */
							allowed = true;
							if (strcmp(e1->context, e0->context) == 0)
								t1->removed = true;
						}
						if (!allowed) {
							tam_act_diag_add(dlist, TAM_ACTION_DIAG_ERROR,
								TAM_ACTION_ERR_TRIGGER_CONFLICT,
								t1->file, t1->line,
								t0->file, t0->line,
								"conflicting trigger in overlapping context");
						}
					} else if (trigs_prefix_conflict(t1, t0)) {
						bool allowed = (t1->replace && t0->file_idx < t1->file_idx);
						/* A matcher cannot hold both, so the
						 * replaced Compose rule goes. */
						if (allowed &&
						    t1->kind == TAM_ACTION_TRIGGER_COMPOSE &&
						    strcmp(e1->context, e0->context) == 0)
							t0->removed = true;
						if (!allowed) {
							tam_act_diag_add(dlist, TAM_ACTION_DIAG_ERROR,
								TAM_ACTION_ERR_AMBIGUOUS_PREFIX,
								t1->file, t1->line,
								t0->file, t0->line,
								"ambiguous prefix in overlapping context");
						}
					}
				}
			}
		}
	}

	if (dlist->error_count > initial_errors)
		goto fail;

	/* Step 5: Build immutable public tam_actions_t */
	set = calloc(1, sizeof(*set));
	if (set == NULL)
		goto oom;
	tam_sha256_hex(digest, set->sha256_hex);

	if (merged_count > 0) {
		set->entries = calloc(merged_count, sizeof(*set->entries));
		set->trig_arrays = calloc(merged_count, sizeof(*set->trig_arrays));
		set->argv_arrays = calloc(merged_count, sizeof(*set->argv_arrays));
		if (set->entries == NULL || set->trig_arrays == NULL ||
		    set->argv_arrays == NULL)
			goto oom;
	}
	set->count = merged_count;
	set->suppressions = sups;
	set->suppression_count = nsups;
	sups = NULL;
	nsups = 0;

	for (i = 0; i < merged_count; i++) {
		struct tam_act_entry_buf *m = &merged[i];
		struct tam_action_entry *dst = &set->entries[i];
		size_t active_trigs = 0;
		size_t ti;

		dst->id = own_str(set, m->id);
		dst->title = own_str(set, m->title);
		dst->context = own_str(set, m->context);
		dst->file = own_str(set, m->file);
		if (dst->id == NULL || dst->title == NULL ||
		    dst->context == NULL || dst->file == NULL)
			goto oom;
		dst->kind = m->kind;
		dst->disabled = m->disabled;
		dst->line = m->line;
		dst->forward = m->forward;

		if (m->kind == TAM_ACTION_TEXT || m->kind == TAM_ACTION_TEMPLATE) {
			dst->text = own_mem(set, m->text, m->text_len);
			if (dst->text == NULL)
				goto oom;
			dst->text_len = m->text_len;
			dst->text_line = m->text_line;
		} else if (m->kind == TAM_ACTION_COMMAND && m->argc > 0) {
			char **av = calloc(m->argc + 1, sizeof(char *));
			if (av == NULL)
				goto oom;
			set->argv_arrays[i] = av;
			for (j = 0; j < m->argc; j++) {
				av[j] = own_str(set, m->argv[j]);
				if (av[j] == NULL)
					goto oom;
			}
			dst->argv = (const char *const *)av;
			dst->argc = m->argc;
		}

		for (ti = 0; ti < m->trigger_count; ti++) {
			if (!m->triggers[ti].removed)
				active_trigs++;
		}
		if (active_trigs > 0) {
			struct tam_action_trigger *ta = calloc(active_trigs, sizeof(*ta));
			size_t k = 0;
			if (ta == NULL)
				goto oom;
			set->trig_arrays[i] = ta;
			for (ti = 0; ti < m->trigger_count; ti++) {
				struct tam_act_trig_buf *tb = &m->triggers[ti];
				if (tb->removed)
					continue;
				ta[k].kind = tb->kind;
				ta[k].replace = tb->replace;
				ta[k].file = own_str(set, tb->file);
				if (ta[k].file == NULL)
					goto oom;
				ta[k].line = tb->line;
				ta[k].chord = tb->chord;
				ta[k].sequence = tb->sequence;
				ta[k].compose = tb->compose;
				if (tb->token != NULL) {
					ta[k].token = own_str(set, tb->token);
					if (ta[k].token == NULL)
						goto oom;
				}
				k++;
			}
			dst->triggers = ta;
			dst->trigger_count = active_trigs;
		}
	}

	*out = set;
	set = NULL;

	for (i = 0; i < merged_count; i++)
		tam_act_entry_buf_free(&merged[i]);
	free(merged);
	if (parsed != NULL) {
		for (i = 0; i < eff_count; i++)
			tam_act_parsed_file_free(&parsed[i]);
		free(parsed);
	}
	if (eff != NULL) {
		for (i = 0; i < eff_count; i++)
			free(eff[i].loaded_data);
		free(eff);
	}
	free(dropins);
	tam_action_diag_list_free(&local_diags);
	return 0;

oom:
	tam_act_diag_add(dlist, TAM_ACTION_DIAG_ERROR, TAM_ACTION_ERR_NOMEM,
		"<memory>", 0, NULL, 0, "out of memory");
	errno = ENOMEM;
fail:
	tam_actions_free(set);
	for (i = 0; i < merged_count; i++)
		tam_act_entry_buf_free(&merged[i]);
	free(merged);
	for (i = 0; i < nsups; i++) {
		free(sups[i].context);
		free(sups[i].token);
	}
	free(sups);
	if (parsed != NULL) {
		for (i = 0; i < eff_count; i++)
			tam_act_parsed_file_free(&parsed[i]);
		free(parsed);
	}
	if (eff != NULL) {
		for (i = 0; i < eff_count; i++)
			free(eff[i].loaded_data);
		free(eff);
	}
	free(dropins);
	tam_action_diag_list_free(&local_diags);
	return -1;
}

int tam_actions_load_sources(const struct tam_action_source *sources,
	size_t count, tam_actions_t **out, struct tam_action_diag_list *diags)
{
	return load_sources(sources, count, NULL, out, diags);
}

static int collect_dir_sources(const char *dir_path,
	enum tam_action_layer_kind layer,
	struct tam_action_source **srcs, char ***paths,
	size_t *count, size_t *cap)
{
	DIR *dir;
	struct dirent *de;

	if (dir_path == NULL || dir_path[0] == '\0')
		return 0;
	dir = opendir(dir_path);
	if (dir == NULL) {
		if (errno == ENOENT || errno == ENOTDIR)
			return 0;
		return -1;
	}

	while ((de = readdir(dir)) != NULL) {
		size_t nlen = strlen(de->d_name);
		size_t dlen;
		char *full;
		if (nlen <= 8 || strcmp(de->d_name + nlen - 8, ".actions") != 0)
			continue;
		dlen = strlen(dir_path);
		full = malloc(dlen + 1 + nlen + 1);
		if (full == NULL) {
			closedir(dir);
			errno = ENOMEM;
			return -1;
		}
		snprintf(full, dlen + 1 + nlen + 1, "%s/%s", dir_path, de->d_name);
		if (*count == *cap) {
			size_t ncap = *cap == 0 ? 8 : *cap * 2;
			struct tam_action_source *ns = realloc(*srcs, ncap * sizeof(*ns));
			char **np = realloc(*paths, ncap * sizeof(*np));
			if (ns == NULL || np == NULL) {
				if (ns != NULL) *srcs = ns;
				if (np != NULL) *paths = np;
				free(full);
				closedir(dir);
				errno = ENOMEM;
				return -1;
			}
			*srcs = ns;
			*paths = np;
			*cap = ncap;
		}
		(*paths)[*count] = full;
		memset(&(*srcs)[*count], 0, sizeof((*srcs)[*count]));
		(*srcs)[*count].layer = layer;
		(*srcs)[*count].path = full;
		(*count)++;
	}
	closedir(dir);
	return 0;
}

static int load_dirs(const struct tam_action_source *base, size_t bases,
	const char *sys_dir, const char *local_dir,
	const char *user_file, const struct tam_act_cut *cut,
	tam_actions_t **out, struct tam_action_diag_list *diags)
{
	struct tam_action_source *srcs = NULL;
	char **paths = NULL;
	size_t count = 0;
	size_t cap = 0;
	int rc = -1;
	size_t i;

	for (i = 0; i < bases; i++) {
		struct tam_action_source *ns = realloc(srcs, (count + 1) * sizeof(*ns));
		char **np = realloc(paths, (count + 1) * sizeof(*np));
		if (ns != NULL) srcs = ns;
		if (np != NULL) paths = np;
		if (ns == NULL || np == NULL ||
		    (paths[count] = strdup(base[i].path)) == NULL) {
			errno = ENOMEM;
			goto cleanup;
		}
		srcs[count] = base[i];
		srcs[count].path = paths[count];
		cap = ++count;
	}

	if (collect_dir_sources(sys_dir, TAM_ACTION_LAYER_SYSTEM,
	    &srcs, &paths, &count, &cap) != 0)
		goto cleanup;
	if (collect_dir_sources(local_dir, TAM_ACTION_LAYER_LOCAL,
	    &srcs, &paths, &count, &cap) != 0)
		goto cleanup;

	if (user_file != NULL && user_file[0] != '\0') {
		struct stat st;
		if (stat(user_file, &st) == 0) {
			char *dup = strdup(user_file);
			if (dup == NULL) {
				errno = ENOMEM;
				goto cleanup;
			}
			if (count == cap) {
				size_t ncap = cap == 0 ? 4 : cap * 2;
				struct tam_action_source *ns = realloc(srcs, ncap * sizeof(*ns));
				char **np = realloc(paths, ncap * sizeof(*np));
				if (ns == NULL || np == NULL) {
					if (ns != NULL) srcs = ns;
					if (np != NULL) paths = np;
					free(dup);
					errno = ENOMEM;
					goto cleanup;
				}
				srcs = ns;
				paths = np;
				cap = ncap;
			}
			paths[count] = dup;
			memset(&srcs[count], 0, sizeof(srcs[count]));
			srcs[count].layer = TAM_ACTION_LAYER_USER;
			srcs[count].path = dup;
			count++;
		}
	}

	rc = load_sources(srcs, count, cut, out, diags);

cleanup:
	for (i = 0; i < count; i++)
		free(paths[i]);
	free(paths);
	free(srcs);
	return rc;
}

int tam_actions_load_dirs(const char *sys_dir, const char *local_dir,
	const char *user_file, tam_actions_t **out,
	struct tam_action_diag_list *diags)
{
	return load_dirs(NULL, 0, sys_dir, local_dir, user_file, NULL, out,
		diags);
}

int tam_actions_load_default(const char *prefix, tam_actions_t **out,
	struct tam_action_diag_list *diags)
{
	return tam_actions_load_default_over(NULL, prefix, out, diags);
}

static int load_default(const struct tam_action_source *base, size_t bases,
	const char *prefix, const struct tam_act_cut *cut, tam_actions_t **out,
	struct tam_action_diag_list *diags)
{
	const char *pfx = (prefix != NULL && prefix[0] != '\0')
		? prefix : "/usr/lib/tamlinux/current";
	const char *home = getenv("HOME");
	const char *xdg_data = getenv("XDG_DATA_HOME");
	const char *xdg_cfg = getenv("XDG_CONFIG_HOME");
	const char *override_file = getenv("TAMLINUX_ACTIONS_FILE");
	char sys_dir[512];
	char local_dir[512];
	char user_file[512];

	snprintf(sys_dir, sizeof(sys_dir), "%s/share/tamlinux/actions.d", pfx);

	if (xdg_data != NULL && xdg_data[0] != '\0')
		snprintf(local_dir, sizeof(local_dir), "%s/tamlinux/actions.d", xdg_data);
	else if (home != NULL && home[0] != '\0')
		snprintf(local_dir, sizeof(local_dir), "%s/.local/share/tamlinux/actions.d", home);
	else
		local_dir[0] = '\0';

	if (override_file != NULL && override_file[0] != '\0')
		snprintf(user_file, sizeof(user_file), "%s", override_file);
	else if (xdg_cfg != NULL && xdg_cfg[0] != '\0')
		snprintf(user_file, sizeof(user_file), "%s/tamlinux/actions", xdg_cfg);
	else if (home != NULL && home[0] != '\0')
		snprintf(user_file, sizeof(user_file), "%s/.config/tamlinux/actions", home);
	else
		user_file[0] = '\0';

	return load_dirs(base, bases, sys_dir,
		local_dir[0] != '\0' ? local_dir : NULL,
		user_file[0] != '\0' ? user_file : NULL,
		cut, out, diags);
}

int tam_actions_load_default_over(const struct tam_action_source *base,
	const char *prefix, tam_actions_t **out,
	struct tam_action_diag_list *diags)
{
	return load_default(base, base != NULL ? 1 : 0, prefix, NULL, out,
		diags);
}

int tam_actions_load_program(const char *program,
	const struct tam_action_source *base, const char *prefix,
	const char *const *commands, size_t command_count,
	tam_actions_t **out, struct tam_action_diag_list *diags)
{
	return tam_act_load_program_keys(program, base, prefix, commands,
		command_count, false, NULL, NULL, true, out, diags);
}

int tam_act_load_program_keys(const char *program,
	const struct tam_action_source *base, const char *prefix,
	const char *const *commands, size_t command_count, bool text_input,
	const char *legacy, const char *legacy_source, bool user_files,
	tam_actions_t **out, struct tam_action_diag_list *diags)
{
	const char *pfx = (prefix != NULL && prefix[0] != '\0')
		? prefix : "/usr/lib/tamlinux/current";
	const char *home = getenv("HOME");
	const char *xdg_cfg = getenv("XDG_CONFIG_HOME");
	char shipped[512];
	char user[512] = "";
	struct tam_act_keys keys;
	struct tam_action_source layers[2];
	size_t n = 0;

	snprintf(shipped, sizeof(shipped), "%s/share/tamlinux/keys", pfx);
	if (xdg_cfg != NULL && xdg_cfg[0] == '/')
		snprintf(user, sizeof(user), "%s/tamlinux/keys", xdg_cfg);
	else if (home != NULL && home[0] != '\0')
		snprintf(user, sizeof(user), "%s/.config/tamlinux/keys", home);
	if (tam_act_keys_fold(program, user_files ? shipped : NULL,
	    user_files && user[0] != '\0' ? user : NULL,
	    commands, command_count, text_input, legacy, legacy_source,
	    &keys, diags) != 0)
		return -1;

	if (base != NULL)
		layers[n++] = *base;
	/* Sorts after "00-builtin-*", so it is layered over the built-in keys. */
	memset(&layers[n], 0, sizeof(layers[n]));
	layers[n].layer = TAM_ACTION_LAYER_SYSTEM;
	layers[n].path = "01-keys.actions";
	layers[n].data = keys.data;
	layers[n].len = keys.len;
	n++;
	struct tam_act_cut cut = {program, "01-keys.actions", keys.broad,
		keys.broad_count};
	int rc = user_files ? load_default(layers, n, prefix, &cut, out, diags)
			    : tam_actions_load_sources(layers, n, out, diags);
	if (rc != 0)
		tam_act_keys_remap(&keys, "01-keys.actions", diags);
	tam_act_keys_free(&keys);
	return rc;
}

void tam_actions_sha256_hex(const tam_actions_t *set, char hex_out[65])
{
	if (hex_out == NULL)
		return;
	if (set == NULL) {
		hex_out[0] = '\0';
		return;
	}
	memcpy(hex_out, set->sha256_hex, 65);
}

size_t tam_actions_count(const tam_actions_t *set)
{
	return set != NULL ? set->count : 0;
}

const struct tam_action_entry *tam_actions_get(const tam_actions_t *set,
	size_t index)
{
	if (set == NULL || index >= set->count)
		return NULL;
	return &set->entries[index];
}

const struct tam_action_entry *tam_actions_find_id(const tam_actions_t *set,
	const char *id)
{
	size_t i;
	if (set == NULL || id == NULL)
		return NULL;
	for (i = 0; i < set->count; i++) {
		if (strcmp(set->entries[i].id, id) == 0)
			return &set->entries[i];
	}
	return NULL;
}

static bool entry_trig_suppressed(const tam_actions_t *set,
	const char *context, const struct tam_action_trigger *t)
{
	size_t i;
	for (i = 0; i < set->suppression_count; i++) {
		const struct tam_act_suppression *s = &set->suppressions[i];
		if (s->kind != t->kind || strcmp(s->context, context) != 0)
			continue;
		if (t->kind == TAM_ACTION_TRIGGER_CHORD &&
		    tam_act_key_eq(&t->chord, &s->chord))
			return true;
		if (t->kind == TAM_ACTION_TRIGGER_SEQUENCE &&
		    seq_eq(t->sequence.steps, t->sequence.count,
		           s->sequence.steps, s->sequence.count))
			return true;
	}
	return false;
}

const struct tam_action_entry *tam_actions_lookup_chord(
	const tam_actions_t *set, const char *context,
	const struct tam_action_key *chord)
{
	char defbuf[128];
	bool has_def;
	size_t i, ti;

	if (set == NULL || context == NULL || chord == NULL)
		return NULL;

	/* Exact context first */
	for (i = 0; i < set->count; i++) {
		const struct tam_action_entry *e = &set->entries[i];
		if (e->disabled || strcmp(e->context, context) != 0)
			continue;
		for (ti = 0; ti < e->trigger_count; ti++) {
			if (e->triggers[ti].kind == TAM_ACTION_TRIGGER_CHORD &&
			    tam_act_key_eq(&e->triggers[ti].chord, chord))
				return e;
		}
	}

	/* Fallback to <app>.default if not suppressed */
	has_def = tam_act_context_app_default(context, defbuf, sizeof(defbuf));
	if (!has_def)
		return NULL;

	for (i = 0; i < set->count; i++) {
		const struct tam_action_entry *e = &set->entries[i];
		if (e->disabled || strcmp(e->context, defbuf) != 0)
			continue;
		for (ti = 0; ti < e->trigger_count; ti++) {
			const struct tam_action_trigger *t = &e->triggers[ti];
			if (t->kind == TAM_ACTION_TRIGGER_CHORD &&
			    tam_act_key_eq(&t->chord, chord) &&
			    !entry_trig_suppressed(set, context, t))
				return e;
		}
	}
	return NULL;
}

enum tam_action_seq_match tam_actions_lookup_sequence(
	const tam_actions_t *set, const char *context,
	const struct tam_action_key *steps, size_t step_count,
	const struct tam_action_entry **exact_out,
	struct tam_action_seq_next *next_out, size_t next_cap,
	size_t *next_count_out)
{
	char defbuf[128];
	bool has_def;
	size_t i, ti;
	size_t next_count = 0;

	if (exact_out != NULL)
		*exact_out = NULL;
	if (next_count_out != NULL)
		*next_count_out = 0;
	if (set == NULL || context == NULL || (step_count > 0 && steps == NULL))
		return TAM_ACTION_SEQ_NONE;

	has_def = tam_act_context_app_default(context, defbuf, sizeof(defbuf));

	for (i = 0; i < set->count; i++) {
		const struct tam_action_entry *e = &set->entries[i];
		bool in_def = false;
		if (e->disabled)
			continue;
		if (strcmp(e->context, context) != 0) {
			if (!has_def || strcmp(e->context, defbuf) != 0)
				continue;
			in_def = true;
		}
		for (ti = 0; ti < e->trigger_count; ti++) {
			const struct tam_action_trigger *t = &e->triggers[ti];
			size_t k;
			bool match = true;

			if (t->kind != TAM_ACTION_TRIGGER_SEQUENCE)
				continue;
			if (in_def && entry_trig_suppressed(set, context, t))
				continue;
			if (t->sequence.count < step_count)
				continue;
			for (k = 0; k < step_count; k++) {
				if (!tam_act_key_eq(&t->sequence.steps[k], &steps[k])) {
					match = false;
					break;
				}
			}
			if (!match)
				continue;

			if (t->sequence.count == step_count && step_count > 0) {
				if (exact_out != NULL)
					*exact_out = e;
				return TAM_ACTION_SEQ_EXACT;
			}

			/* Proper prefix: record next key */
			if (t->sequence.count > step_count) {
				const struct tam_action_key *nk = &t->sequence.steps[step_count];
				bool dup = false;
				size_t ni;
				for (ni = 0; ni < next_count && ni < next_cap; ni++) {
					if (tam_act_key_eq(&next_out[ni].next_key, nk)) {
						/* Multiple children share this next key */
						next_out[ni].entry = NULL;
						dup = true;
						break;
					}
				}
				if (!dup) {
					if (next_out != NULL && next_count < next_cap) {
						next_out[next_count].next_key = *nk;
						next_out[next_count].entry =
							(t->sequence.count == step_count + 1) ? e : NULL;
					}
					next_count++;
				}
			}
		}
	}

	if (next_count_out != NULL)
		*next_count_out = next_count;
	return next_count > 0 ? TAM_ACTION_SEQ_PREFIX : TAM_ACTION_SEQ_NONE;
}

static bool ci_contains(const char *hay, const char *needle)
{
	size_t nlen;
	const char *p;

	if (needle == NULL || needle[0] == '\0')
		return true;
	if (hay == NULL)
		return false;
	nlen = strlen(needle);
	for (p = hay; *p != '\0'; p++) {
		size_t i = 0;
		while (i < nlen && p[i] != '\0' &&
		       tolower((unsigned char)p[i]) == tolower((unsigned char)needle[i]))
			i++;
		if (i == nlen)
			return true;
	}
	return false;
}

static bool trigger_matches_query(const struct tam_action_trigger *t,
	const char *query)
{
	char buf[256];
	size_t pos = 0;
	size_t i;

	switch (t->kind) {
	case TAM_ACTION_TRIGGER_CHORD:
		if (tam_actions_format_key(&t->chord, buf, sizeof(buf)) > 0)
			return ci_contains(buf, query);
		return false;
	case TAM_ACTION_TRIGGER_TOKEN:
		return ci_contains(t->token, query);
	case TAM_ACTION_TRIGGER_SEQUENCE:
		buf[0] = '\0';
		for (i = 0; i < t->sequence.count; i++) {
			char kb[64];
			int n = tam_actions_format_key(&t->sequence.steps[i], kb, sizeof(kb));
			if (n <= 0)
				continue;
			int w = snprintf(buf + pos, sizeof(buf) - pos, "%s%s",
				i > 0 ? " " : "", kb);
			if (w < 0 || pos + (size_t)w >= sizeof(buf))
				break;
			pos += (size_t)w;
		}
		return ci_contains(buf, query);
	case TAM_ACTION_TRIGGER_COMPOSE:
		buf[0] = '\0';
		for (i = 0; i < t->compose.count; i++) {
			char sb[64];
			int n = tam_act_format_compose_sym(t->compose.syms[i], sb, sizeof(sb));
			if (n <= 0)
				continue;
			int w = snprintf(buf + pos, sizeof(buf) - pos, "%s%s",
				i > 0 ? " " : "", sb);
			if (w < 0 || pos + (size_t)w >= sizeof(buf))
				break;
			pos += (size_t)w;
		}
		return ci_contains(buf, query);
	default:
		return false;
	}
}

size_t tam_actions_search(const tam_actions_t *set, const char *context,
	const char *query, const struct tam_action_entry **results_out,
	size_t results_cap)
{
	char defbuf[128];
	bool has_def = false;
	size_t found = 0;
	size_t i, ti;

	if (set == NULL)
		return 0;
	if (context != NULL)
		has_def = tam_act_context_app_default(context, defbuf, sizeof(defbuf));

	for (i = 0; i < set->count; i++) {
		const struct tam_action_entry *e = &set->entries[i];
		bool matched = false;

		if (context != NULL) {
			if (strcmp(e->context, context) != 0 &&
			    (!has_def || strcmp(e->context, defbuf) != 0))
				continue;
		}

		if (ci_contains(e->title, query) || ci_contains(e->id, query)) {
			matched = true;
		} else {
			for (ti = 0; ti < e->trigger_count; ti++) {
				if (trigger_matches_query(&e->triggers[ti], query)) {
					matched = true;
					break;
				}
			}
		}

		if (matched) {
			if (results_out != NULL && found < results_cap)
				results_out[found] = e;
			found++;
		}
	}
	return found;
}
