/* The DEC-compatible parser, after Paul Williams' state diagram
 * (https://vt100.net/emu/dec_ansi_parser), as foot's vt.c also follows
 * it. Written fresh; foot was read for how a UTF-8 terminal treats bytes
 * at and above 0x80 (always text, never C1 controls). */
#include "tam_vte_vt.h"

#include <stdlib.h>
#include <string.h>

#include <tam_uni.h>

void tam_vte_vt_init(struct tam_vte_vt *vt)
{
	memset(vt, 0, sizeof(*vt));
}

void tam_vte_vt_free(struct tam_vte_vt *vt)
{
	free(vt->osc_buf);
	vt->osc_buf = NULL;
	vt->osc_len = 0;
	vt->osc_cap = 0;
	vt->osc_overflow = false;
}

static void osc_reset(struct tam_vte_vt *vt)
{
	vt->osc_len = 0;
	vt->osc_overflow = false;
}

static void osc_push(struct tam_vte_vt *vt, unsigned char c)
{
	if (vt->osc_overflow)
		return;
	if (vt->osc_len >= TAM_VTE_VT_OSC_MAX) {
		vt->osc_overflow = true;
		return;
	}
	if (vt->osc_len + 1 >= vt->osc_cap) {
		size_t ncap = vt->osc_cap == 0 ? 256 : vt->osc_cap * 2;
		if (ncap > TAM_VTE_VT_OSC_MAX + 1)
			ncap = TAM_VTE_VT_OSC_MAX + 1;
		char *nb = realloc(vt->osc_buf, ncap);
		if (nb == NULL) {
			vt->osc_overflow = true;
			return;
		}
		vt->osc_buf = nb;
		vt->osc_cap = ncap;
	}
	vt->osc_buf[vt->osc_len++] = (char)c;
}

static void osc_dispatch(struct tam_vte_vt *vt, struct tam_vte_term *t, bool st)
{
	if (!vt->osc_overflow) {
		const char *data = "";
		if (vt->osc_buf != NULL) {
			vt->osc_buf[vt->osc_len] = '\0';
			data = vt->osc_buf;
		}
		tam_vte_term_osc(t, data, vt->osc_len, st);
	}
	osc_reset(vt);
}

static void clear(struct tam_vte_vt *vt)
{
	vt->nparams = 0;
	vt->have_param = false;
	vt->priv = 0;
	vt->inter = 0;
	vt->ninter = 0;
	vt->params[0] = 0;
	vt->sub[0] = 0;
}

static void collect(struct tam_vte_vt *vt, unsigned char c)
{
	if (vt->ninter++ == 0)
		vt->inter = (char)c;
}

static void param(struct tam_vte_vt *vt, unsigned char c)
{
	if (vt->nparams == 0)
		vt->nparams = 1;
	if (c == ';' || c == ':') {
		if (vt->nparams < TAM_VTE_VT_PARAMS) {
			vt->params[vt->nparams] = 0;
			vt->sub[vt->nparams] = c == ':';
		}
		vt->nparams++;
		return;
	}
	int i = vt->nparams - 1;
	if (i < TAM_VTE_VT_PARAMS) {
		int v = vt->params[i] * 10 + (c - '0');
		vt->params[i] = v > TAM_VTE_VT_PARAM_MAX ? TAM_VTE_VT_PARAM_MAX : v;
	}
}

static void csi_dispatch(struct tam_vte_vt *vt, struct tam_vte_term *t, unsigned char c)
{
	struct tam_vte_csi csi = {
		vt->priv, vt->ninter > 1 ? 0 : vt->inter, (char)c,
		vt->nparams > TAM_VTE_VT_PARAMS ? TAM_VTE_VT_PARAMS : vt->nparams,
		vt->params, vt->sub,
	};
	if (vt->ninter <= 1)
		tam_vte_term_csi(t, &csi);
}

static void flush_utf8(struct tam_vte_vt *vt, struct tam_vte_term *t)
{
	if (vt->ulen > 0) {
		tam_vte_term_print(t, 0xFFFD);
		vt->ulen = 0;
	}
}

static void text(struct tam_vte_vt *vt, struct tam_vte_term *t, unsigned char c)
{
	if (vt->ulen > 0) {
		if ((c & 0xC0) == 0x80) {
			vt->utf8[vt->ulen++] = c;
			if (vt->ulen == vt->uneed) {
				uint32_t cp;
				tam_utf8_decode((const char *)vt->utf8,
					(size_t)vt->ulen, &cp);
				vt->ulen = 0;
				tam_vte_term_print(t, cp);
			}
			return;
		}
		flush_utf8(vt, t); /* broken sequence; c starts afresh */
	}
	if (c < 0x80) {
		tam_vte_term_print(t, c);
		return;
	}
	size_t need = tam_utf8_seq_len(c);
	if (need < 2) {
		tam_vte_term_print(t, 0xFFFD);
		return;
	}
	vt->utf8[0] = c;
	vt->ulen = 1;
	vt->uneed = (int)need;
}

static void step(struct tam_vte_vt *vt, struct tam_vte_term *t, unsigned char c)
{
	/* Transitions from anywhere. */
	if (c == 0x18 || c == 0x1A) {
		flush_utf8(vt, t);
		osc_reset(vt);
		vt->state = TAM_VTE_VT_GROUND;
		return;
	}
	if (c == 0x1B) {
		if (vt->state == TAM_VTE_VT_OSC) {
			vt->state = TAM_VTE_VT_OSC_ESC;
			return;
		}
		osc_reset(vt);
		flush_utf8(vt, t);
		clear(vt);
		vt->state = TAM_VTE_VT_ESCAPE;
		return;
	}

	switch (vt->state) {
	case TAM_VTE_VT_GROUND:
		if (c < 0x20) {
			flush_utf8(vt, t);
			tam_vte_term_control(t, c);
		} else if (c != 0x7F) {
			text(vt, t, c);
		}
		return;

	case TAM_VTE_VT_ESCAPE:
		if (c < 0x20) {
			tam_vte_term_control(t, c);
		} else if (c <= 0x2F) {
			collect(vt, c);
			vt->state = TAM_VTE_VT_ESCAPE_INTER;
		} else if (c == '[') {
			vt->state = TAM_VTE_VT_CSI_ENTRY;
		} else if (c == ']') {
			osc_reset(vt);
			vt->state = TAM_VTE_VT_OSC;
		} else if (c == 'P' || c == 'X' || c == '^' || c == '_') {
			vt->state = TAM_VTE_VT_STRING;
		} else if (c != 0x7F) {
			vt->state = TAM_VTE_VT_GROUND;
			tam_vte_term_esc(t, 0, (char)c);
		}
		return;

	case TAM_VTE_VT_ESCAPE_INTER:
		if (c < 0x20) {
			tam_vte_term_control(t, c);
		} else if (c <= 0x2F) {
			collect(vt, c);
		} else if (c != 0x7F) {
			vt->state = TAM_VTE_VT_GROUND;
			if (vt->ninter == 1)
				tam_vte_term_esc(t, vt->inter, (char)c);
		}
		return;

	case TAM_VTE_VT_CSI_ENTRY:
	case TAM_VTE_VT_CSI_PARAM:
		if (c < 0x20) {
			tam_vte_term_control(t, c);
		} else if ((c >= '0' && c <= '9') || c == ';' || c == ':') {
			param(vt, c);
			vt->state = TAM_VTE_VT_CSI_PARAM;
		} else if (c >= 0x3C && c <= 0x3F) {
			if (vt->state == TAM_VTE_VT_CSI_ENTRY) {
				vt->priv = (char)c;
				vt->state = TAM_VTE_VT_CSI_PARAM;
			} else {
				vt->state = TAM_VTE_VT_CSI_IGNORE;
			}
		} else if (c <= 0x2F) {
			collect(vt, c);
			vt->state = TAM_VTE_VT_CSI_INTER;
		} else if (c >= 0x40 && c <= 0x7E) {
			vt->state = TAM_VTE_VT_GROUND;
			csi_dispatch(vt, t, c);
		}
		return;

	case TAM_VTE_VT_CSI_INTER:
		if (c < 0x20) {
			tam_vte_term_control(t, c);
		} else if (c <= 0x2F) {
			collect(vt, c);
		} else if (c <= 0x3F) {
			vt->state = TAM_VTE_VT_CSI_IGNORE;
		} else if (c <= 0x7E) {
			vt->state = TAM_VTE_VT_GROUND;
			csi_dispatch(vt, t, c);
		}
		return;

	case TAM_VTE_VT_CSI_IGNORE:
		if (c < 0x20)
			tam_vte_term_control(t, c);
		else if (c >= 0x40 && c <= 0x7E)
			vt->state = TAM_VTE_VT_GROUND;
		return;

	case TAM_VTE_VT_OSC:
		if (c == 0x07) {
			vt->state = TAM_VTE_VT_GROUND;
			osc_dispatch(vt, t, false);
		} else if (c >= 0x20) {
			osc_push(vt, c);
		}
		return;

	case TAM_VTE_VT_OSC_ESC:
		if (c == '\\') {
			vt->state = TAM_VTE_VT_GROUND;
			osc_dispatch(vt, t, true);
		} else {
			osc_reset(vt);
			clear(vt);
			vt->state = TAM_VTE_VT_ESCAPE;
			step(vt, t, c);
		}
		return;

	case TAM_VTE_VT_STRING:
		/* Skipped. ESC (handled above) starts ST; BEL ends a string. */
		if (c == 0x07)
			vt->state = TAM_VTE_VT_GROUND;
		return;
	}
}

void tam_vte_vt_feed(struct tam_vte_vt *vt, struct tam_vte_term *t, const unsigned char *s,
	size_t len)
{
	for (size_t i = 0; i < len; i++)
		step(vt, t, s[i]);
}
