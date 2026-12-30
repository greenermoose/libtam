/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Key files: "include", "bind" and "unbind" lines where the last definition
 * of a key wins. They are folded into one action source, which the loader
 * layers over a program's built-in keys (tam-idol, arch/keyboard-actions.md,
 * "Key files"). */
#include "tam_actions_internal.h"
#include "tam.h"

#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#define KEYS_MAX_DEPTH 8
#define KEYS_MAX_DEFS  2048

struct def {
	char context[100];
	char key[96];     /* canonical chord */
	char command[68]; /* "" unbinds */
	char file[256];
	uint32_t line;
	unsigned priority; /* shipped, compatibility, then user */
	bool broad; /* yours, for the whole program */
};

struct fold {
	const char *program;
	const char *shipped_dir;
	const char *user_dir;
	const char *const *commands; /* NULL: not known */
	size_t command_count;
	unsigned priority;
	bool text_input;
	bool layered;
	struct def *defs;
	size_t count, cap;
	const char *open[KEYS_MAX_DEPTH]; /* names being included */
	int depth;
	bool failed;
	struct tam_action_diag_list *diags;
};

static void bad(struct fold *f, const char *file, uint32_t line,
	enum tam_action_diag_code code, const char *fmt, ...) TAM_PRINTF(5, 6);

static void bad(struct fold *f, const char *file, uint32_t line,
	enum tam_action_diag_code code, const char *fmt, ...)
{
	char msg[256];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(msg, sizeof(msg), fmt, ap);
	va_end(ap);
	f->failed = true;
	tam_act_diag_add(f->diags, TAM_ACTION_DIAG_ERROR, code, file, line,
		NULL, 0, "%s", msg);
}

static bool valid_name(const char *s)
{
	if (*s == '\0' || strlen(s) > 32)
		return false;
	for (; *s != '\0'; s++)
		if (!((*s >= 'a' && *s <= 'z') || (*s >= '0' && *s <= '9') ||
		      *s == '-' || *s == '_'))
			return false;
	return true;
}

/* "any" or a program name is that program's default context. False when the
 * line is for another program. */
static bool resolve_context(const struct fold *f, const char *word,
	char *out, size_t cap)
{
	size_t n = strlen(f->program);
	if (strcmp(word, "any") == 0 || strcmp(word, f->program) == 0) {
		snprintf(out, cap, "%s.default", f->program);
		return true;
	}
	if (strncmp(word, "any.", 4) == 0) {
		snprintf(out, cap, "%s.%s", f->program, word + 4);
		return true;
	}
	if (strncmp(word, f->program, n) == 0 && word[n] == '.') {
		snprintf(out, cap, "%s", word);
		return true;
	}
	return false;
}

/* The program's name for a command: the standard's "guidance" and "execute"
 * are libtam-tui's "help" and "commands". NULL when it has neither. */
static const char *command_of(const struct fold *f, const char *word)
{
	static const char *const alias[][2] = {
		{"guidance", "help"}, {"execute", "commands"},
	};
	const char *other = NULL;
	if (f->commands == NULL)
		return word;
	for (size_t i = 0; i < 2; i++) {
		if (strcmp(word, alias[i][0]) == 0)
			other = alias[i][1];
		else if (strcmp(word, alias[i][1]) == 0)
			other = alias[i][0];
	}
	for (size_t i = 0; i < f->command_count; i++)
		if (strcmp(f->commands[i], word) == 0)
			return word;
	for (size_t i = 0; other != NULL && i < f->command_count; i++)
		if (strcmp(f->commands[i], other) == 0)
			return other;
	return NULL;
}

static void define(struct fold *f, const struct def *d)
{
	for (size_t i = 0; i < f->count; i++)
		if (f->defs[i].broad && f->defs[i].priority > d->priority &&
		    strcmp(f->defs[i].key, d->key) == 0)
			return;
	/* Your key for the whole program replaces earlier ones for one view. */
	if (d->broad) {
		size_t n = strlen(f->program) + 1;
		size_t kept = 0;
		for (size_t i = 0; i < f->count; i++)
			if (strcmp(f->defs[i].key, d->key) != 0 ||
			    strncmp(f->defs[i].context, d->context, n) != 0 ||
			    strcmp(f->defs[i].context, d->context) == 0 ||
			    f->defs[i].priority > d->priority)
				f->defs[kept++] = f->defs[i];
		f->count = kept;
	}
	size_t i = 0;
	while (i < f->count && (strcmp(f->defs[i].context, d->context) != 0 ||
	                        strcmp(f->defs[i].key, d->key) != 0))
		i++;
	if (i < f->count && f->defs[i].priority > d->priority)
		return;
	if (i == f->count) {
		if (f->count == KEYS_MAX_DEFS) {
			bad(f, d->file, d->line, TAM_ACTION_ERR_LIMIT_EXCEEDED,
				"more than %d keys", KEYS_MAX_DEFS);
			return;
		}
		if (f->count == f->cap) {
			size_t cap = f->cap != 0 ? f->cap * 2 : 32;
			struct def *defs = realloc(f->defs, cap * sizeof(*defs));
			if (defs == NULL) {
				bad(f, d->file, d->line, TAM_ACTION_ERR_NOMEM,
					"out of memory");
				return;
			}
			f->defs = defs;
			f->cap = cap;
		}
		f->count++;
	}
	f->defs[i] = *d;
}

static void include(struct fold *f, const char *name, const char *from,
	uint32_t line);

static void do_line(struct fold *f, char *text, const char *file, uint32_t line)
{
	char *word[5];
	int n = 0;
	char *save = NULL;
	for (char *w = strtok_r(text, " \t\r", &save); w != NULL && n < 5;
	     w = strtok_r(NULL, " \t\r", &save))
		word[n++] = w;
	if (n == 0 || word[0][0] == '#')
		return;
	if (strcmp(word[0], "version") == 0 && n == 2 &&
	    strcmp(word[1], "1") == 0)
		return;
	if (strcmp(word[0], "include") == 0 && n == 2) {
		include(f, word[1], file, line);
		return;
	}
	bool unbind = strcmp(word[0], "unbind") == 0;
	if (!(unbind && n == 3) && !(strcmp(word[0], "bind") == 0 && n == 4)) {
		bad(f, file, line, TAM_ACTION_ERR_SYNTAX,
			"expected: include NAME, bind PROGRAM KEY COMMAND, "
			"or unbind PROGRAM KEY");
		return;
	}
	struct def d = {0};
	struct tam_action_key key;
	if (tam_actions_parse_key(word[2], &key) != 0 ||
	    tam_actions_format_key(&key, d.key, sizeof(d.key)) < 0) {
		bad(f, file, line, TAM_ACTION_ERR_SYNTAX, "unknown key '%s'",
			word[2]);
		return;
	}
	/* Shipped general-purpose shortcuts must leave editable text alone.
	 * Explicit per-program keys and user choices still take effect. */
	if (f->text_input && f->priority == 0 && strcmp(word[1], "any") == 0 &&
	    key.mods == 0 && key.keysym >= ' ' && key.keysym <= '~')
		return;
	if (!unbind) {
		if (!valid_name(word[3])) {
			bad(f, file, line, TAM_ACTION_ERR_SYNTAX,
				"invalid command '%s'", word[3]);
			return;
		}
	}
	if (strlen(word[1]) >= sizeof(d.context) - 40 ||
	    !resolve_context(f, word[1], d.context, sizeof(d.context)))
		return;
	if (!tam_act_valid_context(d.context, strlen(d.context))) {
		bad(f, file, line, TAM_ACTION_ERR_SYNTAX, "invalid name '%s'",
			word[1]);
		return;
	}
	if (!unbind) {
		const char *command = command_of(f, word[3]);
		if (command == NULL) {
			/* A line for every program skips those without it. */
			if (strncmp(word[1], "any", 3) != 0)
				bad(f, file, line, TAM_ACTION_ERR_MISSING_ACTION,
					"%s has no command '%s'", f->program, word[3]);
			return;
		}
		snprintf(d.command, sizeof(d.command), "%s", command);
	}
	size_t len = strlen(d.context);
	d.priority = f->layered ? f->priority : 0;
	d.broad = f->priority != 0 && len > 8 &&
		strcmp(d.context + len - 8, ".default") == 0;
	snprintf(d.file, sizeof(d.file), "%.255s", file);
	d.line = line;
	define(f, &d);
}

static void read_lines(struct fold *f, char *data, const char *path)
{
	uint32_t line = 0;
	for (char *p = data; p != NULL && *p != '\0';) {
		char *end = strchr(p, '\n');
		if (end != NULL)
			*end++ = '\0';
		do_line(f, p, path, ++line);
		p = end;
	}
}

/* 1 read, 0 absent. */
static int read_keys(struct fold *f, const char *path)
{
	struct stat st;
	if (stat(path, &st) != 0 && (errno == ENOENT || errno == ENOTDIR))
		return 0;
	size_t len = 0;
	char *data = tam_fs_read(path, TAM_ACTIONS_MAX_FILE_SIZE, &len);
	if (data == NULL || memchr(data, '\0', len) != NULL) {
		bad(f, path, 0, TAM_ACTION_ERR_IO, "cannot read the file");
		free(data);
		return 1;
	}
	read_lines(f, data, path);
	free(data);
	return 1;
}

/* The shipped file of a name, then the user's, as if written here. */
static void include(struct fold *f, const char *name, const char *from,
	uint32_t line)
{
	if (!valid_name(name)) {
		bad(f, from, line, TAM_ACTION_ERR_SYNTAX, "invalid name '%s'", name);
		return;
	}
	for (int i = 0; i < f->depth; i++) {
		if (strcmp(f->open[i], name) == 0) {
			bad(f, from, line, TAM_ACTION_ERR_SYNTAX,
				"'%s' includes itself", name);
			return;
		}
	}
	if (f->depth == KEYS_MAX_DEPTH) {
		bad(f, from, line, TAM_ACTION_ERR_LIMIT_EXCEEDED,
			"includes nest too deeply");
		return;
	}
	f->open[f->depth++] = name;
	int found = 0;
	const char *dirs[] = {f->shipped_dir, f->user_dir};
	for (int i = 0; i < 2; i++) {
		char path[512];
		if (dirs[i] == NULL)
			continue;
		unsigned before = f->priority;
		int n = snprintf(path, sizeof(path), "%s/%s.keys", dirs[i], name);
		if (n > 0 && (size_t)n < sizeof(path))
			{
			f->priority = i == 1 ? 2 : 0;
			found += read_keys(f, path);
		}
		f->priority = before;
	}
	f->depth--;
	if (found == 0 && from != NULL && strcmp(name, "standard") != 0)
		bad(f, from, line, TAM_ACTION_ERR_IO, "no key file '%s'", name);
}

int tam_act_keys_fold(const char *program, const char *shipped_dir,
	const char *user_dir, const char *const *commands,
	size_t command_count, bool text_input, const char *legacy,
	const char *legacy_source, struct tam_act_keys *out,
	struct tam_action_diag_list *diags)
{
	struct fold f = {0};
	f.program = program;
	f.shipped_dir = shipped_dir;
	f.user_dir = user_dir;
	f.commands = commands;
	f.command_count = command_count;
	f.text_input = text_input;
	f.layered = text_input || legacy != NULL;
	f.diags = diags;
	memset(out, 0, sizeof(*out));
	if (program == NULL || !valid_name(program)) {
		errno = EINVAL;
		return -1;
	}

	/* A program with no file of its own has the standard keys. */
	bool own = false;
	const char *dirs[] = {shipped_dir, user_dir};
	for (int i = 0; i < 2; i++) {
		char path[512];
		struct stat st;
		if (dirs[i] == NULL)
			continue;
		snprintf(path, sizeof(path), "%s/%s.keys", dirs[i], program);
		own = own || stat(path, &st) == 0;
	}
	include(&f, own ? program : "standard", NULL, 0);
	if (legacy != NULL) {
		char *copy = strdup(legacy);
		if (copy == NULL) {
			free(f.defs);
			return -1;
		}
		f.priority = 1;
		read_lines(&f, copy, legacy_source != NULL ? legacy_source : "legacy keys");
		free(copy);
	}

	size_t cap = 16 + f.count * 320;
	char *data = f.failed ? NULL : malloc(cap);
	struct tam_act_keys_origin *origin =
		f.failed ? NULL : calloc(f.count + 2, sizeof(*origin));
	if (data == NULL || origin == NULL) {
		free(data);
		free(origin);
		free(f.defs);
		return -1;
	}
	size_t len = (size_t)snprintf(data, cap, "version 1\n");
	for (size_t i = 0; i < f.count; i++) {
		const struct def *d = &f.defs[i];
		int n;
		if (d->command[0] == '\0')
			n = snprintf(data + len, cap - len, "unbind %s chord %s\n",
				d->context, d->key);
		else
			n = snprintf(data + len, cap - len, "bind %s %s %s replace\n",
				d->context, d->key, d->command);
		len += (size_t)n;
		memcpy(origin[i].file, d->file, sizeof(origin[i].file));
		origin[i].line = d->line;
	}
	out->broad = calloc(f.count + 1, sizeof(*out->broad));
	if (out->broad == NULL) {
		free(data);
		free(origin);
		free(f.defs);
		return -1;
	}
	for (size_t i = 0; i < f.count; i++)
		if (f.defs[i].broad &&
		    tam_actions_parse_key(f.defs[i].key,
		    &out->broad[out->broad_count]) == 0)
			out->broad_count++;
	out->data = data;
	out->len = len;
	out->origin = origin;
	out->count = f.count;
	free(f.defs);
	return 0;
}

/* Point a diagnostic about the folded source at the line that was written. */
void tam_act_keys_remap(const struct tam_act_keys *keys, const char *path,
	struct tam_action_diag_list *diags)
{
	for (size_t i = 0; diags != NULL && i < diags->count; i++) {
		struct tam_action_diag *d = &diags->items[i];
		if (strcmp(d->file, path) == 0 && d->line >= 2 &&
		    d->line - 2 < keys->count) {
			const struct tam_act_keys_origin *o = &keys->origin[d->line - 2];
			memcpy(d->file, o->file, sizeof(d->file));
			d->line = o->line;
		}
		if (strcmp(d->other_file, path) == 0 && d->other_line >= 2 &&
		    d->other_line - 2 < keys->count) {
			const struct tam_act_keys_origin *o =
				&keys->origin[d->other_line - 2];
			memcpy(d->other_file, o->file, sizeof(d->other_file));
			d->other_line = o->line;
		}
	}
}

void tam_act_keys_free(struct tam_act_keys *keys)
{
	free(keys->data);
	free(keys->origin);
	free(keys->broad);
	memset(keys, 0, sizeof(*keys));
}
