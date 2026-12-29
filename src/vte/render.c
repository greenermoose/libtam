/* Software drawing: fill each cell's background, blend its glyph's
 * coverage mask in the foreground color, then combining marks and cursor. */
#include "tam_vte_render.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <tam_uni.h>

static const uint32_t theme16[16] = {
	0x1a1b26, 0xf7768e, 0x9ece6a, 0xe0af68,
	0x7aa2f7, 0xad8ee6, 0x449dab, 0xa9b1d6,
	0x414868, 0xff7a93, 0xb9f27c, 0xff9e64,
	0x7da6ff, 0xbb9af7, 0x0db9d7, 0xc0caf5,
};

void tam_vte_palette_default(struct tam_vte_palette *p)
{
	static const uint8_t level[6] = { 0, 95, 135, 175, 215, 255 };
	p->fg = 0xa9b1d6;
	p->bg = 0x1a1b26;
	p->cursor = 0xc0caf5;
	p->cursor_text = 0x1a1b26;
	for (int i = 0; i < 16; i++)
		p->index[i] = theme16[i];
	for (int i = 0; i < 216; i++) {
		uint32_t r = level[i / 36], g = level[i / 6 % 6], b = level[i % 6];
		p->index[16 + i] = r << 16 | g << 8 | b;
	}
	for (int i = 0; i < 24; i++) {
		uint32_t v = 8 + 10 * (uint32_t)i;
		p->index[232 + i] = v << 16 | v << 8 | v;
	}
}

uint32_t tam_vte_color_resolve(const struct tam_vte_palette *p, uint32_t color, bool fg)
{
	switch (color >> 24) {
	case 1: return p->index[color & 0xff];
	case 2: return color & 0xffffff;
	default: return fg ? p->fg : p->bg;
	}
}

static uint32_t blend(uint32_t bg, uint32_t fg, unsigned a)
{
	uint32_t out = 0;
	for (int shift = 0; shift <= 16; shift += 8) {
		unsigned b = (bg >> shift) & 0xff, f = (fg >> shift) & 0xff;
		unsigned v = (b * (255 - a) + f * a + 127) / 255;
		out |= (uint32_t)v << shift;
	}
	return out;
}

static uint32_t dim(uint32_t c)
{
	return (c >> 1) & 0x7f7f7f;
}

static void rect(uint32_t *px, int width, int height, int x0, int y0,
	int w, int h, uint32_t color)
{
	for (int y = y0; y < y0 + h; y++) {
		if (y < 0 || y >= height)
			continue;
		for (int x = x0; x < x0 + w; x++)
			if (x >= 0 && x < width)
				px[(size_t)y * (size_t)width + (size_t)x] = color;
	}
}

static void dotted_line(uint32_t *px, int width, int height, int x0, int y0,
	int w, int h, uint32_t color)
{
	for (int y = y0; y < y0 + h; y++) {
		if (y < 0 || y >= height)
			continue;
		for (int x = x0; x < x0 + w; x++) {
			if (x >= 0 && x < width && (((x - x0) / 2) & 1) == 0)
				px[(size_t)y * (size_t)width + (size_t)x] = color;
		}
	}
}

static void draw_glyph(struct tam_vte_font *f, uint32_t cp, int span, uint8_t style,
	uint32_t fg, uint32_t *pixels, int width, int height, int px0, int py0)
{
	const struct tam_vte_glyph *g = tam_vte_font_glyph_styled(f, cp, span, style);
	if (g == NULL)
		return;
	int gw = f->cell_w * span, ch = f->cell_h;
	for (int gy = 0; gy < ch; gy++) {
		int py = py0 + gy;
		if (py < 0 || py >= height)
			continue;
		uint32_t *row = pixels + (size_t)py * (size_t)width;
		const uint8_t *m = g->mask + (size_t)gy * (size_t)gw;
		for (int gx = 0; gx < gw && px0 + gx < width; gx++) {
			if (px0 + gx >= 0 && m[gx] != 0)
				row[px0 + gx] = blend(row[px0 + gx], fg, m[gx]);
		}
	}
}

/* Draw grid row y with its top at pixel row py0. */
static void draw_row(const struct tam_vte_term *t, struct tam_vte_font *f,
	const struct tam_vte_palette *pal, uint32_t *pixels, int width, int height,
	int pad, int py0, int y, bool focused, const struct tam_vte_sel *sel,
	const struct tam_vte_search *search)
{
	int cw = f->cell_w, ch = f->cell_h;
	int line_h = ch / 14 > 0 ? ch / 14 : 1;
	int sb = t->alt_screen ? 0 : t->sb_len;
	int view_off = t->alt_screen ? 0 : t->view_offset;
	bool show_cursor = t->cursor_visible && view_off == 0;

	int row_cols = 0;
	const struct tam_vte_cell *row = tam_vte_term_view_row(t, y, &row_cols);
	int abs_y = sb - view_off + y;
	for (int x = 0; x < t->cols; x++) {
		static const struct tam_vte_cell blank_cell = {
			' ', { 0, 0 }, TAM_VTE_COLOR_DEFAULT, TAM_VTE_COLOR_DEFAULT, 0, 0, 0
		};
		const struct tam_vte_cell *c = (row != NULL && x < row_cols) ?
			&row[x] : &blank_cell;
		if (c->cp == TAM_VTE_CELL_WIDE_TAIL)
			continue;
		int span = (row != NULL && x + 1 < t->cols && x + 1 < row_cols &&
			row[x + 1].cp == TAM_VTE_CELL_WIDE_TAIL) ? 2 : 1;
		uint32_t fg = tam_vte_color_resolve(pal, c->fg, true);
		uint32_t bg = tam_vte_color_resolve(pal, c->bg, false);
		bool cursor_here = show_cursor && focused &&
			x == t->cx && y == t->cy;
		bool selected = sel != NULL && tam_vte_sel_contains(sel, x, abs_y);
		if (((c->attrs & TAM_VTE_ATTR_INVERSE) != 0) ^ selected) {
			uint32_t tmp = fg; fg = bg; bg = tmp;
		}
		int match_st = search != NULL ?
			tam_vte_search_cell_state(search, x, abs_y) : 0;
		if (match_st == 2) {
			fg = pal->index[0];
			bg = pal->index[11];
		} else if (match_st == 1) {
			fg = pal->index[0];
			bg = pal->index[3];
		}
		if (cursor_here && t->cursor_style == TAM_VTE_CURSOR_BLOCK) {
			fg = pal->cursor_text;
			bg = pal->cursor;
		}
		if (c->attrs & TAM_VTE_ATTR_DIM)
			fg = dim(fg);
		int px0 = pad + x * cw;
		rect(pixels, width, height, px0, py0, cw * span, ch, bg);
		if (c->cp != ' ' && !(c->attrs & TAM_VTE_ATTR_HIDDEN)) {
			uint8_t style = 0;
			if (c->attrs & TAM_VTE_ATTR_BOLD)
				style |= TAM_VTE_STYLE_BOLD;
			if (c->attrs & TAM_VTE_ATTR_ITALIC)
				style |= TAM_VTE_STYLE_ITALIC;
			draw_glyph(f, c->cp, span, style, fg, pixels,
				width, height, px0, py0);
			const uint32_t *more = NULL;
			size_t nmore = tam_vte_cell_comb(t, c, &more);
			for (size_t i = 0; i < nmore; i++)
				draw_glyph(f, more[i], span, style,
					fg, pixels, width, height, px0,
					py0);
		}
		bool link_hover = c->link_id != 0 &&
			t->hover_link_id != 0 &&
			c->link_id == t->hover_link_id;
		if ((c->attrs & TAM_VTE_ATTR_UNDERLINE) || link_hover)
			rect(pixels, width, height, px0, py0 + f->baseline + line_h,
				cw * span, line_h, fg);
		else if (c->link_id != 0)
			dotted_line(pixels, width, height, px0,
				py0 + f->baseline + line_h, cw * span,
				line_h, fg);
		if (c->attrs & TAM_VTE_ATTR_STRIKE)
			rect(pixels, width, height, px0, py0 + ch / 2, cw * span,
				line_h, fg);
		if (cursor_here && t->cursor_style == TAM_VTE_CURSOR_UNDERLINE)
			rect(pixels, width, height, px0, py0 + ch - line_h,
				cw * span, line_h, pal->cursor);
		else if (cursor_here && t->cursor_style == TAM_VTE_CURSOR_BAR)
			rect(pixels, width, height, px0, py0, line_h,
				ch, pal->cursor);
	}
	/* Unfocused (or over a wide tail): an outline box. */
	if (show_cursor && !focused && y == t->cy &&
	    t->cx < t->cols && t->cy < t->rows) {
		int x0 = pad + t->cx * cw, y0 = py0;
		rect(pixels, width, height, x0, y0, cw, 1, pal->cursor);
		rect(pixels, width, height, x0, y0 + ch - 1, cw, 1, pal->cursor);
		rect(pixels, width, height, x0, y0, 1, ch, pal->cursor);
		rect(pixels, width, height, x0 + cw - 1, y0, 1, ch, pal->cursor);
	}
}

void tam_vte_render_rows(const struct tam_vte_term *t, struct tam_vte_font *f,
	const struct tam_vte_palette *pal, uint32_t *pixels, int width, int height,
	int pad, bool focused, const struct tam_vte_sel *sel,
	const struct tam_vte_search *search, const bool *rows, bool full)
{
	/* Margins and the leftover strip right and below the grid. */
	if (full)
		rect(pixels, width, height, 0, 0, width, height, pal->bg);

	for (int y = 0; y < t->rows; y++) {
		if (!full && rows != NULL && !rows[y])
			continue;
		draw_row(t, f, pal, pixels, width, height, pad,
			pad + y * f->cell_h, y, focused, sel, search);
	}
}

void tam_vte_render_row(const struct tam_vte_term *t, struct tam_vte_font *f,
	const struct tam_vte_palette *pal, uint32_t *strip, int width, int pad,
	int y, bool focused, const struct tam_vte_sel *sel,
	const struct tam_vte_search *search)
{
	rect(strip, width, f->cell_h, 0, 0, width, f->cell_h, pal->bg);
	if (y >= 0 && y < t->rows)
		draw_row(t, f, pal, strip, width, f->cell_h, pad, 0, y,
			focused, sel, search);
}

void tam_vte_render(const struct tam_vte_term *t, struct tam_vte_font *f,
	const struct tam_vte_palette *pal, uint32_t *pixels, int width, int height,
	int pad, bool focused)
{
	tam_vte_render_rows(t, f, pal, pixels, width, height, pad, focused, NULL,
		NULL, NULL, true);
}

static uint32_t utf8_next(const char *s, size_t len, size_t *pos);

void tam_vte_render_urls(const struct tam_vte_term *t, struct tam_vte_font *f,
	const struct tam_vte_palette *pal, uint32_t *pixels, int width, int height,
	int pad, const struct tam_vte_url_mode *urls)
{
	if (urls == NULL || !urls->active || urls->count == 0)
		return;
	int cw = f->cell_w, ch = f->cell_h;
	int line_h = ch / 14 > 0 ? ch / 14 : 1;
	for (size_t i = 0; i < urls->count; i++) {
		const struct tam_vte_url_item *it = &urls->items[i];
		if (it->row < 0 || it->row >= t->rows)
			continue;
		if (urls->typed_len > 0 &&
		    strncmp(it->label, urls->typed, urls->typed_len) != 0)
			continue;
		int x0 = it->x0 < 0 ? 0 : it->x0;
		int x1 = it->x1 >= t->cols ? t->cols - 1 : it->x1;
		int py0 = pad + it->row * ch;
		if (x1 >= x0) {
			rect(pixels, width, height, pad + x0 * cw,
				py0 + f->baseline + line_h,
				(x1 - x0 + 1) * cw, line_h, pal->index[3]);
		}
		for (int k = 0; it->label[k] != '\0' && x0 + k < t->cols; k++) {
			int px0 = pad + (x0 + k) * cw;
			bool matched = (size_t)k < urls->typed_len;
			uint32_t bg = matched ? pal->index[1] : pal->index[3];
			uint32_t fg = matched ? pal->index[15] : pal->index[0];
			rect(pixels, width, height, px0, py0, cw, ch, bg);
			draw_glyph(f, (unsigned char)it->label[k], 1,
				TAM_VTE_STYLE_BOLD, fg, pixels, width, height,
				px0, py0);
		}
	}
}

/* Draw text from cell x on the row at py0, stopping before cell end. */
static void bar_text(struct tam_vte_font *f, uint32_t fg, uint32_t *pixels,
	int width, int height, int pad, int py0, int x, int end,
	const char *text)
{
	if (text == NULL)
		return;
	size_t len = strlen(text);
	size_t pos = 0;
	while (pos < len && x < end) {
		uint32_t cp = utf8_next(text, len, &pos);
		int w = tam_uni_width(cp);
		if (w < 0)
			w = 1;
		if (w == 0)
			continue;
		int span = w > 1 ? 2 : 1;
		if (x + span > end)
			break;
		if (cp > ' ')
			draw_glyph(f, cp, span, TAM_VTE_STYLE_REGULAR, fg, pixels,
				width, height, pad + x * f->cell_w, py0);
		x += span;
	}
}

int tam_vte_render_text_cols(const char *text)
{
	if (text == NULL)
		return 0;
	size_t len = strlen(text);
	size_t pos = 0;
	int x = 0;
	while (pos < len) {
		int w = tam_uni_width(utf8_next(text, len, &pos));
		if (w < 0)
			w = 1;
		x += w > 1 ? 2 : w;
	}
	return x;
}

void tam_vte_render_bar(struct tam_vte_font *f, const struct tam_vte_palette *pal,
	uint32_t *pixels, int width, int height, int pad, int y_row, int cols,
	const char *text)
{
	int ch = f->cell_h;
	int py0 = pad + y_row * ch;
	if (cols <= 0 || py0 >= height || py0 + ch <= 0)
		return;
	rect(pixels, width, height, 0, py0, width, ch, pal->index[8]);
	bar_text(f, pal->index[15], pixels, width, height, pad, py0, 0, cols,
		text);
}

static uint32_t utf8_next(const char *s, size_t len, size_t *pos)
{
	unsigned char b0 = (unsigned char)s[*pos];
	if (b0 < 0x80) {
		(*pos)++;
		return b0;
	}
	uint32_t cp = 0;
	size_t need = 0;
	uint32_t min_cp = 0;
	if ((b0 & 0xe0) == 0xc0) {
		cp = b0 & 0x1fu; need = 2; min_cp = 0x80;
	} else if ((b0 & 0xf0) == 0xe0) {
		cp = b0 & 0x0fu; need = 3; min_cp = 0x800;
	} else if ((b0 & 0xf8) == 0xf0) {
		cp = b0 & 0x07u; need = 4; min_cp = 0x10000;
	} else {
		(*pos)++;
		return 0xfffdu;
	}
	if (*pos + need > len) {
		(*pos)++;
		return 0xfffdu;
	}
	for (size_t i = 1; i < need; i++) {
		unsigned char bx = (unsigned char)s[*pos + i];
		if ((bx & 0xc0) != 0x80) {
			(*pos)++;
			return 0xfffdu;
		}
		cp = (cp << 6) | (bx & 0x3fu);
	}
	*pos += need;
	if (cp < min_cp || cp > 0x10ffffu || (cp >= 0xd800u && cp <= 0xdfffu))
		return 0xfffdu;
	return cp;
}

int tam_vte_render_preedit(const struct tam_vte_term *t, struct tam_vte_font *f,
	const struct tam_vte_palette *pal, uint32_t *pixels, int width, int height,
	int pad, const struct tam_vte_preedit *pe)
{
	if (pe == NULL || pe->text == NULL || pe->text[0] == '\0')
		return -1;
	if (t->cx < 0 || t->cx >= t->cols || t->cy < 0 || t->cy >= t->rows)
		return -1;

	int cw = f->cell_w, ch = f->cell_h;
	int line_h = ch / 14 > 0 ? ch / 14 : 1;
	size_t len = strlen(pe->text);
	int x = t->cx, y = t->cy;
	int last_y = y;
	int prev_x = -1, prev_y = -1, prev_span = 1;
	uint32_t prev_fg = pal->fg;

	bool has_sel = pe->cursor_begin >= 0 && pe->cursor_end > pe->cursor_begin;
	bool has_bar = pe->cursor_begin >= 0 && pe->cursor_begin == pe->cursor_end;
	bool bar_placed = false;
	int bar_x = x, bar_y = y;

	size_t pos = 0;
	while (pos < len) {
		size_t byte_start = pos;
		if (has_bar && !bar_placed && (int32_t)byte_start >= pe->cursor_begin) {
			bar_x = x;
			bar_y = y;
			bar_placed = true;
		}
		uint32_t cp = utf8_next(pe->text, len, &pos);
		int w = tam_uni_width(cp);
		if (w < 0)
			w = 1;
		if (w == 0) {
			if (prev_x >= 0 && prev_y >= 0) {
				int px0 = pad + prev_x * cw;
				int py0 = pad + prev_y * ch;
				draw_glyph(f, cp, prev_span, TAM_VTE_STYLE_REGULAR,
					prev_fg, pixels, width, height, px0, py0);
			}
			continue;
		}
		int span = w > 1 ? 2 : 1;
		if (span == 2 && t->cols < 2)
			span = 1;
		if (x + span > t->cols) {
			x = 0;
			y++;
			if (y >= t->rows)
				break;
		}
		bool sel = has_sel &&
			(int32_t)byte_start >= pe->cursor_begin &&
			(int32_t)byte_start < pe->cursor_end;
		uint32_t fg = sel ? pal->bg : pal->fg;
		uint32_t bg = sel ? pal->fg : pal->bg;
		int px0 = pad + x * cw;
		int py0 = pad + y * ch;
		rect(pixels, width, height, px0, py0, cw * span, ch, bg);
		if (cp != ' ')
			draw_glyph(f, cp, span, TAM_VTE_STYLE_REGULAR, fg, pixels,
				width, height, px0, py0);
		rect(pixels, width, height, px0, py0 + f->baseline + line_h,
			cw * span, line_h, fg);
		prev_x = x;
		prev_y = y;
		prev_span = span;
		prev_fg = fg;
		last_y = y;
		x += span;
	}

	if (has_bar) {
		if (!bar_placed) {
			if (x >= t->cols && y + 1 < t->rows) {
				bar_x = 0;
				bar_y = y + 1;
			} else if (x >= t->cols) {
				bar_x = t->cols - 1;
				bar_y = y;
			} else {
				bar_x = x;
				bar_y = y;
			}
		}
		if (bar_y < t->rows && bar_x < t->cols) {
			int px0 = pad + bar_x * cw;
			int py0 = pad + bar_y * ch;
			rect(pixels, width, height, px0, py0, line_h, ch,
				pal->cursor);
			if (bar_y > last_y)
				last_y = bar_y;
		}
	}

	return last_y;
}

int tam_vte_render_progress(const struct tam_vte_term *t, const struct tam_vte_font *f,
	const struct tam_vte_palette *pal, uint32_t *pixels, int width, int height)
{
	if (t == NULL || f == NULL || pal == NULL || pixels == NULL ||
	    width <= 0 || height <= 0)
		return 0;
	int strip_h = f->cell_h / 8;
	if (strip_h < 2)
		strip_h = 2;
	if (strip_h > height)
		strip_h = height;

	/* Clear strip to background first. */
	rect(pixels, width, height, 0, 0, width, strip_h, pal->bg);

	if (t->progress_state == TAM_VTE_PROGRESS_NONE)
		return strip_h;

	uint32_t color = pal->index[4];
	int x0 = 0, bar_w = 0;
	switch (t->progress_state) {
	case TAM_VTE_PROGRESS_NORMAL:
		color = pal->index[4];
		bar_w = (int)(((long)width * (long)t->progress_pct) / 100L);
		break;
	case TAM_VTE_PROGRESS_ERROR:
		color = pal->index[1];
		bar_w = (int)(((long)width *
			(long)(t->progress_pct > 0 ? t->progress_pct : 100)) / 100L);
		break;
	case TAM_VTE_PROGRESS_PAUSED:
		color = pal->index[3];
		bar_w = (int)(((long)width *
			(long)(t->progress_pct > 0 ? t->progress_pct : 100)) / 100L);
		break;
	case TAM_VTE_PROGRESS_INDETERMINATE:
		color = pal->index[6];
		bar_w = width / 3;
		if (bar_w < 1)
			bar_w = 1;
		x0 = (width - bar_w) / 2;
		break;
	default:
		return strip_h;
	}
	if (bar_w > 0)
		rect(pixels, width, height, x0, 0, bar_w, strip_h, color);
	return strip_h;
}

int tam_vte_header_height(const struct tam_vte_font *f, int pad)
{
	if (f == NULL || f->cell_h <= 0)
		return 0;
	int vpad = f->cell_h / 4;
	if (vpad < 2)
		vpad = 2;
	if (pad > vpad)
		vpad = pad;
	return f->cell_h + 2 * vpad + 1;
}

void tam_vte_header_close_rect(int width, int header_h,
	int *x, int *y, int *w, int *h)
{
	int bh = header_h > 1 ? header_h - 1 : header_h;
	if (bh < 0)
		bh = 0;
	int bw = bh;
	if (width <= 0) {
		bw = 0;
	} else if (bw > width) {
		bw = width;
	}
	if (x != NULL)
		*x = width > bw ? width - bw : 0;
	if (y != NULL)
		*y = 0;
	if (w != NULL)
		*w = bw;
	if (h != NULL)
		*h = bh;
}

static int utf8_display_cols(const char *s)
{
	if (s == NULL)
		return 0;
	size_t len = strlen(s);
	size_t pos = 0;
	int cols = 0;
	while (pos < len) {
		uint32_t cp = utf8_next(s, len, &pos);
		int w = tam_uni_width(cp);
		if (w < 0)
			w = 1;
		cols += w;
	}
	return cols;
}

static void draw_utf8_clipped(struct tam_vte_font *f, const char *text, int max_cols,
	uint32_t fg, uint32_t *pixels, int width, int height, int x0, int y0)
{
	if (text == NULL || max_cols <= 0)
		return;
	int total = utf8_display_cols(text);
	bool truncate = total > max_cols;
	int limit = truncate && max_cols >= 2 ? max_cols - 1 : max_cols;
	int cw = f->cell_w;
	size_t len = strlen(text);
	size_t pos = 0;
	int x = 0;
	while (pos < len && x < limit) {
		uint32_t cp = utf8_next(text, len, &pos);
		int w = tam_uni_width(cp);
		if (w < 0)
			w = 1;
		if (w == 0)
			continue;
		int span = w > 1 ? 2 : 1;
		if (x + span > limit)
			break;
		if (cp > ' ')
			draw_glyph(f, cp, span, TAM_VTE_STYLE_REGULAR, fg, pixels,
				width, height, x0 + x * cw, y0);
		x += span;
	}
	if (truncate && max_cols >= 2)
		draw_glyph(f, 0x2026u, 1, TAM_VTE_STYLE_REGULAR, fg, pixels,
			width, height, x0 + x * cw, y0);
}

static void draw_close_x(uint32_t *pixels, int width, int height,
	int bx, int by, int bw, int bh, uint32_t fg)
{
	if (bw < 4 || bh < 4)
		return;
	int dim_min = bw < bh ? bw : bh;
	float r = (float)dim_min * 0.24f;
	if (r < 2.5f)
		r = 2.5f;
	float half_thick = dim_min >= 28 ? 0.95f : 0.72f;
	float cx = (float)bx + (float)(bw - 1) * 0.5f;
	float cy = (float)by + (float)(bh - 1) * 0.5f;
	int x_lo = (int)floorf(cx - r - half_thick - 1.5f);
	int x_hi = (int)ceilf(cx + r + half_thick + 1.5f);
	int y_lo = (int)floorf(cy - r - half_thick - 1.5f);
	int y_hi = (int)ceilf(cy + r + half_thick + 1.5f);
	if (x_lo < bx)
		x_lo = bx;
	if (x_hi >= bx + bw)
		x_hi = bx + bw - 1;
	if (y_lo < by)
		y_lo = by;
	if (y_hi >= by + bh)
		y_hi = by + bh - 1;

	/* Distance to two 45-degree segments: (-r,-r)..(r,r) and (-r,r)..(r,-r). */
	const float inv_sqrt2 = 0.70710678f;
	for (int py = y_lo; py <= y_hi; py++) {
		if (py < 0 || py >= height)
			continue;
		uint32_t *row = pixels + (size_t)py * (size_t)width;
		float dy = (float)py - cy;
		for (int px = x_lo; px <= x_hi; px++) {
			if (px < 0 || px >= width)
				continue;
			float dx = (float)px - cx;
			/* Project onto each diagonal and clamp to [-r*sqrt(2), r*sqrt(2)]. */
			float max_t = r * 1.41421356f;
			float t1 = (dx + dy) * inv_sqrt2;
			if (t1 < -max_t)
				t1 = -max_t;
			else if (t1 > max_t)
				t1 = max_t;
			float q1x = t1 * inv_sqrt2, q1y = t1 * inv_sqrt2;
			float d1 = hypotf(dx - q1x, dy - q1y);

			float t2 = (dx - dy) * inv_sqrt2;
			if (t2 < -max_t)
				t2 = -max_t;
			else if (t2 > max_t)
				t2 = max_t;
			float q2x = t2 * inv_sqrt2, q2y = -t2 * inv_sqrt2;
			float d2 = hypotf(dx - q2x, dy - q2y);

			float d = d1 < d2 ? d1 : d2;
			float cov = half_thick + 0.5f - d;
			if (cov <= 0.0f)
				continue;
			unsigned a = cov >= 1.0f ? 255u : (unsigned)(cov * 255.0f + 0.5f);
			row[px] = blend(row[px], fg, a);
		}
	}
}

void tam_vte_render_header(struct tam_vte_font *f, const struct tam_vte_palette *pal,
	uint32_t *pixels, int width, int header_h, int pad,
	const char *title, const char *label, int scroll_offset, bool focused,
	bool close_hover, bool close_pressed)
{
	if (f == NULL || pal == NULL || pixels == NULL ||
	    width <= 0 || header_h <= 0)
		return;

	int body_h = header_h > 1 ? header_h - 1 : header_h;
	uint32_t bg = blend(pal->bg, pal->index[8], focused ? 140 : 65);
	uint32_t border = focused ? pal->index[8] :
		blend(pal->bg, pal->index[8], 160);

	rect(pixels, width, header_h, 0, 0, width, body_h, bg);
	if (header_h > 1)
		rect(pixels, width, header_h, 0, header_h - 1, width, 1, border);

	int bx = 0, by = 0, bw = 0, bh = 0;
	tam_vte_header_close_rect(width, header_h, &bx, &by, &bw, &bh);
	uint32_t x_fg = focused ? pal->fg : dim(pal->fg);
	if (close_pressed && bw > 0 && bh > 0) {
		uint32_t pbg = blend(pal->bg, pal->index[1], 190);
		rect(pixels, width, header_h, bx, by, bw, bh, pbg);
		x_fg = pal->bg;
	} else if (close_hover && bw > 0 && bh > 0) {
		rect(pixels, width, header_h, bx, by, bw, bh, pal->index[1]);
		x_fg = pal->bg;
	}
	draw_close_x(pixels, width, header_h, bx, by, bw, bh, x_fg);

	int cw = f->cell_w, ch = f->cell_h;
	if (cw <= 0 || ch <= 0)
		return;
	int text_x = pad > cw / 2 ? pad : cw / 2;
	int text_y = body_h > ch ? (body_h - ch) / 2 : 0;
	int right_x = bx - cw;

	const char *ver_label = label != NULL ? label : "";
	int vcols = utf8_display_cols(ver_label);
	int ver_w = vcols * cw;
	int ver_x = right_x - ver_w;
	if (vcols > 0 && ver_x > text_x + 2 * cw) {
		uint32_t ver_fg = focused ? pal->fg : dim(pal->fg);
		draw_utf8_clipped(f, ver_label, vcols, ver_fg,
			pixels, width, header_h, ver_x, text_y);
		right_x = ver_x - cw;
	}

	if (scroll_offset > 0) {
		char badge[32];
		snprintf(badge, sizeof(badge), " \xe2\x86\x91%d ", scroll_offset);
		int bcols = utf8_display_cols(badge);
		int badge_w = bcols * cw;
		int badge_x = right_x - badge_w;
		if (badge_x > text_x + 2 * cw) {
			uint32_t pill_bg = blend(bg, pal->index[3], 65);
			int pill_y = text_y > 1 ? text_y - 1 : 0;
			int pill_h = ch + 2;
			if (pill_y + pill_h > body_h)
				pill_h = body_h - pill_y;
			rect(pixels, width, header_h, badge_x, pill_y,
				badge_w, pill_h, pill_bg);
			draw_utf8_clipped(f, badge, bcols, pal->index[3],
				pixels, width, header_h, badge_x, text_y);
			right_x = badge_x - cw;
		}
	}

	if (title != NULL && title[0] != '\0' && right_x > text_x) {
		int max_cols = (right_x - text_x) / cw;
		uint32_t text_fg = focused ? pal->index[15] : pal->fg;
		draw_utf8_clipped(f, title, max_cols, text_fg,
			pixels, width, header_h, text_x, text_y);
	}
}

int tam_vte_footer_height(const struct tam_vte_font *f, int pad)
{
	return tam_vte_header_height(f, pad);
}

void tam_vte_render_footer(struct tam_vte_font *f, const struct tam_vte_palette *pal,
	uint32_t *pixels, int width, int footer_h, int pad,
	const char *left, const char *right, bool focused)
{
	if (f == NULL || pal == NULL || pixels == NULL ||
	    width <= 0 || footer_h <= 0)
		return;

	int body_y = footer_h > 1 ? 1 : 0;
	int body_h = footer_h - body_y;
	uint32_t bg = blend(pal->bg, pal->index[8], focused ? 140 : 65);
	uint32_t border = focused ? pal->index[8] :
		blend(pal->bg, pal->index[8], 160);

	if (body_y > 0)
		rect(pixels, width, footer_h, 0, 0, width, 1, border);
	rect(pixels, width, footer_h, 0, body_y, width, body_h, bg);

	int cw = f->cell_w, ch = f->cell_h;
	if (cw <= 0 || ch <= 0)
		return;
	int text_x = pad > cw / 2 ? pad : cw / 2;
	int text_y = body_y + (body_h > ch ? (body_h - ch) / 2 : 0);
	int left_end_x = width - text_x;

	int rcols = tam_vte_render_text_cols(right);
	if (rcols > 0) {
		int right_w = rcols * cw;
		int right_x = width - text_x - right_w;
		if (right_x >= text_x) {
			uint32_t right_fg = focused ? pal->fg : dim(pal->fg);
			draw_utf8_clipped(f, right, rcols, right_fg,
				pixels, width, footer_h, right_x, text_y);
			left_end_x = right_x - 2 * cw;
		}
	}

	if (left != NULL && left[0] != '\0' && left_end_x > text_x) {
		int max_cols = (left_end_x - text_x) / cw;
		if (max_cols > 0) {
			uint32_t left_fg = focused ? pal->index[15] : pal->fg;
			draw_utf8_clipped(f, left, max_cols, left_fg,
				pixels, width, footer_h, text_x, text_y);
		}
	}
}

/* Large Tamlinux tree (tamarack) from tamlinux/ASCII-ART (6 rows x 8 cols). */
static const char *const TREE_LINES[TAM_VTE_WALLPAPER_ROWS] = {
	"   /\\   ",
	"  /\\/\\  ",
	" ///\\\\\\ ",
	"///\\/\\\\\\",
	"/  ||  \\",
	"   ||   ",
};

int tam_vte_wallpaper_pt_tenths(int logical_h)
{
	if (logical_h <= 0)
		return 240;
	int pt = (int)lround((double)logical_h * 0.20 /
		(double)TAM_VTE_WALLPAPER_ROWS * 0.6);
	if (pt < 16)
		pt = 16;
	if (pt > 64)
		pt = 64;
	return pt * 10;
}

static bool cell_has_content(const struct tam_vte_cell *cell)
{
	return cell->cp != ' ' || cell->bg != TAM_VTE_COLOR_DEFAULT ||
		(cell->attrs & TAM_VTE_ATTR_INVERSE) != 0;
}

int tam_vte_backdrop_start_row(const struct tam_vte_term *t)
{
	if (t == NULL || t->rows <= 0 || t->cols <= 0)
		return 0;
	bool show_cursor = t->cursor_visible && !t->alt_screen &&
		t->view_offset == 0;
	for (int y = t->rows - 1; y >= 0; y--) {
		if (show_cursor && y == t->cy)
			return y + 1;
		int row_cols = 0;
		const struct tam_vte_cell *row =
			tam_vte_term_view_row(t, y, &row_cols);
		if (row == NULL)
			continue;
		int lim = row_cols < t->cols ? row_cols : t->cols;
		for (int x = 0; x < lim; x++) {
			if (cell_has_content(&row[x]))
				return y + 1;
		}
	}
	return 0;
}

static bool cell_is_backdrop(const struct tam_vte_term *t,
	const struct tam_vte_cell *row, int row_cols, int x, int y, int abs_y,
	bool show_cursor, const struct tam_vte_sel *sel,
	const struct tam_vte_search *search)
{
	if (show_cursor && x == t->cx && y == t->cy)
		return false;
	if (sel != NULL && tam_vte_sel_contains(sel, x, abs_y))
		return false;
	if (search != NULL && tam_vte_search_cell_state(search, x, abs_y) != 0)
		return false;
	if (row != NULL && x < row_cols && cell_has_content(&row[x]))
		return false;
	return true;
}

void tam_vte_render_backdrop_tree(const struct tam_vte_term *t,
	struct tam_vte_font *f, struct tam_vte_font *tree_font,
	const struct tam_vte_palette *pal, uint32_t *pixels, int width, int height,
	int pad, bool focused, const struct tam_vte_sel *sel,
	const struct tam_vte_search *search, const bool *rows, bool full,
	uint32_t leaf_rgb, uint32_t trunk_rgb)
{
	(void)pal;
	(void)focused;
	if (t == NULL || f == NULL || tree_font == NULL || pixels == NULL ||
	    t->alt_screen || t->cols <= 0 || t->rows <= 0 ||
	    width <= 0 || height <= 0 ||
	    f->cell_w <= 0 || f->cell_h <= 0 ||
	    tree_font->cell_w <= 0 || tree_font->cell_h <= 0)
		return;
	if (pad < 0)
		pad = 0;

	int cw = f->cell_w, ch = f->cell_h;
	int grid_w = t->cols * cw;
	int grid_h = t->rows * ch;
	int tcw = tree_font->cell_w, tch = tree_font->cell_h;
	int tw = TAM_VTE_WALLPAPER_COLS * tcw;
	int th = TAM_VTE_WALLPAPER_ROWS * tch;
	if (tw <= 0 || th <= 0 || tw > grid_w || th > grid_h)
		return;

	int tree_x0 = pad + (grid_w - tw) / 2;
	int tree_y0 = pad + (grid_h - th) / 2;
	int start_row = tam_vte_backdrop_start_row(t);
	if (tree_y0 < pad + start_row * ch)
		return;
	int view_off = t->view_offset;
	bool show_cursor = t->cursor_visible && view_off == 0;
	int sb = t->sb_len;

	for (int tr = 0; tr < TAM_VTE_WALLPAPER_ROWS; tr++) {
		const char *line = TREE_LINES[tr];
		int gy0 = tree_y0 + tr * tch;
		for (int tc = 0; tc < TAM_VTE_WALLPAPER_COLS && line[tc] != '\0'; tc++) {
			char sym = line[tc];
			if (sym == ' ')
				continue;
			const struct tam_vte_glyph *g = tam_vte_font_glyph(
				tree_font, (uint32_t)(unsigned char)sym, 1);
			if (g == NULL || g->mask == NULL)
				continue;
			uint32_t rgb = (sym == '|') ? trunk_rgb : leaf_rgb;
			int gx0 = tree_x0 + tc * tcw;

			int last_cy = -1;
			const struct tam_vte_cell *row = NULL;
			int row_cols = 0;
			int abs_y = 0;
			bool row_dirty = false;

			for (int dy = 0; dy < tch; dy++) {
				int py = gy0 + dy;
				if (py < pad || py >= height || py >= pad + grid_h)
					continue;
				int cy = (py - pad) / ch;
				if (cy < 0 || cy >= t->rows)
					continue;
				if (cy != last_cy) {
					last_cy = cy;
					row_dirty = full || rows == NULL || rows[cy];
					if (row_dirty) {
						row = tam_vte_term_view_row(t, cy, &row_cols);
						abs_y = sb - view_off + cy;
					}
				}
				if (!row_dirty)
					continue;
				const uint8_t *m = g->mask + (size_t)dy * (size_t)tcw;
				uint32_t *dst = pixels + (size_t)py * (size_t)width;
				int last_cx = -1;
				bool ok = false;
				for (int dx = 0; dx < tcw; dx++) {
					uint8_t cov = m[dx];
					if (cov == 0)
						continue;
					int px = gx0 + dx;
					if (px < pad || px >= width || px >= pad + grid_w)
						continue;
					int cx = (px - pad) / cw;
					if (cx < 0 || cx >= t->cols)
						continue;
					if (cx != last_cx) {
						last_cx = cx;
						ok = cell_is_backdrop(t, row, row_cols,
							cx, cy, abs_y, show_cursor,
							sel, search);
					}
					if (ok)
						dst[px] = blend(dst[px], rgb, cov);
				}
			}
		}
	}
}
