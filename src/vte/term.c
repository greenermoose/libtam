/* What each control, escape and CSI sequence does to the screen. The
 * meanings follow xterm's ctlseqs and the DEC manuals; where they differ,
 * xterm wins, since TERM says xterm-256color. */
#include "tam_vte_term.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <tam_uni.h>
#include <tam.h>

#define TERM_MAX_DIM 4096

static struct tam_vte_cell blank(const struct tam_vte_term *t)
{
	/* Erasing uses the current background (xterm's bce). */
	return (struct tam_vte_cell){ ' ', { 0, 0 }, TAM_VTE_COLOR_DEFAULT, t->pen.bg, 0, 0, 0 };
}

static void mark_row(struct tam_vte_term *t, int y)
{
	if (y >= 0 && y < t->rows && t->dirty_rows != NULL) {
		t->dirty_rows[y] = true;
		t->dirty = true;
	}
}

static void mark_rows(struct tam_vte_term *t, int y0, int y1)
{
	if (y0 < 0)
		y0 = 0;
	if (y1 > t->rows)
		y1 = t->rows;
	for (int y = y0; y < y1; y++)
		mark_row(t, y);
}

static void mark_all(struct tam_vte_term *t)
{
	t->full_dirty = true;
	t->dirty = true;
	mark_rows(t, 0, t->rows);
}

static void fill(struct tam_vte_term *t, int x0, int y, int x1)
{
	struct tam_vte_cell b = blank(t);
	if (y < 0 || y >= t->rows)
		return;
	if (x0 < 0)
		x0 = 0;
	if (x1 > t->cols)
		x1 = t->cols;
	for (int x = x0; x < x1; x++)
		*tam_vte_term_cell(t, x, y) = b;
	mark_row(t, y);
}

static void fill_rows(struct tam_vte_term *t, int y0, int y1)
{
	if (y0 < 0)
		y0 = 0;
	if (y1 > t->rows)
		y1 = t->rows;
	for (int y = y0; y < y1; y++)
		fill(t, 0, y, t->cols);
}

static void clear_grid(struct tam_vte_cell *cells, int cols, int rows)
{
	struct tam_vte_cell b = { ' ', { 0, 0 }, TAM_VTE_COLOR_DEFAULT, TAM_VTE_COLOR_DEFAULT, 0, 0, 0 };
	size_t n = (size_t)cols * (size_t)rows;
	for (size_t i = 0; i < n; i++)
		cells[i] = b;
}

static void sb_clear(struct tam_vte_term *t)
{
	for (int i = 0; i < t->sb_count; i++) {
		int idx = (t->sb_head + i) % TAM_VTE_SB_RING_CAP;
		free(t->sb_pages[idx].cells);
		t->sb_pages[idx].cells = NULL;
		t->sb_pages[idx].cols = 0;
		t->sb_pages[idx].used = 0;
	}
	t->sb_head = 0;
	t->sb_count = 0;
	t->sb_len = 0;
	t->view_offset = 0;
}

static void sb_push_row(struct tam_vte_term *t, const struct tam_vte_cell *row)
{
	struct tam_vte_sb_page *tail = NULL;
	if (t->sb_count > 0) {
		int idx = (t->sb_head + t->sb_count - 1) % TAM_VTE_SB_RING_CAP;
		tail = &t->sb_pages[idx];
	}
	if (tail == NULL || tail->used >= TAM_VTE_SB_PAGE_ROWS || tail->cols != t->cols) {
		if (t->sb_count == TAM_VTE_SB_RING_CAP) {
			struct tam_vte_sb_page *old = &t->sb_pages[t->sb_head];
			t->sb_len -= old->used;
			free(old->cells);
			old->cells = NULL;
			t->sb_head = (t->sb_head + 1) % TAM_VTE_SB_RING_CAP;
			t->sb_count--;
		}
		int idx = (t->sb_head + t->sb_count) % TAM_VTE_SB_RING_CAP;
		tail = &t->sb_pages[idx];
		tail->cells = malloc((size_t)TAM_VTE_SB_PAGE_ROWS * (size_t)t->cols *
			sizeof(*tail->cells));
		if (tail->cells == NULL)
			return;
		tail->cols = t->cols;
		tail->used = 0;
		t->sb_count++;
	}
	memcpy(tail->cells + (size_t)tail->used * (size_t)tail->cols, row,
		(size_t)t->cols * sizeof(*row));
	tail->used++;
	t->sb_len++;
	if (t->view_offset > 0)
		t->view_offset++;
	/* Evict oldest page once total exceeds TAM_VTE_SB_MAX_ROWS. */
	while (t->sb_count > 0) {
		struct tam_vte_sb_page *old = &t->sb_pages[t->sb_head];
		if (t->sb_len - old->used < TAM_VTE_SB_MAX_ROWS)
			break;
		t->sb_len -= old->used;
		free(old->cells);
		old->cells = NULL;
		t->sb_head = (t->sb_head + 1) % TAM_VTE_SB_RING_CAP;
		t->sb_count--;
	}
	if (t->view_offset > t->sb_len)
		t->view_offset = t->sb_len;
}

static void links_clear(struct tam_vte_term *t)
{
	for (size_t i = 0; i < TAM_VTE_LINK_MAX; i++) {
		free(t->links[i].uri);
		free(t->links[i].user_id);
		t->links[i].id = 0;
		t->links[i].uri = NULL;
		t->links[i].user_id = NULL;
	}
	t->link_cursor = 0;
	t->hover_link_id = 0;
}

static void reset(struct tam_vte_term *t)
{
	if (t->alt_screen) {
		struct tam_vte_cell *tmp = t->cells;
		t->cells = t->alt_cells;
		t->alt_cells = tmp;
		t->alt_screen = false;
	}
	sb_clear(t);
	links_clear(t);
	free(t->cwd);
	t->cwd = NULL;
	t->title[0] = '\0';
	t->title_dirty = true;
	tam_vte_term_osc52_clear_write(t);
	t->osc52_read_pending = false;
	memset(&t->notify, 0, sizeof(t->notify));
	memset(&t->notify_acc, 0, sizeof(t->notify_acc));
	t->progress_state = TAM_VTE_PROGRESS_NONE;
	t->progress_pct = 0;
	t->progress_dirty = true;
	t->pal = t->default_pal;
	t->pen = (struct tam_vte_pen){ TAM_VTE_COLOR_DEFAULT, TAM_VTE_COLOR_DEFAULT, 0, 0 };
	t->cx = t->cy = 0;
	t->scroll_top = 0;
	t->scroll_bottom = t->rows - 1;
	t->wrap_next = false;
	t->origin_mode = false;
	t->insert_mode = false;
	t->dec_gfx = false;
	t->cursor_style = TAM_VTE_CURSOR_BLOCK;
	t->cursor_visible = true;
	t->autowrap = true;
	t->app_cursor = false;
	t->app_keypad = false;
	t->mouse_mode = TAM_VTE_MOUSE_NONE;
	t->mouse_sgr = false;
	t->bracketed_paste = false;
	t->sync_output = false;
	t->graphemes = t->graphemes_default;
	t->gc_valid = false;
	memset(t->kitty_kbd, 0, sizeof(t->kitty_kbd));
	t->kitty_kbd_top[0] = 0;
	t->kitty_kbd_top[1] = 0;
	t->saved = (struct tam_vte_saved){ 0, 0, false, false, false, t->pen };
	t->alt_saved = t->saved;
	fill_rows(t, 0, t->rows);
	if (t->alt_cells != NULL)
		clear_grid(t->alt_cells, t->cols, t->rows);
	mark_all(t);
}

int tam_vte_term_init(struct tam_vte_term *t, int cols, int rows)
{
	memset(t, 0, sizeof(*t));
	if (cols < 1 || rows < 1 || cols > TERM_MAX_DIM || rows > TERM_MAX_DIM)
		return -1;
	size_t n = (size_t)cols * (size_t)rows;
	t->cells = malloc(n * sizeof(*t->cells));
	t->alt_cells = malloc(n * sizeof(*t->alt_cells));
	t->dirty_rows = calloc((size_t)rows, sizeof(*t->dirty_rows));
	if (t->cells == NULL || t->alt_cells == NULL || t->dirty_rows == NULL) {
		tam_vte_term_free(t);
		return -1;
	}
	t->cols = cols;
	t->rows = rows;
	t->next_link_id = 1;
	t->osc52_policy = TAM_VTE_OSC52_WRITE;
	t->graphemes_default = true;
	tam_vte_term_set_identity(t, NULL, NULL);
	tam_vte_palette_default(&t->default_pal);
	t->pal = t->default_pal;
	if (gethostname(t->hostname, sizeof(t->hostname) - 1) == 0)
		t->hostname[sizeof(t->hostname) - 1] = '\0';
	else
		t->hostname[0] = '\0';
	tam_vte_vt_init(&t->vt);
	reset(t);
	t->title_dirty = false;
	return 0;
}

/* Copies printable ASCII only: the text goes into an escape sequence. */
static void copy_identity(char *out, size_t cap, const char *in,
	const char *fallback)
{
	size_t n = 0;
	if (in == NULL || in[0] == '\0')
		in = fallback;
	for (; *in != '\0' && n + 1 < cap; in++)
		if (*in > ' ' && *in < 0x7f)
			out[n++] = *in;
	out[n] = '\0';
}

void tam_vte_term_set_identity(struct tam_vte_term *t, const char *program,
	const char *version)
{
	copy_identity(t->program, sizeof(t->program), program, "tam-vte");
	copy_identity(t->version, sizeof(t->version), version, "0");
}

void tam_vte_term_free(struct tam_vte_term *t)
{
	tam_vte_vt_free(&t->vt);
	sb_clear(t);
	links_clear(t);
	free(t->cwd);
	t->cwd = NULL;
	tam_vte_term_osc52_clear_write(t);
	free(t->cells);
	free(t->alt_cells);
	free(t->dirty_rows);
	t->cells = NULL;
	t->alt_cells = NULL;
	t->dirty_rows = NULL;
	free(t->cpool);
	t->cpool = NULL;
	t->cpool_len = t->cpool_cap = 0;
}

static struct tam_vte_cell *resize_grid(const struct tam_vte_cell *old, int old_cols,
	int old_rows, int new_cols, int new_rows, int skip)
{
	struct tam_vte_cell *cells = malloc((size_t)new_cols * (size_t)new_rows *
		sizeof(*cells));
	if (cells == NULL)
		return NULL;
	struct tam_vte_cell b = { ' ', { 0, 0 }, TAM_VTE_COLOR_DEFAULT, TAM_VTE_COLOR_DEFAULT, 0, 0, 0 };
	for (int y = 0; y < new_rows; y++) {
		for (int x = 0; x < new_cols; x++) {
			int oy = y + skip;
			struct tam_vte_cell c = b;
			if (oy >= 0 && oy < old_rows && x < old_cols)
				c = old[(size_t)oy * (size_t)old_cols + (size_t)x];
			/* A wide character cut at the new right edge. */
			if (x == new_cols - 1 && c.cp != TAM_VTE_CELL_WIDE_TAIL &&
			    x + 1 < old_cols && oy >= 0 && oy < old_rows &&
			    old[(size_t)oy * (size_t)old_cols + (size_t)(x + 1)].cp ==
				    TAM_VTE_CELL_WIDE_TAIL) {
				c.cp = ' ';
				c.ncomb = 0;
			}
			cells[(size_t)y * (size_t)new_cols + (size_t)x] = c;
		}
	}
	return cells;
}

int tam_vte_term_resize(struct tam_vte_term *t, int cols, int rows)
{
	if (cols < 1 || rows < 1 || cols > TERM_MAX_DIM || rows > TERM_MAX_DIM)
		return -1;
	if (cols == t->cols && rows == t->rows)
		return 0;
	/* Drop rows from the top when the cursor would fall off. */
	int skip = t->cy - (rows - 1);
	if (skip < 0)
		skip = 0;
	struct tam_vte_cell *cells = resize_grid(t->cells, t->cols, t->rows, cols,
		rows, skip);
	struct tam_vte_cell *alt = resize_grid(t->alt_cells, t->cols, t->rows, cols,
		rows, t->alt_screen ? skip : 0);
	bool *dirty_rows = calloc((size_t)rows, sizeof(*dirty_rows));
	if (cells == NULL || alt == NULL || dirty_rows == NULL) {
		free(cells);
		free(alt);
		free(dirty_rows);
		return -1;
	}
	free(t->cells);
	free(t->alt_cells);
	free(t->dirty_rows);
	t->cells = cells;
	t->alt_cells = alt;
	t->dirty_rows = dirty_rows;
	t->cols = cols;
	t->rows = rows;
	t->cy -= skip;
	if (t->cy < 0)
		t->cy = 0;
	if (t->cx >= cols)
		t->cx = cols - 1;
	t->wrap_next = false;
	t->scroll_top = 0;
	t->scroll_bottom = rows - 1;
	if (t->view_offset > t->sb_len)
		t->view_offset = t->sb_len;
	if (t->saved.cx >= cols)
		t->saved.cx = cols - 1;
	if (t->saved.cy >= rows)
		t->saved.cy = rows - 1;
	if (t->alt_saved.cx >= cols)
		t->alt_saved.cx = cols - 1;
	if (t->alt_saved.cy >= rows)
		t->alt_saved.cy = rows - 1;
	mark_all(t);
	return 0;
}

static void scroll_up(struct tam_vte_term *t, int top, int bot, int n)
{
	if (top < 0)
		top = 0;
	if (bot >= t->rows)
		bot = t->rows - 1;
	int count = bot - top + 1;
	if (n > count)
		n = count;
	if (n <= 0)
		return;
	if (!t->alt_screen && top == 0 && bot == t->rows - 1) {
		for (int i = 0; i < n; i++)
			sb_push_row(t, tam_vte_term_cell(t, 0, i));
	}
	memmove(tam_vte_term_cell(t, 0, top), tam_vte_term_cell(t, 0, top + n),
		(size_t)(count - n) * (size_t)t->cols * sizeof(struct tam_vte_cell));
	fill_rows(t, bot - n + 1, bot + 1);
	if (t->view_offset > 0)
		mark_all(t);
	else
		mark_rows(t, top, bot + 1);
}

static void scroll_down(struct tam_vte_term *t, int top, int bot, int n)
{
	if (top < 0)
		top = 0;
	if (bot >= t->rows)
		bot = t->rows - 1;
	int count = bot - top + 1;
	if (n > count)
		n = count;
	if (n <= 0)
		return;
	memmove(tam_vte_term_cell(t, 0, top + n), tam_vte_term_cell(t, 0, top),
		(size_t)(count - n) * (size_t)t->cols * sizeof(struct tam_vte_cell));
	fill_rows(t, top, top + n);
	mark_rows(t, top, bot + 1);
}

static void linefeed(struct tam_vte_term *t)
{
	if (t->cy == t->scroll_bottom)
		scroll_up(t, t->scroll_top, t->scroll_bottom, 1);
	else if (t->cy < t->rows - 1)
		t->cy++;
	t->wrap_next = false;
	mark_row(t, t->cy);
}

static void move_to(struct tam_vte_term *t, int x, int y)
{
	t->cx = x < 0 ? 0 : x >= t->cols ? t->cols - 1 : x;
	t->cy = y < 0 ? 0 : y >= t->rows ? t->rows - 1 : y;
	t->wrap_next = false;
	mark_row(t, t->cy);
}

static void move_to_origin(struct tam_vte_term *t, int x, int y)
{
	if (t->origin_mode) {
		int min_y = t->scroll_top;
		int max_y = t->scroll_bottom;
		y += min_y;
		if (y < min_y)
			y = min_y;
		if (y > max_y)
			y = max_y;
	}
	move_to(t, x, y);
}

/* Overwriting half of a wide character blanks the other half. */
static void unwide(struct tam_vte_term *t, int x, int y)
{
	struct tam_vte_cell *c = tam_vte_term_cell(t, x, y);
	if (c->cp == TAM_VTE_CELL_WIDE_TAIL && x > 0) {
		struct tam_vte_cell *head = tam_vte_term_cell(t, x - 1, y);
		head->cp = ' ';
		head->ncomb = 0;
	}
	if (x + 1 < t->cols && tam_vte_term_cell(t, x + 1, y)->cp == TAM_VTE_CELL_WIDE_TAIL) {
		struct tam_vte_cell *tail = tam_vte_term_cell(t, x + 1, y);
		tail->cp = ' ';
		tail->ncomb = 0;
	}
}

/* Insert or delete n cells at the cursor, within the line. */
static void shift_cells(struct tam_vte_term *t, int n, bool insert)
{
	int x = t->cx, room = t->cols - x;
	if (n > room)
		n = room;
	if (n <= 0)
		return;
	struct tam_vte_cell *row = tam_vte_term_cell(t, 0, t->cy);
	unwide(t, x, t->cy);
	if (insert) {
		memmove(row + x + n, row + x, (size_t)(room - n) * sizeof(*row));
		fill(t, x, t->cy, x + n);
	} else {
		memmove(row + x, row + x + n, (size_t)(room - n) * sizeof(*row));
		fill(t, t->cols - n, t->cy, t->cols);
	}
	t->wrap_next = false;
	mark_row(t, t->cy);
}

static uint32_t dec_gfx_map(uint32_t cp)
{
	static const uint32_t map[32] = {
		' ',    0x25c6, 0x2592, 0x2409, 0x240c, 0x240d, 0x240a, 0x00b0,
		0x00b1, 0x2424, 0x240b, 0x2518, 0x2510, 0x250c, 0x2514, 0x253c,
		0x23ba, 0x23bb, 0x2500, 0x23bc, 0x23bd, 0x251c, 0x2524, 0x2534,
		0x252c, 0x2502, 0x2264, 0x2265, 0x03c0, 0x2260, 0x00a3, 0x00b7,
	};
	return map[cp - 0x5f];
}

/* ---- Grapheme clusters (DEC mode 2027) --------------------------------- */

#define TAM_VTE_CPOOL_MAX 65536u

size_t tam_vte_cell_comb(const struct tam_vte_term *t, const struct tam_vte_cell *c,
	const uint32_t **out)
{
	if (c->ncomb & TAM_VTE_CELL_COMB_POOL) {
		*out = t->cpool + c->comb[0];
		return c->comb[1];
	}
	*out = c->comb;
	return c->ncomb;
}

/* Store n code points in the pool (reusing a recent identical run) and set
 * *off. False when the pool is full. */
static bool cpool_put(struct tam_vte_term *t, const uint32_t *cps, size_t n,
	uint32_t *off)
{
	size_t from = t->cpool_len > 256 ? t->cpool_len - 256 : 0;
	for (size_t i = from; i + n <= t->cpool_len; i++) {
		if (memcmp(t->cpool + i, cps, n * sizeof(*cps)) == 0) {
			*off = (uint32_t)i;
			return true;
		}
	}
	if (t->cpool_len + n > TAM_VTE_CPOOL_MAX)
		return false;
	if (t->cpool_len + n > t->cpool_cap) {
		size_t cap = t->cpool_cap ? t->cpool_cap * 2 : 256;
		while (cap < t->cpool_len + n)
			cap *= 2;
		if (cap > TAM_VTE_CPOOL_MAX)
			cap = TAM_VTE_CPOOL_MAX;
		uint32_t *p = realloc(t->cpool, cap * sizeof(*p));
		if (p == NULL)
			return false;
		t->cpool = p;
		t->cpool_cap = cap;
	}
	memcpy(t->cpool + t->cpool_len, cps, n * sizeof(*cps));
	*off = (uint32_t)t->cpool_len;
	t->cpool_len += n;
	return true;
}

/* Add cp to c's cluster. False when it cannot be kept. */
static bool cell_cluster_add(struct tam_vte_term *t, struct tam_vte_cell *c, uint32_t cp)
{
	if (!(c->ncomb & TAM_VTE_CELL_COMB_POOL) && c->ncomb < TAM_VTE_CELL_COMB_MAX) {
		c->comb[c->ncomb++] = cp;
		return true;
	}
	const uint32_t *old = NULL;
	size_t n = tam_vte_cell_comb(t, c, &old);
	if (n + 1 >= TAM_VTE_CLUSTER_MAX)
		return false;
	uint32_t tmp[TAM_VTE_CLUSTER_MAX];
	memcpy(tmp, old, n * sizeof(*tmp));
	tmp[n] = cp;
	uint32_t off = 0;
	if (!cpool_put(t, tmp, n + 1, &off))
		return false;
	c->comb[0] = off;
	c->comb[1] = (uint32_t)(n + 1);
	c->ncomb = TAM_VTE_CELL_COMB_POOL;
	return true;
}

static int cell_cluster_width(const struct tam_vte_term *t, const struct tam_vte_cell *c)
{
	char u8[TAM_VTE_CLUSTER_MAX * 4];
	size_t len = tam_utf8_encode(c->cp, u8);
	const uint32_t *more = NULL;
	size_t n = tam_vte_cell_comb(t, c, &more);
	for (size_t i = 0; i < n && len + 4 <= sizeof(u8); i++)
		len += tam_utf8_encode(more[i], u8 + len);
	return tam_uni_cluster_width(u8, len);
}

/* Join cp to the cluster just printed. False when cp starts a new one. */
static bool cluster_join(struct tam_vte_term *t, uint32_t cp)
{
	if (!t->graphemes || !t->gc_valid || t->gc_cx != t->cx ||
	    t->gc_cy != t->cy || t->gc_wrap != t->wrap_next) {
		t->gc_state = 0;
		t->gc_last = cp;
		return false;
	}
	bool brk = tam_uni_grapheme_break(t->gc_last, cp, &t->gc_state);
	t->gc_last = cp;
	if (brk)
		return false;
	struct tam_vte_cell *c = tam_vte_term_cell(t, t->gc_x, t->gc_y);
	if (c->cp != t->gc_base)
		return false;
	bool wide = t->gc_x + 1 < t->cols &&
		tam_vte_term_cell(t, t->gc_x + 1, t->gc_y)->cp == TAM_VTE_CELL_WIDE_TAIL;
	if (!cell_cluster_add(t, c, cp))
		return true; /* too long to keep: drop it, keep the width */
	if (!wide && cell_cluster_width(t, c) == 2 && !t->wrap_next &&
	    t->cx == t->gc_x + 1 && t->cx < t->cols) {
		/* A flag, VS16 or keycap made the cluster wide. */
		unwide(t, t->cx, t->cy);
		struct tam_vte_cell *tail = tam_vte_term_cell(t, t->cx, t->cy);
		*tail = *c;
		tail->cp = TAM_VTE_CELL_WIDE_TAIL;
		tail->ncomb = 0;
		if (t->cx + 1 >= t->cols) {
			t->cx = t->cols - 1;
			t->wrap_next = t->autowrap;
		} else {
			t->cx++;
		}
	}
	mark_row(t, t->gc_y);
	t->gc_cx = t->cx;
	t->gc_cy = t->cy;
	t->gc_wrap = t->wrap_next;
	return true;
}

void tam_vte_term_print(struct tam_vte_term *t, uint32_t cp)
{
	if (t->dec_gfx && cp >= 0x5f && cp <= 0x7e)
		cp = dec_gfx_map(cp);

	if (cluster_join(t, cp))
		return;
	int w = tam_uni_width(cp);
	if (w == 0) {
		t->gc_valid = false;
		if (cp < 0x20)
			return;
		int px = t->wrap_next ? t->cx : (t->cx > 0 ? t->cx - 1 : -1);
		if (px < 0)
			return;
		struct tam_vte_cell *prev = tam_vte_term_cell(t, px, t->cy);
		if (prev->cp == TAM_VTE_CELL_WIDE_TAIL && px > 0)
			prev = tam_vte_term_cell(t, px - 1, t->cy);
		if (prev->cp != TAM_VTE_CELL_WIDE_TAIL && prev->ncomb < TAM_VTE_CELL_COMB_MAX) {
			prev->comb[prev->ncomb++] = cp;
			mark_row(t, t->cy);
		}
		return;
	}
	if (w < 0 || w > t->cols) {
		t->gc_valid = false;
		return;
	}
	if (t->wrap_next && t->autowrap) {
		t->cx = 0;
		linefeed(t);
	}
	if (t->cx + w > t->cols) {
		if (!t->autowrap)
			return;
		fill(t, t->cx, t->cy, t->cols);
		t->cx = 0;
		linefeed(t);
	}
	if (t->insert_mode)
		shift_cells(t, w, true);
	unwide(t, t->cx, t->cy);
	struct tam_vte_cell *c = tam_vte_term_cell(t, t->cx, t->cy);
	*c = (struct tam_vte_cell){
		cp, { 0, 0 }, t->pen.fg, t->pen.bg, t->pen.attrs, 0,
		t->pen.link_id
	};
	if (w == 2) {
		unwide(t, t->cx + 1, t->cy);
		c[1] = *c;
		c[1].cp = TAM_VTE_CELL_WIDE_TAIL;
	}
	mark_row(t, t->cy);
	t->gc_x = t->cx;
	t->gc_y = t->cy;
	t->gc_base = cp;
	if (t->cx + w >= t->cols) {
		t->cx = t->cols - 1;
		t->wrap_next = t->autowrap;
	} else {
		t->cx += w;
		t->wrap_next = false;
	}
	t->gc_valid = true;
	t->gc_cx = t->cx;
	t->gc_cy = t->cy;
	t->gc_wrap = t->wrap_next;
}

void tam_vte_term_control(struct tam_vte_term *t, unsigned char c)
{
	switch (c) {
	case '\b':
		if (t->cx > 0)
			t->cx--;
		t->wrap_next = false;
		break;
	case '\t': {
		int x = (t->cx / 8 + 1) * 8;
		t->cx = x >= t->cols ? t->cols - 1 : x;
		t->wrap_next = false;
		break;
	}
	case '\n':
	case '\v':
	case '\f':
		linefeed(t);
		break;
	case '\r':
		t->cx = 0;
		t->wrap_next = false;
		break;
	default:
		/* BEL, SO, SI and the rest: nothing yet. */
		return;
	}
	mark_row(t, t->cy);
}

void tam_vte_term_reply(struct tam_vte_term *t, const void *data, size_t len)
{
	if (t->reply_len + len <= sizeof(t->reply)) {
		memcpy(t->reply + t->reply_len, data, len);
		t->reply_len += len;
	}
}

void tam_vte_term_mark_all(struct tam_vte_term *t)
{
	mark_all(t);
}

static void reply(struct tam_vte_term *t, const char *s)
{
	tam_vte_term_reply(t, s, strlen(s));
}

static void save_cursor(struct tam_vte_term *t)
{
	t->saved = (struct tam_vte_saved){
		t->cx, t->cy, t->wrap_next, t->origin_mode, t->dec_gfx, t->pen
	};
}

static void restore_cursor(struct tam_vte_term *t)
{
	t->origin_mode = t->saved.origin;
	t->dec_gfx = t->saved.dec_gfx;
	move_to(t, t->saved.cx, t->saved.cy);
	t->wrap_next = t->saved.wrap_next;
	t->pen = t->saved.pen;
}

void tam_vte_term_esc(struct tam_vte_term *t, char inter, char final)
{
	if (inter == '(') {
		if (final == '0')
			t->dec_gfx = true;
		else if (final == 'B')
			t->dec_gfx = false;
		return;
	}
	if (inter != 0)
		return;
	switch (final) {
	case '7':
		save_cursor(t);
		break;
	case '8':
		restore_cursor(t);
		break;
	case 'D':
		linefeed(t);
		break;
	case 'E':
		t->cx = 0;
		linefeed(t);
		break;
	case 'M':
		if (t->cy == t->scroll_top)
			scroll_down(t, t->scroll_top, t->scroll_bottom, 1);
		else if (t->cy > 0)
			t->cy--;
		t->wrap_next = false;
		mark_row(t, t->cy);
		break;
	case 'c':
		reset(t);
		break;
	case '=':
		t->app_keypad = true;
		break;
	case '>':
		t->app_keypad = false;
		break;
	default:
		return;
	}
	mark_row(t, t->cy);
}

static int arg(const struct tam_vte_csi *c, int i, int dflt)
{
	if (i >= c->n || c->p[i] == 0)
		return dflt;
	return c->p[i];
}

/* 38 and 48: 5;n or 2;r;g;b, with ';' or ':' between. Returns how many
 * parameters after the 38 or 48 were used. */
static int extended_color(const struct tam_vte_csi *c, int i, uint32_t *out)
{
	if (i + 1 >= c->n)
		return c->n - i - 1;
	int kind = c->p[i + 1];
	if (kind == 5 && i + 2 < c->n) {
		*out = TAM_VTE_COLOR_INDEX(c->p[i + 2] & 0xff);
		return 2;
	}
	if (kind == 2) {
		/* 38:2:<colorspace>:r:g:b has one more field than 38;2;r;g;b. */
		int j = i + 2;
		if (c->sub[i + 1] && i + 5 < c->n && c->sub[i + 5])
			j++;
		if (j + 2 < c->n) {
			uint32_t r = (uint32_t)c->p[j] & 0xff;
			uint32_t g = (uint32_t)c->p[j + 1] & 0xff;
			uint32_t b = (uint32_t)c->p[j + 2] & 0xff;
			*out = TAM_VTE_COLOR_RGB(r << 16 | g << 8 | b);
			return j + 2 - i;
		}
	}
	return c->n - i - 1;
}

static void sgr(struct tam_vte_term *t, const struct tam_vte_csi *c)
{
	struct tam_vte_pen *p = &t->pen;
	if (c->n == 0) {
		uint32_t lid = p->link_id;
		*p = (struct tam_vte_pen){ 0, 0, 0, lid };
		return;
	}
	for (int i = 0; i < c->n; i++) {
		int v = c->p[i];
		if (i > 0 && c->sub[i])
			continue; /* sub-parameters we do not use (4:3 curly) */
		switch (v) {
		case 0: {
			uint32_t lid = p->link_id;
			*p = (struct tam_vte_pen){ 0, 0, 0, lid };
			break;
		}
		case 1: p->attrs |= TAM_VTE_ATTR_BOLD; break;
		case 2: p->attrs |= TAM_VTE_ATTR_DIM; break;
		case 3: p->attrs |= TAM_VTE_ATTR_ITALIC; break;
		case 4: p->attrs |= TAM_VTE_ATTR_UNDERLINE; break;
		case 5: p->attrs |= TAM_VTE_ATTR_BLINK; break;
		case 7: p->attrs |= TAM_VTE_ATTR_INVERSE; break;
		case 8: p->attrs |= TAM_VTE_ATTR_HIDDEN; break;
		case 9: p->attrs |= TAM_VTE_ATTR_STRIKE; break;
		case 21: p->attrs |= TAM_VTE_ATTR_UNDERLINE; break;
		case 22: p->attrs &= ~(TAM_VTE_ATTR_BOLD | TAM_VTE_ATTR_DIM); break;
		case 23: p->attrs &= ~TAM_VTE_ATTR_ITALIC; break;
		case 24: p->attrs &= ~TAM_VTE_ATTR_UNDERLINE; break;
		case 25: p->attrs &= ~TAM_VTE_ATTR_BLINK; break;
		case 27: p->attrs &= ~TAM_VTE_ATTR_INVERSE; break;
		case 28: p->attrs &= ~TAM_VTE_ATTR_HIDDEN; break;
		case 29: p->attrs &= ~TAM_VTE_ATTR_STRIKE; break;
		case 38: i += extended_color(c, i, &p->fg); break;
		case 39: p->fg = TAM_VTE_COLOR_DEFAULT; break;
		case 48: i += extended_color(c, i, &p->bg); break;
		case 49: p->bg = TAM_VTE_COLOR_DEFAULT; break;
		default:
			if (v >= 30 && v <= 37)
				p->fg = TAM_VTE_COLOR_INDEX(v - 30);
			else if (v >= 40 && v <= 47)
				p->bg = TAM_VTE_COLOR_INDEX(v - 40);
			else if (v >= 90 && v <= 97)
				p->fg = TAM_VTE_COLOR_INDEX(v - 90 + 8);
			else if (v >= 100 && v <= 107)
				p->bg = TAM_VTE_COLOR_INDEX(v - 100 + 8);
			break;
		}
	}
}

static void switch_screen(struct tam_vte_term *t, bool alt, bool clear_alt,
	bool save_on_enter)
{
	if (alt == t->alt_screen) {
		if (alt && clear_alt) {
			fill_rows(t, 0, t->rows);
			mark_all(t);
		}
		return;
	}
	if (alt && save_on_enter)
		save_cursor(t);

	struct tam_vte_cell *tmp_cells = t->cells;
	t->cells = t->alt_cells;
	t->alt_cells = tmp_cells;

	struct tam_vte_saved tmp_saved = t->saved;
	t->saved = t->alt_saved;
	t->alt_saved = tmp_saved;

	t->alt_screen = alt;
	t->view_offset = 0;
	t->scroll_top = 0;
	t->scroll_bottom = t->rows - 1;
	if (alt && clear_alt)
		fill_rows(t, 0, t->rows);
	if (!alt && save_on_enter)
		restore_cursor(t);
	mark_all(t);
}

static void dec_mode(struct tam_vte_term *t, const struct tam_vte_csi *c, bool on)
{
	for (int i = 0; i < c->n; i++) {
		switch (c->p[i]) {
		case 1: t->app_cursor = on; break;
		case 6:
			t->origin_mode = on;
			move_to_origin(t, 0, 0);
			break;
		case 7: t->autowrap = on; if (!on) t->wrap_next = false; break;
		case 25:
			t->cursor_visible = on;
			mark_row(t, t->cy);
			break;
		case 47:
			switch_screen(t, on, false, false);
			break;
		case 1047:
			switch_screen(t, on, true, false);
			break;
		case 1049:
			switch_screen(t, on, true, true);
			break;
		case 1000:
		case 1002:
		case 1003:
			if (on)
				t->mouse_mode = (enum tam_vte_mouse_mode)c->p[i];
			else if ((int)t->mouse_mode == c->p[i])
				t->mouse_mode = TAM_VTE_MOUSE_NONE;
			break;
		case 1006:
			t->mouse_sgr = on;
			break;
		case 2004:
			t->bracketed_paste = on;
			break;
		case 2026:
			t->sync_output = on;
			break;
		case 2027:
			t->graphemes = on;
			t->gc_valid = false;
			break;
		default: break;
		}
	}
}

static void ansi_mode(struct tam_vte_term *t, const struct tam_vte_csi *c, bool on)
{
	for (int i = 0; i < c->n; i++) {
		if (c->p[i] == 4)
			t->insert_mode = on;
	}
}

static void kitty_kbd_csi(struct tam_vte_term *t, const struct tam_vte_csi *c)
{
	int scr = t->alt_screen ? 1 : 0;
	uint8_t *stack = t->kitty_kbd[scr];
	int *top = &t->kitty_kbd_top[scr];

	if (c->priv == '?') {
		char buf[24];
		snprintf(buf, sizeof(buf), "\033[?%uu", (unsigned)stack[*top]);
		reply(t, buf);
		return;
	}
	if (c->priv == '>') {
		uint8_t flags = (uint8_t)((c->n > 0 ? c->p[0] : 0) & 0x1f);
		if (*top + 1 < TAM_VTE_KITTY_KBD_STACK_MAX)
			(*top)++;
		else
			memmove(stack, stack + 1, TAM_VTE_KITTY_KBD_STACK_MAX - 1);
		stack[*top] = flags;
		return;
	}
	if (c->priv == '<') {
		int pop = arg(c, 0, 1);
		if (pop >= *top) {
			*top = 0;
			stack[0] = 0;
		} else {
			*top -= pop;
		}
		return;
	}
	if (c->priv == '=') {
		uint8_t flags = (uint8_t)((c->n > 0 ? c->p[0] : 0) & 0x1f);
		int mode = arg(c, 1, 1);
		if (mode == 1)
			stack[*top] = flags;
		else if (mode == 2)
			stack[*top] |= flags;
		else if (mode == 3)
			stack[*top] &= (uint8_t)~flags;
	}
}

static int version_num(const struct tam_vte_term *t)
{
	int maj = 0, min = 0, pat = 0;
	(void)sscanf(t->version, "%d.%d.%d", &maj, &min, &pat);
	if (maj < 0)
		maj = 0;
	if (min < 0)
		min = 0;
	if (pat < 0)
		pat = 0;
	return maj * 10000 + min * 100 + pat;
}

static void decrqm_dec(struct tam_vte_term *t, const struct tam_vte_csi *c)
{
	int mode = c->n > 0 ? c->p[0] : 0;
	int status = 0; /* 0 = not recognized, 1 = set, 2 = reset */
	switch (mode) {
	case 1: status = t->app_cursor ? 1 : 2; break;
	case 6: status = t->origin_mode ? 1 : 2; break;
	case 7: status = t->autowrap ? 1 : 2; break;
	case 25: status = t->cursor_visible ? 1 : 2; break;
	case 47:
	case 1047:
	case 1049: status = t->alt_screen ? 1 : 2; break;
	case 1000: status = t->mouse_mode == TAM_VTE_MOUSE_X10 ? 1 : 2; break;
	case 1002: status = t->mouse_mode == TAM_VTE_MOUSE_DRAG ? 1 : 2; break;
	case 1003: status = t->mouse_mode == TAM_VTE_MOUSE_ANY ? 1 : 2; break;
	case 1006: status = t->mouse_sgr ? 1 : 2; break;
	case 2004: status = t->bracketed_paste ? 1 : 2; break;
	case 2026: status = t->sync_output ? 1 : 2; break;
	case 2027: status = t->graphemes ? 1 : 2; break;
	default: status = 0; break;
	}
	char buf[32];
	snprintf(buf, sizeof(buf), "\033[?%d;%d$y", mode, status);
	reply(t, buf);
}

static void decrqm_ansi(struct tam_vte_term *t, const struct tam_vte_csi *c)
{
	int mode = c->n > 0 ? c->p[0] : 0;
	int status = 0;
	if (mode == 4)
		status = t->insert_mode ? 1 : 2;
	char buf[32];
	snprintf(buf, sizeof(buf), "\033[%d;%d$y", mode, status);
	reply(t, buf);
}

void tam_vte_term_csi(struct tam_vte_term *t, const struct tam_vte_csi *c)
{
	char buf[96];

	if (c->priv == '?') {
		if (c->inter == 0 && c->final == 'h')
			dec_mode(t, c, true);
		else if (c->inter == 0 && c->final == 'l')
			dec_mode(t, c, false);
		else if (c->inter == 0 && c->final == 'u')
			kitty_kbd_csi(t, c);
		else if (c->inter == '$' && c->final == 'p')
			decrqm_dec(t, c);
		return;
	}
	if (c->priv == '>' || c->priv == '<' || c->priv == '=') {
		if (c->inter == 0 && c->final == 'u') {
			kitty_kbd_csi(t, c);
		} else if (c->priv == '>' && c->inter == 0 && c->final == 'c') {
			if (arg(c, 0, 0) == 0) {
				snprintf(buf, sizeof(buf), "\033[>1;%d;0c",
					version_num(t));
				reply(t, buf);
			}
		} else if (c->priv == '>' && c->inter == 0 && c->final == 'q') {
			if (arg(c, 0, 0) == 0) {
				snprintf(buf, sizeof(buf),
					"\033P>|%s(%s)\033\\", t->program,
					t->version);
				reply(t, buf);
			}
		}
		return;
	}
	if (c->priv != 0)
		return;
	if (c->inter == ' ') {
		if (c->final == 'q') {
			switch (arg(c, 0, 0)) {
			case 0: case 1: case 2:
				t->cursor_style = TAM_VTE_CURSOR_BLOCK;
				break;
			case 3: case 4:
				t->cursor_style = TAM_VTE_CURSOR_UNDERLINE;
				break;
			case 5: case 6:
				t->cursor_style = TAM_VTE_CURSOR_BAR;
				break;
			}
			mark_row(t, t->cy);
		}
		return;
	}
	if (c->inter == '$') {
		if (c->final == 'p')
			decrqm_ansi(t, c);
		return;
	}
	if (c->inter != 0)
		return;

	int n = arg(c, 0, 1);
	switch (c->final) {
	case 'A': {
		int top = t->cy >= t->scroll_top ? t->scroll_top : 0;
		int ny = t->cy - n;
		move_to(t, t->cx, ny < top ? top : ny);
		break;
	}
	case 'B': {
		int bot = t->cy <= t->scroll_bottom ? t->scroll_bottom : t->rows - 1;
		int ny = t->cy + n;
		move_to(t, t->cx, ny > bot ? bot : ny);
		break;
	}
	case 'C': move_to(t, t->cx + n, t->cy); break;
	case 'D': move_to(t, t->cx - n, t->cy); break;
	case 'E': move_to(t, 0, t->cy + n); break;
	case 'F': move_to(t, 0, t->cy - n); break;
	case 'G': case '`': move_to(t, n - 1, t->cy); break;
	case 'd': move_to_origin(t, t->cx, n - 1); break;
	case 'H': case 'f': move_to_origin(t, arg(c, 1, 1) - 1, n - 1); break;
	case 'J':
		switch (arg(c, 0, 0)) {
		case 0:
			fill(t, t->cx, t->cy, t->cols);
			fill_rows(t, t->cy + 1, t->rows);
			break;
		case 1:
			fill_rows(t, 0, t->cy);
			fill(t, 0, t->cy, t->cx + 1);
			break;
		case 2:
			fill_rows(t, 0, t->rows);
			mark_all(t);
			t->cleared = true;
			break;
		case 3:
			if (!t->alt_screen)
				sb_clear(t);
			fill_rows(t, 0, t->rows);
			mark_all(t);
			t->cleared = true;
			break;
		}
		break;
	case 'K':
		switch (arg(c, 0, 0)) {
		case 0: fill(t, t->cx, t->cy, t->cols); break;
		case 1: fill(t, 0, t->cy, t->cx + 1); break;
		case 2: fill(t, 0, t->cy, t->cols); break;
		}
		break;
	case '@': shift_cells(t, n, true); break;
	case 'P': shift_cells(t, n, false); break;
	case 'X':
		unwide(t, t->cx, t->cy);
		fill(t, t->cx, t->cy, t->cx + n);
		break;
	case 'L':
		if (t->cy >= t->scroll_top && t->cy <= t->scroll_bottom) {
			scroll_down(t, t->cy, t->scroll_bottom, n);
			move_to(t, 0, t->cy);
		}
		break;
	case 'M':
		if (t->cy >= t->scroll_top && t->cy <= t->scroll_bottom) {
			scroll_up(t, t->cy, t->scroll_bottom, n);
			move_to(t, 0, t->cy);
		}
		break;
	case 'S': scroll_up(t, t->scroll_top, t->scroll_bottom, n); break;
	case 'T': scroll_down(t, t->scroll_top, t->scroll_bottom, n); break;
	case 'h': ansi_mode(t, c, true); break;
	case 'l': ansi_mode(t, c, false); break;
	case 'r': {
		int top = arg(c, 0, 1) - 1;
		int bot = arg(c, 1, t->rows) - 1;
		if (top < 0)
			top = 0;
		if (bot >= t->rows)
			bot = t->rows - 1;
		if (top < bot) {
			t->scroll_top = top;
			t->scroll_bottom = bot;
			move_to_origin(t, 0, 0);
		}
		break;
	}
	case 'm': sgr(t, c); break;
	case 'n':
		if (arg(c, 0, 0) == 5) {
			reply(t, "\033[0n");
		} else if (arg(c, 0, 0) == 6) {
			int ry = t->origin_mode ? t->cy - t->scroll_top + 1 : t->cy + 1;
			snprintf(buf, sizeof(buf), "\033[%d;%dR", ry, t->cx + 1);
			reply(t, buf);
		}
		break;
	case 'c':
		if (arg(c, 0, 0) == 0)
			reply(t, "\033[?62;22c"); /* VT220 with ANSI color */
		break;
	default:
		break;
	}
}

void tam_vte_term_feed(struct tam_vte_term *t, const void *data, size_t len)
{
	tam_vte_vt_feed(&t->vt, t, data, len);
}

unsigned tam_vte_term_kitty_kbd_flags(const struct tam_vte_term *t)
{
	int scr = t->alt_screen ? 1 : 0;
	return t->kitty_kbd[scr][t->kitty_kbd_top[scr]];
}

void tam_vte_term_set_palette(struct tam_vte_term *t, const struct tam_vte_palette *pal)
{
	if (pal == NULL)
		return;
	t->default_pal = *pal;
	t->pal = *pal;
	mark_all(t);
}

void tam_vte_term_set_osc52_policy(struct tam_vte_term *t, enum tam_vte_osc52_policy policy)
{
	t->osc52_policy = policy;
}

void tam_vte_term_set_graphemes(struct tam_vte_term *t, bool on)
{
	t->graphemes_default = on;
	t->graphemes = on;
	t->gc_valid = false;
}

void tam_vte_term_osc52_clear_write(struct tam_vte_term *t)
{
	free(t->osc52_write_data);
	t->osc52_write_data = NULL;
	t->osc52_write_len = 0;
	t->osc52_write_pending = false;
	t->osc52_write_clip = false;
	t->osc52_write_prim = false;
}

const struct tam_vte_link *tam_vte_term_link(const struct tam_vte_term *t, uint32_t link_id)
{
	if (link_id == 0)
		return NULL;
	for (size_t i = 0; i < TAM_VTE_LINK_MAX; i++) {
		if (t->links[i].id == link_id)
			return &t->links[i];
	}
	return NULL;
}

const char *tam_vte_term_link_uri(const struct tam_vte_term *t, int x, int abs_y)
{
	int row_cols = 0;
	const struct tam_vte_cell *row = tam_vte_term_abs_row(t, abs_y, &row_cols);
	if (row == NULL || x < 0 || x >= row_cols)
		return NULL;
	const struct tam_vte_link *l = tam_vte_term_link(t, row[x].link_id);
	return l != NULL ? l->uri : NULL;
}

void tam_vte_term_scroll_view(struct tam_vte_term *t, int delta)
{
	if (t->alt_screen || t->sb_len == 0) {
		t->view_offset = 0;
		return;
	}
	int next = t->view_offset + delta;
	if (next < 0)
		next = 0;
	if (next > t->sb_len)
		next = t->sb_len;
	if (next != t->view_offset) {
		t->view_offset = next;
		mark_all(t);
	}
}

void tam_vte_term_reset_view(struct tam_vte_term *t)
{
	if (t->view_offset != 0) {
		t->view_offset = 0;
		mark_all(t);
	}
}

const struct tam_vte_cell *tam_vte_term_abs_row(const struct tam_vte_term *t, int abs_y,
	int *out_cols)
{
	int sb = t->alt_screen ? 0 : t->sb_len;
	if (abs_y < 0 || abs_y >= sb + t->rows) {
		*out_cols = 0;
		return NULL;
	}
	if (abs_y < sb) {
		int rem = abs_y;
		for (int i = 0; i < t->sb_count; i++) {
			int idx = (t->sb_head + i) % TAM_VTE_SB_RING_CAP;
			const struct tam_vte_sb_page *p = &t->sb_pages[idx];
			if (rem < p->used) {
				*out_cols = p->cols;
				return p->cells + (size_t)rem * (size_t)p->cols;
			}
			rem -= p->used;
		}
		*out_cols = 0;
		return NULL;
	}
	*out_cols = t->cols;
	return tam_vte_term_cell(t, 0, abs_y - sb);
}

const struct tam_vte_cell *tam_vte_term_view_row(const struct tam_vte_term *t, int y,
	int *out_cols)
{
	if (t->alt_screen || t->view_offset == 0) {
		if (y < 0 || y >= t->rows) {
			*out_cols = 0;
			return NULL;
		}
		*out_cols = t->cols;
		return tam_vte_term_cell(t, 0, y);
	}
	int abs_y = t->sb_len - t->view_offset + y;
	return tam_vte_term_abs_row(t, abs_y, out_cols);
}

void tam_vte_term_notify_clear(struct tam_vte_term *t)
{
	memset(&t->notify, 0, sizeof(t->notify));
}

static size_t term_utf8_encode(uint32_t cp, char out[4])
{
	if (cp < 0x80u) {
		out[0] = (char)cp;
		return 1;
	} else if (cp < 0x800u) {
		out[0] = (char)(0xc0u | (cp >> 6));
		out[1] = (char)(0x80u | (cp & 0x3fu));
		return 2;
	} else if (cp < 0x10000u) {
		out[0] = (char)(0xe0u | (cp >> 12));
		out[1] = (char)(0x80u | ((cp >> 6) & 0x3fu));
		out[2] = (char)(0x80u | (cp & 0x3fu));
		return 3;
	} else if (cp <= 0x10ffffu) {
		out[0] = (char)(0xf0u | (cp >> 18));
		out[1] = (char)(0x80u | ((cp >> 12) & 0x3fu));
		out[2] = (char)(0x80u | ((cp >> 6) & 0x3fu));
		out[3] = (char)(0x80u | (cp & 0x3fu));
		return 4;
	}
	return 0;
}

static int term_buf_append(char **buf, size_t *len, size_t *cap,
	const char *s, size_t n)
{
	if (*len + n + 1 > *cap) {
		size_t ncap = *cap == 0 ? 1024 : *cap * 2;
		while (ncap < *len + n + 1)
			ncap *= 2;
		char *nb = realloc(*buf, ncap);
		if (nb == NULL)
			return -1;
		*buf = nb;
		*cap = ncap;
	}
	memcpy(*buf + *len, s, n);
	*len += n;
	(*buf)[*len] = '\0';
	return 0;
}

char *tam_vte_term_dump_text(const struct tam_vte_term *t, size_t *out_len)
{
	if (out_len != NULL)
		*out_len = 0;
	if (t == NULL)
		return NULL;
	int sb = t->alt_screen ? 0 : t->sb_len;
	int total = sb + t->rows;
	/* Find the last non-blank line so trailing empty screen rows aren't dumped. */
	int last_row = -1;
	for (int y = total - 1; y >= 0; y--) {
		int ncols = 0;
		const struct tam_vte_cell *row = tam_vte_term_abs_row(t, y, &ncols);
		if (row == NULL)
			continue;
		for (int x = ncols - 1; x >= 0; x--) {
			if ((row[x].cp != ' ' && row[x].cp != 0) ||
			    row[x].ncomb > 0) {
				last_row = y;
				break;
			}
		}
		if (last_row >= 0)
			break;
	}

	char *buf = NULL;
	size_t len = 0, cap = 0;
	for (int y = 0; y <= last_row; y++) {
		int ncols = 0;
		const struct tam_vte_cell *row = tam_vte_term_abs_row(t, y, &ncols);
		int last_col = -1;
		if (row != NULL) {
			for (int x = ncols - 1; x >= 0; x--) {
				if ((row[x].cp != ' ' && row[x].cp != 0) ||
				    row[x].ncomb > 0) {
					last_col = x;
					break;
				}
			}
		}
		for (int x = 0; x <= last_col; x++) {
			const struct tam_vte_cell *c = &row[x];
			if (c->cp == TAM_VTE_CELL_WIDE_TAIL)
				continue;
			char u8[4];
			size_t un = term_utf8_encode(c->cp == 0 ? ' ' : c->cp, u8);
			if (un > 0 &&
			    term_buf_append(&buf, &len, &cap, u8, un) != 0)
				goto oom;
			const uint32_t *more = NULL;
			size_t nmore = tam_vte_cell_comb(t, c, &more);
			for (size_t i = 0; i < nmore; i++) {
				un = term_utf8_encode(more[i], u8);
				if (un > 0 &&
				    term_buf_append(&buf, &len, &cap, u8, un) != 0)
					goto oom;
			}
		}
		if (term_buf_append(&buf, &len, &cap, "\n", 1) != 0)
			goto oom;
	}
	if (buf == NULL) {
		buf = malloc(1);
		if (buf == NULL)
			return NULL;
		buf[0] = '\0';
	}
	if (out_len != NULL)
		*out_len = len;
	return buf;

oom:
	free(buf);
	return NULL;
}

int tam_vte_term_save_text(const struct tam_vte_term *t, const char *path)
{
	if (t == NULL || path == NULL || path[0] == '\0') {
		errno = EINVAL;
		return -1;
	}
	size_t len = 0;
	char *text = tam_vte_term_dump_text(t, &len);
	if (text == NULL) {
		errno = ENOMEM;
		return -1;
	}
	int fd = open(path, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
	if (fd < 0) {
		int saved = errno;
		free(text);
		errno = saved;
		return -1;
	}
	size_t done = 0;
	while (done < len) {
		ssize_t n = write(fd, text + done, len - done);
		if (n < 0) {
			if (errno == EINTR)
				continue;
			int saved = errno;
			close(fd);
			unlink(path);
			free(text);
			errno = saved;
			return -1;
		}
		done += (size_t)n;
	}
	free(text);
	if (close(fd) != 0)
		return -1;
	return 0;
}
