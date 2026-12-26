/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Comprehensive tests for libtam-actions.a (KB08):
 *   - All 25 normative KB07 fixtures (tests/data/actions-fixtures/expected.txt)
 *   - tam-macro key normalization parity without libxkbcommon
 *   - Chord, sequence-prefix, and search lookups
 *   - Preservation-first writer (byte-for-byte untouched preservation, x-* fields)
 *   - Hostile/boundary inputs, CRLF, forward-compat version 1.x, SHA-256, dirs */
#include "tam_actions.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int g_pass = 0;
static int g_fail = 0;

#define CHECK(cond, ...) do { \
	if (cond) { \
		g_pass++; \
	} else { \
		g_fail++; \
		fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__); \
		fprintf(stderr, __VA_ARGS__); \
		fprintf(stderr, "\n"); \
	} \
} while (0)

static char *read_all(const char *path, size_t *len_out)
{
	FILE *f = fopen(path, "rb");
	char *buf;
	long sz;
	size_t n;

	if (f == NULL)
		return NULL;
	fseek(f, 0, SEEK_END);
	sz = ftell(f);
	fseek(f, 0, SEEK_SET);
	if (sz < 0) {
		fclose(f);
		return NULL;
	}
	buf = malloc((size_t)sz + 1);
	if (buf == NULL) {
		fclose(f);
		return NULL;
	}
	n = fread(buf, 1, (size_t)sz, f);
	buf[n] = '\0';
	fclose(f);
	if (len_out != NULL)
		*len_out = n;
	return buf;
}

static void trim_ws(char *s)
{
	size_t n = strlen(s);
	while (n > 0 && (s[n - 1] == ' ' || s[n - 1] == '\t' ||
	                 s[n - 1] == '\r' || s[n - 1] == '\n'))
		s[--n] = '\0';
	char *p = s;
	while (*p == ' ' || *p == '\t')
		p++;
	if (p != s)
		memmove(s, p, strlen(p) + 1);
}

/* --- 1. Normative KB07 fixtures (tests/data/actions-fixtures/expected.txt) --- */
static void test_kb07_fixtures(void)
{
	const char *root = "tests/data/actions-fixtures";
	char exp_path[256];
	FILE *f;
	char line[512];
	int cases = 0;

	snprintf(exp_path, sizeof(exp_path), "%s/expected.txt", root);
	f = fopen(exp_path, "r");
	CHECK(f != NULL, "cannot open %s", exp_path);
	if (f == NULL)
		return;

	while (fgets(line, sizeof(line), f) != NULL) {
		char *bar;
		char *lhs;
		char *rhs;
		struct tam_action_source srcs[8];
		char *bufs[8];
		char rels[8][512];
		size_t nsrcs = 0;
		tam_actions_t *set = NULL;
		struct tam_action_diag_list diags;
		int rc;

		trim_ws(line);
		if (line[0] == '\0' || line[0] == '#')
			continue;

		bar = strchr(line, '|');
		CHECK(bar != NULL, "malformed expected.txt line: %s", line);
		if (bar == NULL)
			continue;
		*bar = '\0';
		lhs = line;
		rhs = bar + 1;
		trim_ws(lhs);
		trim_ws(rhs);
		cases++;

		/* Parse '+'-separated layers */
		char *tok = lhs;
		while (tok != NULL && nsrcs < 8) {
			char *plus = strchr(tok, '+');
			enum tam_action_layer_kind layer = TAM_ACTION_LAYER_USER;
			char full[600];
			size_t len = 0;

			if (plus != NULL)
				*plus = '\0';
			if (strncmp(tok, "sys:", 4) == 0) {
				layer = TAM_ACTION_LAYER_SYSTEM;
				tok += 4;
			} else if (strncmp(tok, "local:", 6) == 0) {
				layer = TAM_ACTION_LAYER_LOCAL;
				tok += 6;
			}
			snprintf(rels[nsrcs], sizeof(rels[nsrcs]), "%s", tok);
			snprintf(full, sizeof(full), "%s/%s", root, tok);
			bufs[nsrcs] = read_all(full, &len);
			CHECK(bufs[nsrcs] != NULL, "failed reading fixture %s", full);
			if (bufs[nsrcs] == NULL)
				break;

			memset(&srcs[nsrcs], 0, sizeof(srcs[nsrcs]));
			srcs[nsrcs].layer = layer;
			srcs[nsrcs].path = rels[nsrcs];
			srcs[nsrcs].data = bufs[nsrcs];
			srcs[nsrcs].len = len;
			nsrcs++;
			tok = plus != NULL ? plus + 1 : NULL;
		}

		memset(&diags, 0, sizeof(diags));
		rc = tam_actions_load_sources(srcs, nsrcs, &set, &diags);

		if (strcmp(rhs, "ok") == 0) {
			CHECK(rc == 0 && diags.error_count == 0 && diags.warn_count == 0,
				"fixture %s expected ok, got rc=%d errs=%zu warns=%zu (%s)",
				rels[0], rc, diags.error_count, diags.warn_count,
				diags.count > 0 ? diags.items[0].message : "");
			CHECK(set != NULL, "fixture %s returned NULL set", rels[0]);
		} else if (strncmp(rhs, "warn ", 5) == 0 || strncmp(rhs, "error ", 6) == 0) {
			bool is_err = (rhs[0] == 'e');
			char *spec = rhs + (is_err ? 6 : 5);
			char *c1 = strchr(spec, ':');
			char *c2 = c1 != NULL ? strchr(c1 + 1, ':') : NULL;
			char *c3 = c2 != NULL ? strchr(c2 + 1, ':') : NULL;
			char *c4 = c3 != NULL ? strchr(c3 + 1, ':') : NULL;
			const char *exp_code = spec;
			const char *exp_file = NULL;
			uint32_t exp_line = 0;
			const char *exp_other_file = NULL;
			uint32_t exp_other_line = 0;

			if (c1 != NULL && c2 != NULL) {
				*c1 = '\0';
				*c2 = '\0';
				exp_file = c1 + 1;
				if (c3 != NULL && c4 != NULL) {
					*c3 = '\0';
					*c4 = '\0';
					exp_line = (uint32_t)strtoul(c2 + 1, NULL, 10);
					exp_other_file = c3 + 1;
					exp_other_line = (uint32_t)strtoul(c4 + 1, NULL, 10);
				} else {
					exp_line = (uint32_t)strtoul(c2 + 1, NULL, 10);
				}
			}

			if (is_err) {
				CHECK(rc == -1 && set == NULL && diags.error_count >= 1,
					"fixture %s expected error %s, got rc=%d errs=%zu",
					rels[0], exp_code, rc, diags.error_count);
			} else {
				CHECK(rc == 0 && set != NULL && diags.error_count == 0 &&
				      diags.warn_count >= 1,
					"fixture %s expected warn %s, got rc=%d warns=%zu",
					rels[0], exp_code, rc, diags.warn_count);
			}

			if (diags.count > 0) {
				const struct tam_action_diag *d = &diags.items[0];
				CHECK(strcmp(tam_actions_diag_code_name(d->code), exp_code) == 0,
					"fixture %s expected code '%s', got '%s' (%s)",
					rels[0], exp_code,
					tam_actions_diag_code_name(d->code), d->message);
				CHECK(exp_file != NULL && strcmp(d->file, exp_file) == 0,
					"fixture %s expected file '%s', got '%s'",
					rels[0], exp_file ? exp_file : "", d->file);
				CHECK(d->line == exp_line,
					"fixture %s expected line %u, got %u",
					rels[0], exp_line, d->line);
				if (exp_other_file != NULL) {
					CHECK(strcmp(d->other_file, exp_other_file) == 0,
						"fixture %s expected other_file '%s', got '%s'",
						rels[0], exp_other_file, d->other_file);
					CHECK(d->other_line == exp_other_line,
						"fixture %s expected other_line %u, got %u",
						rels[0], exp_other_line, d->other_line);
				}
			}
		} else {
			CHECK(false, "unexpected rhs: %s", rhs);
		}

		tam_actions_free(set);
		tam_action_diag_list_free(&diags);
		for (size_t i = 0; i < nsrcs; i++)
			free(bufs[i]);
	}
	fclose(f);
	CHECK(cases == 25, "expected 25 KB07 fixture cases, ran %d", cases);
}

/* --- 2. tam-macro key parity without libxkbcommon --- */
static void to_upper_str(char *s)
{
	while (*s != '\0') {
		*s = (char)toupper((unsigned char)*s);
		s++;
	}
}

static void test_tam_macro_key_parity(void)
{
	static const struct { const char *in; const char *exp_upper; } good[] = {
		{ "/", "SLASH" },
		{ "slash", "SLASH" },
		{ "backspace", "BACKSPACE" },
		{ "BackSpace", "BACKSPACE" },
		{ "'", "APOSTROPHE" },
		{ "\\", "BACKSLASH" },
		{ ";", "SEMICOLON" },
		{ " ", "SPACE" },
		{ "PageUp", "PRIOR" },
		{ "Page_Up", "PRIOR" },
		{ "PageDown", "NEXT" },
		{ "Enter", "RETURN" },
		{ "Esc", "ESCAPE" },
		{ "KP_Enter", "KP_ENTER" },
		{ "F24", "F24" },
		{ "code:38", "CODE:38" },
		{ "XF86AudioMute", "XF86AUDIOMUTE" },
		{ "\"", "QUOTEDBL" },
		{ "`", "GRAVE" },
		{ "$", "DOLLAR" },
		{ "(", "PARENLEFT" },
		{ "+", "PLUS" },
		{ ".", "PERIOD" }
	};
	static const char *const bad[] = {
		"", "$(touch /tmp/bad)", "BOGUS", "Super_L", "Shift_L",
		"Control_R", "Alt_L", "Meta_L", "Hyper_L",
		"code:0", "code:8", "code:256", "code:999", "code:abc"
	};
	char buf[64];
	size_t i;

	for (i = 0; i < sizeof(good) / sizeof(good[0]); i++) {
		int n = tam_actions_key_identity(good[i].in, buf, sizeof(buf));
		CHECK(n > 0, "key_identity rejected valid key '%s'", good[i].in);
		if (n > 0) {
			to_upper_str(buf);
			CHECK(strcmp(buf, good[i].exp_upper) == 0,
				"key_identity('%s') -> '%s', expected '%s'",
				good[i].in, buf, good[i].exp_upper);
		}
	}

	for (i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
		int n = tam_actions_key_identity(bad[i], buf, sizeof(buf));
		CHECK(n < 0, "key_identity accepted invalid key '%s' -> '%s'",
			bad[i], n >= 0 ? buf : "");
	}

	/* Canonical chord formatting and alias equivalence */
	struct tam_action_key k1, k2;
	CHECK(tam_actions_parse_key("alt+meta+/", &k1) == 0, "parse alt+meta+/");
	CHECK(tam_actions_parse_key("Meta+Alt+slash", &k2) == 0, "parse Meta+Alt+slash");
	CHECK(k1.mods == k2.mods && k1.keysym == k2.keysym, "alias normalization");
	CHECK(tam_actions_format_key(&k1, buf, sizeof(buf)) > 0, "format key");
	CHECK(strcmp(buf, "Meta+Alt+slash") == 0, "canonical format got '%s'", buf);

	/* Trailing '+' key */
	CHECK(tam_actions_parse_key("Ctrl++", &k1) == 0, "parse Ctrl++");
	CHECK(k1.mods == TAM_ACTION_MOD_CTRL && k1.keysym == TAM_KEYSYM_plus, "Ctrl++ sym");
	CHECK(tam_actions_format_key(&k1, buf, sizeof(buf)) > 0 &&
	      strcmp(buf, "Ctrl+plus") == 0, "format Ctrl++");
}

/* --- 3. Lookups (chord, sequence prefix, search) --- */
static void test_lookups(void)
{
	static const char doc[] =
		"version 1\n"
		"action sig\n"
		"  title Signature\n"
		"  context editor\n"
		"  chord Meta+Alt+m\n"
		"  sequence m s\n"
		"  token :sig\n"
		"  text Best wishes\n"
		"end\n"
		"action mail-reply\n"
		"  title Mail reply\n"
		"  context editor\n"
		"  sequence m r\n"
		"  text Reply body\n"
		"end\n"
		"action disabled-cmd\n"
		"  title Disabled command\n"
		"  context desktop\n"
		"  chord Meta+Return\n"
		"  command exec tam-last\n"
		"  disabled\n"
		"end\n"
		"bind tam-clif.default Tab focus-next\n"
		"bind tam-clif.default Escape cancel-mode\n"
		"bind tam-clif.compose Tab field-next replace\n"
		"unbind tam-clif.prompt chord Escape\n";

	struct tam_action_source src = {
		.layer = TAM_ACTION_LAYER_USER,
		.path = "test.actions",
		.data = doc,
		.len = sizeof(doc) - 1
	};
	tam_actions_t *set = NULL;
	struct tam_action_diag_list diags = {0};
	struct tam_action_key k;
	const struct tam_action_entry *e;

	CHECK(tam_actions_load_sources(&src, 1, &set, &diags) == 0, "load lookup fixture");
	CHECK(set != NULL, "set non-NULL");
	if (set == NULL) {
		tam_action_diag_list_free(&diags);
		return;
	}

	/* Chord lookup in editor */
	CHECK(tam_actions_parse_key("Alt+Meta+M", &k) == 0, "parse Alt+Meta+M");
	e = tam_actions_lookup_chord(set, "editor", &k);
	CHECK(e != NULL && strcmp(e->id, "sig") == 0, "lookup Meta+Alt+m");

	/* Disabled entry is skipped by chord lookup */
	CHECK(tam_actions_parse_key("Meta+Enter", &k) == 0, "parse Meta+Enter");
	CHECK(tam_actions_lookup_chord(set, "desktop", &k) == NULL, "disabled entry skipped");

	/* Fallback to <app>.default and subcontext replace */
	CHECK(tam_actions_parse_key("Tab", &k) == 0, "parse Tab");
	e = tam_actions_lookup_chord(set, "tam-clif.messages", &k);
	CHECK(e != NULL && strcmp(e->id, "tam-clif.default.focus-next") == 0, "default fallback");
	e = tam_actions_lookup_chord(set, "tam-clif.compose", &k);
	CHECK(e != NULL && strcmp(e->id, "tam-clif.compose.field-next") == 0, "subcontext replace");

	/* Scoped unbind suppresses default in prompt only */
	CHECK(tam_actions_parse_key("Escape", &k) == 0, "parse Escape");
	CHECK(tam_actions_lookup_chord(set, "tam-clif.prompt", &k) == NULL, "prompt Escape unbound");
	e = tam_actions_lookup_chord(set, "tam-clif.messages", &k);
	CHECK(e != NULL && strcmp(e->id, "tam-clif.default.cancel-mode") == 0, "messages keeps Escape");

	/* Sequence lookup: prefix -> exact */
	struct tam_action_key seq[2];
	struct tam_action_seq_next nexts[4];
	size_t nnext = 0;
	const struct tam_action_entry *exact = NULL;

	CHECK(tam_actions_parse_key("m", &seq[0]) == 0, "parse m");
	CHECK(tam_actions_parse_key("s", &seq[1]) == 0, "parse s");
	CHECK(tam_actions_lookup_sequence(set, "editor", seq, 1, &exact, nexts, 4, &nnext)
	      == TAM_ACTION_SEQ_PREFIX, "sequence 'm' is prefix");
	CHECK(nnext == 2, "sequence 'm' has 2 next keys, got %zu", nnext);
	CHECK(tam_actions_lookup_sequence(set, "editor", seq, 2, &exact, nexts, 4, &nnext)
	      == TAM_ACTION_SEQ_EXACT && exact != NULL && strcmp(exact->id, "sig") == 0,
	      "sequence 'm s' is exact sig");

	/* Search by title, ID, and trigger */
	const struct tam_action_entry *res[8];
	CHECK(tam_actions_search(set, NULL, "signa", res, 8) == 1 &&
	      strcmp(res[0]->id, "sig") == 0, "search by title");
	CHECK(tam_actions_search(set, NULL, ":sig", res, 8) == 1 &&
	      strcmp(res[0]->id, "sig") == 0, "search by token");
	CHECK(tam_actions_search(set, "editor", "mail", res, 8) == 1 &&
	      strcmp(res[0]->id, "mail-reply") == 0, "search filtered by context");

	tam_actions_free(set);
	tam_action_diag_list_free(&diags);
}

/* --- 4. Preservation-first writer --- */
static void test_writer(void)
{
	static const char orig[] =
		"# Header comment preserved\n"
		"version 1\n"
		"\n"
		"# First action comment\n"
		"action first\n"
		"  title First\n"
		"  context editor\n"
		"  text Alpha\n"
		"end\n"
		"\n"
		"# Target comment\n"
		"action sig\n"
		"  title Old Signature\n"
		"  context editor\n"
		"  chord Meta+Alt+m\n"
		"  x-keys.pin true\n"
		"  text Old body\n"
		"end\n"
		"\n"
		"# Trailing comment\n"
		"bind tam-clif.messages k line-up\n";

	struct tam_action_write_trigger trig = {
		.kind = TAM_ACTION_TRIGGER_CHORD,
		.spec = "Meta+Alt+m",
		.replace = false
	};
	struct tam_action_write_spec spec = {
		.id = "sig",
		.title = "New Signature",
		.context = "editor",
		.triggers = &trig,
		.trigger_count = 1,
		.kind = TAM_ACTION_TEXT,
		.text = "Line 1\nEND\nLine 3",
		.text_len = 0
	};
	char *edited = NULL;
	size_t edited_len = 0;

	CHECK(tam_actions_write_entry_buf(orig, sizeof(orig) - 1, &spec,
	      &edited, &edited_len) == 0, "write_entry_buf");
	if (edited != NULL) {
		/* Everything before "action sig\n" must be byte-for-byte identical */
		const char *orig_sig = strstr(orig, "action sig\n");
		size_t prefix_len = (size_t)(orig_sig - orig);
		CHECK(edited_len > prefix_len &&
		      memcmp(edited, orig, prefix_len) == 0,
		      "prefix bytes before edited entry changed");

		/* Everything after "action sig ... end\n" must be byte-for-byte identical */
		const char *orig_tail = strstr(orig, "\n# Trailing comment\n");
		size_t tail_len = strlen(orig_tail);
		CHECK(edited_len >= tail_len &&
		      memcmp(edited + edited_len - tail_len, orig_tail, tail_len) == 0,
		      "suffix bytes after edited entry changed");

		/* Extension field preserved and heredoc marker avoided END collision */
		CHECK(strstr(edited, "  x-keys.pin true\n") != NULL,
			"extension field x-keys.pin not preserved");
		CHECK(strstr(edited, "  text <<END_1\n") != NULL,
			"heredoc marker did not avoid END collision");

		/* Edited file must parse cleanly and yield exact new body */
		struct tam_action_source src = {
			.layer = TAM_ACTION_LAYER_USER,
			.path = "edited.actions",
			.data = edited,
			.len = edited_len
		};
		tam_actions_t *set = NULL;
		struct tam_action_diag_list diags = {0};
		CHECK(tam_actions_load_sources(&src, 1, &set, &diags) == 0,
			"edited file parses cleanly");
		if (set != NULL) {
			const struct tam_action_entry *e = tam_actions_find_id(set, "sig");
			CHECK(e != NULL && strcmp(e->title, "New Signature") == 0 &&
			      strcmp(e->text, "Line 1\nEND\nLine 3") == 0,
			      "edited entry content round-trips");
		}
		tam_actions_free(set);
		tam_action_diag_list_free(&diags);

		/* Remove entry leaves prefix + suffix intact */
		char *removed = NULL;
		size_t removed_len = 0;
		CHECK(tam_actions_remove_entry_buf(edited, edited_len, "sig",
		      &removed, &removed_len) == 0, "remove_entry_buf");
		if (removed != NULL) {
			CHECK(strstr(removed, "action sig") == NULL, "sig removed");
			CHECK(memcmp(removed, orig, prefix_len) == 0, "remove preserved prefix");
			CHECK(memcmp(removed + removed_len - tail_len, orig_tail, tail_len) == 0,
				"remove preserved suffix");
			free(removed);
		}
		free(edited);
	}

	/* Atomic file write: valid succeeds, invalid leaves file untouched */
	char dir_tmpl[] = "/tmp/libtam_actions_test_XXXXXX";
	char *dir = mkdtemp(dir_tmpl);
	CHECK(dir != NULL, "mkdtemp");
	if (dir != NULL) {
		char path[256];
		struct tam_action_diag_list diags = {0};
		snprintf(path, sizeof(path), "%s/actions", dir);

		CHECK(tam_actions_write_entry_file(path, &spec, &diags) == 0,
			"write_entry_file creates valid file");
		tam_action_diag_list_free(&diags);

		size_t before_len = 0;
		char *before = read_all(path, &before_len);
		CHECK(before != NULL && before_len > 0, "read back written file");

		/* Attempt invalid write (reserved key Alt+F1) */
		struct tam_action_write_trigger bad_trig = {
			.kind = TAM_ACTION_TRIGGER_CHORD,
			.spec = "Alt+F1",
			.replace = false
		};
		struct tam_action_write_spec bad_spec = {
			.id = "bad-entry",
			.title = "Bad",
			.context = "tam-clif.messages",
			.triggers = &bad_trig,
			.trigger_count = 1,
			.kind = TAM_ACTION_TEXT,
			.text = "Nope"
		};
		CHECK(tam_actions_write_entry_file(path, &bad_spec, &diags) == -1,
			"invalid write_entry_file rejected");
		CHECK(diags.error_count > 0 &&
		      diags.items[0].code == TAM_ACTION_ERR_RESERVED_KEY,
			"invalid write reported reserved-key");
		tam_action_diag_list_free(&diags);

		size_t after_len = 0;
		char *after = read_all(path, &after_len);
		CHECK(after != NULL && after_len == before_len &&
		      memcmp(before, after, before_len) == 0,
			"failed write left file untouched");
		free(before);
		free(after);
		unlink(path);
		rmdir(dir);
	}
}

/* Comments and blank lines inside the edited block stay above their lines. */
static void test_writer_comments(void)
{
	static const char orig[] =
		"version 1\n\n"
		"action sig\n"
		"  # about the name\n"
		"  title Signature\n"
		"  context editor\n"
		"\n"
		"  # held\n"
		"  chord Meta+Alt+m\n"
		"  # steps\n"
		"  sequence m s\n"
		"  # pinned\n"
		"  x-keys.pin yes\n"
		"  text <<END\n"
		"# body, not a comment\n"
		"END\n"
		"  # trailing\n"
		"end\n";
	static const char want[] =
		"version 1\n\n"
		"action sig\n"
		"  # about the name\n"
		"  title Signature\n"
		"  context editor\n"
		"\n"
		"  # held\n"
		"  chord Meta+Alt+n\n"
		"  # steps\n"
		"  sequence m s\n"
		"  text # body, not a comment\n"
		"  # pinned\n"
		"  x-keys.pin yes\n"
		"  # trailing\n"
		"end\n";
	struct tam_action_write_trigger trigs[2] = {
		{ .kind = TAM_ACTION_TRIGGER_CHORD, .spec = "Meta+Alt+n" },
		{ .kind = TAM_ACTION_TRIGGER_SEQUENCE, .spec = "m s" },
	};
	struct tam_action_write_spec spec = {
		.id = "sig", .title = "Signature", .context = "editor",
		.triggers = trigs, .trigger_count = 2,
		.kind = TAM_ACTION_TEXT, .text = "# body, not a comment",
	};
	char *out = NULL;
	size_t len = 0;

	CHECK(tam_actions_write_entry_buf(orig, sizeof(orig) - 1, &spec,
	      &out, &len) == 0, "write entry with comments");
	CHECK(out != NULL && strcmp(out, want) == 0,
	      "comments inside the edited block are kept");
	if (out != NULL && strcmp(out, want) != 0)
		fprintf(stderr, "got:\n%s", out);
	free(out);

	/* A comment above a removed field moves above `end`. */
	out = NULL;
	spec.trigger_count = 1;
	CHECK(tam_actions_write_entry_buf(orig, sizeof(orig) - 1, &spec,
	      &out, &len) == 0, "write entry without a sequence");
	CHECK(out != NULL && strstr(out, "# steps\n") != NULL,
	      "comment of a removed field survives");
	free(out);
}

/* --- 5. Hostile / boundary / forward-compat / SHA-256 --- */
static void test_hostile_and_bounds(void)
{
	/* CRLF + version 1.2 unknown field forward-compat */
	static const char fwd[] =
		"version 1.2\r\n"
		"action hello\r\n"
		"  title Hello\r\n"
		"  context editor\r\n"
		"  future-field some future value\r\n"
		"  x-app.tag v1\r\n"
		"  text Hi\r\n"
		"end\r\n";
	struct tam_action_source src = {
		.layer = TAM_ACTION_LAYER_USER,
		.path = "fwd.actions",
		.data = fwd,
		.len = sizeof(fwd) - 1
	};
	tam_actions_t *set1 = NULL;
	tam_actions_t *set2 = NULL;
	struct tam_action_diag_list diags = {0};
	char h1[65], h2[65];

	CHECK(tam_actions_load_sources(&src, 1, &set1, &diags) == 0,
		"version 1.2 with unknown field and CRLF succeeds");
	CHECK(tam_actions_load_sources(&src, 1, &set2, &diags) == 0, "second load");
	if (set1 != NULL && set2 != NULL) {
		tam_actions_sha256_hex(set1, h1);
		tam_actions_sha256_hex(set2, h2);
		CHECK(strlen(h1) == 64 && strcmp(h1, h2) == 0, "SHA-256 deterministic");
	}
	tam_actions_free(set1);
	tam_actions_free(set2);
	tam_action_diag_list_free(&diags);

	/* Embedded NUL rejected with limit-exceeded */
	static const char nul_doc[] = "version 1\naction a\n  context editor\n  text hi\0there\nend\n";
	src.data = nul_doc;
	src.len = sizeof(nul_doc) - 1;
	set1 = NULL;
	CHECK(tam_actions_load_sources(&src, 1, &set1, &diags) == -1 &&
	      diags.count > 0 && diags.items[0].code == TAM_ACTION_ERR_LIMIT_EXCEEDED,
	      "embedded NUL rejected");
	tam_action_diag_list_free(&diags);

	/* Oversized file (> 1 MiB) rejected with limit-exceeded */
	src.data = "version 1\n";
	src.len = TAM_ACTIONS_MAX_FILE_SIZE + 1u;
	CHECK(tam_actions_load_sources(&src, 1, &set1, &diags) == -1 &&
	      diags.count > 0 && diags.items[0].code == TAM_ACTION_ERR_LIMIT_EXCEEDED,
	      "oversized file rejected");
	tam_action_diag_list_free(&diags);
}

static int load_text(const char *src, tam_actions_t **set)
{
	struct tam_action_source s = { .layer = TAM_ACTION_LAYER_USER,
		.path = "user.actions", .data = src, .len = strlen(src) };
	return tam_actions_load_sources(&s, 1, set, NULL);
}

static void test_compose_adapter(void)
{
	static const char family[] =
		"\xf0\x9f\x91\xa8\xe2\x80\x8d\xf0\x9f\x91\xa9\xe2\x80\x8d"
		"\xf0\x9f\x91\xa7";
	char src[512];
	snprintf(src, sizeof(src),
		"version 1\n"
		"action fam\n context compose\n compose : f :\n text %s\nend\n"
		"action off\n context compose\n compose # #\n text no\n disabled\nend\n",
		family);
	tam_actions_t *set = NULL;
	struct tam_actions_compose rules = { 0 };
	CHECK(load_text(src, &set) == 0, "compose set loads");
	CHECK(set != NULL && tam_actions_compose_load(set, &rules, NULL) == 0,
		"compose rules load");
	CHECK(rules.rules.count == 1, "disabled rule left out");
	struct tam_compose_text c;
	const char *text = NULL;
	size_t len = 0;
	tam_compose_text_init(&c, &rules.rules);
	(void)tam_compose_text_feed(&c, TAM_KEYSYM_Multi_key, &text, &len);
	(void)tam_compose_text_feed(&c, ':', &text, &len);
	(void)tam_compose_text_feed(&c, 'f', &text, &len);
	CHECK(tam_compose_text_feed(&c, ':', &text, &len) == TAM_COMPOSE_COMPLETED &&
		len == strlen(family) && memcmp(text, family, len) == 0,
		"family emoji whole");
	tam_actions_compose_free(&rules);
	tam_actions_free(set);

	/* A built-in clash is refused with the file and line. */
	set = NULL;
	CHECK(load_text("version 1\naction e\n context compose\n compose ' e\n"
		" text x\nend\n", &set) == 0, "clash set loads");
	struct tam_action_diag_list diags = { 0 };
	CHECK(set != NULL &&
		tam_actions_compose_load(set, &rules, &diags) == -1, "clash refused");
	CHECK(diags.count == 1 && diags.items[0].line == 4 &&
		diags.items[0].code == TAM_ACTION_ERR_TRIGGER_CONFLICT,
		"clash diagnostic");
	CHECK(rules.user == NULL, "output unchanged");
	tam_action_diag_list_free(&diags);
	tam_actions_free(set);

	/* A higher layer replacing a prefix leaves only its own rule. */
	static const char low[] = "version 1\naction a\n context compose\n"
		" compose # #\n text low\nend\n";
	static const char high[] = "version 1\naction b\n context compose\n"
		" compose # # # replace\n text high\nend\n";
	struct tam_action_source s[] = {
		{ TAM_ACTION_LAYER_SYSTEM, "sys.actions", low, sizeof(low) - 1u },
		{ TAM_ACTION_LAYER_USER, "user.actions", high, sizeof(high) - 1u },
	};
	set = NULL;
	CHECK(tam_actions_load_sources(s, 2, &set, NULL) == 0, "replace loads");
	CHECK(set != NULL && tam_actions_compose_load(set, &rules, NULL) == 0 &&
		rules.rules.count == 1, "replaced rule dropped");
	tam_actions_compose_free(&rules);
	tam_actions_free(set);
}

static const struct tm g_now = {
	.tm_year = 126, .tm_mon = 0, .tm_mday = 5, .tm_hour = 7, .tm_min = 3,
};

/* Load one editor template and expand it; returns the diagnostic line of a
 * refused load, or 0 when it expanded into `x`. */
static uint32_t template_case(const char *body, struct tam_action_expansion *x,
	enum tam_action_diag_code *code)
{
	static char src[100000];
	int n = snprintf(src, sizeof(src), "version 1\naction t\n"
		" context editor\n token ;t\n template <<END\n%s\nEND\nend\n", body);
	struct tam_action_source s = { .layer = TAM_ACTION_LAYER_USER,
		.path = "t.actions", .data = src, .len = (size_t)n };
	struct tam_action_diag_list diags = { 0 };
	tam_actions_t *set = NULL;
	uint32_t line = 0;

	if (tam_actions_load_sources(&s, 1, &set, &diags) != 0) {
		CHECK(diags.count > 0 &&
			strcmp(diags.items[0].file, "t.actions") == 0,
			"template diagnostic names the file");
		line = diags.count > 0 ? diags.items[0].line : 1;
		if (code != NULL && diags.count > 0)
			*code = diags.items[0].code;
	} else {
		CHECK(tam_actions_expand(tam_actions_get(set, 0), &g_now, x,
			NULL) == 0, "expand %s", body);
	}
	tam_action_diag_list_free(&diags);
	tam_actions_free(set);
	return line;
}

static void test_tokens(void)
{
	static const char src[] = "version 1\n"
		"action sig\n context editor\n token :sig\n text S\nend\n"
		"action long\n context editor\n token x:sig\n text L\nend\n"
		"action uni\n context editor\n token \xc3\xa9t\xc3\xa9\n text U\nend\n"
		"action off\n context editor\n token ;off\n text O\n disabled\nend\n";
	static const struct {
		const char *before;
		bool at_start;
		const char *id; /* NULL: no match */
	} cases[] = {
		{ ":sig", true, "sig" },
		{ ":sig", false, NULL },
		{ "hi :sig", false, "sig" },
		{ "a\n:sig", false, "sig" },
		{ "(:sig", false, "sig" },
		{ "a\xc2\xa0:sig", false, "sig" },
		{ "a\xe3\x80\x80:sig", false, "sig" },
		{ "a:sig", false, NULL },
		{ "7:sig", false, NULL },
		{ "\xc3\xa9:sig", false, NULL },
		{ "e\xcc\x81:sig", false, NULL },
		{ "\xe2\x80\x9c:sig", false, NULL },
		{ "\xa0:sig", false, NULL },
		{ "\xc0\xa0:sig", false, NULL },
		{ "\x80\x80\x80\x80\x80:sig", false, NULL },
		{ " x:sig", false, "long" },
		{ " \xc3\xa9t\xc3\xa9", false, "uni" },
		{ " \xa9t\xc3\xa9", false, NULL },
		{ " :sig ", false, NULL },
		{ " :SIG", false, NULL },
		{ " ;off", false, NULL },
		{ "", true, NULL },
	};
	tam_actions_t *set = NULL;
	CHECK(load_text(src, &set) == 0, "token set loads");
	for (size_t i = 0; set != NULL && i < sizeof(cases) / sizeof(*cases); i++) {
		struct tam_action_token_match m = { 0 };
		size_t len = strlen(cases[i].before);
		/* An exact-size copy lets ASan catch reads outside it. */
		char *copy = malloc(len > 0 ? len : 1);
		memcpy(copy, cases[i].before, len);
		bool hit = tam_actions_lookup_token(set, copy, len,
			cases[i].at_start, &m);
		CHECK(hit == (cases[i].id != NULL), "token case %zu", i);
		if (hit && cases[i].id != NULL)
			CHECK(strcmp(m.entry->id, cases[i].id) == 0 &&
				m.start + m.len == len &&
				m.len == strlen(m.trigger->token), "token span %zu", i);
		free(copy);
	}
	tam_actions_free(set);
}

static void test_templates(void)
{
	struct tam_action_expansion x = { 0 };
	CHECK(template_case("${1} ${date} ${time}\n${1:name} ${2|a,bb|} ${2}"
		" ${3}$4 $ {x} ${0}.$", &x, NULL) == 0, "template loads");
	static const char want[] =
		"name 2026-01-05 07:03\nname a a $4 $ {x} .$";
	CHECK(x.text != NULL && x.len == strlen(want) &&
		strcmp(x.text, want) == 0, "expanded: %s", x.text);
	CHECK(x.field_count == 5 && x.cursor == x.len - 2, "fields and cursor");
	if (x.field_count == 5) {
		CHECK(x.fields[0].number == 1 && x.fields[0].start == 0 &&
			x.fields[0].len == 4 && x.fields[1].number == 1 &&
			x.fields[1].start == 22, "mirror takes the default");
		CHECK(x.fields[2].choice_count == 2 &&
			x.fields[2].choices == x.fields[3].choices &&
			strcmp(x.fields[3].choices[1], "bb") == 0, "mirrored choices");
		CHECK(x.fields[4].number == 3 && x.fields[4].len == 0, "empty field");
	}
	tam_actions_expansion_free(&x);

	CHECK(template_case("plain", &x, NULL) == 0 && x.cursor == 5,
		"no fields puts the cursor at the end");
	tam_actions_expansion_free(&x);

	static const char *const bad[] = {
		"${", "x ${1", "${1:", "${1:a", "${}", "${1x}", "${1|}", "${1|a,}",
		"${1|,a}", "${1|a|x", "${1|a", "${0:x}", "${0|a|}", "${0}${0}",
		"${1:${2}}", "${1|${2}|}", "${1:a}${1:b}", "${1|a|}${1:a}",
		"${100}",
		"${99999999999999999999}", "${clipboard}", "${selection}",
		"${env}", "${date:x}", "${ date}",
	};
	for (size_t i = 0; i < sizeof(bad) / sizeof(*bad); i++) {
		char body[128];
		snprintf(body, sizeof(body), "ok\n%s", bad[i]);
		/* The body starts on line 6; the fault is on its second line. */
		uint32_t line = template_case(body, &x, NULL);
		CHECK(line == 7, "bad template %s: line %u", bad[i], line);
		tam_actions_expansion_free(&x);
	}

	CHECK(template_case("${1:42} ${1:42} ${1}", &x, NULL) == 0 &&
		strcmp(x.text, "42 42 42") == 0, "identical definitions mirror");
	tam_actions_expansion_free(&x);

	/* A short source that would expand past the body bound. */
	static char big[50000];
	enum tam_action_diag_code code = TAM_ACTION_OK;
	size_t n = (size_t)snprintf(big, sizeof(big), "${1|a,");
	memset(big + n, 'b', 2000);
	n += 2000;
	n += (size_t)snprintf(big + n, sizeof(big) - n, "|}");
	for (int i = 0; i < 20; i++)
		n += (size_t)snprintf(big + n, sizeof(big) - n, "${1}");
	CHECK(template_case(big, &x, &code) != 0 &&
		code == TAM_ACTION_ERR_LIMIT_EXCEEDED, "overlong result refused");
	tam_actions_expansion_free(&x);

	n = 0;
	for (int i = 0; i < 65; i++)
		n += (size_t)snprintf(big + n, sizeof(big) - n, "${1}");
	code = TAM_ACTION_OK;
	CHECK(template_case(big, &x, &code) != 0 &&
		code == TAM_ACTION_ERR_LIMIT_EXCEEDED, "too many fields");
	tam_actions_expansion_free(&x);

	/* Random field soup: refused or expanded, never a bad access. */
	static const char alphabet[] = "$${{}}|,:0123datime x\n";
	uint32_t seed = 1;
	for (int round = 0; round < 3000; round++) {
		char body[48];
		size_t len = 1 + (size_t)(round % 40);
		for (size_t i = 0; i < len; i++) {
			seed = seed * 1103515245u + 12345u;
			body[i] = alphabet[(seed >> 16) % (sizeof(alphabet) - 1u)];
		}
		body[len] = '\0';
		body[0] = 'a';
		(void)template_case(body, &x, NULL);
		tam_actions_expansion_free(&x);
	}

	tam_actions_t *set = NULL;
	CHECK(load_text("version 1\naction a\n context editor\n token ;a\n"
		" text ${x} literal\nend\n", &set) == 0, "text loads");
	if (set != NULL) {
		const struct tam_action_entry *e = tam_actions_get(set, 0);
		CHECK(tam_actions_expand(e, &g_now, &x, NULL) == 0 &&
			strcmp(x.text, "${x} literal") == 0, "text stays literal");
		tam_actions_expansion_free(&x);
		struct tm wrong = g_now;
		wrong.tm_mon = 12;
		CHECK(tam_actions_expand(e, &wrong, &x, NULL) == -1 &&
			errno == EINVAL && x.text == NULL, "bad clock refused");
		CHECK(tam_actions_expand(e, NULL, &x, NULL) == -1, "no clock");
	}
	tam_actions_free(set);
}

/* A user's replace takes a key from a later built-in entry, when the user's
 * entry merges with an earlier one. */
static void test_replace_order(void)
{
	static const char base[] =
		"version 1\nbind app.list Delete delete\nbind app.list s sort\n";
	static const char user[] =
		"version 1\nbind app.list s delete replace\n";
	struct tam_action_source s[2] = {
		{TAM_ACTION_LAYER_SYSTEM, "00-builtin-app.actions", base,
		 sizeof(base) - 1},
		{TAM_ACTION_LAYER_USER, "actions", user, sizeof(user) - 1},
	};
	tam_actions_t *set = NULL;
	struct tam_action_key key;

	CHECK(tam_actions_load_sources(s, 2, &set, NULL) == 0, "replace loads");
	CHECK(tam_actions_parse_key("s", &key) == 0, "key");
	const struct tam_action_entry *e =
		tam_actions_lookup_chord(set, "app.list", &key);
	CHECK(e != NULL && strcmp(e->id, "app.list.delete") == 0,
	      "the key moved");
	tam_actions_free(set);
}

int main(void)
{
	test_kb07_fixtures();
	test_tam_macro_key_parity();
	test_lookups();
	test_writer();
	test_writer_comments();
	test_hostile_and_bounds();
	test_compose_adapter();
	test_tokens();
	test_templates();
	test_replace_order();

	printf("test_actions: %d passed, %d failed\n", g_pass, g_fail);
	return g_fail == 0 ? 0 : 1;
}
