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

#endif
