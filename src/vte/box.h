/* Procedural box-drawing (U+2500..U+257F), block elements (U+2580..U+259F),
 * Braille patterns (U+2800..U+28FF), Powerline separators (U+E0B0..U+E0BF,
 * U+E0D2, U+E0D4), git-branch commit graph (U+F5D0..U+F60D), and Legacy
 * Computing sextants and smooth mosaic wedges (U+1FB00..U+1FB6F) rendered
 * directly into cell coverage masks so lines, blocks, and prompts join
 * pixel-for-pixel across adjacent cells. */
#ifndef TAM_VTE_BOX_H
#define TAM_VTE_BOX_H

#include <stdbool.h>
#include <stdint.h>

/* Draw cp into a w x h coverage mask (0..255). Returns true if cp is in a
 * procedurally drawn range, false if it should be rendered from a font. */
bool tam_vte_box_draw(uint32_t cp, uint8_t *mask, int w, int h);

/* Internal helper (src/font/symbols.c) for Powerline, git-branch, and Legacy
 * Computing symbol ranges, called by tam_vte_box_draw(). */
bool tam_vte_symbols_draw(uint32_t cp, uint8_t *mask, int w, int h);

#endif
