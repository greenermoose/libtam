/* SPDX-License-Identifier: GPL-3.0-or-later */
/* TrueType fonts and antialiased filling (libtam-font.a, not frozen at 1.0).
 *
 * Table parsing, character map, pair kerning and glyf outlines, and scan
 * conversion of outlines and polygons into 8-bit coverage masks. The font
 * file is untrusted input; every read is checked against the file's length.
 * Choosing fonts, caching glyphs and laying out text belong to the caller. */
#ifndef TAM_FONT_H
#define TAM_FONT_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

struct tam_ttf {
	const uint8_t *data;
	size_t len;
	uint32_t glyf, glyf_len, loca, loca_len, hmtx, hmtx_len;
	uint32_t gpos, gpos_len, kern, kern_len; /* lengths are 0 when absent */
	uint32_t cmap;     /* offset of the chosen cmap subtable */
	uint16_t cmap_fmt; /* 4 or 12 */
	int loca_long;
	uint16_t num_glyphs, num_hmetrics, units_per_em;
	int16_t ascender, descender, line_gap;
	int16_t x_height, cap_height; /* 0 when OS/2 has no value */
};

/* A glyph's contours in font units, y up. Off-curve points are quadratic
 * control points, as in the glyf table. Start from { 0 }; one outline can be
 * reused for many glyphs. */
struct tam_outline {
	float *x, *y;
	uint8_t *on;
	size_t npoints, cap;
	uint16_t *ends; /* index of each contour's last point */
	size_t ncontours, ccap;
};

/* Parse the font in data (which must outlive f). Returns 0, or -1 with a
 * message in err. */
int tam_ttf_load(struct tam_ttf *f, const uint8_t *data, size_t len,
	char *err, size_t errlen);
/* Glyph index for a code point; 0 (the missing glyph) when not mapped. */
uint32_t tam_ttf_glyph(const struct tam_ttf *f, uint32_t cp);
/* Advance width in font units. */
int tam_ttf_advance(const struct tam_ttf *f, uint32_t glyph);
/* Horizontal pair adjustment in font units, from GPOS or the older kern
 * table; 0 when the font has none for the pair. */
int tam_ttf_kern(const struct tam_ttf *f, uint32_t left, uint32_t right);
/* Fill o with the glyph's outline, composites resolved. Returns 0, or -1 on
 * malformed data or a limit. An empty glyph (space) gives 0 points. */
int tam_ttf_outline(const struct tam_ttf *f, uint32_t glyph,
	struct tam_outline *o);
void tam_outline_free(struct tam_outline *o);

/* Draw o into mask (w x h bytes, zeroed by this call). A font-unit point
 * (x, y) lands at pixel (x * sx + ox, oy - y * sy): y grows downward, oy is
 * the baseline. Parts outside the mask are clipped. Returns 0, or -1 when
 * out of memory. */
int tam_raster(const struct tam_outline *o, float sx, float sy, float ox,
	float oy, uint8_t *mask, int w, int h);

/* Fill one closed polygon of n points (x, y pairs in pixels) into mask, after
 * shifting every point by (ox, oy). Coverage is exact-area and antialiased.
 * Self-overlapping and same-orientation overlapping parts stay covered;
 * opposite windings cancel. Points outside the mask are clipped. Returns 0,
 * or -1 when out of memory. */
int tam_raster_polygon(const float *xy, size_t n, float ox, float oy,
	uint8_t *mask, int w, int h);

#ifdef __cplusplus
}
#endif

#endif
