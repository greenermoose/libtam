/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Preservation-first single-entry writer for Tamlinux keyboard action files.
 * Changes only the target `action <id> ... end` block, preserving all other
 * bytes (comments, blank lines, order, other entries) and unknown extension
 * fields (`x-*` or newer minor-version lines) inside the edited block. */
#include "tam_actions_internal.h"
#include "tam.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

struct strbuf {
	char *data;
	size_t len;
	size_t cap;
};

static int sb_append_mem(struct strbuf *sb, const char *s, size_t n)
{
	if (n == 0)
		return 0;
	if (sb->len + n + 1 > sb->cap) {
		size_t ncap = sb->cap == 0 ? 256 : sb->cap * 2;
		while (ncap < sb->len + n + 1)
			ncap *= 2;
		char *nd = realloc(sb->data, ncap);
		if (nd == NULL) {
			errno = ENOMEM;
			return -1;
		}
		sb->data = nd;
		sb->cap = ncap;
	}
	memcpy(sb->data + sb->len, s, n);
	sb->len += n;
	sb->data[sb->len] = '\0';
	return 0;
}

static int sb_append(struct strbuf *sb, const char *s)
{
	return sb_append_mem(sb, s, strlen(s));
}

/* A comment or blank line of the edited block, kept above the field line it
 * preceded: the `ord`th line (from 0) starting with `kw`. */
struct note {
	char kw[12];
	unsigned ord;
	size_t off;	/* in notes.text */
	size_t len;
	bool done;
};

struct notes {
	struct strbuf text;
	struct note *items;
	size_t count;
};

static void notes_reset(struct notes *n)
{
	n->text.len = 0;
	n->count = 0;
}

static void notes_free(struct notes *n)
{
	free(n->text.data);
	free(n->items);
}

static int notes_add(struct notes *n, const char *kw, size_t kwlen,
	unsigned ord, const char *s, size_t len)
{
	struct note *items = realloc(n->items, (n->count + 1) * sizeof(*items));
	struct note *it;
	if (items == NULL) {
		errno = ENOMEM;
		return -1;
	}
	n->items = items;
	it = &items[n->count];
	memset(it, 0, sizeof(*it));
	memcpy(it->kw, kw, kwlen < sizeof(it->kw) ? kwlen : sizeof(it->kw) - 1);
	it->ord = ord;
	it->off = n->text.len;
	it->len = len;
	if (sb_append_mem(&n->text, s, len) != 0)
		return -1;
	n->count++;
	return 0;
}

/* Append the notes for one field line, or every remaining note if kw is NULL. */
static int notes_emit(struct notes *n, struct strbuf *out, const char *kw,
	unsigned ord)
{
	size_t i;
	for (i = 0; n != NULL && i < n->count; i++) {
		struct note *it = &n->items[i];
		if (it->done || (kw != NULL &&
		    (strcmp(it->kw, kw) != 0 || it->ord != ord)))
			continue;
		if (sb_append_mem(out, n->text.data + it->off, it->len) != 0)
			return -1;
		it->done = true;
	}
	return 0;
}

static bool is_hspace(char c)
{
	return c == ' ' || c == '\t';
}

static bool is_known_field(const char *kw, size_t len)
{
	static const char *const known[] = {
		"title", "context", "chord", "sequence", "compose", "token",
		"text", "template", "command", "forward", "disabled", "end"
	};
	size_t i;
	for (i = 0; i < sizeof(known) / sizeof(known[0]); i++) {
		if (strlen(known[i]) == len && memcmp(kw, known[i], len) == 0)
			return true;
	}
	return false;
}

/* Locate the byte range [start_out, end_out) of `action <id> ... end` in src,
 * respecting heredocs so `end` inside a heredoc is never misidentified.
 * Also collects unknown/extension lines inside that block into `preserved`,
 * and its comment and blank lines into `notes`. */
static bool find_action_block(const char *src, size_t src_len, const char *id,
	size_t *start_out, size_t *end_out, struct strbuf *preserved,
	struct notes *notes)
{
	const char *p = src;
	const char *end = src + src_len;
	size_t id_len = strlen(id);
	bool in_action = false;
	bool is_target = false;
	bool in_heredoc = false;
	char marker[65];
	size_t marker_len = 0;
	size_t block_start = 0;
	const char *pending = NULL;	/* first comment not yet anchored */
	const char *seen[64];
	size_t seen_len[64];
	size_t nseen = 0;

	while (p < end) {
		const char *lstart = p;
		const char *nl = memchr(p, '\n', (size_t)(end - p));
		const char *lend = nl != NULL ? nl : end;
		const char *next_p = nl != NULL ? nl + 1 : end;
		const char *c = lstart;
		const char *trim_end = lend;

		if (trim_end > lstart && trim_end[-1] == '\r')
			trim_end--;

		if (in_heredoc) {
			size_t llen = (size_t)(trim_end - lstart);
			if (llen == marker_len && memcmp(lstart, marker, llen) == 0)
				in_heredoc = false;
			p = next_p;
			continue;
		}

		while (c < trim_end && is_hspace(*c))
			c++;

		if (c >= trim_end || *c == '#') {
			if (in_action && is_target && pending == NULL)
				pending = lstart;
			p = next_p;
			continue;
		}

		const char *kw = c;
		while (c < trim_end && !is_hspace(*c))
			c++;
		size_t kwlen = (size_t)(c - kw);

		if (!in_action) {
			if (kwlen == 6 && memcmp(kw, "action", 6) == 0) {
				while (c < trim_end && is_hspace(*c))
					c++;
				const char *idw = c;
				while (c < trim_end && !is_hspace(*c))
					c++;
				size_t idwlen = (size_t)(c - idw);
				in_action = true;
				is_target = (idwlen == id_len && memcmp(idw, id, id_len) == 0);
				if (is_target) {
					block_start = (size_t)(lstart - src);
					if (preserved != NULL)
						preserved->len = 0;
					if (notes != NULL)
						notes_reset(notes);
					pending = NULL;
					nseen = 0;
				}
			}
		} else {
			if (is_target && pending != NULL) {
				size_t plen = (size_t)(lstart - pending);
				unsigned ord = 0;
				size_t i;
				for (i = 0; i < nseen; i++) {
					if (seen_len[i] == kwlen &&
					    memcmp(seen[i], kw, kwlen) == 0)
						ord++;
				}
				/* Above an extension line, travel with it. */
				if (!is_known_field(kw, kwlen)) {
					if (preserved != NULL &&
					    sb_append_mem(preserved, pending, plen) != 0)
						return false;
				} else if (notes != NULL &&
				    notes_add(notes, kw, kwlen, ord, pending, plen) != 0) {
					return false;
				}
				pending = NULL;
			}
			if (is_target && nseen < sizeof(seen) / sizeof(seen[0])) {
				seen[nseen] = kw;
				seen_len[nseen++] = kwlen;
			}
			if (kwlen == 3 && memcmp(kw, "end", 3) == 0) {
				if (is_target) {
					*start_out = block_start;
					*end_out = (size_t)(next_p - src);
					return true;
				}
				in_action = false;
				is_target = false;
			} else if ((kwlen == 4 && memcmp(kw, "text", 4) == 0) ||
			           (kwlen == 8 && memcmp(kw, "template", 8) == 0)) {
				while (c < trim_end && is_hspace(*c))
					c++;
				if (trim_end - c >= 2 && c[0] == '<' && c[1] == '<') {
					const char *ms = c + 2;
					const char *me = trim_end;
					while (me > ms && is_hspace(me[-1]))
						me--;
					size_t ml = (size_t)(me - ms);
					if (ml > 0 && ml < sizeof(marker)) {
						memcpy(marker, ms, ml);
						marker[ml] = '\0';
						marker_len = ml;
						in_heredoc = true;
					}
				}
			} else if (is_target && preserved != NULL && !is_known_field(kw, kwlen)) {
				/* Preserve unknown / extension field line verbatim */
				if (sb_append_mem(preserved, lstart, (size_t)(next_p - lstart)) != 0)
					return false;
				if (nl == NULL) {
					if (sb_append(preserved, "\n") != 0)
						return false;
				}
			}
		}

		p = next_p;
	}
	return false;
}

static bool body_contains_marker_line(const char *body, size_t len,
	const char *marker)
{
	size_t mlen = strlen(marker);
	const char *p = body;
	const char *end = body + len;

	while (p <= end) {
		const char *nl = memchr(p, '\n', (size_t)(end - p));
		const char *lend = nl != NULL ? nl : end;
		if ((size_t)(lend - p) == mlen && memcmp(p, marker, mlen) == 0)
			return true;
		if (nl == NULL)
			break;
		p = nl + 1;
	}
	return false;
}

static void choose_heredoc_marker(const char *body, size_t len,
	char out[32])
{
	unsigned int n;
	if (!body_contains_marker_line(body, len, "END")) {
		snprintf(out, 32, "END");
		return;
	}
	for (n = 1; n < 100000u; n++) {
		snprintf(out, 32, "END_%u", n);
		if (!body_contains_marker_line(body, len, out))
			return;
	}
	snprintf(out, 32, "END_EOF");
}

static int append_command_arg(struct strbuf *sb, const char *arg)
{
	bool need_quote = false;
	const char *p;

	if (arg[0] == '\0')
		need_quote = true;
	for (p = arg; *p != '\0'; p++) {
		if (*p == ' ' || *p == '\t' || *p == '"' || *p == '\\') {
			need_quote = true;
			break;
		}
	}
	if (!need_quote)
		return sb_append(sb, arg);

	if (sb_append(sb, "\"") != 0)
		return -1;
	for (p = arg; *p != '\0'; p++) {
		if (*p == '"' || *p == '\\') {
			if (sb_append(sb, "\\") != 0)
				return -1;
		}
		if (sb_append_mem(sb, p, 1) != 0)
			return -1;
	}
	return sb_append(sb, "\"");
}

static int format_action_block(const struct tam_action_write_spec *spec,
	const struct strbuf *preserved, struct notes *notes,
	struct strbuf *out)
{
	size_t i;
	unsigned kinds[4] = {0};

	if (spec == NULL || spec->id == NULL || spec->context == NULL) {
		errno = EINVAL;
		return -1;
	}

	if (sb_append(out, "action ") != 0 ||
	    sb_append(out, spec->id) != 0 ||
	    (spec->replace && sb_append(out, " replace") != 0) ||
	    sb_append(out, "\n") != 0)
		return -1;

	if (spec->title != NULL && spec->title[0] != '\0') {
		if (notes_emit(notes, out, "title", 0) != 0 ||
		    sb_append(out, "  title ") != 0 ||
		    sb_append(out, spec->title) != 0 ||
		    sb_append(out, "\n") != 0)
			return -1;
	}

	if (notes_emit(notes, out, "context", 0) != 0 ||
	    sb_append(out, "  context ") != 0 ||
	    sb_append(out, spec->context) != 0 ||
	    sb_append(out, "\n") != 0)
		return -1;

	for (i = 0; i < spec->trigger_count; i++) {
		const struct tam_action_write_trigger *t = &spec->triggers[i];
		const char *kw = NULL;
		if (t->spec == NULL) {
			errno = EINVAL;
			return -1;
		}
		switch (t->kind) {
		case TAM_ACTION_TRIGGER_CHORD:    kw = "chord";    break;
		case TAM_ACTION_TRIGGER_SEQUENCE: kw = "sequence"; break;
		case TAM_ACTION_TRIGGER_COMPOSE:  kw = "compose";  break;
		case TAM_ACTION_TRIGGER_TOKEN:    kw = "token";    break;
		default:
			errno = EINVAL;
			return -1;
		}
		if (notes_emit(notes, out, kw, kinds[t->kind]++) != 0 ||
		    sb_append(out, "  ") != 0 ||
		    sb_append(out, kw) != 0 ||
		    sb_append(out, " ") != 0 ||
		    sb_append(out, t->spec) != 0 ||
		    (t->replace && sb_append(out, " replace") != 0) ||
		    sb_append(out, "\n") != 0)
			return -1;
	}

	if (spec->kind == TAM_ACTION_TEXT || spec->kind == TAM_ACTION_TEMPLATE) {
		const char *kw = spec->kind == TAM_ACTION_TEMPLATE ? "template" : "text";
		const char *body = spec->text;
		size_t blen;
		bool use_heredoc = false;

		if (body == NULL) {
			errno = EINVAL;
			return -1;
		}
		blen = spec->text_len > 0 ? spec->text_len : strlen(body);
		if (blen == 0) {
			errno = EINVAL;
			return -1;
		}
		if (notes_emit(notes, out, kw, 0) != 0)
			return -1;
		if (memchr(body, '\n', blen) != NULL ||
		    memchr(body, '\r', blen) != NULL ||
		    is_hspace(body[0]) || is_hspace(body[blen - 1]) ||
		    (blen >= 2 && body[0] == '<' && body[1] == '<'))
			use_heredoc = true;

		if (use_heredoc) {
			char marker[32];
			choose_heredoc_marker(body, blen, marker);
			if (sb_append(out, "  ") != 0 ||
			    sb_append(out, kw) != 0 ||
			    sb_append(out, " <<") != 0 ||
			    sb_append(out, marker) != 0 ||
			    sb_append(out, "\n") != 0 ||
			    sb_append_mem(out, body, blen) != 0 ||
			    sb_append(out, "\n") != 0 ||
			    sb_append(out, marker) != 0 ||
			    sb_append(out, "\n") != 0)
				return -1;
		} else {
			if (sb_append(out, "  ") != 0 ||
			    sb_append(out, kw) != 0 ||
			    sb_append(out, " ") != 0 ||
			    sb_append_mem(out, body, blen) != 0 ||
			    sb_append(out, "\n") != 0)
				return -1;
		}
	} else if (spec->kind == TAM_ACTION_COMMAND) {
		if (spec->argv == NULL || spec->argc == 0) {
			errno = EINVAL;
			return -1;
		}
		if (notes_emit(notes, out, "command", 0) != 0 ||
		    sb_append(out, "  command") != 0)
			return -1;
		for (i = 0; i < spec->argc; i++) {
			if (spec->argv[i] == NULL ||
			    sb_append(out, " ") != 0 ||
			    append_command_arg(out, spec->argv[i]) != 0)
				return -1;
		}
		if (sb_append(out, "\n") != 0)
			return -1;
	} else if (spec->kind == TAM_ACTION_FORWARD) {
		if (spec->forward == NULL || spec->forward[0] == '\0') {
			errno = EINVAL;
			return -1;
		}
		if (notes_emit(notes, out, "forward", 0) != 0 ||
		    sb_append(out, "  forward ") != 0 ||
		    sb_append(out, spec->forward) != 0 ||
		    sb_append(out, "\n") != 0)
			return -1;
	} else {
		errno = EINVAL;
		return -1;
	}

	if (spec->disabled) {
		if (notes_emit(notes, out, "disabled", 0) != 0 ||
		    sb_append(out, "  disabled\n") != 0)
			return -1;
	}

	if (preserved != NULL && preserved->len > 0) {
		if (sb_append_mem(out, preserved->data, preserved->len) != 0)
			return -1;
	}

	/* Above `end`, or above a field the new block no longer has. */
	if (notes_emit(notes, out, NULL, 0) != 0)
		return -1;

	return sb_append(out, "end\n");
}

int tam_actions_write_entry_buf(const char *src, size_t src_len,
	const struct tam_action_write_spec *spec,
	char **out_buf, size_t *out_len)
{
	struct strbuf preserved;
	struct notes notes;
	struct strbuf block;
	struct strbuf result;
	size_t bstart = 0;
	size_t bend = 0;
	bool found = false;

	memset(&preserved, 0, sizeof(preserved));
	memset(&notes, 0, sizeof(notes));
	memset(&block, 0, sizeof(block));
	memset(&result, 0, sizeof(result));

	if (spec == NULL || spec->id == NULL || out_buf == NULL) {
		errno = EINVAL;
		return -1;
	}

	if (src != NULL && src_len > 0)
		found = find_action_block(src, src_len, spec->id,
			&bstart, &bend, &preserved, &notes);

	if (format_action_block(spec, &preserved, &notes, &block) != 0)
		goto fail;

	if (src == NULL || src_len == 0) {
		if (sb_append(&result, "version 1\n\n") != 0 ||
		    sb_append_mem(&result, block.data, block.len) != 0)
			goto fail;
	} else if (found) {
		if (sb_append_mem(&result, src, bstart) != 0 ||
		    sb_append_mem(&result, block.data, block.len) != 0 ||
		    sb_append_mem(&result, src + bend, src_len - bend) != 0)
			goto fail;
	} else {
		if (sb_append_mem(&result, src, src_len) != 0)
			goto fail;
		if (result.len > 0 && result.data[result.len - 1] != '\n') {
			if (sb_append(&result, "\n") != 0)
				goto fail;
		}
		if (result.len > 1 && result.data[result.len - 2] != '\n') {
			if (sb_append(&result, "\n") != 0)
				goto fail;
		}
		if (sb_append_mem(&result, block.data, block.len) != 0)
			goto fail;
	}

	free(preserved.data);
	notes_free(&notes);
	free(block.data);
	*out_buf = result.data;
	if (out_len != NULL)
		*out_len = result.len;
	return 0;

fail:
	free(preserved.data);
	notes_free(&notes);
	free(block.data);
	free(result.data);
	return -1;
}

int tam_actions_remove_entry_buf(const char *src, size_t src_len,
	const char *id, char **out_buf, size_t *out_len)
{
	size_t bstart = 0;
	size_t bend = 0;
	struct strbuf result;

	memset(&result, 0, sizeof(result));

	if (id == NULL || out_buf == NULL) {
		errno = EINVAL;
		return -1;
	}

	if (src == NULL || src_len == 0 ||
	    !find_action_block(src, src_len, id, &bstart, &bend, NULL, NULL)) {
		if (src != NULL && src_len > 0) {
			if (sb_append_mem(&result, src, src_len) != 0)
				goto fail;
		} else {
			result.data = calloc(1, 1);
			if (result.data == NULL) {
				errno = ENOMEM;
				goto fail;
			}
		}
		*out_buf = result.data;
		if (out_len != NULL)
			*out_len = result.len;
		return 0;
	}

	if (sb_append_mem(&result, src, bstart) != 0 ||
	    sb_append_mem(&result, src + bend, src_len - bend) != 0)
		goto fail;

	if (result.data == NULL) {
		result.data = calloc(1, 1);
		if (result.data == NULL) {
			errno = ENOMEM;
			goto fail;
		}
	}

	*out_buf = result.data;
	if (out_len != NULL)
		*out_len = result.len;
	return 0;

fail:
	free(result.data);
	return -1;
}

static int read_existing_file(const char *path, char **buf_out, size_t *len_out)
{
	int fd = open(path, O_RDONLY | O_CLOEXEC);
	size_t cap = 4096;
	size_t len = 0;
	char *buf = NULL;

	if (fd < 0) {
		if (errno == ENOENT) {
			*buf_out = NULL;
			*len_out = 0;
			return 0;
		}
		return -1;
	}

	buf = malloc(cap);
	if (buf == NULL) {
		close(fd);
		errno = ENOMEM;
		return -1;
	}
	for (;;) {
		if (len == cap) {
			if (cap >= TAM_ACTIONS_MAX_FILE_SIZE) {
				free(buf);
				close(fd);
				errno = EFBIG;
				return -1;
			}
			size_t ncap = cap * 2;
			if (ncap > TAM_ACTIONS_MAX_FILE_SIZE)
				ncap = TAM_ACTIONS_MAX_FILE_SIZE;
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
	*buf_out = buf;
	*len_out = len;
	return 0;
}

static int validate_and_atomic_write(const char *path,
	const char *buf, size_t len, struct tam_action_diag_list *diags)
{
	struct tam_action_source src;
	tam_actions_t *validated = NULL;

	memset(&src, 0, sizeof(src));
	src.layer = TAM_ACTION_LAYER_USER;
	src.path = path;
	src.data = buf;
	src.len = len;

	if (tam_actions_load_sources(&src, 1, &validated, diags) != 0)
		return -1;
	tam_actions_free(validated);

	if (tam_fs_write_atomic(path, buf, len, TAM_FS_KEEP_MODE, 0644) < 0)
		return -1;
	return 0;
}

int tam_actions_write_entry_file(const char *path,
	const struct tam_action_write_spec *spec,
	struct tam_action_diag_list *diags)
{
	char *orig = NULL;
	size_t orig_len = 0;
	char *edited = NULL;
	size_t edited_len = 0;
	int rc = -1;

	if (path == NULL || spec == NULL) {
		errno = EINVAL;
		return -1;
	}
	if (read_existing_file(path, &orig, &orig_len) != 0)
		return -1;
	if (tam_actions_write_entry_buf(orig, orig_len, spec,
	    &edited, &edited_len) != 0)
		goto cleanup;
	rc = validate_and_atomic_write(path, edited, edited_len, diags);

cleanup:
	free(orig);
	free(edited);
	return rc;
}

int tam_actions_remove_entry_file(const char *path, const char *id,
	struct tam_action_diag_list *diags)
{
	char *orig = NULL;
	size_t orig_len = 0;
	char *edited = NULL;
	size_t edited_len = 0;
	int rc = -1;

	if (path == NULL || id == NULL) {
		errno = EINVAL;
		return -1;
	}
	if (read_existing_file(path, &orig, &orig_len) != 0)
		return -1;
	if (tam_actions_remove_entry_buf(orig, orig_len, id,
	    &edited, &edited_len) != 0)
		goto cleanup;
	rc = validate_and_atomic_write(path, edited, edited_len, diags);

cleanup:
	free(orig);
	free(edited);
	return rc;
}
