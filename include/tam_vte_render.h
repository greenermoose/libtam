/* Drawing the grid into pixels. */
#ifndef TAM_VTE_RENDER_H
#define TAM_VTE_RENDER_H

#include <stdbool.h>
#include <stdint.h>

#include "tam_vte_font.h"
#include "tam_vte_search.h"
#include "tam_vte_select.h"
#include "tam_vte_term.h"
#include "tam_vte_url.h"

/* Draw t into a width x height XRGB8888 image with pad pixels of margin.
 * focused draws the active cursor, otherwise an outline. */
void tam_vte_render(const struct tam_vte_term *t, struct tam_vte_font *f,
	const struct tam_vte_palette *pal, uint32_t *pixels, int width, int height,
	int pad, bool focused);

/* Draw only the rows where rows[y] is true, or everything when full is true. */
void tam_vte_render_rows(const struct tam_vte_term *t, struct tam_vte_font *f,
	const struct tam_vte_palette *pal, uint32_t *pixels, int width, int height,
	int pad, bool focused, const struct tam_vte_sel *sel,
	const struct tam_vte_search *search, const bool *rows, bool full);

/* Draw grid row y alone into a width x cell_h strip, margins included. For
 * callers that copy finished rows to memory that is slow to read back. */
void tam_vte_render_row(const struct tam_vte_term *t, struct tam_vte_font *f,
	const struct tam_vte_palette *pal, uint32_t *strip, int width, int pad,
	int y, bool focused, const struct tam_vte_sel *sel,
	const struct tam_vte_search *search);

/* Draw URL mode underlines and hint badges overlaid on the grid. */
void tam_vte_render_urls(const struct tam_vte_term *t, struct tam_vte_font *f,
	const struct tam_vte_palette *pal, uint32_t *pixels, int width, int height,
	int pad, const struct tam_vte_url_mode *urls);

/* Draw a single-row status/overlay bar (e.g. for --keys) at grid row y_row. */
void tam_vte_render_bar(struct tam_vte_font *f, const struct tam_vte_palette *pal,
	uint32_t *pixels, int width, int height, int pad, int y_row, int cols,
	const char *text);

/* Height in device pixels of the bottom footer bar (0 if font is NULL). */
int tam_vte_footer_height(const struct tam_vte_font *f, int pad);

/* Draw the program's bottom footer bar (OSC 7777) into a width x footer_h
 * strip flush to the window bottom, matching the window header chrome:
 * right aligned right, left clipped to the space before it. */
void tam_vte_render_footer(struct tam_vte_font *f, const struct tam_vte_palette *pal,
	uint32_t *pixels, int width, int footer_h, int pad,
	const char *left, const char *right, bool focused);

/* Width of UTF-8 text in cells, as the bars draw it. */
int tam_vte_render_text_cols(const char *text);

/* Draw (or clear) the subtle OSC 9;4 progress strip along the top edge.
 * Returns the pixel height of the strip touched (0 if height <= 0). */
int tam_vte_render_progress(const struct tam_vte_term *t, const struct tam_vte_font *f,
	const struct tam_vte_palette *pal, uint32_t *pixels, int width, int height);

struct tam_vte_preedit {
	const char *text;       /* UTF-8 preedit text, or NULL/empty */
	int32_t cursor_begin;   /* byte offset in text, or -1 if hidden */
	int32_t cursor_end;     /* byte offset in text, or -1 if hidden */
};

/* Draw an active IME preedit string overlaid at the terminal cursor.
 * Returns the last grid row touched (or -1 if nothing was drawn). */
int tam_vte_render_preedit(const struct tam_vte_term *t, struct tam_vte_font *f,
	const struct tam_vte_palette *pal, uint32_t *pixels, int width, int height,
	int pad, const struct tam_vte_preedit *pe);

/* Height in device pixels of the window header bar (0 if font is NULL). */
int tam_vte_header_height(const struct tam_vte_font *f, int pad);

/* Compute the top-right close-button rectangle in device pixels within a
 * width x header_h header strip. */
void tam_vte_header_close_rect(int width, int header_h,
	int *x, int *y, int *w, int *h);

/* Draw the top window header bar with title text, optional scrollback offset
 * indicator (when scroll_offset > 0), right-aligned label
 * (the program and version; NULL for none), and top-right X close button. */
void tam_vte_render_header(struct tam_vte_font *f, const struct tam_vte_palette *pal,
	uint32_t *pixels, int width, int header_h, int pad,
	const char *title, const char *label, int scroll_offset, bool focused,
	bool close_hover, bool close_pressed);

/* Default subdued Tamlinux tree wallpaper colors (RGB, matching tam-pane). */
#define TAM_VTE_WALLPAPER_ROWS 6
#define TAM_VTE_WALLPAPER_COLS 8
#define TAM_VTE_WALLPAPER_LEAF_RGB  0x364a2au
#define TAM_VTE_WALLPAPER_TRUNK_RGB 0x584b3bu

/* Target whole-point size (in tenths of a point) for the Large Tamlinux tree
 * in a terminal area logical_h pixels tall, clamped to 16..64 pt (matches
 * tam-pane's tp_wallpaper_pt_tenths). */
int tam_vte_wallpaper_pt_tenths(int logical_h);

/* First grid row strictly below the lowest visible row with content
 * (non-space glyph, non-default background, inverse attribute, or visible
 * cursor). Returns 0 when the entire visible grid is empty. */
int tam_vte_backdrop_start_row(const struct tam_vte_term *t);

/* Blend the subdued Large Tamlinux tree (6x8 from tamlinux/ASCII-ART) onto
 * unwritten default-background backdrop pixels of t for rows marked true in
 * rows (or every grid row when full is true).
 *
 * f is the terminal cell font (for grid coordinates and cell occlusion).
 * tree_font rasterizes the tree glyphs (pass f for 1x cell-sized wallpaper,
 * or a larger cached font for tam-pane-style wallpaper). The tree stays
 * centered in the grid and is hidden completely when t->alt_screen is active,
 * when the tree exceeds the grid pixel area, or when the lowest used row
 * reaches the tree's bounding box. */
void tam_vte_render_backdrop_tree(const struct tam_vte_term *t,
	struct tam_vte_font *f, struct tam_vte_font *tree_font,
	const struct tam_vte_palette *pal, uint32_t *pixels, int width, int height,
	int pad, bool focused, const struct tam_vte_sel *sel,
	const struct tam_vte_search *search, const bool *rows, bool full,
	uint32_t leaf_rgb, uint32_t trunk_rgb);

#endif
