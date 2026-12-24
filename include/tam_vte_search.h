/* Incremental search across scrollback and the live screen. Pure logic:
 * no Wayland, no pty, so it is unit-tested directly against struct tam_vte_term. */
#ifndef TAM_VTE_SEARCH_H
#define TAM_VTE_SEARCH_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "tam_vte_term.h"

#define TAM_VTE_SEARCH_QUERY_MAX 256
#define TAM_VTE_SEARCH_MAX_MATCHES 8192

struct tam_vte_search_match {
	int abs_y;
	int x0;
	int x1; /* inclusive column index */
};

struct tam_vte_search {
	bool active;
	char query[TAM_VTE_SEARCH_QUERY_MAX];
	size_t query_len;
	struct tam_vte_search_match *matches;
	size_t match_count;
	size_t match_cap;
	int current; /* index into matches, or -1 if none */
	int saved_view_offset;
};

/* Enter search mode, saving the current view_offset for Esc cancellation. */
void tam_vte_search_start(struct tam_vte_search *s, const struct tam_vte_term *t);
/* Exit search mode and release match storage. */
void tam_vte_search_end(struct tam_vte_search *s);
void tam_vte_search_free(struct tam_vte_search *s);

/* Edit the UTF-8 query and recompute matches against t. */
void tam_vte_search_push_cp(struct tam_vte_search *s, const struct tam_vte_term *t,
	uint32_t cp);
void tam_vte_search_push_utf8(struct tam_vte_search *s, const struct tam_vte_term *t,
	const char *utf8, size_t len);
void tam_vte_search_pop_cp(struct tam_vte_search *s, const struct tam_vte_term *t);
void tam_vte_search_pop_word(struct tam_vte_search *s, const struct tam_vte_term *t);
void tam_vte_search_clear_query(struct tam_vte_search *s, const struct tam_vte_term *t);
void tam_vte_search_refresh(struct tam_vte_search *s, const struct tam_vte_term *t);

/* Step to an older (-1) or newer (+1) match, wrapping around. */
void tam_vte_search_next(struct tam_vte_search *s, int delta);

/* Scroll t->view_offset so the current match is visible (primary screen). */
void tam_vte_search_sync_view(const struct tam_vte_search *s, struct tam_vte_term *t);

/* Current match pointer, or NULL when inactive / no matches. */
const struct tam_vte_search_match *tam_vte_search_current(const struct tam_vte_search *s);

/* Highlight state for cell (x, abs_y): 0 = none, 1 = match, 2 = current. */
int tam_vte_search_cell_state(const struct tam_vte_search *s, int x, int abs_y);

/* Format the bottom status bar text into buf. */
void tam_vte_search_format_bar(const struct tam_vte_search *s, char *buf, size_t cap);

#endif
