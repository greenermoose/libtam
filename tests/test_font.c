/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The TrueType parser and the rasterizer, on a font built in memory, on
 * damaged copies of it. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "check.h"
#include "tam_font.h"
#include "ttf_fixture.h"

static long mask_sum(const uint8_t *m, int w, int h)
{
	long s = 0;
	for (int i = 0; i < w * h; i++)
		s += m[i];
	return s;
}

/* One Latin kern feature and one pair-positioning lookup. */
#define GPOS_PREFIX \
	0,1, 0,0, 0,10, 0,30, 0,44, \
	0,1, 'l','a','t','n',0,8, 0,4,0,0, 0,0, 255,255, 0,1, 0,0, \
	0,1, 'k','e','r','n',0,8, 0,0,0,1,0,0, \
	0,1,0,4, 0,2,0,0,0,1,0,8

static void test_kerning(void)
{
	static const uint8_t pair[] = {
		GPOS_PREFIX,
		0,1,0,12,0,4,0,0,0,1,0,18, /* PairPos format 1 */
		0,1,0,1,0,1,             /* coverage glyph 1 */
		0,1,0,2,255,136          /* glyph 2, -120 */
	};
	static const uint8_t classes[] = {
		GPOS_PREFIX,
		0,2,0,24,0,4,0,0,0,30,0,38,0,2,0,2,
		0,0,0,0,0,0,255,156,     /* 2x2 matrix, last entry -100 */
		0,1,0,1,0,1,             /* coverage glyph 1 */
		0,1,0,1,0,1,0,1,         /* glyph 1 -> class 1 */
		0,1,0,2,0,1,0,1          /* glyph 2 -> class 1 */
	};
	static const uint8_t legacy[] = {
		0,0,0,1, 0,0,0,20,0,1, 0,1,0,6,0,0,0,0, 0,1,0,2,255,176
	};
	struct tam_ttf f = {.data = pair, .gpos_len = sizeof(pair), .num_glyphs = 4};
	CHECK(tam_ttf_kern(&f, 1, 2) == -120);
	CHECK(tam_ttf_kern(&f, 2, 1) == 0);
	f.data = classes;
	f.gpos_len = sizeof(classes);
	CHECK(tam_ttf_kern(&f, 1, 2) == -100);
	CHECK(tam_ttf_kern(&f, 1, 3) == 0);
	f.data = legacy;
	f.gpos_len = 0;
	f.kern_len = sizeof(legacy);
	CHECK(tam_ttf_kern(&f, 1, 2) == -80);

	uint8_t damaged[sizeof(classes)];
	f.data = damaged;
	f.kern_len = 0;
	memcpy(damaged, classes, sizeof(classes));
	for (size_t cut = 0; cut < sizeof(classes); cut++) {
		f.gpos_len = cut;
		(void)tam_ttf_kern(&f, 1, 2);
	}
	f.gpos_len = sizeof(classes);
	srand(29);
	for (unsigned i = 0; i < 3000; i++) {
		memcpy(damaged, classes, sizeof(classes));
		for (unsigned j = 0; j < 4; j++)
			damaged[(size_t)rand() % sizeof(classes)] = (uint8_t)rand();
		(void)tam_ttf_kern(&f, 1, 2);
	}
}

static void test_polygon(void)
{
	static const float square[] = { 0, 0, 10, 0, 10, 10, 0, 10 };
	uint8_t mask[16 * 16];
	CHECK(tam_raster_polygon(square, 4, 2, 2, mask, 16, 16) == 0);
	CHECK(labs(mask_sum(mask, 16, 16) - 100 * 255) <= 2);
	CHECK(mask[2 * 16 + 2] == 255 && mask[1 * 16 + 1] == 0);
	/* Half a pixel across: the edge columns are half covered. */
	CHECK(tam_raster_polygon(square, 4, 2.5f, 2, mask, 16, 16) == 0);
	CHECK(mask[5 * 16 + 2] > 100 && mask[5 * 16 + 2] < 155);
	/* Too few points draw nothing; an empty mask is left alone. */
	CHECK(tam_raster_polygon(square, 2, 0, 0, mask, 16, 16) == 0);
	CHECK(mask_sum(mask, 16, 16) == 0);
	mask[0] = 7;
	struct tam_outline none = { 0 };
	CHECK(tam_raster_polygon(square, 4, 0, 0, mask, 0, 16) == 0);
	CHECK(tam_raster(&none, 1, 1, 0, 0, mask, -1, 16) == 0);
	CHECK(mask[0] == 7);
}

int main(void)
{
	test_kerning();
	test_polygon();
	struct fx fx;
	size_t len = fx_build(&fx);
	struct tam_ttf f;
	char err[160];
	struct tam_outline o = { 0 };

	int loaded = tam_ttf_load(&f, fx.b, len, err, sizeof(err));
	if (loaded != 0)
		fprintf(stderr, "  fixture: %s\n", err);
	CHECK(loaded == 0);
	CHECK(f.units_per_em == 1000 && f.num_glyphs == 4);
	CHECK(f.x_height == 500 && f.ascender == 800 && f.descender == -200);
	CHECK(tam_ttf_glyph(&f, 'A') == 1 && tam_ttf_glyph(&f, 'C') == 3);
	CHECK(tam_ttf_glyph(&f, 'Z') == 0 && tam_ttf_glyph(&f, 0x1F600) == 0);
	CHECK(tam_ttf_advance(&f, 1) == 600);

	CHECK(tam_ttf_outline(&f, 1, &o) == 0);
	CHECK(o.npoints == 4 && o.ncontours == 1 && o.ends[0] == 3);
	CHECK(o.x[2] == 500 && o.y[2] == 700);
	CHECK(tam_ttf_outline(&f, 2, &o) == 0); /* the composite */
	CHECK(o.npoints == 4 && o.x[0] == 100 && o.x[1] == 600);
	CHECK(tam_ttf_outline(&f, 0, &o) == 0 && o.npoints == 0);

	/* Exact area: a 10 x 14 pixel square covers 140 pixels' worth, wherever
	 * it sits on the grid. */
	uint8_t mask[32 * 32];
	CHECK(tam_ttf_outline(&f, 1, &o) == 0);
	CHECK(tam_raster(&o, 0.02f, 0.02f, 4.0f, 20.0f, mask, 32, 32) == 0);
	CHECK(labs(mask_sum(mask, 32, 32) - 140 * 255) <= 2);
	CHECK(mask[10 * 32 + 8] == 255 && mask[2 * 32 + 2] == 0);
	CHECK(tam_raster(&o, 0.02f, 0.02f, 4.5f, 20.25f, mask, 32, 32) == 0);
	CHECK(labs(mask_sum(mask, 32, 32) - 140 * 255) <= 140);
	CHECK(mask[10 * 32 + 4] > 100 && mask[10 * 32 + 4] < 155); /* half */
	/* Clipped at every edge without writing outside the mask. */
	CHECK(tam_raster(&o, 0.1f, 0.1f, -10.0f, 40.0f, mask, 32, 32) == 0);
	CHECK(mask[31 * 32 + 0] == 255 && mask[31 * 32 + 31] == 255);
	CHECK(mask[0] == 255); /* the square runs off the top too */

	/* Only control points: a rounded shape, smaller than its box. */
	CHECK(tam_ttf_outline(&f, 3, &o) == 0 && o.npoints == 4);
	CHECK(tam_raster(&o, 0.02f, 0.02f, 4.0f, 20.0f, mask, 32, 32) == 0);
	long round_area = mask_sum(mask, 32, 32) / 255;
	CHECK(round_area > 40 && round_area < 140);

	/* Every truncation of the font, and random damage, fails safely. */
	uint8_t copy[sizeof(fx.b)];
	for (size_t cut = 0; cut < len; cut++) {
		memcpy(copy, fx.b, cut);
		if (tam_ttf_load(&f, copy, cut, err, sizeof(err)) == 0)
			for (uint32_t g = 0; g < 4; g++)
				(void)tam_ttf_outline(&f, g, &o);
	}
	srand(2);
	for (int round = 0; round < 3000; round++) {
		memcpy(copy, fx.b, len);
		for (int k = 0; k < 4; k++)
			copy[(size_t)rand() % len] = (uint8_t)rand();
		if (tam_ttf_load(&f, copy, len, err, sizeof(err)) != 0)
			continue;
		for (uint32_t cp = 'A'; cp <= 'D'; cp++) {
			uint32_t g = tam_ttf_glyph(&f, cp);
			if (tam_ttf_outline(&f, g, &o) == 0)
				(void)tam_raster(&o, 0.02f, 0.02f, 4, 20, mask, 32, 32);
		}
	}
	CHECK(tam_ttf_load(&f, (const uint8_t *)"OTTO", 4, err, sizeof(err)) != 0);

	tam_outline_free(&o);
	CHECK_DONE("test_font");
}
