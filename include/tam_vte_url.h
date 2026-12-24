/* Keyboard URL mode: collect visible OSC 8 and plain-text URLs, assign
 * prefix-free hint labels, and validate URIs before launching. Pure logic. */
#ifndef TAM_VTE_URL_H
#define TAM_VTE_URL_H

#include <stdbool.h>
#include <stddef.h>

#include "tam_vte_term.h"

#define TAM_VTE_URL_MAX 256
#define TAM_VTE_URL_LABEL_MAX 8

struct tam_vte_url_item {
	int row; /* visible row 0..rows-1 */
	int x0;
	int x1; /* inclusive column index */
	char label[TAM_VTE_URL_LABEL_MAX];
	char *uri;
};

struct tam_vte_url_mode {
	bool active;
	struct tam_vte_url_item items[TAM_VTE_URL_MAX];
	size_t count;
	int label_len;
	char typed[TAM_VTE_URL_LABEL_MAX];
	size_t typed_len;
};

enum tam_vte_url_step {
	TAM_VTE_URL_IGNORED = 0,
	TAM_VTE_URL_PENDING,
	TAM_VTE_URL_MATCHED
};

/* Validate that uri uses an allowlisted scheme and contains no control chars. */
bool tam_vte_url_is_safe(const char *uri);

/* Scan visible rows of t (OSC 8 hyperlinks first, then plain-text URLs),
 * populate items with hint labels, and activate URL mode. Returns count. */
size_t tam_vte_url_start(struct tam_vte_url_mode *u, const struct tam_vte_term *t);

/* Exit URL mode and free owned URI strings. */
void tam_vte_url_end(struct tam_vte_url_mode *u);

/* Feed one ASCII character (folded to lowercase). On TAM_VTE_URL_MATCHED, sets
 * *out_uri to a pointer valid until tam_vte_url_end(). */
enum tam_vte_url_step tam_vte_url_feed(struct tam_vte_url_mode *u, char ch,
	const char **out_uri);

/* Remove the last typed hint character (Backspace). */
void tam_vte_url_pop(struct tam_vte_url_mode *u);

/* Format the bottom status bar text for URL mode. */
void tam_vte_url_format_bar(const struct tam_vte_url_mode *u, char *buf, size_t cap);

#endif
