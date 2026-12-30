/* SPDX-License-Identifier: GPL-3.0-or-later */
/* libtam-tui: frames drawn into memory, compared cell by cell, and what they
 * write read back by the terminal core. */
#include <fcntl.h>
#include <locale.h>
#include <poll.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "check.h"
#include "tam_tty.h"
#include "tam_tui.h"
#include "tam_uni.h"
#include "tam_vte_term.h"

/* ---- A failing allocation -------------------------------------------- */

void *__real_malloc(size_t n);
void *__wrap_malloc(size_t n);
static int fail_malloc;

void *__wrap_malloc(size_t n)
{
	if (fail_malloc > 0 && --fail_malloc == 0)
		return NULL;
	return __real_malloc(n);
}

/* ---- Output ---------------------------------------------------------- */

static char sent[1 << 20];
static size_t sent_len;
static struct tam_vte_term term;
static int refuse_writes;

static int take(void *ctx, const char *buf, size_t len)
{
	(void)ctx;
	if (refuse_writes)
		return -1;
	if (sent_len + len < sizeof(sent)) {
		memcpy(sent + sent_len, buf, len);
		sent_len += len;
		sent[sent_len] = '\0';
	}
	tam_vte_term_feed(&term, buf, len);
	return 0;
}

static tam_tui_t *open_screen(int rows, int cols, tam_tui_colors_t colors,
			      tam_tui_chars_t chars)
{
	tam_vte_term_free(&term);
	CHECK(tam_vte_term_init(&term, cols, rows) == 0);
	tam_tui_options_t o = {.rows = rows, .cols = cols, .colors = colors,
			       .chars = chars, .write = take};
	tam_tui_t *t = tam_tui_open(&o);
	CHECK(t != NULL);
	return t;
}

static int finish(tam_tui_t *t)
{
	sent_len = 0;
	sent[0] = '\0';
	return tam_tui_frame_end(t);
}

/* A row of the last frame, trailing blanks removed. */
static const char *row(const tam_tui_t *t, int y)
{
	static char buf[8192];
	size_t n = 0;
	tam_tui_cell_t c;
	for (int x = 0; tam_tui_cell(t, y, x, &c) && n < sizeof(buf) - 32; x++) {
		size_t len = strlen(c.text);
		memcpy(buf + n, c.text, len);
		n += len;
	}
	while (n > 0 && buf[n - 1] == ' ')
		n--;
	buf[n] = '\0';
	return buf;
}

static int role(const tam_tui_t *t, int y, int x)
{
	tam_tui_cell_t c;
	return tam_tui_cell(t, y, x, &c) ? c.role : -1;
}

#define ROW(t, y, want) check_row(t, y, want, __LINE__)

static void check_row(const tam_tui_t *t, int y, const char *want, int line)
{
	const char *got = row(t, y);
	CHECK(strcmp(got, want) == 0);
	if (strcmp(got, want) != 0)
		fprintf(stderr, "  line %d row %d:\n  got  [%s]\n  want [%s]\n",
			line, y, got, want);
}

/* The terminal shows what the frame holds. */
static void shows_frame(const tam_tui_t *t)
{
	int bad = 0;
	tam_tui_cell_t c;
	for (int y = 0; y < term.rows; y++) {
		for (int x = 0; x < term.cols; x++) {
			const struct tam_vte_cell *v = tam_vte_term_cell(&term, x, y);
			if (!tam_tui_cell(t, y, x, &c)) {
				bad++;
				continue;
			}
			uint32_t cp = TAM_VTE_CELL_WIDE_TAIL;
			if (c.text[0] != '\0')
				tam_utf8_decode(c.text, strlen(c.text), &cp);
			if (v->cp != cp)
				bad++;
		}
	}
	CHECK(bad == 0);
}

/* ---- A tam-file in miniature ------------------------------------------ */

static const char *const parents[] = {"..", "Desktop/", "Documents/",
				      "Downloads/"};
static const char *const files[] = {"drafts/", "notes.md", "report.pdf",
				    "budget.csv"};

static size_t four(void *ctx)
{
	(void)ctx;
	return 4;
}

static void parent_row(void *ctx, size_t i, tam_tui_row_t *out)
{
	(void)ctx;
	out->cells[0] = parents[i];
}

static void file_row(void *ctx, size_t i, tam_tui_row_t *out)
{
	(void)ctx;
	out->cells[0] = files[i];
	out->marked = i >= 2;
}

static size_t preview_count(void *ctx)
{
	(void)ctx;
	return 2;
}

static void preview_line(void *ctx, size_t i, tam_tui_line_t *out)
{
	(void)ctx;
	out->text = i == 0 ? "notes.md" : "2.1 KiB, changed today";
	out->len = TAM_TUI_NUL;
}

static void sample(tam_tui_t *t)
{
	static tam_tui_list_t left, middle;
	static tam_tui_view_t preview;
	memset(&left, 0, sizeof(left));
	memset(&middle, 0, sizeof(middle));
	memset(&preview, 0, sizeof(preview));
	left.current = 2;
	middle.current = 1;

	const tam_tui_list_model_t parent = {.count = four, .row = parent_row};
	const tam_tui_list_model_t list = {.count = four, .row = file_row};
	const tam_tui_view_model_t view = {.count = preview_count,
					   .line = preview_line};
	/* The side panes close first: the preview, then the parents. */
	const tam_tui_pane_t panes[3] = {{17, 0, 1}, {22, 0, 2}, {20, 1, 0}};
	tam_tui_rect_t r[3];

	tam_tui_frame_begin(t);
	tam_tui_title(t, "tam-file", "/home/sam/Documents");
	tam_tui_split(t, tam_tui_body(t), TAM_TUI_SIDE_BY_SIDE, panes, 3, r);
	tam_tui_list_draw(t, r[0], &left, &parent, false);
	tam_tui_list_draw(t, r[1], &middle, &list, true);
	tam_tui_view_draw(t, r[2], &preview, &view);
	const tam_tui_status_t status = {
		.left = "2 marked   2/4   sort: name",
		.hints = "Ctrl+G Help  Ctrl+E Commands",
		.version = "0.3.0"};
	tam_tui_status(t, &status);
}

static void sizes_and_colors(void)
{
	for (int set = TAM_TUI_COLORS_256; set <= TAM_TUI_COLORS_NONE; set++) {
		for (int ascii = 0; ascii < 2; ascii++) {
			tam_tui_chars_t chars =
				ascii ? TAM_TUI_CHARS_ASCII : TAM_TUI_CHARS_UNICODE;
			const char *bar = ascii ? "|" : "\xe2\x94\x82";
			char want[512];

			tam_tui_t *t = open_screen(24, 80, set, chars);
			sample(t);
			CHECK(finish(t) == 0);
			ROW(t, 0, " tam-file   /home/sam/Documents");
			snprintf(want, sizeof(want),
				 "  ..             %s  drafts/             %s"
				 "notes.md", bar, bar);
			ROW(t, 1, want);
			snprintf(want, sizeof(want),
				 "  Desktop/       %s> notes.md            %s"
				 "2.1 KiB, changed today", bar, bar);
			ROW(t, 2, want);
			snprintf(want, sizeof(want),
				 "> Documents/     %s* report.pdf          %s",
				 bar, bar);
			ROW(t, 3, want);
			ROW(t, 23, " Ctrl+G Help  Ctrl+E Commands  2 marked   2/4"
				   "   sort: name               v0.3.0");
			CHECK(role(t, 2, 20) == TAM_TUI_ROLE_CURRENT);
			CHECK(role(t, 3, 0) == TAM_TUI_ROLE_TEXT); /* not focused */
			CHECK(role(t, 3, 20) == TAM_TUI_ROLE_MARKED);
			CHECK(role(t, 1, 17) == TAM_TUI_ROLE_BORDER);
			shows_frame(t);
			CHECK((strstr(sent, ";38;5;") != NULL) ==
			      (set == TAM_TUI_COLORS_256));
			if (set == TAM_TUI_COLORS_NONE) {
				CHECK(strstr(sent, ";3") == NULL);
				CHECK(strstr(sent, ";4m") != NULL ||
				      strstr(sent, ";7m") != NULL);
				CHECK(strstr(sent, ";4;") == NULL);
			}
			const struct tam_vte_cell *cur =
				tam_vte_term_cell(&term, 20, 2);
			CHECK((cur->attrs & TAM_VTE_ATTR_INVERSE) != 0);

			/* The same frame again writes nothing. */
			sample(t);
			CHECK(finish(t) == 0);
			CHECK(sent_len == 0);
			tam_tui_close(t);

			t = open_screen(12, 40, set, chars);
			sample(t);
			CHECK(finish(t) == 0);
			ROW(t, 0, " tam-file   /home/sam/Documents");
			snprintf(want, sizeof(want), "  ..             %s  drafts/", bar);
			ROW(t, 1, want);
			snprintf(want, sizeof(want), "  Desktop/       %s> notes.md", bar);
			ROW(t, 2, want);
			ROW(t, 11, ascii ? " Ctrl+G Help  2 marked   2/4   sort: n~"
					 : " Ctrl+G Help  2 marked   2/4   sort: n\xe2\x80\xa6");
			shows_frame(t);
			tam_tui_close(t);

			t = open_screen(5, 20, set, chars);
			sample(t);
			CHECK(finish(t) == 0);
			CHECK(!tam_tui_too_small(t));
			ROW(t, 0, ascii ? " tam-file   ~cuments"
					: " tam-file   \xe2\x80\xa6" "cuments");
			ROW(t, 1, "  drafts/");
			ROW(t, 2, "> notes.md");
			ROW(t, 3, "* report.pdf");
			ROW(t, 4, ascii ? " 2 marked   2/4   ~"
					 : " 2 marked   2/4   \xe2\x80\xa6");
			shows_frame(t);
			sample(t);
			CHECK(finish(t) == 0);
			CHECK(sent_len == 0);
			tam_tui_close(t);
		}
	}
}

static void small_and_resized(void)
{
	tam_tui_t *t = open_screen(4, 12, TAM_TUI_COLORS_256, TAM_TUI_CHARS_ASCII);
	CHECK(tam_tui_too_small(t));
	sample(t);
	CHECK(finish(t) == 0);
	ROW(t, 0, "Window too");
	ROW(t, 1, "small");
	ROW(t, 2, "");

	CHECK(tam_tui_resize(t, 10, 40) == 0);
	CHECK(tam_vte_term_resize(&term, 40, 10) == 0);
	sample(t);
	CHECK(finish(t) == 0);
	CHECK(sent_len > 0);
	shows_frame(t);

	/* A failed allocation keeps the old size and a usable screen. */
	for (int n = 1; n <= 2; n++) {
		fail_malloc = n;
		CHECK(tam_tui_resize(t, 30, 90) == -1);
		fail_malloc = 0;
		CHECK(tam_tui_screen(t).rows == 10);
		sample(t);
		CHECK(finish(t) == 0);
		CHECK(sent_len > 0); /* in full */
		shows_frame(t);
	}

	/* A failed write is repeated in full. */
	tam_tui_frame_begin(t);
	tam_tui_put(t, tam_tui_screen(t), 0, 0, "changed", TAM_TUI_NUL, 0);
	refuse_writes = 1;
	CHECK(finish(t) == -1);
	refuse_writes = 0;
	tam_tui_frame_begin(t);
	tam_tui_put(t, tam_tui_screen(t), 0, 0, "changed", TAM_TUI_NUL, 0);
	CHECK(finish(t) == 0);
	CHECK(sent_len > 300);
	shows_frame(t);
	tam_tui_close(t);
}

/* ---- Random frames against the terminal ------------------------------ */

static void random_frames(void)
{
	static const char *const pieces[] = {
		"a", "b", " ", "xyz", "\xc3\xa9", "\xe4\xb8\xad", "e\xcc\x81",
		"\t", "\xf0\x9f\x98\x80", "\x1b[2J", "\xff"};
	tam_tui_t *t = open_screen(8, 30, TAM_TUI_COLORS_8, TAM_TUI_CHARS_UNICODE);
	uint32_t seed = 1;
	for (int frame = 0; frame < 3000; frame++) {
		tam_tui_frame_begin(t);
		tam_tui_rect_t all = tam_tui_screen(t);
		for (int k = 0; k < 12; k++) {
			seed = seed * 1103515245u + 12345u;
			const char *p = pieces[(seed >> 16) % 11];
			tam_tui_rect_t area = {0, (int)(seed >> 8) % 7, all.rows,
					       (int)(seed >> 4) % 31};
			tam_tui_put(t, area, (int)(seed >> 20) % 8,
				    (int)(seed >> 12) % 30, p, TAM_TUI_NUL,
				    (int)(seed >> 24) % 11);
		}
		if (frame % 3 == 0)
			tam_tui_cursor(t, all, frame % 8, frame % 30);
		if (finish(t) != 0) {
			CHECK(0);
			break;
		}
		int before = check_failures;
		shows_frame(t);
		if (frame % 3 == 0)
			CHECK(term.cursor_visible && term.cy == frame % 8 &&
			      term.cx == frame % 30);
		else
			CHECK(!term.cursor_visible);
		if (check_failures != before) {
			fprintf(stderr, "  at frame %d\n", frame);
			break;
		}
	}
	tam_tui_close(t);
}

/* ---- Hostile text ----------------------------------------------------- */

static size_t one(void *ctx)
{
	(void)ctx;
	return 1;
}

static void hostile_row(void *ctx, size_t i, tam_tui_row_t *out)
{
	(void)i;
	out->cells[0] = ctx;
}

static void hostile_names(void)
{
	static const struct {
		const char *name, *shown;
	} cases[] = {
		{"a\x1b]0;owned\x07z", "> a?]0;owned?z"},
		{"a\x1b[2Jz", "> a?[2Jz"},
		{"a\r\nz", "> a?z"},
		{"a\xc2\x9b" "31mz", "> a?31mz"},          /* C1 CSI */
		{"a\x9bz", "> a?z"},                      /* bare byte */
		{"txt\xe2\x80\xae" "exe.pdf", "> txt?exe.pdf"}, /* reorders */
		{"a\xe2\x80\xa8z", "> a?z"},
		{"a\x7f\x08z", "> a??z"},
		{"\xcc\x81x", "> ?x"},                    /* mark alone */
		{"a\xf4\x90\x80\x80", "> a????"},
	};
	tam_tui_t *t = open_screen(5, 30, TAM_TUI_COLORS_256, TAM_TUI_CHARS_UNICODE);
	for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		tam_tui_list_t list = {0};
		tam_tui_list_model_t model = {.count = one, .row = hostile_row,
					      .ctx = (void *)cases[i].name};
		tam_tui_frame_begin(t);
		tam_tui_list_draw(t, tam_tui_body(t), &list, &model, true);
		tam_tui_status_t status = {.left = cases[i].name};
		tam_tui_status(t, &status);
		tam_tui_title(t, "tam-file", cases[i].name);
		CHECK(finish(t) == 0);
		ROW(t, 1, cases[i].shown);
		shows_frame(t);

		char line[256];
		CHECK(tam_tui_status_format(line, sizeof(line), 30, &status,
					    TAM_TUI_CHARS_UNICODE) > 0);
		for (const unsigned char *p = (unsigned char *)line; *p; p++)
			CHECK(*p >= 0x20 && *p != 0x7f);
	}
	tam_tui_close(t);

	/* In ASCII, nothing above it reaches the terminal. */
	t = open_screen(5, 30, TAM_TUI_COLORS_256, TAM_TUI_CHARS_ASCII);
	tam_tui_frame_begin(t);
	tam_tui_put(t, tam_tui_screen(t), 0, 0, "caf\xc3\xa9 \xe4\xb8\xad",
		    TAM_TUI_NUL, 0);
	CHECK(finish(t) == 0);
	ROW(t, 0, "caf? ?");
	for (size_t i = 0; i < sent_len; i++)
		CHECK((unsigned char)sent[i] < 0x80);
	tam_tui_close(t);
}

/* ---- Lists ------------------------------------------------------------ */

#define MANY 100000
static size_t rows_asked;

static size_t many(void *ctx)
{
	(void)ctx;
	return MANY;
}

static void many_row(void *ctx, size_t i, tam_tui_row_t *out)
{
	(void)ctx;
	static char name[32], size[32];
	rows_asked++;
	snprintf(name, sizeof(name), "file %zu", i);
	snprintf(size, sizeof(size), "%zu B", i % 1000);
	out->cells[0] = name;
	out->cells[1] = size;
}

static void long_list(void)
{
	static const tam_tui_column_t columns[] = {{{10, 1, 1}, false},
						   {{8, 0, 0}, true}};
	const tam_tui_list_model_t model = {.count = many, .row = many_row,
					    .columns = columns, .ncolumns = 2};
	tam_tui_t *t = open_screen(12, 40, TAM_TUI_COLORS_256,
				   TAM_TUI_CHARS_UNICODE);
	tam_tui_list_t list = {0};
	static const size_t places[] = {0, 9, 10, 500, 99999, 99998, 40000, 0};
	for (size_t k = 0; k < sizeof(places) / sizeof(places[0]); k++) {
		tam_tui_list_set(&list, MANY, places[k]);
		rows_asked = 0;
		tam_tui_frame_begin(t);
		tam_tui_list_draw(t, tam_tui_body(t), &list, &model, true);
		CHECK(finish(t) == 0);
		CHECK(rows_asked == 10);
		CHECK(list.current == places[k]);
		CHECK(list.current >= list.top && list.current - list.top < 10);
		int y = 1 + (int)(list.current - list.top);
		char want[64];
		snprintf(want, sizeof(want), "> file %zu", places[k]);
		CHECK(strncmp(row(t, y), want, strlen(want)) == 0);
		CHECK(role(t, y, 39) == TAM_TUI_ROLE_CURRENT);
	}
	ROW(t, 1, "> file 0                             0 B");

	tam_tui_list_page(&list, MANY, 1);
	CHECK(list.current == 9);
	tam_tui_list_page(&list, MANY, -1);
	CHECK(list.current == 0);
	tam_tui_list_move(&list, MANY, -5);
	CHECK(list.current == 0);
	tam_tui_list_set(&list, MANY, SIZE_MAX);
	CHECK(list.current == MANY - 1);
	tam_tui_list_move(&list, MANY, 5);
	CHECK(list.current == MANY - 1);
	tam_tui_list_move(&list, MANY, -1);
	CHECK(list.current == MANY - 2);
	list.top = 0;
	list.current = 0;
	tam_tui_list_scroll(&list, MANY, 3);
	CHECK(list.top == 3 && list.current == 3);
	tam_tui_list_scroll(&list, MANY, -3);
	CHECK(list.top == 0 && list.current == 3);
	tam_tui_list_scroll(&list, MANY, 1000000);
	CHECK(list.top == MANY - 10 && list.current == MANY - 10);
	/* A list that shrank, and an empty one. */
	tam_tui_list_set(&list, 3, list.current);
	CHECK(list.current == 2);
	tam_tui_list_move(&list, 0, 1);
	tam_tui_list_scroll(&list, 0, 1);
	CHECK(list.current == 0 && list.top == 0);
	tam_tui_close(t);
}

static void tree_row(void *ctx, size_t i, tam_tui_row_t *out)
{
	(void)ctx;
	static const char *const names[] = {"src", "tui", "list.c", "tests"};
	static const int depth[] = {0, 1, 2, 0};
	static const int branch[] = {TAM_TUI_BRANCH_OPEN, TAM_TUI_BRANCH_OPEN,
				     TAM_TUI_LEAF, TAM_TUI_BRANCH_CLOSED};
	out->cells[0] = names[i];
	out->depth = depth[i];
	out->branch = branch[i];
	out->marked = i == 1;
}

static void tree(void)
{
	const tam_tui_list_model_t model = {.count = four, .row = tree_row};
	tam_tui_t *t = open_screen(6, 20, TAM_TUI_COLORS_NONE,
				   TAM_TUI_CHARS_ASCII);
	tam_tui_list_t list = {.current = 1};
	tam_tui_frame_begin(t);
	tam_tui_list_draw(t, tam_tui_body(t), &list, &model, true);
	CHECK(finish(t) == 0);
	ROW(t, 1, "  - src");
	ROW(t, 2, ">*  - tui");
	ROW(t, 3, "        list.c");
	ROW(t, 4, "  + tests");
	tam_tui_close(t);
}

/* ---- Views ------------------------------------------------------------ */

static size_t hundred(void *ctx)
{
	(void)ctx;
	return 100;
}

static void numbered(void *ctx, size_t i, tam_tui_line_t *out)
{
	(void)ctx;
	static char text[128];
	static const tam_tui_span_t spans[] = {{0, 4, TAM_TUI_ROLE_ACCENT}};
	snprintf(text, sizeof(text), "line %zu\tx .......................... end%zu",
		 i, i);
	out->text = text;
	out->len = TAM_TUI_NUL;
	out->spans = spans;
	out->nspans = 1;
}

static void views(void)
{
	const tam_tui_view_model_t model = {.count = hundred, .line = numbered};
	tam_tui_t *t = open_screen(7, 20, TAM_TUI_COLORS_256,
				   TAM_TUI_CHARS_UNICODE);
	tam_tui_view_t view = {0};
#define DRAW() do { tam_tui_frame_begin(t); \
		tam_tui_view_draw(t, tam_tui_body(t), &view, &model); \
		CHECK(finish(t) == 0); } while (0)
	DRAW();
	ROW(t, 1, "line 0  x ..........");
	CHECK(role(t, 1, 0) == TAM_TUI_ROLE_ACCENT);
	CHECK(role(t, 1, 4) == TAM_TUI_ROLE_TEXT);
	tam_tui_view_page(&view, 100, 1);
	CHECK(view.top == 4);
	tam_tui_view_scroll(&view, 100, 1000);
	CHECK(view.top == 95);
	tam_tui_view_scroll(&view, 100, -1000);
	CHECK(view.top == 0);
	tam_tui_view_sideways(&view, 5);
	DRAW();
	ROW(t, 1, "0  x ...............");
	tam_tui_view_sideways(&view, -50);
	CHECK(view.left == 0);

	/* A match far down and far to the right comes into view. */
	const char *line = "line 60\tx .......................... end60";
	size_t at = (size_t)(strstr(line, "end60") - line);
	tam_tui_view_match(&view, 100, 60, at, 5);
	DRAW();
	CHECK(view.top <= 60 && 60 - view.top < 5);
	int y = 1 + (int)(60 - view.top);
	const char *got = row(t, y);
	CHECK(strstr(got, "end60") != NULL);
	int matched = 0;
	for (int x = 0; x < 20; x++)
		matched += role(t, y, x) == TAM_TUI_ROLE_MATCH;
	CHECK(matched == 5);
	tam_tui_view_match(&view, 100, 60, 0, 0);
	DRAW();
	for (int x = 0; x < 20; x++)
		CHECK(role(t, y, x) != TAM_TUI_ROLE_MATCH);
#undef DRAW
	tam_tui_close(t);
}

/* ---- Splits, tabs, roles ---------------------------------------------- */

static void splits_and_tabs(void)
{
	tam_tui_t *t = open_screen(10, 40, TAM_TUI_COLORS_256,
				   TAM_TUI_CHARS_ASCII);
	const tam_tui_pane_t panes[3] = {{10, 1, 0}, {20, 1, 2}, {10, 1, 1}};
	tam_tui_rect_t r[3], area = {0, 0, 10, 40};
	tam_tui_frame_begin(t);
	CHECK(tam_tui_split(t, area, TAM_TUI_SIDE_BY_SIDE, panes, 3, r) == 2);
	CHECK(r[0].cols == 0 && r[1].cols + r[2].cols == 39);
	CHECK(r[1].col == 0 && r[2].col == r[1].cols + 1);
	area.cols = 15;
	CHECK(tam_tui_split(t, area, TAM_TUI_SIDE_BY_SIDE, panes, 3, r) == 1);
	CHECK(r[0].cols == 0 && r[1].cols == 15 && r[2].cols == 0);
	area.cols = 42;
	CHECK(tam_tui_split(t, area, TAM_TUI_SIDE_BY_SIDE, panes, 3, r) == 3);
	CHECK(r[0].cols == 10 && r[1].cols == 20 && r[2].cols == 10);
	CHECK(tam_tui_split(t, area, TAM_TUI_SIDE_BY_SIDE, panes, 0, r) == -1);
	CHECK(tam_tui_split(t, area, TAM_TUI_SIDE_BY_SIDE, panes, 9, r) == -1);

	static const char *const names[] = {"status", "log", "branches",
					    "remotes", "stashes"};
	tam_tui_rect_t top = {0, 0, 1, 40};
	tam_tui_frame_begin(t);
	tam_tui_tabs(t, top, names, 5, 0);
	const tam_tui_pane_t halves[2] = {{2, 1, 0}, {2, 1, 0}};
	tam_tui_rect_t body = {1, 0, 9, 40}, half[2];
	CHECK(tam_tui_split(t, body, TAM_TUI_STACKED, halves, 2, half) == 2);
	CHECK(half[0].rows == 4 && half[1].rows == 4 && half[1].row == 6);
	CHECK(finish(t) == 0);
	ROW(t, 0, " status  log  branches  remotes        >");
	CHECK(role(t, 0, 1) == TAM_TUI_ROLE_CURRENT);
	CHECK(role(t, 0, 9) == TAM_TUI_ROLE_TEXT);
	ROW(t, 5, "----------------------------------------");

	tam_tui_frame_begin(t);
	tam_tui_tabs(t, top, names, 5, 4);
	CHECK(finish(t) == 0);
	CHECK(strncmp(row(t, 0), "< ", 2) == 0);
	CHECK(strstr(row(t, 0), "stashes") != NULL);
	CHECK(strchr(row(t, 0), '>') == NULL);

	/* A theme's color for a role, and a role of the program's own. */
	tam_tui_style_t red = {196, 17, TAM_TUI_BOLD};
	CHECK(tam_tui_style(t, TAM_TUI_COLORS_256, TAM_TUI_ROLE_PROGRAM, red) == 0);
	CHECK(tam_tui_style(t, TAM_TUI_COLORS_AUTO, 0, red) == -1);
	CHECK(tam_tui_style(t, TAM_TUI_COLORS_256, TAM_TUI_ROLES, red) == -1);
	tam_tui_frame_begin(t);
	tam_tui_put(t, top, 0, 0, "kw", 2, TAM_TUI_ROLE_PROGRAM);
	CHECK(finish(t) == 0);
	CHECK(strstr(sent, "\x1b[0;1;38;5;196;48;5;17mkw") != NULL);
	tam_tui_close(t);
}

/* ---- Status ----------------------------------------------------------- */

static void status_line(void)
{
	const tam_tui_status_t s = {.left = "Find: rep_   1 of 5",
				    .hints = "Enter Keep  Esc Cancel"};
	const tam_tui_status_t e = {
		.left = "Cannot open secret.txt: permission denied",
		.hints = "Esc Close", .version = "0.3.0"};
	char out[1024];
	CHECK(tam_tui_status_format(out, sizeof(out), 50, &s,
				    TAM_TUI_CHARS_UNICODE) == 50);
	CHECK(strcmp(out, " Enter Keep  Esc Cancel  Find: rep_   1 of 5      ") == 0);
	CHECK(tam_tui_status_format(out, sizeof(out), 36, &s,
				    TAM_TUI_CHARS_UNICODE) == 36);
	CHECK(strcmp(out, " Enter Keep  Find: rep_   1 of 5    ") == 0);
	CHECK(tam_tui_status_format(out, sizeof(out), 30, &e,
				    TAM_TUI_CHARS_ASCII) == 30);
	CHECK(strcmp(out, " Esc Close  Cannot open secr~ ") == 0);
	for (int width = 1; width <= 90; width++) {
		for (int k = 0; k < 2; k++) {
			size_t n = tam_tui_status_format(out, sizeof(out), width,
							 k ? &e : &s,
							 TAM_TUI_CHARS_UNICODE);
			CHECK(tam_uni_str_width(out, n) == width);
		}
	}
	tam_tui_status_t k = {.left = "", .hints = "y Sync  q Quit",
			      .version = "1.2.1", .name = "tam-knox"};
	CHECK(tam_tui_status_format(out, sizeof(out), 40, &k,
				    TAM_TUI_CHARS_ASCII) == 40);
	CHECK(strcmp(out, " y Sync  q Quit         tam-knox v1.2.1 ") == 0);
	k.left = "Saved";
	CHECK(tam_tui_status_format(out, sizeof(out), 40, &k,
				    TAM_TUI_CHARS_ASCII) == 40);
	CHECK(strcmp(out, " y Sync  q Quit  Saved  tam-knox v1.2.1 ") == 0);
	CHECK(tam_tui_status_format(out, sizeof(out), 32, &k,
				    TAM_TUI_CHARS_ASCII) == 32);
	CHECK(strcmp(out, " y Sync  q Quit  Saved   v1.2.1 ") == 0);
	for (int width = 1; width <= 90; width++) {
		size_t n = tam_tui_status_format(out, sizeof(out), width, &k,
						 TAM_TUI_CHARS_UNICODE);
		CHECK(tam_uni_str_width(out, n) == width);
	}
	const tam_tui_status_t tabbed = {.left = "a\tb"};
	CHECK(tam_tui_status_format(out, sizeof(out), 14, &tabbed,
				    TAM_TUI_CHARS_ASCII) == 14);
	CHECK(strcmp(out, " a       b    ") == 0);
	CHECK(tam_tui_status_format(out, 10, 40, &s, TAM_TUI_CHARS_ASCII) == 0);
	CHECK(out[0] == '\0');
}

/* ---- On a terminal ---------------------------------------------------- */

static size_t drain(int fd, char *buf, size_t cap)
{
	size_t n = 0;
	struct pollfd p = {fd, POLLIN, 0};
	while (n < cap - 1 && poll(&p, 1, 50) > 0) {
		ssize_t got = read(fd, buf + n, cap - 1 - n);
		if (got <= 0)
			break;
		n += (size_t)got;
	}
	buf[n] = '\0';
	return n;
}

static void on_a_pty(void)
{
	int master = posix_openpt(O_RDWR | O_NOCTTY);
	CHECK(master >= 0);
	CHECK(grantpt(master) == 0 && unlockpt(master) == 0);
	int slave = open(ptsname(master), O_RDWR | O_NOCTTY);
	CHECK(slave >= 0);
	tam_tty_t tty;
	CHECK(tam_tty_open(&tty, slave, slave) == 0);
	tam_tui_options_t o = {.tty = &tty};
	setenv("TAM_UI", "gui", 1);
	tam_tui_t *t = tam_tui_open(&o);
	CHECK(t != NULL);
	if (t == NULL)
		return;
	/* What it starts uses text too. */
	CHECK(strcmp(getenv("TAM_UI"), "tui") == 0);
	CHECK(tty.raw && tty.alt_screen && tty.cursor_hidden && tty.paste_on);
	static char buf[65536];
	drain(master, buf, sizeof(buf));
	CHECK(strstr(buf, "\x1b[?1049h") != NULL);

	sample(t);
	CHECK(tam_tui_frame_end(t) == 0);
	CHECK(drain(master, buf, sizeof(buf)) > 0);
	sample(t);
	CHECK(tam_tui_frame_end(t) == 0);
	CHECK(drain(master, buf, sizeof(buf)) == 0);

	CHECK(tam_tui_suspend(t) == 0);
	CHECK(!tty.raw && !tty.alt_screen && !tty.cursor_hidden);
	sample(t);
	drain(master, buf, sizeof(buf));
	CHECK(tam_tui_frame_end(t) == 0); /* suspended: nothing */
	CHECK(drain(master, buf, sizeof(buf)) == 0);
	CHECK(tam_tui_resume(t) == 0);
	CHECK(tty.raw && tty.alt_screen && tty.cursor_hidden);
	sample(t);
	CHECK(tam_tui_frame_end(t) == 0);
	CHECK(drain(master, buf, sizeof(buf)) > 100);

	/* The cursor shows and hides through tam_tty. */
	sample(t);
	tam_tui_cursor(t, tam_tui_screen(t), 1, 1);
	CHECK(tam_tui_frame_end(t) == 0);
	CHECK(!tty.cursor_hidden);
	drain(master, buf, sizeof(buf));
	CHECK(strstr(buf, "\x1b[?25h") != NULL);
	sample(t);
	CHECK(tam_tui_frame_end(t) == 0);
	CHECK(tty.cursor_hidden);
	drain(master, buf, sizeof(buf));

	/* A full redraw after too-small must still restore the cursor. */
	CHECK(tam_tui_resize(t, 4, 18) == 0);
	sample(t);
	tam_tui_cursor(t, tam_tui_screen(t), 1, 1);
	CHECK(tam_tui_frame_end(t) == 0);
	CHECK(tty.cursor_hidden);
	drain(master, buf, sizeof(buf));
	CHECK(tam_tui_resize(t, 24, 80) == 0);
	sample(t);
	tam_tui_cursor(t, tam_tui_screen(t), 1, 1);
	CHECK(tam_tui_frame_end(t) == 0);
	CHECK(!tty.cursor_hidden);
	drain(master, buf, sizeof(buf));
	CHECK(strstr(buf, "\x1b[?25h") != NULL);

	tam_tui_close(t);
	CHECK(!tty.raw && !tty.alt_screen && !tty.cursor_hidden && !tty.paste_on);

	/* A cursor requested on the very first frame must appear immediately. */
	CHECK(tam_tty_open(&tty, slave, slave) == 0);
	t = tam_tui_open(&o);
	CHECK(t != NULL);
	if (t != NULL) {
		CHECK(tty.cursor_hidden);
		drain(master, buf, sizeof(buf));
		sample(t);
		tam_tui_cursor(t, tam_tui_screen(t), 1, 1);
		CHECK(tam_tui_frame_end(t) == 0);
		CHECK(!tty.cursor_hidden);
		drain(master, buf, sizeof(buf));
		CHECK(strstr(buf, "\x1b[?25h") != NULL);
		tam_tui_close(t);
	}
	close(slave);
	close(master);
}

static void list_headers(void)
{
	static const tam_tui_column_t columns[] = {
		{{10, 1, 2}, false, "Name ^", "sort-name", TAM_TUI_ROLE_TITLE,
		 TAM_TUI_ROLE_ACCENT},
		{{8, 0, 1}, true, "Size", "sort-size", 0, 0},
	};
	const tam_tui_list_model_t model = {.count = many, .row = many_row,
					    .columns = columns, .ncolumns = 2};
	tam_tui_t *t = open_screen(12, 40, TAM_TUI_COLORS_256,
				   TAM_TUI_CHARS_UNICODE);
	tam_tui_list_t list = {0};
	CHECK(tam_tui_hover(t, true) == 0);
	tam_tui_frame_begin(t);
	tam_tui_list_draw(t, tam_tui_body(t), &list, &model, true);
	CHECK(finish(t) == 0);
	/* Body has 10 rows; 1 is header, so 9 data rows fit. */
	CHECK(list.page == 9);
	ROW(t, 1, "  Name ^                            Size");
	CHECK(role(t, 1, 2) == TAM_TUI_ROLE_TITLE);
	CHECK(role(t, 1, 20) == TAM_TUI_ROLE_TITLE);
	CHECK(role(t, 1, 36) == TAM_TUI_ROLE_DIM);
	ROW(t, 2, "> file 0                             0 B");
	/* Current focused row keeps CURRENT role; other rows use cell_role. */
	CHECK(role(t, 2, 2) == TAM_TUI_ROLE_CURRENT);
	CHECK(role(t, 3, 2) == TAM_TUI_ROLE_ACCENT);
	CHECK(role(t, 3, 36) == TAM_TUI_ROLE_TEXT);

	/* Clicking a header emits its action. */
	tam_tui_hit_t hit;
	CHECK(tam_tui_hit(t, 1, 2, &hit) && hit.kind == TAM_TUI_HIT_ACTION &&
	      strcmp(hit.action, "sort-name") == 0);
	CHECK(tam_tui_hit(t, 1, 36, &hit) && hit.kind == TAM_TUI_HIT_ACTION &&
	      strcmp(hit.action, "sort-size") == 0);
	const char *click_size = "\x1b[<0;37;2M\x1b[<0;37;2m";
	CHECK(tam_tui_feed(t, click_size, strlen(click_size)) ==
	      (int)strlen(click_size));
	tam_tui_event_t ev;
	CHECK(tam_tui_next(t, &ev) == 1 && ev.type == TAM_TUI_EVENT_ACTION &&
	      ev.clicked && strcmp(ev.action, "sort-size") == 0);
	CHECK(tam_tui_next(t, &ev) == 0);

	/* Hovering the header does not move list selection. */
	list.current = 3;
	const char *hover_hdr = "\x1b[<35;3;2M";
	CHECK(tam_tui_feed(t, hover_hdr, strlen(hover_hdr)) ==
	      (int)strlen(hover_hdr));
	CHECK(tam_tui_next(t, &ev) == 0 && list.current == 3);

	tam_tui_close(t);
}

static void styled_text(void)
{
	tam_tui_t *t = open_screen(8, 50, TAM_TUI_COLORS_256,
				    TAM_TUI_CHARS_UNICODE);
	tam_tui_rect_t area = tam_tui_body(t);
	tam_tui_style_t style = {TAM_TUI_RGB(0xffa020), 25, TAM_TUI_ITALIC};
	tam_tui_truecolor(t, true);
	for (int i = 0; i < 2; i++) {
		tam_tui_frame_begin(t);
		CHECK(tam_tui_put_styled(t, area, 0, 0, "e\xcc\x81\xe5\xad\x97",
					 TAM_TUI_NUL, style) == 3);
		CHECK(finish(t) == 0);
		if (i == 0)
			CHECK(strstr(sent, ";3;38;2;255;160;32;48;5;25m") != NULL);
		else
			CHECK(sent_len == 0);
	}
	tam_tui_frame_begin(t);
	style.fg = TAM_TUI_RGB(0xffa021);
	tam_tui_put_styled(t, area, 0, 0, "e\xcc\x81\xe5\xad\x97", TAM_TUI_NUL, style);
	CHECK(finish(t) == 0 && strstr(sent, "255;160;33") != NULL);
	tam_tui_close(t);

	t = open_screen(8, 50, TAM_TUI_COLORS_8, TAM_TUI_CHARS_ASCII);
	tam_tui_truecolor(t, true);
	tam_tui_frame_begin(t);
	tam_tui_put_styled(t, tam_tui_body(t), 0, 0, "console", TAM_TUI_NUL, style);
	CHECK(finish(t) == 0 && strstr(sent, ";38;2;") == NULL &&
	      strstr(sent, ";38;5;") == NULL);
	tam_tui_close(t);
}

int main(void)
{
	setlocale(LC_CTYPE, "C.UTF-8");
	unsetenv("NO_COLOR");
	sizes_and_colors();
	small_and_resized();
	random_frames();
	hostile_names();
	long_list();
	list_headers();
	tree();
	views();
	splits_and_tabs();
	status_line();
	styled_text();
	on_a_pty();
	tam_vte_term_free(&term);
	CHECK_DONE("test_tui");
}
