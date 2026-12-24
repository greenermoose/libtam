/* Text selection over the terminal screen and scrollback: drag, word
 * and line selection, and UTF-8 extraction. Pure logic, no Wayland. */
#ifndef TAM_VTE_SELECT_H
#define TAM_VTE_SELECT_H

#include <stdbool.h>
#include <stddef.h>

#include "tam_vte_term.h"

enum tam_vte_sel_kind {
	TAM_VTE_SEL_CHAR = 0,
	TAM_VTE_SEL_WORD,
	TAM_VTE_SEL_LINE
};

struct tam_vte_sel {
	bool active;
	bool dragging;
	enum tam_vte_sel_kind kind;
	int ax, ay; /* anchor (col, abs_y) */
	int bx, by; /* end (col, abs_y) */
	/* Normalized inclusive range [sx, sy] .. [ex, ey] for fast queries. */
	int sx, sy;
	int ex, ey;
};

void tam_vte_sel_start(struct tam_vte_sel *s, const struct tam_vte_term *t, int x, int abs_y,
	enum tam_vte_sel_kind kind);
void tam_vte_sel_update(struct tam_vte_sel *s, const struct tam_vte_term *t, int x, int abs_y);
void tam_vte_sel_end(struct tam_vte_sel *s);
void tam_vte_sel_clear(struct tam_vte_sel *s);
bool tam_vte_sel_contains(const struct tam_vte_sel *s, int x, int abs_y);

/* Newly allocated NUL-terminated UTF-8 string, or NULL when empty/OOM. */
char *tam_vte_sel_extract(const struct tam_vte_term *t, const struct tam_vte_sel *s,
	size_t *out_len);

#endif
