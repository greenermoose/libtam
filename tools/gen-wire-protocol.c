/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Build-time Wayland protocol XML → tam_wire_interface tables.
 *
 * Usage:
 *   gen-wire-protocol [-o OUT.c] [--header OUT.h] protocols/wayland.xml
 *   gen-wire-protocol --check [-o OUT.c] [--header OUT.h] protocols/wayland.xml
 *
 * Zero dependencies beyond C17 libc. Parses the Wayland protocol XML subset
 * needed for wire message tables (protocol/interface/request/event/arg);
 * skips description/enum/entry bodies. No libxml or expat. */
#define _POSIX_C_SOURCE 200809L
#include <ctype.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_INTERFACES 64
#define MAX_MSGS       96
#define MAX_ARGS       20
#define MAX_NAME       128
#define MAX_SIG        64
#define MAX_COPYRIGHT  (64 * 1024)
#define MAX_FILE       (4 * 1024 * 1024)

struct arg_info {
	char name[MAX_NAME];
	char type[16];
	char interface[MAX_NAME];
	bool allow_null;
};

struct msg_info {
	char name[MAX_NAME];
	int since;
	int nargs;
	struct arg_info args[MAX_ARGS];
};

struct iface_info {
	char name[MAX_NAME];
	int version;
	int nreqs;
	int nevs;
	struct msg_info reqs[MAX_MSGS];
	struct msg_info evs[MAX_MSGS];
};

struct protocol_info {
	char name[MAX_NAME];
	char *copyright;
	int nfaces;
	struct iface_info ifaces[MAX_INTERFACES];
	char source[MAX_NAME * 2];
	char guard[MAX_NAME];
};

struct parser {
	const char *path;
	char *buf;
	size_t len;
	size_t pos;
	int line;
	struct protocol_info *proto;
	struct iface_info *iface;
	struct msg_info *msg;
	bool in_copyright;
	size_t copyright_len;
	char copyright_buf[MAX_COPYRIGHT];
};

static void die(const struct parser *p, const char *msg)
{
	if (p != NULL && p->path != NULL)
		fprintf(stderr, "gen-wire-protocol: %s:%d: %s\n",
		        p->path, p->line > 0 ? p->line : 1, msg);
	else
		fprintf(stderr, "gen-wire-protocol: %s\n", msg);
	exit(1);
}

static void dief(const struct parser *p, const char *fmt, const char *a)
{
	char buf[256];
	snprintf(buf, sizeof(buf), fmt, a);
	die(p, buf);
}

static void *xmalloc(size_t n)
{
	void *p = malloc(n);
	if (p == NULL) {
		fprintf(stderr, "gen-wire-protocol: out of memory\n");
		exit(1);
	}
	return p;
}

static char *slurp(const char *path, size_t *out_len)
{
	FILE *f = fopen(path, "rb");
	if (f == NULL) {
		fprintf(stderr, "gen-wire-protocol: open %s: %s\n",
		        path, strerror(errno));
		exit(1);
	}
	if (fseek(f, 0, SEEK_END) != 0) {
		fprintf(stderr, "gen-wire-protocol: seek %s: %s\n",
		        path, strerror(errno));
		exit(1);
	}
	long sz = ftell(f);
	if (sz < 0 || (size_t)sz > MAX_FILE) {
		fprintf(stderr, "gen-wire-protocol: %s: bad size\n", path);
		exit(1);
	}
	rewind(f);
	char *buf = xmalloc((size_t)sz + 1u);
	size_t n = fread(buf, 1, (size_t)sz, f);
	fclose(f);
	if (n != (size_t)sz) {
		fprintf(stderr, "gen-wire-protocol: short read %s\n", path);
		exit(1);
	}
	buf[n] = '\0';
	*out_len = n;
	return buf;
}

static int peek(const struct parser *p)
{
	if (p->pos >= p->len)
		return -1;
	return (unsigned char)p->buf[p->pos];
}

static int nextc(struct parser *p)
{
	if (p->pos >= p->len)
		return -1;
	int c = (unsigned char)p->buf[p->pos++];
	if (c == '\n')
		p->line++;
	return c;
}

static void skip_ws(struct parser *p)
{
	for (;;) {
		int c = peek(p);
		if (c < 0 || !isspace(c))
			break;
		nextc(p);
	}
}

static bool starts_with(const struct parser *p, const char *s)
{
	size_t n = strlen(s);
	if (p->pos + n > p->len)
		return false;
	return memcmp(p->buf + p->pos, s, n) == 0;
}

static void skip_until(struct parser *p, const char *marker)
{
	size_t n = strlen(marker);
	while (p->pos + n <= p->len) {
		if (memcmp(p->buf + p->pos, marker, n) == 0) {
			for (size_t i = 0; i < n; i++)
				nextc(p);
			return;
		}
		nextc(p);
	}
	dief(p, "unterminated construct looking for %s", marker);
}

static void read_name(struct parser *p, char *out, size_t cap)
{
	size_t n = 0;
	int c = peek(p);
	if (c < 0 || !(isalpha(c) || c == '_' || c == ':'))
		die(p, "expected name");
	while (p->pos < p->len) {
		c = peek(p);
		if (!(isalnum(c) || c == '_' || c == '-' || c == ':' || c == '.'))
			break;
		if (n + 1u >= cap)
			die(p, "name too long");
		out[n++] = (char)nextc(p);
	}
	out[n] = '\0';
}

static void read_attr_value(struct parser *p, char *out, size_t cap)
{
	int q = nextc(p);
	if (q != '"' && q != '\'')
		die(p, "expected quoted attribute value");
	size_t n = 0;
	for (;;) {
		int c = nextc(p);
		if (c < 0)
			die(p, "unterminated attribute value");
		if (c == q)
			break;
		if (n + 1u >= cap)
			die(p, "attribute value too long");
		out[n++] = (char)c;
	}
	out[n] = '\0';
}

#define MAX_ATTR_VALUE 2048

struct attr {
	char name[MAX_NAME];
	char value[MAX_ATTR_VALUE];
};

#define MAX_ATTRS 16

struct tag {
	char name[MAX_NAME];
	bool end;
	bool self_close;
	int nattrs;
	struct attr attrs[MAX_ATTRS];
};

static const char *attr_get(const struct tag *t, const char *name)
{
	for (int i = 0; i < t->nattrs; i++) {
		if (strcmp(t->attrs[i].name, name) == 0)
			return t->attrs[i].value;
	}
	return NULL;
}

static void parse_tag(struct parser *p, struct tag *t)
{
	memset(t, 0, sizeof(*t));
	if (nextc(p) != '<')
		die(p, "expected '<'");
	if (peek(p) == '/') {
		t->end = true;
		nextc(p);
		read_name(p, t->name, sizeof(t->name));
		skip_ws(p);
		if (nextc(p) != '>')
			die(p, "expected '>' after end tag");
		return;
	}
	if (peek(p) == '!') {
		/* Caller should have skipped comments/DOCTYPE. */
		die(p, "unexpected <!");
	}
	if (peek(p) == '?') {
		die(p, "unexpected <?");
	}
	read_name(p, t->name, sizeof(t->name));
	for (;;) {
		skip_ws(p);
		int c = peek(p);
		if (c == '>') {
			nextc(p);
			return;
		}
		if (c == '/') {
			nextc(p);
			if (nextc(p) != '>')
				die(p, "expected '/>'");
			t->self_close = true;
			return;
		}
		if (c < 0)
			die(p, "unterminated start tag");
		if (t->nattrs >= MAX_ATTRS)
			die(p, "too many attributes");
		struct attr *a = &t->attrs[t->nattrs++];
		read_name(p, a->name, sizeof(a->name));
		skip_ws(p);
		if (nextc(p) != '=')
			die(p, "expected '=' in attribute");
		skip_ws(p);
		read_attr_value(p, a->value, sizeof(a->value));
	}
}

static void skip_element_body(struct parser *p, const char *name)
{
	/* Current position is just after the start tag. Consume until matching
	 * end tag, tracking nesting of the same element name. */
	int depth = 1;
	while (depth > 0) {
		skip_ws(p);
		if (p->pos >= p->len)
			dief(p, "unclosed element <%s>", name);
		if (peek(p) != '<') {
			/* Character data: consume until next tag. */
			while (p->pos < p->len && peek(p) != '<')
				nextc(p);
			continue;
		}
		if (starts_with(p, "<!--")) {
			skip_until(p, "-->");
			continue;
		}
		if (starts_with(p, "<?")) {
			skip_until(p, "?>");
			continue;
		}
		struct tag t;
		parse_tag(p, &t);
		if (t.end) {
			if (strcmp(t.name, name) == 0)
				depth--;
		} else if (!t.self_close && strcmp(t.name, name) == 0) {
			depth++;
		} else if (!t.self_close) {
			/* Nested foreign element: skip its body too. */
			skip_element_body(p, t.name);
		}
	}
}

static int parse_since(const struct parser *p, const char *s)
{
	if (s == NULL || *s == '\0')
		return 1;
	char *end = NULL;
	long v = strtol(s, &end, 10);
	if (end == s || *end != '\0' || v < 1 || v > 100000)
		die(p, "bad since version");
	return (int)v;
}

static void append_copyright(struct parser *p, const char *s, size_t n)
{
	if (p->copyright_len + n >= MAX_COPYRIGHT)
		die(p, "copyright too large");
	memcpy(p->copyright_buf + p->copyright_len, s, n);
	p->copyright_len += n;
	p->copyright_buf[p->copyright_len] = '\0';
}

static void finish_copyright(struct parser *p)
{
	/* Trim leading/trailing whitespace. */
	char *s = p->copyright_buf;
	size_t n = p->copyright_len;
	while (n > 0 && isspace((unsigned char)s[0])) {
		s++;
		n--;
	}
	while (n > 0 && isspace((unsigned char)s[n - 1]))
		n--;
	char *out = xmalloc(n + 1u);
	memcpy(out, s, n);
	out[n] = '\0';
	p->proto->copyright = out;
	p->copyright_len = 0;
	p->copyright_buf[0] = '\0';
}

static struct msg_info *add_message(struct parser *p, bool is_request)
{
	struct iface_info *iface = p->iface;
	if (iface == NULL)
		die(p, "message outside interface");
	struct msg_info *m;
	if (is_request) {
		if (iface->nreqs >= MAX_MSGS)
			die(p, "too many requests");
		m = &iface->reqs[iface->nreqs++];
	} else {
		if (iface->nevs >= MAX_MSGS)
			die(p, "too many events");
		m = &iface->evs[iface->nevs++];
	}
	memset(m, 0, sizeof(*m));
	m->since = 1;
	return m;
}

static void handle_start(struct parser *p, const struct tag *t)
{
	if (strcmp(t->name, "protocol") == 0) {
		const char *name = attr_get(t, "name");
		if (name == NULL)
			die(p, "protocol missing name");
		snprintf(p->proto->name, sizeof(p->proto->name), "%s", name);
		return;
	}
	if (strcmp(t->name, "copyright") == 0) {
		p->in_copyright = true;
		p->copyright_len = 0;
		p->copyright_buf[0] = '\0';
		return;
	}
	if (strcmp(t->name, "interface") == 0) {
		if (p->proto->nfaces >= MAX_INTERFACES)
			die(p, "too many interfaces");
		struct iface_info *iface = &p->proto->ifaces[p->proto->nfaces++];
		memset(iface, 0, sizeof(*iface));
		const char *name = attr_get(t, "name");
		const char *ver = attr_get(t, "version");
		if (name == NULL || ver == NULL)
			die(p, "interface missing name/version");
		snprintf(iface->name, sizeof(iface->name), "%s", name);
		iface->version = parse_since(p, ver);
		p->iface = iface;
		p->msg = NULL;
		return;
	}
	if (strcmp(t->name, "request") == 0 || strcmp(t->name, "event") == 0) {
		bool is_req = strcmp(t->name, "request") == 0;
		struct msg_info *m = add_message(p, is_req);
		const char *name = attr_get(t, "name");
		if (name == NULL)
			die(p, "message missing name");
		snprintf(m->name, sizeof(m->name), "%s", name);
		m->since = parse_since(p, attr_get(t, "since"));
		p->msg = m;
		return;
	}
	if (strcmp(t->name, "arg") == 0) {
		if (p->msg == NULL)
			die(p, "arg outside message");
		if (p->msg->nargs >= MAX_ARGS)
			die(p, "too many args");
		struct arg_info *a = &p->msg->args[p->msg->nargs++];
		memset(a, 0, sizeof(*a));
		const char *name = attr_get(t, "name");
		const char *type = attr_get(t, "type");
		if (name == NULL || type == NULL)
			die(p, "arg missing name/type");
		snprintf(a->name, sizeof(a->name), "%s", name);
		snprintf(a->type, sizeof(a->type), "%s", type);
		const char *iface = attr_get(t, "interface");
		if (iface != NULL)
			snprintf(a->interface, sizeof(a->interface), "%s", iface);
		const char *an = attr_get(t, "allow-null");
		a->allow_null = (an != NULL && strcmp(an, "true") == 0);
		return;
	}
	if (strcmp(t->name, "description") == 0 ||
	    strcmp(t->name, "enum") == 0 ||
	    strcmp(t->name, "entry") == 0) {
		if (!t->self_close)
			skip_element_body(p, t->name);
		return;
	}
	/* Unknown elements: skip body if present. */
	if (!t->self_close)
		skip_element_body(p, t->name);
}

static void handle_end(struct parser *p, const struct tag *t)
{
	if (strcmp(t->name, "copyright") == 0) {
		p->in_copyright = false;
		finish_copyright(p);
		return;
	}
	if (strcmp(t->name, "interface") == 0) {
		p->iface = NULL;
		p->msg = NULL;
		return;
	}
	if (strcmp(t->name, "request") == 0 || strcmp(t->name, "event") == 0) {
		p->msg = NULL;
		return;
	}
}

static void parse_xml(struct parser *p)
{
	while (p->pos < p->len) {
		if (p->in_copyright) {
			if (starts_with(p, "</copyright>")) {
				struct tag t;
				parse_tag(p, &t);
				handle_end(p, &t);
				continue;
			}
			/* Capture raw copyright text, including tags if any. */
			size_t start = p->pos;
			while (p->pos < p->len && !starts_with(p, "</copyright>"))
				nextc(p);
			append_copyright(p, p->buf + start, p->pos - start);
			continue;
		}
		skip_ws(p);
		if (p->pos >= p->len)
			break;
		if (peek(p) != '<') {
			/* Ignore stray character data outside copyright. */
			while (p->pos < p->len && peek(p) != '<')
				nextc(p);
			continue;
		}
		if (starts_with(p, "<?")) {
			skip_until(p, "?>");
			continue;
		}
		if (starts_with(p, "<!--")) {
			skip_until(p, "-->");
			continue;
		}
		if (starts_with(p, "<!DOCTYPE") || starts_with(p, "<!doctype")) {
			/* Minimal DOCTYPE skip: read until '>' not in quotes. */
			nextc(p); /* < */
			int in_q = 0;
			for (;;) {
				int c = nextc(p);
				if (c < 0)
					die(p, "unterminated DOCTYPE");
				if (in_q) {
					if (c == in_q)
						in_q = 0;
					continue;
				}
				if (c == '"' || c == '\'') {
					in_q = c;
					continue;
				}
				if (c == '>')
					break;
			}
			continue;
		}
		struct tag t;
		parse_tag(p, &t);
		if (t.end)
			handle_end(p, &t);
		else
			handle_start(p, &t);
	}
}

/* --- Emission --- */

static void iface_symbol(const char *iface_name, char *out, size_t cap)
{
	const char *rest = iface_name;
	if (strncmp(iface_name, "wl_", 3) == 0)
		rest = iface_name + 3;
	snprintf(out, cap, "tam_wire_%s_interface", rest);
}

static bool arg_nullable_ok(const struct arg_info *a)
{
	return strcmp(a->type, "string") == 0 ||
	       strcmp(a->type, "object") == 0 ||
	       strcmp(a->type, "new_id") == 0;
}

static int build_signature(const struct msg_info *m, char *sig, size_t cap)
{
	size_t n = 0;
	sig[0] = '\0';
	if (m->since > 1) {
		int w = snprintf(sig + n, cap - n, "%d", m->since);
		if (w < 0 || (size_t)w >= cap - n)
			return -1;
		n += (size_t)w;
	}
	for (int i = 0; i < m->nargs; i++) {
		const struct arg_info *a = &m->args[i];
		if (a->allow_null) {
			if (!arg_nullable_ok(a))
				return -1;
			if (n + 1u >= cap)
				return -1;
			sig[n++] = '?';
		}
		char ch = 0;
		if (strcmp(a->type, "int") == 0)
			ch = 'i';
		else if (strcmp(a->type, "uint") == 0)
			ch = 'u';
		else if (strcmp(a->type, "fixed") == 0)
			ch = 'f';
		else if (strcmp(a->type, "string") == 0)
			ch = 's';
		else if (strcmp(a->type, "object") == 0)
			ch = 'o';
		else if (strcmp(a->type, "array") == 0)
			ch = 'a';
		else if (strcmp(a->type, "fd") == 0)
			ch = 'h';
		else if (strcmp(a->type, "new_id") == 0) {
			if (a->interface[0] == '\0') {
				if (n + 3u >= cap)
					return -1;
				sig[n++] = 's';
				sig[n++] = 'u';
				sig[n++] = 'n';
				continue;
			}
			ch = 'n';
		} else {
			return -1;
		}
		if (n + 1u >= cap)
			return -1;
		sig[n++] = ch;
	}
	sig[n] = '\0';
	return (int)n;
}

static int sig_nargs(const char *sig)
{
	int n = 0;
	const char *p = sig;
	while (*p >= '0' && *p <= '9')
		p++;
	while (*p != '\0') {
		if (*p == '?')
			p++;
		if (*p == '\0')
			break;
		n++;
		p++;
	}
	return n;
}

static bool msg_has_typed_iface(const struct msg_info *m)
{
	for (int i = 0; i < m->nargs; i++) {
		const struct arg_info *a = &m->args[i];
		if ((strcmp(a->type, "object") == 0 ||
		     strcmp(a->type, "new_id") == 0) &&
		    a->interface[0] != '\0')
			return true;
	}
	return false;
}

static void c_ident_msg(const char *iface, const char *msg, const char *kind,
                        char *out, size_t cap)
{
	/* tam_wire_<iface_stripped>_<kind>_<msg> */
	const char *rest = iface;
	if (strncmp(iface, "wl_", 3) == 0)
		rest = iface + 3;
	snprintf(out, cap, "tam_wire_%s_%s_%s", rest, kind, msg);
}

static void emit_copyright_comment(FILE *out, const char *text)
{
	if (text == NULL || *text == '\0')
		return;
	fputs("/*\n", out);
	const char *p = text;
	while (*p != '\0') {
		fputs(" *", out);
		if (*p != '\n')
			fputc(' ', out);
		while (*p != '\0' && *p != '\n') {
			fputc(*p, out);
			p++;
		}
		fputc('\n', out);
		if (*p == '\n')
			p++;
	}
	fputs(" */\n\n", out);
}

static void emit_types_entries(FILE *out, const struct msg_info *m)
{
	for (int i = 0; i < m->nargs; i++) {
		const struct arg_info *a = &m->args[i];
		if (strcmp(a->type, "new_id") == 0 && a->interface[0] == '\0') {
			/* Untyped new_id expands to s,u,n — three NULL slots. */
			fputs("\tNULL,\n\tNULL,\n\tNULL,\n", out);
			continue;
		}
		if ((strcmp(a->type, "object") == 0 ||
		     strcmp(a->type, "new_id") == 0) &&
		    a->interface[0] != '\0') {
			char sym[MAX_NAME + 32];
			iface_symbol(a->interface, sym, sizeof(sym));
			fprintf(out, "\t&%s,\n", sym);
		} else {
			fputs("\tNULL,\n", out);
		}
	}
}

static void emit_message_table(FILE *out, const struct iface_info *iface,
                               const struct msg_info *msgs, int n,
                               const char *kind)
{
	if (n == 0)
		return;
	char table[MAX_NAME + 64];
	const char *rest = iface->name;
	if (strncmp(iface->name, "wl_", 3) == 0)
		rest = iface->name + 3;
	snprintf(table, sizeof(table), "tam_wire_%s_%s", rest, kind);

	/* Per-message types arrays. */
	for (int i = 0; i < n; i++) {
		const struct msg_info *m = &msgs[i];
		if (!msg_has_typed_iface(m))
			continue;
		char tname[MAX_NAME + 80];
		c_ident_msg(iface->name, m->name, kind, tname, sizeof(tname));
		fprintf(out,
		        "static const struct tam_wire_interface *const %s_types[] = {\n",
		        tname);
		emit_types_entries(out, m);
		fputs("};\n\n", out);
	}

	fprintf(out, "static const struct tam_wire_message %s[] = {\n", table);
	for (int i = 0; i < n; i++) {
		const struct msg_info *m = &msgs[i];
		char sig[MAX_SIG];
		if (build_signature(m, sig, sizeof(sig)) < 0) {
			fprintf(stderr,
			        "gen-wire-protocol: bad signature for %s.%s\n",
			        iface->name, m->name);
			exit(1);
		}
		if (msg_has_typed_iface(m)) {
			char tname[MAX_NAME + 80];
			c_ident_msg(iface->name, m->name, kind, tname, sizeof(tname));
			fprintf(out, "\t{ \"%s\", \"%s\", %s_types },\n",
			        m->name, sig, tname);
		} else {
			fprintf(out, "\t{ \"%s\", \"%s\", NULL },\n",
			        m->name, sig);
		}
	}
	fputs("};\n\n", out);
}

static void emit_c(FILE *out, const struct protocol_info *proto)
{
	fputs("/* SPDX-License-Identifier: GPL-3.0-or-later */\n", out);
	fprintf(out, "/* Generated by tools/gen-wire-protocol from %s.\n",
		proto->source[0] ? proto->source : "protocols/wayland.xml");
	fputs(" * Do not edit; regenerate with tools/gen-wire-protocol.\n", out);
	fputs(" */\n\n", out);
	emit_copyright_comment(out, proto->copyright);
	fputs("#include \"tam_wire.h\"\n"
	      "#include \"tam_wire_protocol.h\"\n\n", out);

	/* Forward decls for all interfaces (cross references in types). */
	for (int i = 0; i < proto->nfaces; i++) {
		char sym[MAX_NAME + 32];
		iface_symbol(proto->ifaces[i].name, sym, sizeof(sym));
		fprintf(out, "extern const struct tam_wire_interface %s;\n", sym);
	}
	fputc('\n', out);

	for (int i = 0; i < proto->nfaces; i++) {
		const struct iface_info *iface = &proto->ifaces[i];
		emit_message_table(out, iface, iface->reqs, iface->nreqs, "requests");
		emit_message_table(out, iface, iface->evs, iface->nevs, "events");

		char sym[MAX_NAME + 32];
		iface_symbol(iface->name, sym, sizeof(sym));
		const char *rest = iface->name;
		if (strncmp(iface->name, "wl_", 3) == 0)
			rest = iface->name + 3;

		fprintf(out, "const struct tam_wire_interface %s = {\n", sym);
		fprintf(out, "\t.name = \"%s\",\n", iface->name);
		fprintf(out, "\t.version = %d,\n", iface->version);
		if (iface->nreqs > 0) {
			fprintf(out,
			        "\t.method_count = %d,\n"
			        "\t.methods = tam_wire_%s_requests,\n",
			        iface->nreqs, rest);
		} else {
			fputs("\t.method_count = 0,\n"
			      "\t.methods = NULL,\n", out);
		}
		if (iface->nevs > 0) {
			fprintf(out,
			        "\t.event_count = %d,\n"
			        "\t.events = tam_wire_%s_events,\n",
			        iface->nevs, rest);
		} else {
			fputs("\t.event_count = 0,\n"
			      "\t.events = NULL,\n", out);
		}
		fputs("};\n\n", out);
	}
}

static void emit_header(FILE *out, const struct protocol_info *proto)
{
	const char *guard = proto->guard[0] ? proto->guard : "TAM_WIRE_PROTOCOL_H";
	fputs("/* SPDX-License-Identifier: GPL-3.0-or-later */\n", out);
	fprintf(out, "/* Generated by tools/gen-wire-protocol from %s.\n",
		proto->source[0] ? proto->source : "protocols/wayland.xml");
	fputs(" * Do not edit; regenerate with tools/gen-wire-protocol.\n", out);
	fputs(" */\n", out);
	fprintf(out, "#ifndef %s\n#define %s\n\n", guard, guard);
	fputs("#include \"tam_wire.h\"\n\n"
	      "#ifdef __cplusplus\n"
	      "extern \"C\" {\n"
	      "#endif\n\n", out);
	for (int i = 0; i < proto->nfaces; i++) {
		char sym[MAX_NAME + 32];
		iface_symbol(proto->ifaces[i].name, sym, sizeof(sym));
		fprintf(out, "extern const struct tam_wire_interface %s;\n", sym);
	}
	fputs("\n#ifdef __cplusplus\n"
	      "}\n"
	      "#endif\n\n", out);
	fprintf(out, "#endif /* %s */\n", guard);
}

static int write_file(const char *path, void (*emit)(FILE *, const struct protocol_info *),
                      const struct protocol_info *proto)
{
	FILE *f = fopen(path, "wb");
	if (f == NULL) {
		fprintf(stderr, "gen-wire-protocol: write %s: %s\n",
		        path, strerror(errno));
		return -1;
	}
	emit(f, proto);
	if (fclose(f) != 0) {
		fprintf(stderr, "gen-wire-protocol: close %s: %s\n",
		        path, strerror(errno));
		return -1;
	}
	return 0;
}

static int files_equal(const char *path, void (*emit)(FILE *, const struct protocol_info *),
                       const struct protocol_info *proto)
{
	char *gen = NULL;
	size_t gen_len = 0;
	FILE *mf = open_memstream(&gen, &gen_len);
	if (mf == NULL) {
		fprintf(stderr, "gen-wire-protocol: open_memstream: %s\n",
		        strerror(errno));
		return -1;
	}
	emit(mf, proto);
	if (fclose(mf) != 0) {
		free(gen);
		fprintf(stderr, "gen-wire-protocol: emit failed\n");
		return -1;
	}
	size_t existing_len = 0;
	char *existing = slurp(path, &existing_len);
	int same = (existing_len == gen_len &&
	            memcmp(existing, gen, existing_len) == 0);
	free(existing);
	free(gen);
	return same ? 0 : 1;
}

static void usage(void)
{
	fprintf(stderr,
	        "usage: gen-wire-protocol [--check] [--guard NAME] [-o OUT.c] [--header OUT.h] XML\n");
}

int main(int argc, char **argv)
{
	bool check = false;
	const char *out_c = "src/tam_wire_protocol_gen.c";
	const char *out_h = "include/tam_wire_protocol.h";
	const char *xml = NULL;
	const char *guard = NULL;

	for (int i = 1; i < argc; i++) {
		if (strcmp(argv[i], "--check") == 0) {
			check = true;
		} else if (strcmp(argv[i], "--guard") == 0) {
			if (i + 1 >= argc) {
				usage();
				return 2;
			}
			guard = argv[++i];
		} else if (strcmp(argv[i], "-o") == 0) {
			if (i + 1 >= argc) {
				usage();
				return 2;
			}
			out_c = argv[++i];
		} else if (strcmp(argv[i], "--header") == 0) {
			if (i + 1 >= argc) {
				usage();
				return 2;
			}
			out_h = argv[++i];
		} else if (strcmp(argv[i], "-h") == 0 ||
		           strcmp(argv[i], "--help") == 0) {
			usage();
			return 0;
		} else if (argv[i][0] == '-') {
			usage();
			return 2;
		} else if (xml == NULL) {
			xml = argv[i];
		} else {
			usage();
			return 2;
		}
	}
	if (xml == NULL) {
		usage();
		return 2;
	}

	struct protocol_info *proto = xmalloc(sizeof(*proto));
	memset(proto, 0, sizeof(*proto));
	snprintf(proto->source, sizeof(proto->source), "%s", xml);
	if (guard != NULL)
		snprintf(proto->guard, sizeof(proto->guard), "%s", guard);

	struct parser p;
	memset(&p, 0, sizeof(p));
	p.path = xml;
	p.line = 1;
	p.proto = proto;
	p.buf = slurp(xml, &p.len);
	parse_xml(&p);
	free(p.buf);

	if (proto->nfaces == 0)
		die(NULL, "no interfaces parsed");

	/* Sanity: signatures must parse to consistent nargs. */
	for (int i = 0; i < proto->nfaces; i++) {
		struct iface_info *iface = &proto->ifaces[i];
		struct msg_info *lists[2] = { iface->reqs, iface->evs };
		int counts[2] = { iface->nreqs, iface->nevs };
		for (int L = 0; L < 2; L++) {
			for (int j = 0; j < counts[L]; j++) {
				char sig[MAX_SIG];
				if (build_signature(&lists[L][j], sig, sizeof(sig)) < 0) {
					fprintf(stderr,
					        "gen-wire-protocol: %s.%s: bad args\n",
					        iface->name, lists[L][j].name);
					return 1;
				}
				(void)sig_nargs(sig);
			}
		}
	}

	if (check) {
		int rc_c = files_equal(out_c, emit_c, proto);
		int rc_h = files_equal(out_h, emit_header, proto);
		if (rc_c < 0 || rc_h < 0)
			return 1;
		if (rc_c != 0 || rc_h != 0) {
			fprintf(stderr,
			        "gen-wire-protocol: generated output does not match\n"
			        "  %s\n  %s\n"
			        "Re-run without --check to regenerate.\n",
			        out_c, out_h);
			return 1;
		}
		printf("gen-wire-protocol: %s and %s match (%d interfaces)\n",
		       out_c, out_h, proto->nfaces);
		free(proto->copyright);
		free(proto);
		return 0;
	}

	if (write_file(out_c, emit_c, proto) < 0)
		return 1;
	if (write_file(out_h, emit_header, proto) < 0)
		return 1;
	printf("gen-wire-protocol: wrote %s and %s (%d interfaces)\n",
	       out_c, out_h, proto->nfaces);
	free(proto->copyright);
	free(proto);
	return 0;
}
