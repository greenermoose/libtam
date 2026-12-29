/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The cell font: grid fitting, the glyph cache and fallbacks, on a font
 * built in memory and on the real terminal font when installed. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "check.h"
#include "tam_vte_font.h"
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
		printf("test_vte_font: Nerd Font symbols: skipped (%s not installed)\n",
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
	if (tam_ttf_glyph(&font.ttf, icon) != 0) {
		printf("test_vte_font: Nerd Font symbols: skipped (%s has them)\n",
			main_font);
		tam_vte_font_close(&font);
		return;
	}
	tam_vte_font_load_default_fallbacks(&font);
	size_t k = 0;
	while (k < font.nfallbacks &&
	       tam_ttf_glyph(&font.fallbacks[k].ttf, icon) == 0)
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
			printf("test_vte_font: Nerd Font symbols: U+F015 from %s"
				" (main font %s, coverage %ld)\n", symbols,
				main_font, sum);
	}
	tam_vte_font_close(&font);
}

/* Emoji that the text and symbol fonts lack come from monochrome Noto
 * Emoji, and draw as more than a blank or the missing-glyph box. */
static void test_emoji_fallback(void)
{
	static const char *const paths[] = {
		"/usr/share/fonts/tamlinux/NotoEmoji-Regular.ttf",
		"/usr/share/fonts/TTF/NotoEmoji-Regular.ttf",
	};
	const char *emoji = NULL;
	for (size_t i = 0; i < sizeof(paths) / sizeof(paths[0]); i++)
		if (emoji == NULL && access(paths[i], R_OK) == 0)
			emoji = paths[i];
	const char *main_font = tam_vte_font_find(NULL);
	if (emoji == NULL || main_font == NULL) {
		printf("test_vte_font: emoji: skipped (%s not installed)\n",
			emoji == NULL ? "Noto Emoji" : "main font");
		return;
	}

	struct tam_vte_font font;
	char err[160];
	const uint32_t paperclip = 0x1F4CE, unmapped = 0x0378;
	if (tam_vte_font_open(&font, main_font, 9, 96, err, sizeof(err)) != 0) {
		CHECK(!"the main font opens");
		return;
	}
	tam_vte_font_load_default_fallbacks(&font);
	bool found = tam_ttf_glyph(&font.ttf, paperclip) != 0;
	for (size_t k = 0; !found && k < font.nfallbacks; k++)
		found = tam_ttf_glyph(&font.fallbacks[k].ttf, paperclip) != 0;
	CHECK(found);
	/* An emoji takes two cells. */
	const struct tam_vte_glyph *g = tam_vte_font_glyph(&font, paperclip, 2);
	const uint8_t *drawn = g != NULL ? g->mask : NULL;
	g = tam_vte_font_glyph(&font, unmapped, 2);
	const uint8_t *missing = g != NULL ? g->mask : NULL;
	CHECK(drawn != NULL && missing != NULL);
	if (drawn != NULL && missing != NULL) {
		long sum = mask_sum(drawn, 2 * font.cell_w, font.cell_h);
		CHECK(sum > 0);
		CHECK(memcmp(drawn, missing,
			2 * (size_t)font.cell_w * (size_t)font.cell_h) != 0);
		printf("test_vte_font: emoji: U+1F4CE with %s installed"
			" (coverage %ld)\n", emoji, sum);
	}
	tam_vte_font_close(&font);
}

int main(void)
{
	struct fx fx;
	size_t len = fx_build(&fx);
	char err[160];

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
		CHECK(tam_ttf_glyph(&font.ttf, 0xF015) == 0);
		tam_vte_font_load_default_fallbacks(&font);
		CHECK(font.nfallbacks >= 1 &&
			tam_ttf_glyph(&font.fallbacks[0].ttf, 0xF015) != 0);
		CHECK(font.cell_w == 7); /* the same cell as the Nerd Font */
		tam_vte_font_close(&font);
	} else {
		printf("test_vte_font: %s or %s not installed; skipped\n", plain,
			symbols);
	}

	/* The full Nerd Font, on hosts that still have it. */
	const char *real = "/usr/share/fonts/TTF/JetBrainsMonoNerdFont-Regular.ttf";
	if (access(real, R_OK) == 0) {
		CHECK(tam_vte_font_open(&font, real, 9, 96, err, sizeof(err)) == 0);
		printf("test_vte_font: JetBrains Mono at 9 pt: cell %dx%d, baseline %d,"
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
		printf("test_vte_font: %s not installed; skipped\n", real);
	}

	test_symbols_fallback();
	test_emoji_fallback();

	CHECK_DONE("test_vte_font");
}
