/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Build-time compiler for libtam-vte keyboard layouts.
 *
 * Usage:
 *   gen-layouts -o OUT.c layouts/us.layout [...]
 *
 * Zero dependencies beyond C17 libc. Validates evdev names and UTF-8 tokens
 * at build time. */
#include <ctype.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "tam_vte_evdev.h"
#include "tam_vte_keys.h"

#define MAX_LAYOUTS 32
#define MAX_LINE    512

struct key_entry {
	const char *name;
	uint32_t code;
};

static const struct key_entry evdev_table[] = {
	{ "KEY_ESC", TAM_VTE_KEY_ESC },
	{ "KEY_1", TAM_VTE_KEY_1 }, { "KEY_2", TAM_VTE_KEY_2 }, { "KEY_3", TAM_VTE_KEY_3 },
	{ "KEY_4", TAM_VTE_KEY_4 }, { "KEY_5", TAM_VTE_KEY_5 }, { "KEY_6", TAM_VTE_KEY_6 },
	{ "KEY_7", TAM_VTE_KEY_7 }, { "KEY_8", TAM_VTE_KEY_8 }, { "KEY_9", TAM_VTE_KEY_9 },
	{ "KEY_0", TAM_VTE_KEY_0 },
	{ "KEY_MINUS", TAM_VTE_KEY_MINUS }, { "KEY_EQUAL", TAM_VTE_KEY_EQUAL },
	{ "KEY_BACKSPACE", TAM_VTE_KEY_BACKSPACE }, { "KEY_TAB", TAM_VTE_KEY_TAB },
	{ "KEY_Q", TAM_VTE_KEY_Q }, { "KEY_W", TAM_VTE_KEY_W }, { "KEY_E", TAM_VTE_KEY_E },
	{ "KEY_R", TAM_VTE_KEY_R }, { "KEY_T", TAM_VTE_KEY_T }, { "KEY_Y", TAM_VTE_KEY_Y },
	{ "KEY_U", TAM_VTE_KEY_U }, { "KEY_I", TAM_VTE_KEY_I }, { "KEY_O", TAM_VTE_KEY_O },
	{ "KEY_P", TAM_VTE_KEY_P },
	{ "KEY_LEFTBRACE", TAM_VTE_KEY_LEFTBRACE },
	{ "KEY_RIGHTBRACE", TAM_VTE_KEY_RIGHTBRACE },
	{ "KEY_ENTER", TAM_VTE_KEY_ENTER }, { "KEY_LEFTCTRL", TAM_VTE_KEY_LEFTCTRL },
	{ "KEY_A", TAM_VTE_KEY_A }, { "KEY_S", TAM_VTE_KEY_S }, { "KEY_D", TAM_VTE_KEY_D },
	{ "KEY_F", TAM_VTE_KEY_F }, { "KEY_G", TAM_VTE_KEY_G }, { "KEY_H", TAM_VTE_KEY_H },
	{ "KEY_J", TAM_VTE_KEY_J }, { "KEY_K", TAM_VTE_KEY_K }, { "KEY_L", TAM_VTE_KEY_L },
	{ "KEY_SEMICOLON", TAM_VTE_KEY_SEMICOLON },
	{ "KEY_APOSTROPHE", TAM_VTE_KEY_APOSTROPHE },
	{ "KEY_GRAVE", TAM_VTE_KEY_GRAVE },
	{ "KEY_LEFTSHIFT", TAM_VTE_KEY_LEFTSHIFT },
	{ "KEY_BACKSLASH", TAM_VTE_KEY_BACKSLASH },
	{ "KEY_Z", TAM_VTE_KEY_Z }, { "KEY_X", TAM_VTE_KEY_X }, { "KEY_C", TAM_VTE_KEY_C },
	{ "KEY_V", TAM_VTE_KEY_V }, { "KEY_B", TAM_VTE_KEY_B }, { "KEY_N", TAM_VTE_KEY_N },
	{ "KEY_M", TAM_VTE_KEY_M },
	{ "KEY_COMMA", TAM_VTE_KEY_COMMA }, { "KEY_DOT", TAM_VTE_KEY_DOT },
	{ "KEY_SLASH", TAM_VTE_KEY_SLASH },
	{ "KEY_RIGHTSHIFT", TAM_VTE_KEY_RIGHTSHIFT },
	{ "KEY_KPASTERISK", TAM_VTE_KEY_KPASTERISK },
	{ "KEY_LEFTALT", TAM_VTE_KEY_LEFTALT }, { "KEY_SPACE", TAM_VTE_KEY_SPACE },
	{ "KEY_CAPSLOCK", TAM_VTE_KEY_CAPSLOCK },
	{ "KEY_F1", TAM_VTE_KEY_F1 }, { "KEY_F2", TAM_VTE_KEY_F2 },
	{ "KEY_F3", TAM_VTE_KEY_F3 }, { "KEY_F4", TAM_VTE_KEY_F4 },
	{ "KEY_F5", TAM_VTE_KEY_F5 }, { "KEY_F6", TAM_VTE_KEY_F6 },
	{ "KEY_F7", TAM_VTE_KEY_F7 }, { "KEY_F8", TAM_VTE_KEY_F8 },
	{ "KEY_F9", TAM_VTE_KEY_F9 }, { "KEY_F10", TAM_VTE_KEY_F10 },
	{ "KEY_NUMLOCK", TAM_VTE_KEY_NUMLOCK },
	{ "KEY_SCROLLLOCK", TAM_VTE_KEY_SCROLLLOCK },
	{ "KEY_KP7", TAM_VTE_KEY_KP7 }, { "KEY_KP8", TAM_VTE_KEY_KP8 },
	{ "KEY_KP9", TAM_VTE_KEY_KP9 }, { "KEY_KPMINUS", TAM_VTE_KEY_KPMINUS },
	{ "KEY_KP4", TAM_VTE_KEY_KP4 }, { "KEY_KP5", TAM_VTE_KEY_KP5 },
	{ "KEY_KP6", TAM_VTE_KEY_KP6 }, { "KEY_KPPLUS", TAM_VTE_KEY_KPPLUS },
	{ "KEY_KP1", TAM_VTE_KEY_KP1 }, { "KEY_KP2", TAM_VTE_KEY_KP2 },
	{ "KEY_KP3", TAM_VTE_KEY_KP3 }, { "KEY_KP0", TAM_VTE_KEY_KP0 },
	{ "KEY_KPDOT", TAM_VTE_KEY_KPDOT },
	{ "KEY_102ND", TAM_VTE_KEY_102ND },
	{ "KEY_F11", TAM_VTE_KEY_F11 }, { "KEY_F12", TAM_VTE_KEY_F12 },
	{ "KEY_KPENTER", TAM_VTE_KEY_KPENTER },
	{ "KEY_RIGHTCTRL", TAM_VTE_KEY_RIGHTCTRL },
	{ "KEY_KPSLASH", TAM_VTE_KEY_KPSLASH },
	{ "KEY_SYSRQ", TAM_VTE_KEY_SYSRQ }, { "KEY_RIGHTALT", TAM_VTE_KEY_RIGHTALT },
	{ "KEY_HOME", TAM_VTE_KEY_HOME }, { "KEY_UP", TAM_VTE_KEY_UP },
	{ "KEY_PAGEUP", TAM_VTE_KEY_PAGEUP }, { "KEY_LEFT", TAM_VTE_KEY_LEFT },
	{ "KEY_RIGHT", TAM_VTE_KEY_RIGHT }, { "KEY_END", TAM_VTE_KEY_END },
	{ "KEY_DOWN", TAM_VTE_KEY_DOWN }, { "KEY_PAGEDOWN", TAM_VTE_KEY_PAGEDOWN },
	{ "KEY_INSERT", TAM_VTE_KEY_INSERT }, { "KEY_DELETE", TAM_VTE_KEY_DELETE },
	{ "KEY_LEFTMETA", TAM_VTE_KEY_LEFTMETA },
	{ "KEY_RIGHTMETA", TAM_VTE_KEY_RIGHTMETA },
	{ "KEY_COMPOSE", TAM_VTE_KEY_COMPOSE },
};

static const struct key_entry dead_table[] = {
	{ "dead_acute", TAM_VTE_KEY_DEAD_BIT | TAM_VTE_DEAD_ACUTE },
	{ "dead_grave", TAM_VTE_KEY_DEAD_BIT | TAM_VTE_DEAD_GRAVE },
	{ "dead_circumflex", TAM_VTE_KEY_DEAD_BIT | TAM_VTE_DEAD_CIRCUMFLEX },
	{ "dead_tilde", TAM_VTE_KEY_DEAD_BIT | TAM_VTE_DEAD_TILDE },
	{ "dead_diaeresis", TAM_VTE_KEY_DEAD_BIT | TAM_VTE_DEAD_DIAERESIS },
	{ "dead_cedilla", TAM_VTE_KEY_DEAD_BIT | TAM_VTE_DEAD_CEDILLA },
	{ "dead_ring", TAM_VTE_KEY_DEAD_BIT | TAM_VTE_DEAD_RING },
};

struct parsed_layout {
	char name[64];
	bool has_altgr;
	uint32_t map[TAM_VTE_KEY_COUNT][4];
};

static struct parsed_layout layouts[MAX_LAYOUTS];
static size_t layout_count = 0;

static int lookup_evdev(const char *name, uint32_t *out)
{
	for (size_t i = 0; i < sizeof(evdev_table) / sizeof(evdev_table[0]); i++) {
		if (strcmp(evdev_table[i].name, name) == 0) {
			*out = evdev_table[i].code;
			return 0;
		}
	}
	return -1;
}

static int decode_utf8_single(const char *tok, uint32_t *out)
{
	const unsigned char *s = (const unsigned char *)tok;
	size_t len = strlen(tok);
	if (len == 0)
		return -1;
	uint32_t cp = 0;
	size_t want = 0;
	if (s[0] < 0x80) {
		cp = s[0];
		want = 1;
	} else if ((s[0] & 0xe0) == 0xc0) {
		if (len < 2 || (s[1] & 0xc0) != 0x80)
			return -1;
		cp = ((uint32_t)(s[0] & 0x1f) << 6) | (uint32_t)(s[1] & 0x3f);
		if (cp < 0x80)
			return -1;
		want = 2;
	} else if ((s[0] & 0xf0) == 0xe0) {
		if (len < 3 || (s[1] & 0xc0) != 0x80 || (s[2] & 0xc0) != 0x80)
			return -1;
		cp = ((uint32_t)(s[0] & 0x0f) << 12) |
		     ((uint32_t)(s[1] & 0x3f) << 6) |
		     (uint32_t)(s[2] & 0x3f);
		if (cp < 0x800 || (cp >= 0xd800 && cp <= 0xdfff))
			return -1;
		want = 3;
	} else if ((s[0] & 0xf8) == 0xf0) {
		if (len < 4 || (s[1] & 0xc0) != 0x80 || (s[2] & 0xc0) != 0x80 ||
		    (s[3] & 0xc0) != 0x80)
			return -1;
		cp = ((uint32_t)(s[0] & 0x07) << 18) |
		     ((uint32_t)(s[1] & 0x3f) << 12) |
		     ((uint32_t)(s[2] & 0x3f) << 6) |
		     (uint32_t)(s[3] & 0x3f);
		if (cp < 0x10000 || cp > 0x10ffff)
			return -1;
		want = 4;
	} else {
		return -1;
	}
	if (len != want)
		return -1;
	*out = cp;
	return 0;
}

static int parse_token(const char *tok, uint32_t *out)
{
	if (strcmp(tok, "none") == 0) {
		*out = 0;
		return 0;
	}
	if (strcmp(tok, "space") == 0) {
		*out = 0x20;
		return 0;
	}
	for (size_t i = 0; i < sizeof(dead_table) / sizeof(dead_table[0]); i++) {
		if (strcmp(dead_table[i].name, tok) == 0) {
			*out = dead_table[i].code;
			return 0;
		}
	}
	if (tok[0] == 'U' && tok[1] == '+' && tok[2] != '\0') {
		char *end = NULL;
		unsigned long v = strtoul(tok + 2, &end, 16);
		if (*end != '\0' || v == 0 || v > 0x10ffff ||
		    (v >= 0xd800 && v <= 0xdfff))
			return -1;
		*out = (uint32_t)v;
		return 0;
	}
	return decode_utf8_single(tok, out);
}

static int split_tokens(char *line, char *toks[], int max_toks)
{
	int n = 0;
	char *p = line;
	while (*p != '\0') {
		while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')
			p++;
		if (*p == '\0')
			break;
		if (n == 0 && *p == '#')
			return 0;
		if (n >= max_toks)
			return -1;
		toks[n++] = p;
		while (*p != '\0' && *p != ' ' && *p != '\t' &&
		       *p != '\r' && *p != '\n')
			p++;
		if (*p != '\0')
			*p++ = '\0';
	}
	return n;
}

static int parse_layout_file(const char *path)
{
	if (layout_count >= MAX_LAYOUTS) {
		fprintf(stderr, "gen-layouts: too many layouts (max %d)\n",
			MAX_LAYOUTS);
		return -1;
	}
	FILE *f = fopen(path, "r");
	if (f == NULL) {
		perror(path);
		return -1;
	}
	struct parsed_layout *l = &layouts[layout_count];
	memset(l, 0, sizeof(*l));

	char line[MAX_LINE];
	int lineno = 0;
	while (fgets(line, sizeof(line), f) != NULL) {
		lineno++;
		char *toks[8];
		int n = split_tokens(line, toks, 8);
		if (n < 0) {
			fprintf(stderr, "%s:%d: too many tokens\n", path, lineno);
			fclose(f);
			return -1;
		}
		if (n == 0)
			continue;

		if (strcmp(toks[0], "name") == 0) {
			if (n != 2 || strlen(toks[1]) >= sizeof(l->name)) {
				fprintf(stderr, "%s:%d: bad name directive\n",
					path, lineno);
				fclose(f);
				return -1;
			}
			for (size_t i = 0; i < layout_count; i++) {
				if (strcmp(layouts[i].name, toks[1]) == 0) {
					fprintf(stderr,
						"%s:%d: duplicate layout '%s'\n",
						path, lineno, toks[1]);
					fclose(f);
					return -1;
				}
			}
			strcpy(l->name, toks[1]);
		} else if (strcmp(toks[0], "altgr") == 0) {
			if (n != 2) {
				fprintf(stderr, "%s:%d: bad altgr directive\n",
					path, lineno);
				fclose(f);
				return -1;
			}
			if (strcmp(toks[1], "rightalt") == 0) {
				l->has_altgr = true;
			} else if (strcmp(toks[1], "none") == 0) {
				l->has_altgr = false;
			} else {
				fprintf(stderr,
					"%s:%d: altgr must be none or rightalt\n",
					path, lineno);
				fclose(f);
				return -1;
			}
		} else if (strcmp(toks[0], "include") == 0) {
			if (n != 2) {
				fprintf(stderr, "%s:%d: bad include directive\n",
					path, lineno);
				fclose(f);
				return -1;
			}
			const struct parsed_layout *base = NULL;
			for (size_t i = 0; i < layout_count; i++) {
				if (strcmp(layouts[i].name, toks[1]) == 0) {
					base = &layouts[i];
					break;
				}
			}
			if (base == NULL) {
				fprintf(stderr,
					"%s:%d: unknown include layout '%s'\n",
					path, lineno, toks[1]);
				fclose(f);
				return -1;
			}
			memcpy(l->map, base->map, sizeof(l->map));
		} else if (strncmp(toks[0], "KEY_", 4) == 0) {
			uint32_t code = 0;
			if (lookup_evdev(toks[0], &code) != 0) {
				fprintf(stderr, "%s:%d: unknown key '%s'\n",
					path, lineno, toks[0]);
				fclose(f);
				return -1;
			}
			if (n < 3 || n > 5) {
				fprintf(stderr,
					"%s:%d: key line needs 2..4 levels\n",
					path, lineno);
				fclose(f);
				return -1;
			}
			uint32_t lvls[4] = { 0, 0, 0, 0 };
			for (int i = 1; i < n; i++) {
				if (parse_token(toks[i], &lvls[i - 1]) != 0) {
					fprintf(stderr,
						"%s:%d: invalid token '%s'\n",
						path, lineno, toks[i]);
					fclose(f);
					return -1;
				}
			}
			for (int i = 0; i < 4; i++)
				l->map[code][i] = lvls[i];
		} else {
			fprintf(stderr, "%s:%d: unknown directive '%s'\n",
				path, lineno, toks[0]);
			fclose(f);
			return -1;
		}
	}
	fclose(f);
	if (l->name[0] == '\0') {
		fprintf(stderr, "%s: missing 'name' directive\n", path);
		return -1;
	}
	layout_count++;
	return 0;
}

static int emit_c(const char *out_path)
{
	FILE *f = fopen(out_path, "w");
	if (f == NULL) {
		perror(out_path);
		return -1;
	}
	fputs("/* Generated by tools/gen-vte-layouts.c; do not edit by hand. */\n"
	      "#include \"tam_vte_keys.h\"\n\n", f);

	fputs("const struct tam_vte_layout tam_vte_layouts[] = {\n", f);
	for (size_t i = 0; i < layout_count; i++) {
		const struct parsed_layout *l = &layouts[i];
		fprintf(f, "\t{\n\t\t.name = \"%s\",\n\t\t.has_altgr = %s,\n"
			"\t\t.map = {\n", l->name,
			l->has_altgr ? "true" : "false");
		for (uint32_t c = 0; c < TAM_VTE_KEY_COUNT; c++) {
			if (l->map[c][0] == 0 && l->map[c][1] == 0 &&
			    l->map[c][2] == 0 && l->map[c][3] == 0)
				continue;
			fprintf(f, "\t\t\t[%u] = { 0x%xu, 0x%xu, 0x%xu, 0x%xu },\n",
				c, l->map[c][0], l->map[c][1],
				l->map[c][2], l->map[c][3]);
		}
		fputs("\t\t},\n\t},\n", f);
	}
	fprintf(f, "};\nconst size_t tam_vte_layout_count_val = %zu;\n",
		layout_count);

	if (fclose(f) != 0) {
		perror(out_path);
		return -1;
	}
	return 0;
}

int main(int argc, char **argv)
{
	const char *out_path = NULL;
	const char *layout_paths[MAX_LAYOUTS];
	size_t npaths = 0;

	for (int i = 1; i < argc; i++) {
		if (strcmp(argv[i], "-o") == 0 && i + 1 < argc) {
			out_path = argv[++i];
		} else if (argv[i][0] == '-') {
			fprintf(stderr, "gen-layouts: unknown option %s\n",
				argv[i]);
			return 2;
		} else {
			if (npaths >= MAX_LAYOUTS) {
				fprintf(stderr, "gen-layouts: too many inputs\n");
				return 2;
			}
			layout_paths[npaths++] = argv[i];
		}
	}
	if (out_path == NULL || npaths == 0) {
		fprintf(stderr,
			"usage: gen-layouts -o OUT.c LAYOUT...\n");
		return 2;
	}

	for (size_t i = 0; i < npaths; i++) {
		if (parse_layout_file(layout_paths[i]) != 0)
			return 1;
	}
	if (emit_c(out_path) != 0)
		return 1;
	return 0;
}
