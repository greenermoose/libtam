/* The byte-stream parser for what programs write to the terminal: Paul
 * Williams' DEC-compatible state machine (https://vt100.net/emu/), with
 * UTF-8 text. It knows nothing about the screen; it hands each complete
 * piece to the terminal (term.c). */
#ifndef TAM_VTE_VT_H
#define TAM_VTE_VT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define TAM_VTE_VT_PARAMS 32
#define TAM_VTE_VT_PARAM_MAX 65535
#define TAM_VTE_VT_OSC_MAX (128u * 1024u)

enum tam_vte_vt_state {
	TAM_VTE_VT_GROUND,
	TAM_VTE_VT_ESCAPE,
	TAM_VTE_VT_ESCAPE_INTER,
	TAM_VTE_VT_CSI_ENTRY,
	TAM_VTE_VT_CSI_PARAM,
	TAM_VTE_VT_CSI_INTER,
	TAM_VTE_VT_CSI_IGNORE,
	TAM_VTE_VT_OSC,
	TAM_VTE_VT_OSC_ESC,
	TAM_VTE_VT_STRING /* DCS, SOS, PM, APC: skipped until ST or BEL */
};

struct tam_vte_vt {
	enum tam_vte_vt_state state;
	int params[TAM_VTE_VT_PARAMS];
	uint8_t sub[TAM_VTE_VT_PARAMS]; /* 1 when the parameter followed a ':' */
	int nparams;
	bool have_param;
	char priv;  /* CSI private marker: < = > ? or 0 */
	char inter; /* the first intermediate byte, or 0 */
	int ninter;
	unsigned char utf8[4];
	int ulen, uneed;
	char *osc_buf;
	size_t osc_len;
	size_t osc_cap;
	bool osc_overflow;
};

/* A complete CSI sequence. Missing parameters are 0; the handler applies
 * its defaults. */
struct tam_vte_csi {
	char priv, inter, final;
	int n;
	const int *p;
	const uint8_t *sub;
};

struct tam_vte_term;

void tam_vte_vt_init(struct tam_vte_vt *vt);
void tam_vte_vt_free(struct tam_vte_vt *vt);
void tam_vte_vt_feed(struct tam_vte_vt *vt, struct tam_vte_term *t, const unsigned char *s,
	size_t len);

/* Implemented by term.c and osc.c. */
void tam_vte_term_print(struct tam_vte_term *t, uint32_t cp);
void tam_vte_term_control(struct tam_vte_term *t, unsigned char c);
void tam_vte_term_esc(struct tam_vte_term *t, char inter, char final);
void tam_vte_term_csi(struct tam_vte_term *t, const struct tam_vte_csi *csi);
void tam_vte_term_osc(struct tam_vte_term *t, const char *data, size_t len, bool st);

#endif
