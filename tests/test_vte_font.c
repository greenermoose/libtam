/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The TrueType parser and the rasterizer, on a font built in memory, on
 * damaged copies of it, and on the real terminal font when installed. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "check.h"
#include "tam_vte_font.h"
#include "raster.h"
#include "tam_vte_ttf.h"
#include "ttf_fixture.h"

static long mask_sum(const uint8_t *m, int w, int h)
{
	long s = 0;
	for (int i = 0; i < w * h; i++)
		s += m[i];
	return s;
}

/* Nerd Font icons must come from the installed symbols font, whichever
 * folder the distribution puts it in, and must draw as more than a blank or
 * the missing-glyph box. */
static void test_symbols_fallback(void)
{
	static const char *const paths[] = {
		"/usr/share/fonts/TTF/SymbolsNerdFontMono-Regular.ttf",
		"/usr/share/fonts/nerd-fonts/SymbolsNerdFontMono-Regular.ttf",
		"/usr/share/fonts/NerdFonts/ttf/symbols/"
			"SymbolsNerdFontMono-Regular.ttf",
		"/usr/share/fonts/symbols-nerd-font/SymbolsNerdFontMono-Regular.ttf",
	};
	const char *symbols = NULL;
	for (size_t i = 0; i < sizeof(paths) / sizeof(paths[0]); i++)
		if (symbols == NULL && access(paths[i], R_OK) == 0)
			symbols = paths[i];
	const char *main_font = tam_vte_font_find(NULL);
	if (symbols == NULL || main_font == NULL) {
		printf("test_ttf: Nerd Font symbols: skipped (%s not installed)\n",
			symbols == NULL ? "symbols font" : "main font");
		return;
	}

	struct tam_vte_font font;
	char err[160];
	const uint32_t icon = 0xF015, unmapped = 0x0378;
	if (tam_vte_font_open(&font, main_font, 9, 96, err, sizeof(err)) != 0) {
		CHECK(!"the main font opens");
		return;
	}
	if (tam_vte_ttf_glyph(&font.ttf, icon) != 0) {
		printf("test_ttf: Nerd Font symbols: skipped (%s has them)\n",
			main_font);
		tam_vte_font_close(&font);
		return;
	}
	tam_vte_font_load_default_fallbacks(&font);
	size_t k = 0;
	while (k < font.nfallbacks &&
	       tam_vte_ttf_glyph(&font.fallbacks[k].ttf, icon) == 0)
		k++;
	CHECK(k < font.nfallbacks);
	if (k < font.nfallbacks) {
		/* The face that supplies it is that very file. */
		const struct tam_vte_face *face = &font.fallbacks[k];
		FILE *fp = fopen(symbols, "rb");
		uint8_t *want = malloc(face->map_len + 1);
		CHECK(fp != NULL && want != NULL);
		if (fp != NULL && want != NULL)
			CHECK(fread(want, 1, face->map_len + 1, fp) ==
					face->map_len &&
				memcmp(want, face->map, face->map_len) == 0);
		free(want);
		if (fp != NULL)
			fclose(fp);
	}
	const struct tam_vte_glyph *g = tam_vte_font_glyph(&font, icon, 1);
	const uint8_t *drawn = g != NULL ? g->mask : NULL;
	g = tam_vte_font_glyph(&font, unmapped, 1);
	const uint8_t *missing = g != NULL ? g->mask : NULL;
	CHECK(drawn != NULL && missing != NULL);
	if (drawn != NULL && missing != NULL) {
		long sum = mask_sum(drawn, font.cell_w, font.cell_h);
		CHECK(sum > 0);
		CHECK(memcmp(drawn, missing,
			(size_t)font.cell_w * (size_t)font.cell_h) != 0);
		if (k < font.nfallbacks)
			printf("test_ttf: Nerd Font symbols: U+F015 from %s"
				" (main font %s, coverage %ld)\n", symbols,
				main_font, sum);
	}
	tam_vte_font_close(&font);
}

int main(void)
{
	struct fx fx;
	size_t len = fx_build(&fx);
	struct tam_vte_ttf f;
	char err[160];
	struct tam_vte_outline o = { 0 };

	int loaded = tam_vte_ttf_load(&f, fx.b, len, err, sizeof(err));
	if (loaded != 0)
		fprintf(stderr, "  fixture: %s\n", err);
	CHECK(loaded == 0);
	CHECK(f.units_per_em == 1000 && f.num_glyphs == 4);
	CHECK(f.x_height == 500 && f.ascender == 800 && f.descender == -200);
	CHECK(tam_vte_ttf_glyph(&f, 'A') == 1 && tam_vte_ttf_glyph(&f, 'C') == 3);
	CHECK(tam_vte_ttf_glyph(&f, 'Z') == 0 && tam_vte_ttf_glyph(&f, 0x1F600) == 0);
	CHECK(tam_vte_ttf_advance(&f, 1) == 600);

	CHECK(tam_vte_ttf_outline(&f, 1, &o) == 0);
	CHECK(o.npoints == 4 && o.ncontours == 1 && o.ends[0] == 3);
	CHECK(o.x[2] == 500 && o.y[2] == 700);
	CHECK(tam_vte_ttf_outline(&f, 2, &o) == 0); /* the composite */
	CHECK(o.npoints == 4 && o.x[0] == 100 && o.x[1] == 600);
	CHECK(tam_vte_ttf_outline(&f, 0, &o) == 0 && o.npoints == 0);

	/* Exact area: a 10 x 14 pixel square covers 140 pixels' worth, wherever
	 * it sits on the grid. */
	uint8_t mask[32 * 32];
	CHECK(tam_vte_ttf_outline(&f, 1, &o) == 0);
	CHECK(tam_vte_raster(&o, 0.02f, 0.02f, 4.0f, 20.0f, mask, 32, 32) == 0);
	CHECK(labs(mask_sum(mask, 32, 32) - 140 * 255) <= 2);
	CHECK(mask[10 * 32 + 8] == 255 && mask[2 * 32 + 2] == 0);
	CHECK(tam_vte_raster(&o, 0.02f, 0.02f, 4.5f, 20.25f, mask, 32, 32) == 0);
	CHECK(labs(mask_sum(mask, 32, 32) - 140 * 255) <= 140);
	CHECK(mask[10 * 32 + 4] > 100 && mask[10 * 32 + 4] < 155); /* half */
	/* Clipped at every edge without writing outside the mask. */
	CHECK(tam_vte_raster(&o, 0.1f, 0.1f, -10.0f, 40.0f, mask, 32, 32) == 0);
	CHECK(mask[31 * 32 + 0] == 255 && mask[31 * 32 + 31] == 255);
	CHECK(mask[0] == 255); /* the square runs off the top too */

	/* Only control points: a rounded shape, smaller than its box. */
	CHECK(tam_vte_ttf_outline(&f, 3, &o) == 0 && o.npoints == 4);
	CHECK(tam_vte_raster(&o, 0.02f, 0.02f, 4.0f, 20.0f, mask, 32, 32) == 0);
	long round_area = mask_sum(mask, 32, 32) / 255;
	CHECK(round_area > 40 && round_area < 140);

	/* Every truncation of the font, and random damage, fails safely. */
	uint8_t copy[sizeof(fx.b)];
	for (size_t cut = 0; cut < len; cut++) {
		memcpy(copy, fx.b, cut);
		if (tam_vte_ttf_load(&f, copy, cut, err, sizeof(err)) == 0)
			for (uint32_t g = 0; g < 4; g++)
				(void)tam_vte_ttf_outline(&f, g, &o);
	}
	srand(2);
	for (int round = 0; round < 3000; round++) {
		memcpy(copy, fx.b, len);
		for (int k = 0; k < 4; k++)
			copy[(size_t)rand() % len] = (uint8_t)rand();
		if (tam_vte_ttf_load(&f, copy, len, err, sizeof(err)) != 0)
			continue;
		for (uint32_t cp = 'A'; cp <= 'D'; cp++) {
			uint32_t g = tam_vte_ttf_glyph(&f, cp);
			if (tam_vte_ttf_outline(&f, g, &o) == 0)
				(void)tam_vte_raster(&o, 0.02f, 0.02f, 4, 20, mask, 32, 32);
		}
	}
	CHECK(tam_vte_ttf_load(&f, (const uint8_t *)"OTTO", 4, err, sizeof(err)) != 0);

	/* Grid fitting on the fixture: 12 px em, x-height 500 -> 6 px. */
	struct tam_vte_font font;
	CHECK(tam_vte_font_init(&font, fx.b, len, 9, 96, err, sizeof(err)) == 0);
	CHECK(fabsf(500 * font.scale_y - 6.0f) < 0.001f);
	CHECK(fabsf(font.scale_x - 0.012f) < 0.0001f); /* across: untouched */
	CHECK(font.cell_w > 0 && font.cell_h == font.baseline + 3);
	const struct tam_vte_glyph *g = tam_vte_font_glyph(&font, 'A', 1);
	CHECK(g != NULL && mask_sum(g->mask, font.cell_w, font.cell_h) > 0);
	CHECK(tam_vte_font_glyph(&font, 'A', 1) == g); /* cached */
	for (uint32_t cp = 1; cp < 3000; cp++) /* forces the cache to grow */
		CHECK(tam_vte_font_glyph(&font, cp, 1 + (int)(cp % 2)) != NULL);
	tam_vte_font_close(&font);

	/* Plain JetBrains Mono has no Nerd Font icons; the default fallbacks
	 * supply them from Symbols Nerd Font Mono, first in the list. */
	const char *plain = "/usr/share/fonts/TTF/JetBrainsMono-Regular.ttf";
	const char *symbols =
		"/usr/share/fonts/TTF/SymbolsNerdFontMono-Regular.ttf";
	if (access(plain, R_OK) == 0 && access(symbols, R_OK) == 0) {
		if (getenv("TAM_LAST_FONT") == NULL)
			CHECK(strcmp(tam_vte_font_find(NULL), plain) == 0);
		CHECK(tam_vte_font_open(&font, plain, 9, 96, err, sizeof(err)) == 0);
		CHECK(tam_vte_ttf_glyph(&font.ttf, 0xF015) == 0);
		tam_vte_font_load_default_fallbacks(&font);
		CHECK(font.nfallbacks >= 1 &&
			tam_vte_ttf_glyph(&font.fallbacks[0].ttf, 0xF015) != 0);
		CHECK(font.cell_w == 7); /* the same cell as the Nerd Font */
		tam_vte_font_close(&font);
	} else {
		printf("test_ttf: %s or %s not installed; skipped\n", plain,
			symbols);
	}

	/* The full Nerd Font, on hosts that still have it. */
	const char *real = "/usr/share/fonts/TTF/JetBrainsMonoNerdFont-Regular.ttf";
	if (access(real, R_OK) == 0) {
		CHECK(tam_vte_font_open(&font, real, 9, 96, err, sizeof(err)) == 0);
		printf("test_ttf: JetBrains Mono at 9 pt: cell %dx%d, baseline %d,"
			" x-height %.2f px\n", font.cell_w, font.cell_h,
			font.baseline, font.ttf.x_height * font.scale_y);
		CHECK(font.cell_w == 7); /* as foot draws it at 9 pt */
		CHECK(font.cell_h >= 13 && font.cell_h <= 20);
		g = tam_vte_font_glyph(&font, 'g', 1);
		CHECK(g != NULL && mask_sum(g->mask, font.cell_w, font.cell_h) > 0);
		g = tam_vte_font_glyph(&font, 0xF015, 1); /* a Nerd Font icon */
		CHECK(g != NULL);
		tam_vte_font_close(&font);
	} else {
		printf("test_ttf: %s not installed; skipped\n", real);
	}

	test_symbols_fallback();

	tam_vte_outline_free(&o);
	CHECK_DONE("test_ttf");
}
