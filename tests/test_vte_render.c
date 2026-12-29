/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Grid to pixels. Writes OUTDIR/render-96dpi.ppm and render-120dpi.ppm,
 * sample screens drawn with the real terminal font when it is installed,
 * to look at by eye. */
#include <locale.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "check.h"
#include "box.h"
#include "tam_vte_font.h"
#include "tam_vte_render.h"
#include "tam_vte_term.h"
#include "ttf_fixture.h"

/* The fixture font draws only 'A', so a label of other letters would be blank
 * on a host without the fallback fonts. */
#define HDR_LABEL "AAA-AAAA AA.A.A"

static int write_ppm(const char *path, const uint32_t *px, int w, int h)
{
	FILE *f = fopen(path, "wb");
	if (f == NULL)
		return -1;
	fprintf(f, "P6\n%d %d\n255\n", w, h);
	for (int i = 0; i < w * h; i++) {
		unsigned char rgb[3] = { (unsigned char)(px[i] >> 16),
			(unsigned char)(px[i] >> 8), (unsigned char)px[i] };
		fwrite(rgb, 1, 3, f);
	}
	return fclose(f);
}

static void feed(struct tam_vte_term *t, const char *s)
{
	tam_vte_term_feed(t, s, strlen(s));
}

int main(int argc, char **argv)
{
	const char *outdir = argc > 1 ? argv[1] : "build";
	struct fx fx;
	size_t len = fx_build(&fx);
	struct tam_vte_font font;
	struct tam_vte_term t;
	struct tam_vte_palette pal;
	char err[200];

	setlocale(LC_CTYPE, "C.UTF-8");
	tam_vte_palette_default(&pal);
	CHECK(pal.index[1] == 0xf7768e && pal.index[16] == 0 &&
		pal.index[231] == 0xffffff && pal.index[255] == 0xeeeeee);
	CHECK(tam_vte_color_resolve(&pal, TAM_VTE_COLOR_DEFAULT, true) == pal.fg);
	CHECK(tam_vte_color_resolve(&pal, TAM_VTE_COLOR_RGB(0x123456), false) == 0x123456);

	/* The fixture font: 'A' is a solid block, so pixels are predictable. */
	CHECK(tam_vte_font_init(&font, fx.b, len, 9, 96, err, sizeof(err)) == 0);
	CHECK(tam_vte_term_init(&t, 4, 2) == 0);
	feed(&t, "\033[31mA\033[0m \033[44m \033[0m");
	int pad = 2, w = 4 * font.cell_w + 2 * pad, h = 2 * font.cell_h + 2 * pad;
	uint32_t *px = calloc((size_t)w * (size_t)h, sizeof(*px));
	CHECK(px != NULL);
	tam_vte_render(&t, &font, &pal, px, w, h, pad, true);
	int cy = pad + font.baseline - 2; /* inside the block */
	CHECK(px[0] == pal.bg);
	CHECK(px[cy * w + pad + font.cell_w / 2] == pal.index[1]);
	CHECK(px[cy * w + pad + 2 * font.cell_w + 1] == pal.index[4]);
	/* The cursor block sits after the last character. */
	CHECK(px[cy * w + pad + 3 * font.cell_w + 1] == pal.cursor);
	tam_vte_render(&t, &font, &pal, px, w, h, pad, false);
	CHECK(px[(pad + 1) * w + pad + 3 * font.cell_w + 1] == pal.bg);
	CHECK(px[pad * w + pad + 3 * font.cell_w + 1] == pal.cursor);

	/* Underline and bar cursor styles, plus partial row rendering. */
	feed(&t, "\033[4 q");
	tam_vte_render(&t, &font, &pal, px, w, h, pad, true);
	CHECK(px[(pad + font.cell_h - 1) * w + pad + 3 * font.cell_w + 1] == pal.cursor);
	CHECK(px[cy * w + pad + 3 * font.cell_w + 1] == pal.bg);
	feed(&t, "\033[6 q");
	tam_vte_render(&t, &font, &pal, px, w, h, pad, true);
	CHECK(px[cy * w + pad + 3 * font.cell_w] == pal.cursor);

	/* Partial tam_vte_render_rows: only row 1 drawn, row 0 left as sentinel. */
	px[pad * w + pad] = 0x123456;
	bool only_row1[2] = { false, true };
	tam_vte_render_rows(&t, &font, &pal, px, w, h, pad, true, NULL, NULL,
		only_row1, false);
	CHECK(px[pad * w + pad] == 0x123456);

	/* Selection highlights by inverting fg and bg. */
	struct tam_vte_sel sel;
	tam_vte_sel_start(&sel, &t, 0, 0, TAM_VTE_SEL_CHAR);
	tam_vte_sel_end(&sel);
	tam_vte_render_rows(&t, &font, &pal, px, w, h, pad, true, &sel, NULL, NULL,
		true);
	CHECK(px[cy * w + pad + font.cell_w / 2] == pal.bg);

	/* Scrollback rendering hides the live cursor and shows history. */
	feed(&t, "\r\nbc\r\nde");
	CHECK(t.sb_len == 1);
	tam_vte_term_scroll_view(&t, 1);
	tam_vte_render_rows(&t, &font, &pal, px, w, h, pad, true, NULL, NULL, NULL,
		true);
	CHECK(px[cy * w + pad + font.cell_w / 2] == pal.index[1]);

	/* Overlay bar rendering (--keys): fills bar strip and draws glyphs. */
	{
		int bh = 3 * font.cell_h + 2 * pad;
		uint32_t *bpx = calloc((size_t)w * (size_t)bh, sizeof(*bpx));
		CHECK(bpx != NULL);
		tam_vte_render_bar(&font, &pal, bpx, w, bh, pad, 2, 4, "A   extra");
		int bar_y = pad + 2 * font.cell_h;
		CHECK(bpx[bar_y * w + 0] == pal.index[8]);
		CHECK(bpx[(bar_y + font.baseline - 2) * w + pad + font.cell_w / 2] == pal.index[15]);
		/* Out-of-bounds y_row is a safe no-op. */
		tam_vte_render_bar(&font, &pal, bpx, w, bh, pad, 99, 4, "clipped");
		free(bpx);
	}

	/* Footer bar (OSC 7777): dedicated bottom chrome strip matching the
	 * header height/tint/focus dimming, 1px top border, right-aligned text
	 * at the right edge, left clipped with ellipsis leaving two cells
	 * before right, and a right text too wide left out. */
	{
		CHECK(tam_vte_render_text_cols("abc") == 3);
		CHECK(tam_vte_render_text_cols("a\xc2\xb7" "b") == 3);
		CHECK(tam_vte_render_text_cols("\xe4\xb8\xad") == 2);
		CHECK(tam_vte_render_text_cols(NULL) == 0);
		CHECK(tam_vte_footer_height(NULL, pad) == 0);
		int fh = tam_vte_footer_height(&font, pad);
		CHECK(fh == tam_vte_header_height(&font, pad) && fh > font.cell_h);
		int cols = 12;
		int text_x = pad > font.cell_w / 2 ? pad : font.cell_w / 2;
		int fw = cols * font.cell_w + 2 * text_x;
		uint32_t *fpx = calloc((size_t)fw * (size_t)fh, sizeof(*fpx));
		CHECK(fpx != NULL);
		tam_vte_render_footer(&font, &pal, fpx, fw, fh, pad,
			"AAAAAAAAAAAA", "AA", true);
		uint32_t bg_focused = fpx[(fh - 1) * fw + 0];
		CHECK(bg_focused != pal.bg);
		CHECK(fpx[0 * fw + 0] == pal.index[8]); /* 1px top divider */
		/* Cells 8 and 9 are the 2-cell gap: background only. */
		bool gap_clear = true, right_inked = false, left_inked = false;
		for (int y = 1; y < fh; y++) {
			for (int x = text_x + 8 * font.cell_w;
			     x < text_x + 10 * font.cell_w; x++)
				if (fpx[y * fw + x] != bg_focused)
					gap_clear = false;
			for (int x = text_x + 10 * font.cell_w;
			     x < fw - text_x; x++)
				if (fpx[y * fw + x] != bg_focused)
					right_inked = true;
			for (int x = text_x; x < text_x + 8 * font.cell_w; x++)
				if (fpx[y * fw + x] != bg_focused)
					left_inked = true;
		}
		CHECK(gap_clear && right_inked && left_inked);
		/* Unfocused footer uses a distinct dimmed background. */
		tam_vte_render_footer(&font, &pal, fpx, fw, fh, pad,
			"AAAAAAAAAAAA", "AA", false);
		uint32_t bg_unfocused = fpx[(fh - 1) * fw + 0];
		CHECK(bg_unfocused != pal.bg && bg_unfocused != bg_focused);
		/* A right text wider than the bar is dropped; left uses all. */
		tam_vte_render_footer(&font, &pal, fpx, fw, fh, pad,
			"AAAAAAAAAAAA", "AAAAAAAAAAAAAAAA", true);
		bool last_inked = false;
		for (int y = 1; y < fh; y++)
			for (int x = text_x + 11 * font.cell_w;
			     x < fw - text_x; x++)
				if (fpx[y * fw + x] != bg_focused)
					last_inked = true;
		CHECK(last_inked);
		/* Narrow width clips safely without out-of-bounds writes. */
		tam_vte_render_footer(&font, &pal, fpx, 8, fh, pad,
			"very long footer left text", "right", true);
		free(fpx);
	}

	/* IME preedit overlay rendering: underline, selection highlight, bar/hidden cursor. */
	{
		struct tam_vte_term pt;
		CHECK(tam_vte_term_init(&pt, 6, 2) == 0);
		int pw = 6 * font.cell_w + 2 * pad;
		int ph = 2 * font.cell_h + 2 * pad;
		uint32_t *ppx = calloc((size_t)pw * (size_t)ph, sizeof(*ppx));
		CHECK(ppx != NULL);
		tam_vte_render(&pt, &font, &pal, ppx, pw, ph, pad, true);

		/* Empty/NULL preedit is a no-op returning -1. */
		struct tam_vte_preedit pe_empty = { NULL, 0, 0 };
		CHECK(tam_vte_render_preedit(&pt, &font, &pal, ppx, pw, ph, pad, &pe_empty) == -1);

		/* Normal preedit with selection on second char ("AA", sel 1..2). */
		struct tam_vte_preedit pe_sel = { "AA", 1, 2 };
		CHECK(tam_vte_render_preedit(&pt, &font, &pal, ppx, pw, ph, pad, &pe_sel) == 0);
		int line_h = font.cell_h / 14 > 0 ? font.cell_h / 14 : 1;
		int ul_y = pad + font.baseline + line_h;
		/* Cell 0: normal bg, fg glyph + fg underline. */
		CHECK(ppx[cy * pw + pad + font.cell_w / 2] == pal.fg);
		CHECK(ppx[ul_y * pw + pad + font.cell_w / 2] == pal.fg);
		/* Cell 1: inverted (fg background, bg glyph). */
		CHECK(ppx[pad * pw + pad + font.cell_w + 1] == pal.fg);
		CHECK(ppx[cy * pw + pad + font.cell_w + font.cell_w / 2] == pal.bg);

		/* Bar cursor at end of preedit (cursor_begin == cursor_end == 1). */
		tam_vte_render(&pt, &font, &pal, ppx, pw, ph, pad, false);
		struct tam_vte_preedit pe_bar = { "A", 1, 1 };
		CHECK(tam_vte_render_preedit(&pt, &font, &pal, ppx, pw, ph, pad, &pe_bar) == 0);
		CHECK(ppx[cy * pw + pad + font.cell_w] == pal.cursor);

		/* Hidden cursor (-1, -1) draws no bar cursor at cell 1. */
		tam_vte_render(&pt, &font, &pal, ppx, pw, ph, pad, false);
		struct tam_vte_preedit pe_hid = { "A", -1, -1 };
		CHECK(tam_vte_render_preedit(&pt, &font, &pal, ppx, pw, ph, pad, &pe_hid) == 0);
		CHECK(ppx[cy * pw + pad + font.cell_w] == pal.bg);

		/* Wrapping across row boundary returns row 1. */
		feed(&pt, "12345"); /* cx == 5 */
		struct tam_vte_preedit pe_wrap = { "AB", 0, 0 };
		CHECK(tam_vte_render_preedit(&pt, &font, &pal, ppx, pw, ph, pad, &pe_wrap) == 1);

		free(ppx);
		tam_vte_term_free(&pt);
	}

	/* OSC 8 hyperlink dotted underline vs hovered solid underline & OSC 11 bg update. */
	{
		struct tam_vte_term lt;
		CHECK(tam_vte_term_init(&lt, 6, 2) == 0);
		feed(&lt, "\033]8;;https://tamlinux.org\033\\AA\033]8;;\033\\");
		feed(&lt, "\033]11;#112233\033\\");
		int lw = 6 * font.cell_w + 2 * pad;
		int lh = 2 * font.cell_h + 2 * pad;
		uint32_t *lpx = calloc((size_t)lw * (size_t)lh, sizeof(*lpx));
		CHECK(lpx != NULL);
		int line_h = font.cell_h / 14 > 0 ? font.cell_h / 14 : 1;
		int ul_y = pad + font.baseline + line_h;

		/* Unhovered: dotted underline (on at x+0, off at x+2), bg from OSC 11. */
		tam_vte_render(&lt, &font, &lt.pal, lpx, lw, lh, pad, false);
		CHECK(lpx[0] == 0x112233);
		CHECK(lpx[ul_y * lw + pad + 0] == lt.pal.fg);
		CHECK(lpx[ul_y * lw + pad + 2] == 0x112233);

		/* Hovered: solid underline across the whole cell. */
		lt.hover_link_id = tam_vte_term_cell(&lt, 0, 0)->link_id;
		tam_vte_render(&lt, &font, &lt.pal, lpx, lw, lh, pad, false);
		CHECK(lpx[ul_y * lw + pad + 0] == lt.pal.fg);
		CHECK(lpx[ul_y * lw + pad + 2] == lt.pal.fg);

		free(lpx);
		tam_vte_term_free(&lt);
	}
	free(px);
	tam_vte_term_free(&t);
	tam_vte_font_close(&font);

	/* Procedural box drawing, block elements, and Braille patterns. */
	{
		int bw = 10, bh = 20;
		uint8_t m[200];
		CHECK(!tam_vte_box_draw('A', m, bw, bh));
		CHECK(tam_vte_box_draw(0x2500, m, bw, bh)); /* ─ */
		CHECK(m[(bh / 2) * bw + 0] == 255);
		CHECK(m[(bh / 2) * bw + (bw - 1)] == 255);
		CHECK(m[0] == 0);
		CHECK(tam_vte_box_draw(0x2502, m, bw, bh)); /* │ */
		CHECK(m[0 * bw + bw / 2] == 255);
		CHECK(m[(bh - 1) * bw + bw / 2] == 255);
		CHECK(m[0] == 0);
		CHECK(tam_vte_box_draw(0x253C, m, bw, bh)); /* ┼ */
		CHECK(m[(bh / 2) * bw + 0] == 255 && m[0 * bw + bw / 2] == 255);
		CHECK(tam_vte_box_draw(0x256D, m, bw, bh)); /* ╭ */
		CHECK(m[(bh / 2) * bw + (bw - 1)] == 255 &&
			m[(bh - 1) * bw + bw / 2] == 255);
		CHECK(tam_vte_box_draw(0x2571, m, bw, bh)); /* ╱ */
		CHECK(m[(bh / 2) * bw + bw / 2] > 0);
		CHECK(tam_vte_box_draw(0x2588, m, bw, bh)); /* █ */
		CHECK(m[0] == 255 && m[bw * bh - 1] == 255);
		CHECK(tam_vte_box_draw(0x2584, m, bw, bh)); /* ▄ */
		CHECK(m[0] == 0 && m[(bh - 1) * bw] == 255);
		CHECK(tam_vte_box_draw(0x2592, m, bw, bh)); /* ▒ */
		CHECK(m[0] == 128 && m[bw * bh - 1] == 128);
		CHECK(tam_vte_box_draw(0x259A, m, bw, bh)); /* ▚ */
		CHECK(m[0] == 255 && m[bw - 1] == 0 &&
			m[(bh - 1) * bw] == 0 && m[bw * bh - 1] == 255);
		CHECK(tam_vte_box_draw(0x2800, m, bw, bh)); /* ⠀ */
		int sum0 = 0;
		for (int i = 0; i < bw * bh; i++)
			sum0 += m[i];
		CHECK(sum0 == 0);
		CHECK(tam_vte_box_draw(0x28FF, m, bw, bh)); /* ⣿ */
		int sum_all = 0;
		for (int i = 0; i < bw * bh; i++)
			sum_all += m[i];
		CHECK(sum_all > 0);
		CHECK(tam_vte_box_draw(0x2801, m, bw, bh)); /* ⠁ */
		int sum_one = 0;
		for (int i = 0; i < bw * bh; i++)
			sum_one += m[i];
		CHECK(sum_one > 0 && sum_one < sum_all);
	}

	/* Sample screens with the real font, at scale 1 (96 dpi) and at
	 * 1.25 (120 dpi, as on Fred's DP-1 and DP-2). */
	const char *path = tam_vte_font_find(NULL);
	static const int dpis[] = { 96, 120 };
	for (int k = 0; path != NULL && k < 2; k++) {
		if (tam_vte_font_open(&font, path, 9, dpis[k], err, sizeof(err)) != 0)
			break;
		tam_vte_font_load_siblings(&font);
		tam_vte_font_load_default_fallbacks(&font);
		if (font.faces[TAM_VTE_STYLE_BOLD].loaded) {
			const struct tam_vte_glyph *gr = tam_vte_font_glyph_styled(&font,
				'M', 1, TAM_VTE_STYLE_REGULAR);
			const struct tam_vte_glyph *gb = tam_vte_font_glyph_styled(&font,
				'M', 1, TAM_VTE_STYLE_BOLD);
			CHECK(gr != NULL && gb != NULL);
			CHECK(memcmp(gr->mask, gb->mask,
				(size_t)font.cell_w * (size_t)font.cell_h) != 0);
		}
		if (font.faces[TAM_VTE_STYLE_ITALIC].loaded) {
			const struct tam_vte_glyph *gr = tam_vte_font_glyph_styled(&font,
				'a', 1, TAM_VTE_STYLE_REGULAR);
			const struct tam_vte_glyph *gi = tam_vte_font_glyph_styled(&font,
				'a', 1, TAM_VTE_STYLE_ITALIC);
			CHECK(gr != NULL && gi != NULL);
			CHECK(memcmp(gr->mask, gi->mask,
				(size_t)font.cell_w * (size_t)font.cell_h) != 0);
		}
		/* Zero-advance combining mark (U+0301) must land inside the cell. */
		{
			const struct tam_vte_glyph *gc = tam_vte_font_glyph(&font, 0x0301, 1);
			CHECK(gc != NULL);
			int sum = 0;
			for (int i = 0; i < font.cell_w * font.cell_h; i++)
				sum += gc->mask[i];
			CHECK(sum > 0);
		}
		/* Devanagari fallback (abugida page: U+0915 KA, U+093F
		 * vowel sign I, U+094D virama): some loaded face must
		 * map each, so they never render as .notdef tofu. */
		if (access("/usr/share/fonts/noto/NotoSansDevanagari-Regular.ttf",
				R_OK) == 0) {
			static const uint32_t deva[] = { 0x0915, 0x093F, 0x094D };
			for (size_t dc = 0; dc < 3; dc++) {
				int found = tam_ttf_glyph(&font.ttf,
					deva[dc]) != 0;
				for (size_t fi = 0;
				     !found && fi < font.nfallbacks; fi++)
					found = tam_ttf_glyph(
						&font.fallbacks[fi].ttf,
						deva[dc]) != 0;
				CHECK(found);
			}
		}
		CHECK(tam_vte_term_init(&t, 64, 14) == 0);
		feed(&t, "\033[32mfred@bosgame\033[0m:\033[34m~/Code/tamlinux/tam-last\033[0m$ ls --color\r\n"
			"\033[1;34march\033[0m  \033[1;34mbuild\033[0m  COPYRIGHT  LICENSE  Makefile  README\r\n"
			"\033[1mbold\033[0m  \033[3mitalic\033[0m  \033[1;3mbold-italic\033[0m  \033[4munderline\033[0m  \033[7minverse\033[0m\r\n"
			"\033[38;5;208m256 colours\033[0m, \033[38;2;180;120;250mdirect colour\033[0m\r\n"
			"\xe2\x94\x8c\xe2\x94\x80\xe2\x94\xac\xe2\x94\x80\xe2\x94\x90 \xe2\x95\x94\xe2\x95\x90\xe2\x95\x97 \xe2\x95\xad\xe2\x94\x80\xe2\x95\xae \xe2\x96\x80\xe2\x96\x84\xe2\x96\x88\xe2\x96\x91\xe2\x96\x92\xe2\x96\x93 \xe2\xa0\x81\xe2\xa0\x8b\xe2\xa3\xbf\r\n"
			"\xe2\x94\x94\xe2\x94\x80\xe2\x94\xb4\xe2\x94\x80\xe2\x94\x98 \xe2\x95\x9a\xe2\x95\x90\xe2\x95\x9d \xe2\x95\xb0\xe2\x94\x80\xe2\x95\xaf \xe2\x95\xb1\xe2\x95\xb2\xe2\x95\xb3\r\n"
			"Unicode: caf\xc3\xa9, \xce\xbb, \xe2\x86\x92, \xe2\x98\x85, Nerd \xef\x80\x95\r\n"
			"The quick brown fox jumps over the lazy dog 0123456789\r\n"
			"il1| O0 {}[]() <>=! ->  ~`'\" @#$%^&*\r\n"
			"\033[32mfred@bosgame\033[0m:\033[34m~\033[0m$ ");
		w = t.cols * font.cell_w + 4;
		h = t.rows * font.cell_h + 4;
		px = calloc((size_t)w * (size_t)h, sizeof(*px));
		CHECK(px != NULL);
		tam_vte_render(&t, &font, &pal, px, w, h, 2, true);
		char out[512];
		snprintf(out, sizeof(out), "%s/render-%ddpi.ppm", outdir, dpis[k]);
		CHECK(write_ppm(out, px, w, h) == 0);
		printf("test_render: wrote %s (%s, cells of %dx%d px)\n", out,
			path, font.cell_w, font.cell_h);

		/* Search highlight, URL hint overlay, and UTF-8 status bar. */
		if (k == 0) {
			struct tam_vte_search srch;
			memset(&srch, 0, sizeof(srch));
			tam_vte_search_start(&srch, &t);
			tam_vte_search_push_utf8(&srch, &t, "Unicode", 7);
			CHECK(srch.match_count == 1);
			tam_vte_render_rows(&t, &font, &pal, px, w, h, 2, true,
				NULL, &srch, NULL, true);
			tam_vte_render_bar(&font, &pal, px, w, h, 2, t.rows - 1,
				t.cols, "search: caf\xc3\xa9_  [1/1]");
			tam_vte_search_free(&srch);

			feed(&t, "\r\nhttps://tamlinux.org/last");
			struct tam_vte_url_mode urls;
			memset(&urls, 0, sizeof(urls));
			CHECK(tam_vte_url_start(&urls, &t) == 1);
			tam_vte_render_urls(&t, &font, &pal, px, w, h, 2, &urls);
			tam_vte_url_end(&urls);
		}

		free(px);
		tam_vte_term_free(&t);
		tam_vte_font_close(&font);
	}

	/* Procedural symbols (0.3.1): Powerline, git-branch, Legacy Computing
	 * sextants and smooth mosaic wedges, plus tiny-cell safety. */
	{
		uint8_t mask[16 * 32];
		static const uint32_t pl_extra[] = { 0xE0D2, 0xE0D4 };
		for (uint32_t cp = 0xE0B0; cp <= 0xE0BF; cp++) {
			CHECK(tam_vte_box_draw(cp, mask, 10, 20));
			int sum = 0;
			for (int i = 0; i < 10 * 20; i++)
				sum += mask[i];
			CHECK(sum > 0);
		}
		for (size_t k = 0; k < 2; k++) {
			CHECK(tam_vte_box_draw(pl_extra[k], mask, 10, 20));
			int sum = 0;
			for (int i = 0; i < 10 * 20; i++)
				sum += mask[i];
			CHECK(sum > 0);
		}
		/* E0B4 + E0D4 are complementary semicircles (pixel sums ~255). */
		uint8_t m1[10 * 20], m2[10 * 20];
		CHECK(tam_vte_box_draw(0xE0B4, m1, 10, 20));
		CHECK(tam_vte_box_draw(0xE0D4, m2, 10, 20));
		CHECK(m1[10 * 10 + 1] > 200 && m2[10 * 10 + 1] < 60);
		CHECK(m1[0 * 10 + 9] < 60 && m2[0 * 10 + 9] > 200);

		for (uint32_t cp = 0xF5D0; cp <= 0xF60D; cp++) {
			CHECK(tam_vte_box_draw(cp, mask, 10, 20));
			int sum = 0;
			for (int i = 0; i < 10 * 20; i++)
				sum += mask[i];
			CHECK(sum > 0);
		}
		for (uint32_t cp = 0x1FB00; cp <= 0x1FB6F; cp++) {
			CHECK(tam_vte_box_draw(cp, mask, 10, 20));
			int sum = 0;
			for (int i = 0; i < 10 * 20; i++)
				sum += mask[i];
			CHECK(sum > 0);
		}
		/* Tiny cell sizes and non-procedural codepoints stay safe. */
		CHECK(tam_vte_box_draw(0xE0B0, mask, 1, 1));
		CHECK(tam_vte_box_draw(0xF5EE, mask, 2, 2));
		CHECK(tam_vte_box_draw(0x1FB3C, mask, 1, 1));
		CHECK(!tam_vte_box_draw('A', mask, 10, 20));
		CHECK(!tam_vte_box_draw(0xE0B0, mask, 0, 10));
	}

	/* OSC 9;4 progress strip rendering (states 0..4). */
	{
		struct tam_vte_term pt;
		CHECK(tam_vte_term_init(&pt, 10, 2) == 0);
		int pw = 100, ph = 20;
		uint32_t *ppx = calloc((size_t)pw * (size_t)ph, sizeof(*ppx));
		CHECK(ppx != NULL);
		feed(&pt, "\033]9;4;1;50\033\\");
		int sh = tam_vte_render_progress(&pt, &font, &pal, ppx, pw, ph);
		CHECK(sh >= 2);
		CHECK(ppx[0] == pal.index[4]);
		CHECK(ppx[49] == pal.index[4]);
		CHECK(ppx[50] == pal.bg);
		feed(&pt, "\033]9;4;2;100\033\\");
		(void)tam_vte_render_progress(&pt, &font, &pal, ppx, pw, ph);
		CHECK(ppx[99] == pal.index[1]);
		feed(&pt, "\033]9;4;3\033\\");
		(void)tam_vte_render_progress(&pt, &font, &pal, ppx, pw, ph);
		CHECK(ppx[0] == pal.bg && ppx[pw / 2] == pal.index[6]);
		feed(&pt, "\033]9;4;4;25\033\\");
		(void)tam_vte_render_progress(&pt, &font, &pal, ppx, pw, ph);
		CHECK(ppx[10] == pal.index[3] && ppx[80] == pal.bg);
		feed(&pt, "\033]9;4;0\033\\");
		(void)tam_vte_render_progress(&pt, &font, &pal, ppx, pw, ph);
		CHECK(ppx[0] == pal.bg && ppx[pw / 2] == pal.bg);
		free(ppx);
		tam_vte_term_free(&pt);
	}

	/* Window header bar, version label, scrollback badge, and top-right X close button. */
	{
		struct tam_vte_font hfont;
		CHECK(tam_vte_font_init(&hfont, fx.b, len, 9, 96, err, sizeof(err)) == 0);
		int hh = tam_vte_header_height(&hfont, pad);
		CHECK(hh > hfont.cell_h && hh < hfont.cell_h * 3);
		CHECK(tam_vte_header_height(NULL, pad) == 0);

		int hw = 360;
		int bx = -1, by = -1, bw = -1, bh = -1;
		tam_vte_header_close_rect(hw, hh, &bx, &by, &bw, &bh);
		CHECK(by == 0 && bh == hh - 1 && bw == bh);
		CHECK(bx == hw - bw && bx > 0);

		uint32_t *hpx = calloc((size_t)hw * (size_t)hh, sizeof(*hpx));
		CHECK(hpx != NULL);

		/* Focused vs unfocused header background and 1px bottom divider. */
		tam_vte_render_header(&hfont, &pal, hpx, hw, hh, pad, "A", HDR_LABEL, 0, true,
			false, false);
		uint32_t bg_focused = hpx[0];
		CHECK(bg_focused != pal.bg);
		CHECK(hpx[(hh - 1) * hw + 0] == pal.index[8]);

		/* Right-aligned program and version label draws immediately before the X button. */
		int ver_cols = (int)strlen(HDR_LABEL);
		int ver_x = bx - hfont.cell_w - ver_cols * hfont.cell_w;
		CHECK(ver_x > pad + 2 * hfont.cell_w);
		int ver_lit = 0;
		for (int py = 0; py < hh - 1; py++) {
			for (int px_i = ver_x; px_i < bx - hfont.cell_w; px_i++) {
				if (hpx[py * hw + px_i] != bg_focused)
					ver_lit++;
			}
		}
		CHECK(ver_lit > 0);

		tam_vte_render_header(&hfont, &pal, hpx, hw, hh, pad, "A", HDR_LABEL, 0, false,
			false, false);
		uint32_t bg_unfocused = hpx[0];
		CHECK(bg_unfocused != pal.bg && bg_unfocused != bg_focused);

		/* Hovering the X button fills its background with pal.index[1] and draws X in pal.bg. */
		tam_vte_render_header(&hfont, &pal, hpx, hw, hh, pad, "A", HDR_LABEL, 0, true,
			true, false);
		CHECK(hpx[by * hw + bx] == pal.index[1]);
		CHECK(hpx[(by + bh / 2) * hw + (bx + bw / 2)] == pal.bg);

		/* Pressing the X button uses a distinct pressed fill color. */
		tam_vte_render_header(&hfont, &pal, hpx, hw, hh, pad, "A", HDR_LABEL, 0, true,
			true, true);
		CHECK(hpx[by * hw + bx] != pal.index[1] &&
			hpx[by * hw + bx] != bg_focused);

		/* Scrollback indicator draws a badge to the left of the version label. */
		int badge_sample_x = ver_x - hfont.cell_w * 2;
		CHECK(badge_sample_x > pad + 2 * hfont.cell_w);
		tam_vte_render_header(&hfont, &pal, hpx, hw, hh, pad, "A", HDR_LABEL, 0, true,
			false, false);
		uint32_t before_scroll = hpx[(hh / 2) * hw + badge_sample_x];
		tam_vte_render_header(&hfont, &pal, hpx, hw, hh, pad, "A", HDR_LABEL, 42, true,
			false, false);
		uint32_t with_scroll = hpx[(hh / 2) * hw + badge_sample_x];
		CHECK(with_scroll != before_scroll);

		/* Narrow width and long title clip safely without OOB writes. */
		tam_vte_render_header(&hfont, &pal, hpx, 12, hh, pad,
			"very long window title that must clip cleanly",
			HDR_LABEL, 999,
			true, true, false);
		free(hpx);
		tam_vte_font_close(&hfont);
	}

	/* A row drawn alone matches the same row of the whole image. */
	{
		struct tam_vte_font rf;
		CHECK(tam_vte_font_init(&rf, fx.b, len, 9, 96, err,
			sizeof(err)) == 0);
		struct tam_vte_term rt;
		CHECK(tam_vte_term_init(&rt, 10, 4) == 0);
		static const char text[] =
			"AA\r\n\033[7mA\033[0m A\r\n\033[4mAAA";
		tam_vte_term_feed(&rt, text, sizeof(text) - 1);
		int rpad = 3;
		int rw = 10 * rf.cell_w + 2 * rpad + 5;
		int rh = 4 * rf.cell_h + 2 * rpad;
		uint32_t *whole = calloc((size_t)rw * (size_t)rh, 4);
		uint32_t *strip = calloc((size_t)rw * (size_t)rf.cell_h, 4);
		CHECK(whole != NULL && strip != NULL);
		for (int focus = 0; focus < 2; focus++) {
			tam_vte_render(&rt, &rf, &rt.pal, whole, rw, rh, rpad,
				focus != 0);
			for (int y = 0; y < 4; y++) {
				tam_vte_render_row(&rt, &rf, &rt.pal, strip, rw,
					rpad, y, focus != 0, NULL, NULL);
				CHECK(memcmp(strip, whole + (size_t)(rpad +
					y * rf.cell_h) * (size_t)rw,
					(size_t)rw * (size_t)rf.cell_h * 4) == 0);
			}
		}
		free(whole);
		free(strip);
		tam_vte_term_free(&rt);
		tam_vte_font_close(&rf);
	}

	/* Backdrop Tamlinux tree wallpaper: sizing, occlusion, alt screen, damage. */
	{
		CHECK(tam_vte_wallpaper_pt_tenths(0) == 240);
		CHECK(tam_vte_wallpaper_pt_tenths(-10) == 240);
		CHECK(tam_vte_wallpaper_pt_tenths(200) == 160);
		CHECK(tam_vte_wallpaper_pt_tenths(1080) == 220);
		CHECK(tam_vte_wallpaper_pt_tenths(4000) == 640);

		const char *real_path = tam_vte_font_find(NULL);
		struct tam_vte_font bf, tf;
		bool using_real = false;
		if (real_path != NULL &&
		    tam_vte_font_open(&bf, real_path, 9.0f, 96, err, sizeof(err)) == 0) {
			if (tam_vte_font_open(&tf, real_path, 16.0f, 96, err, sizeof(err)) == 0) {
				using_real = true;
			} else {
				tam_vte_font_close(&bf);
			}
		}
		if (!using_real) {
			CHECK(tam_vte_font_init(&bf, fx.b, len, 9, 96, err,
				sizeof(err)) == 0);
			CHECK(tam_vte_font_init(&tf, fx.b, len, 16, 96, err,
				sizeof(err)) == 0);
		}

		struct tam_vte_term bt;
		int cols = 40, rows = 20, bpad = 2;
		CHECK(tam_vte_term_init(&bt, cols, rows) == 0);
		int bw = cols * bf.cell_w + 2 * bpad;
		int bh = rows * bf.cell_h + 2 * bpad;
		uint32_t *base = calloc((size_t)bw * (size_t)bh, 4);
		uint32_t *with_tree = calloc((size_t)bw * (size_t)bh, 4);
		uint32_t *partial = calloc((size_t)bw * (size_t)bh, 4);
		CHECK(base != NULL && with_tree != NULL && partial != NULL);

		/* Keep cursor off the tree area for baseline empty test. */
		tam_vte_render_rows(&bt, &bf, &bt.pal, base, bw, bh, bpad, true,
			NULL, NULL, NULL, true);
		tam_vte_render_rows(&bt, &bf, &bt.pal, with_tree, bw, bh, bpad,
			true, NULL, NULL, NULL, true);
		tam_vte_render_backdrop_tree(&bt, &bf, &tf, &bt.pal, with_tree,
			bw, bh, bpad, true, NULL, NULL, NULL, true,
			TAM_VTE_WALLPAPER_LEAF_RGB, TAM_VTE_WALLPAPER_TRUNK_RGB);

		int diff_px = 0;
		for (int i = 0; i < bw * bh; i++) {
			if (with_tree[i] != base[i])
				diff_px++;
		}
		if (using_real) {
			CHECK(diff_px > 0);

			/* Alt screen hides the tree completely. */
			feed(&bt, "\033[?1049h");
			tam_vte_render_rows(&bt, &bf, &bt.pal, partial, bw, bh,
				bpad, true, NULL, NULL, NULL, true);
			tam_vte_render_backdrop_tree(&bt, &bf, &tf, &bt.pal,
				partial, bw, bh, bpad, true, NULL, NULL, NULL,
				true, TAM_VTE_WALLPAPER_LEAF_RGB,
				TAM_VTE_WALLPAPER_TRUNK_RGB);
			tam_vte_render_rows(&bt, &bf, &bt.pal, base, bw, bh,
				bpad, true, NULL, NULL, NULL, true);
			CHECK(memcmp(partial, base, (size_t)bw * (size_t)bh * 4) == 0);
			feed(&bt, "\033[?1049l");

			/* Find a painted tree pixel and its owning cell. */
			int sample_px = -1, sample_py = -1;
			tam_vte_render_rows(&bt, &bf, &bt.pal, base, bw, bh,
				bpad, true, NULL, NULL, NULL, true);
			for (int py = bpad; py < bh - bpad && sample_px < 0; py++) {
				for (int px_i = bpad; px_i < bw - bpad; px_i++) {
					if (with_tree[py * bw + px_i] != base[py * bw + px_i]) {
						sample_px = px_i;
						sample_py = py;
						break;
					}
				}
			}
			CHECK(sample_px >= 0 && sample_py >= 0);
			int scx = (sample_px - bpad) / bf.cell_w;
			int scy = (sample_py - bpad) / bf.cell_h;
			uint32_t tree_px = with_tree[sample_py * bw + sample_px];

			/* Check tam_vte_backdrop_start_row directly. */
			CHECK(tam_vte_backdrop_start_row(&bt) == 1); /* cursor at row 0 */

			/* Output strictly above the tree leaves it fully visible. */
			feed(&bt, "hello");
			CHECK(tam_vte_backdrop_start_row(&bt) == 1);
			tam_vte_render_rows(&bt, &bf, &bt.pal, partial, bw, bh,
				bpad, true, NULL, NULL, NULL, true);
			tam_vte_render_backdrop_tree(&bt, &bf, &tf, &bt.pal,
				partial, bw, bh, bpad, true, NULL, NULL, NULL,
				true, TAM_VTE_WALLPAPER_LEAF_RGB,
				TAM_VTE_WALLPAPER_TRUNK_RGB);
			CHECK(partial[sample_py * bw + sample_px] == tree_px);

			/* Blank row above a lower line of text hides the entire tree
			 * (no stray pixels peeking between or beside text lines). */
			char seq[64];
			snprintf(seq, sizeof(seq), "\033[%d;1HA\033[1;1H",
				scy + 1);
			feed(&bt, seq);
			CHECK(tam_vte_backdrop_start_row(&bt) == scy + 1);
			tam_vte_render_rows(&bt, &bf, &bt.pal, partial, bw, bh,
				bpad, true, NULL, NULL, NULL, true);
			tam_vte_render_backdrop_tree(&bt, &bf, &tf, &bt.pal,
				partial, bw, bh, bpad, true, NULL, NULL, NULL,
				true, TAM_VTE_WALLPAPER_LEAF_RGB,
				TAM_VTE_WALLPAPER_TRUNK_RGB);
			CHECK(memcmp(partial, base, (size_t)bw * (size_t)bh * 4) != 0);
			/* Every tree pixel at sample_px/sample_py must be gone. */
			CHECK(partial[sample_py * bw + sample_px] == bt.pal.bg);
			/* Reset that cell back to plain space. */
			snprintf(seq, sizeof(seq), "\033[%d;1H \033[1;1H",
				scy + 1);
			feed(&bt, seq);
			CHECK(tam_vte_backdrop_start_row(&bt) == 1);

			/* Non-default bg occludes the cell and hides the tree. */
			snprintf(seq, sizeof(seq), "\033[%d;%dH\033[44m \033[0m",
				scy + 1, scx + 1);
			feed(&bt, seq);
			tam_vte_render_rows(&bt, &bf, &bt.pal, partial, bw, bh,
				bpad, true, NULL, NULL, NULL, true);
			tam_vte_render_backdrop_tree(&bt, &bf, &tf, &bt.pal,
				partial, bw, bh, bpad, true, NULL, NULL, NULL,
				true, TAM_VTE_WALLPAPER_LEAF_RGB,
				TAM_VTE_WALLPAPER_TRUNK_RGB);
			CHECK(partial[sample_py * bw + sample_px] == bt.pal.index[4]);

			/* Inverse space occludes the cell and hides the tree. */
			snprintf(seq, sizeof(seq), "\033[%d;%dH\033[7m \033[0m",
				scy + 1, scx + 1);
			feed(&bt, seq);
			tam_vte_render_rows(&bt, &bf, &bt.pal, partial, bw, bh,
				bpad, true, NULL, NULL, NULL, true);
			tam_vte_render_backdrop_tree(&bt, &bf, &tf, &bt.pal,
				partial, bw, bh, bpad, true, NULL, NULL, NULL,
				true, TAM_VTE_WALLPAPER_LEAF_RGB,
				TAM_VTE_WALLPAPER_TRUNK_RGB);
			CHECK(partial[sample_py * bw + sample_px] == bt.pal.fg);

			/* Plain space restored: cursor sitting on the cell hides the tree. */
			snprintf(seq, sizeof(seq), "\033[%d;%dH \033[%d;%dH",
				scy + 1, scx + 1, scy + 1, scx + 1);
			feed(&bt, seq);
			CHECK(tam_vte_backdrop_start_row(&bt) == scy + 1);
			tam_vte_render_rows(&bt, &bf, &bt.pal, partial, bw, bh,
				bpad, false, NULL, NULL, NULL, true);
			tam_vte_render_backdrop_tree(&bt, &bf, &tf, &bt.pal,
				partial, bw, bh, bpad, false, NULL, NULL, NULL,
				true, TAM_VTE_WALLPAPER_LEAF_RGB,
				TAM_VTE_WALLPAPER_TRUNK_RGB);
			CHECK(partial[sample_py * bw + sample_px] != tree_px);

			/* Clear back to empty screen and verify partial dirty-row redraw
			 * matches full redraw and does not double-blend on undrawn rows. */
			feed(&bt, "\033[2J\033[1;1H");
			CHECK(tam_vte_backdrop_start_row(&bt) == 1);
			struct tam_vte_sel sel;
			memset(&sel, 0, sizeof(sel));
			tam_vte_sel_start(&sel, &bt, scx, bt.sb_len + scy,
				TAM_VTE_SEL_CHAR);
			tam_vte_sel_update(&sel, &bt, scx, bt.sb_len + scy);
			tam_vte_render_rows(&bt, &bf, &bt.pal, partial, bw, bh,
				bpad, true, &sel, NULL, NULL, true);
			tam_vte_render_backdrop_tree(&bt, &bf, &tf, &bt.pal,
				partial, bw, bh, bpad, true, &sel, NULL, NULL,
				true, TAM_VTE_WALLPAPER_LEAF_RGB,
				TAM_VTE_WALLPAPER_TRUNK_RGB);
			CHECK(partial[sample_py * bw + sample_px] == bt.pal.fg);

			/* Partial dirty-row redraw matches full redraw and does
			 * not double-blend on undrawn rows. */
			bool dirty[20];
			memset(dirty, 0, sizeof(dirty));
			dirty[scy] = true;
			memcpy(partial, base, (size_t)bw * (size_t)bh * 4);
			tam_vte_render_rows(&bt, &bf, &bt.pal, partial, bw, bh,
				bpad, true, NULL, NULL, dirty, false);
			tam_vte_render_backdrop_tree(&bt, &bf, &tf, &bt.pal,
				partial, bw, bh, bpad, true, NULL, NULL, dirty,
				false, TAM_VTE_WALLPAPER_LEAF_RGB,
				TAM_VTE_WALLPAPER_TRUNK_RGB);
			CHECK(partial[sample_py * bw + sample_px] == tree_px);
			/* Calling again with dirty[scy] == false leaves pixel untouched. */
			dirty[scy] = false;
			tam_vte_render_backdrop_tree(&bt, &bf, &tf, &bt.pal,
				partial, bw, bh, bpad, true, NULL, NULL, dirty,
				false, TAM_VTE_WALLPAPER_LEAF_RGB,
				TAM_VTE_WALLPAPER_TRUNK_RGB);
			CHECK(partial[sample_py * bw + sample_px] == tree_px);
			/* Full redraw of dirty row matches with_tree row slice. */
			int y0 = bpad + scy * bf.cell_h;
			CHECK(memcmp(partial + (size_t)y0 * (size_t)bw,
				with_tree + (size_t)y0 * (size_t)bw,
				(size_t)bw * (size_t)bf.cell_h * 4) == 0);
		}

		/* Tiny grid smaller than tree skips cleanly without writing. */
		struct tam_vte_term tiny;
		CHECK(tam_vte_term_init(&tiny, 4, 2) == 0);
		int tw = 4 * bf.cell_w + 2 * bpad;
		int th = 2 * bf.cell_h + 2 * bpad;
		uint32_t *tpx = calloc((size_t)tw * (size_t)th, 4);
		CHECK(tpx != NULL);
		tam_vte_render_backdrop_tree(&tiny, &bf, &tf, &tiny.pal, tpx,
			tw, th, bpad, true, NULL, NULL, NULL, true,
			TAM_VTE_WALLPAPER_LEAF_RGB, TAM_VTE_WALLPAPER_TRUNK_RGB);
		for (int i = 0; i < tw * th; i++)
			CHECK(tpx[i] == 0);
		free(tpx);
		tam_vte_term_free(&tiny);

		free(base);
		free(with_tree);
		free(partial);
		tam_vte_term_free(&bt);
		tam_vte_font_close(&tf);
		tam_vte_font_close(&bf);
	}

	CHECK_DONE("test_render");
}
