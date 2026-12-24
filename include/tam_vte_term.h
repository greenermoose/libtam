/* The terminal's screen: a grid of cells, the cursor, the drawing pen and
 * the modes programs set. Pure logic: no Wayland, no pty, so it is tested
 * by feeding bytes and reading cells back. */
#ifndef TAM_VTE_TERM_H
#define TAM_VTE_TERM_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "tam_vte_vt.h"

/* Colors: 0 is the default; 0x01000000 | n is palette entry n (0..255);
 * 0x02000000 | 0xRRGGBB is direct color. */
#define TAM_VTE_COLOR_DEFAULT 0u
#define TAM_VTE_COLOR_INDEX(n) (0x01000000u | (uint32_t)(n))
#define TAM_VTE_COLOR_RGB(rgb) (0x02000000u | ((uint32_t)(rgb) & 0xffffffu))

enum {
	TAM_VTE_ATTR_BOLD = 1 << 0,
	TAM_VTE_ATTR_DIM = 1 << 1,
	TAM_VTE_ATTR_ITALIC = 1 << 2,
	TAM_VTE_ATTR_UNDERLINE = 1 << 3,
	TAM_VTE_ATTR_BLINK = 1 << 4,
	TAM_VTE_ATTR_INVERSE = 1 << 5,
	TAM_VTE_ATTR_HIDDEN = 1 << 6,
	TAM_VTE_ATTR_STRIKE = 1 << 7
};

enum tam_vte_cursor_style {
	TAM_VTE_CURSOR_BLOCK = 0,
	TAM_VTE_CURSOR_UNDERLINE,
	TAM_VTE_CURSOR_BAR
};

enum tam_vte_mouse_mode {
	TAM_VTE_MOUSE_NONE = 0,
	TAM_VTE_MOUSE_X10 = 1000,
	TAM_VTE_MOUSE_DRAG = 1002,
	TAM_VTE_MOUSE_ANY = 1003
};

#define TAM_VTE_SB_PAGE_ROWS 64
#define TAM_VTE_SB_MAX_ROWS 4096
#define TAM_VTE_SB_RING_CAP 128
#define TAM_VTE_KITTY_KBD_STACK_MAX 16
#define TAM_VTE_TITLE_MAX 512
#define TAM_VTE_IDENTITY_MAX 32
#define TAM_VTE_FOOTER_LEFT_MAX 512
#define TAM_VTE_FOOTER_RIGHT_MAX 128
#define TAM_VTE_CWD_MAX 4096
#define TAM_VTE_LINK_MAX 256
#define TAM_VTE_LINK_URI_MAX 2048
#define TAM_VTE_REPLY_MAX 4096
#define TAM_VTE_NOTIFY_TITLE_MAX 256
#define TAM_VTE_NOTIFY_BODY_MAX 2048
#define TAM_VTE_NOTIFY_ID_MAX 64

enum tam_vte_notify_urgency {
	TAM_VTE_NOTIFY_LOW = 0,
	TAM_VTE_NOTIFY_NORMAL = 1,
	TAM_VTE_NOTIFY_CRITICAL = 2
};

enum tam_vte_progress_state {
	TAM_VTE_PROGRESS_NONE = 0,
	TAM_VTE_PROGRESS_NORMAL = 1,
	TAM_VTE_PROGRESS_ERROR = 2,
	TAM_VTE_PROGRESS_INDETERMINATE = 3,
	TAM_VTE_PROGRESS_PAUSED = 4
};

struct tam_vte_notify {
	bool pending;
	bool only_unfocused;
	enum tam_vte_notify_urgency urgency;
	char title[TAM_VTE_NOTIFY_TITLE_MAX];
	char body[TAM_VTE_NOTIFY_BODY_MAX];
};

struct tam_vte_notify_acc {
	bool active;
	bool only_unfocused;
	enum tam_vte_notify_urgency urgency;
	char id[TAM_VTE_NOTIFY_ID_MAX];
	char title[TAM_VTE_NOTIFY_TITLE_MAX];
	size_t title_len;
	char body[TAM_VTE_NOTIFY_BODY_MAX];
	size_t body_len;
};

struct tam_vte_palette {
	uint32_t fg, bg, cursor, cursor_text;
	uint32_t index[256];
};

/* The compiled-in colors: Tamlinux's current dark theme (Tokyo Night) for
 * the first 16, then the standard 6x6x6 cube and gray ramp. */
void tam_vte_palette_default(struct tam_vte_palette *p);
uint32_t tam_vte_color_resolve(const struct tam_vte_palette *p, uint32_t color,
	bool fg);

enum tam_vte_osc52_policy {
	TAM_VTE_OSC52_WRITE = 0, /* default: write-only (copy allowed, read denied) */
	TAM_VTE_OSC52_DISABLED,  /* neither read nor write */
	TAM_VTE_OSC52_READ,      /* read-only */
	TAM_VTE_OSC52_BOTH       /* read and write */
};

struct tam_vte_link {
	uint32_t id;   /* non-zero monotonic id; 0 = unused slot */
	char *uri;     /* validated URI string */
	char *user_id; /* optional id= parameter from OSC 8, or NULL */
};

struct tam_vte_sb_page {
	struct tam_vte_cell *cells;
	int cols;
	int used;
};

/* The right half of a wide character. */
#define TAM_VTE_CELL_WIDE_TAIL 0xFFFFFFFFu
#define TAM_VTE_CELL_COMB_MAX 2
/* In ncomb: the cluster's code points after cp are in the terminal's
 * cluster pool, at comb[0], comb[1] of them (see tam_vte_cell_comb). */
#define TAM_VTE_CELL_COMB_POOL 0x80u
/* The longest grapheme cluster a cell keeps, in code points. */
#define TAM_VTE_CLUSTER_MAX 32

struct tam_vte_cell {
	uint32_t cp; /* ' ' when blank */
	uint32_t comb[TAM_VTE_CELL_COMB_MAX];
	uint32_t fg, bg;
	uint16_t attrs;
	uint8_t ncomb;
	uint32_t link_id; /* 0 = no OSC 8 hyperlink */
};

struct tam_vte_pen {
	uint32_t fg, bg;
	uint16_t attrs;
	uint32_t link_id;
};

struct tam_vte_saved {
	int cx, cy;
	bool wrap_next;
	bool origin;
	bool dec_gfx;
	struct tam_vte_pen pen;
};

struct tam_vte_term {
	int cols, rows;
	struct tam_vte_cell *cells;
	struct tam_vte_cell *alt_cells;
	bool alt_screen;
	int cx, cy;
	int scroll_top, scroll_bottom;
	bool wrap_next; /* the last column was written; wrap before the next */
	bool origin_mode;
	bool insert_mode;
	bool dec_gfx;
	enum tam_vte_cursor_style cursor_style;
	struct tam_vte_pen pen;
	struct tam_vte_saved saved;
	struct tam_vte_saved alt_saved;
	bool cursor_visible;
	bool autowrap;
	bool app_cursor; /* DECCKM: cursor keys send SS3 */
	bool app_keypad; /* DECKPAM */
	enum tam_vte_mouse_mode mouse_mode; /* 1000, 1002, 1003 */
	bool mouse_sgr; /* 1006 */
	bool bracketed_paste; /* 2004 */
	bool sync_output; /* 2026: synchronized update (BSU/ESU) */
	/* 2027: a grapheme cluster (UAX #29) shares one cell and is as wide as
	 * libtam's tam_uni_cluster_width says; on unless configured off. */
	bool graphemes;
	bool graphemes_default;
	/* The cluster being printed: its cell, its base, the cursor after it
	 * and the UAX #29 state, so the next code point can join it. */
	bool gc_valid;
	int gc_x, gc_y, gc_cx, gc_cy;
	bool gc_wrap;
	uint32_t gc_base, gc_last;
	uint16_t gc_state;
	/* Code points of clusters longer than a cell holds: append-only,
	 * deduplicated against recent entries, capped at TAM_VTE_CPOOL_MAX. */
	uint32_t *cpool;
	size_t cpool_len, cpool_cap;
	uint8_t kitty_kbd[2][TAM_VTE_KITTY_KBD_STACK_MAX]; /* 0 = primary, 1 = alt */
	int kitty_kbd_top[2];
	struct tam_vte_sb_page sb_pages[TAM_VTE_SB_RING_CAP];
	int sb_head;
	int sb_count;
	int sb_len; /* total rows in scrollback */
	int view_offset; /* 0 = live bottom, >0 = scrolled up */
	/* Dynamic palette (OSC 4, 10, 11, 12, 104, 110-112). */
	struct tam_vte_palette pal;
	struct tam_vte_palette default_pal;
	/* What XTVERSION and DA2 answer: the program that owns the terminal. */
	char program[TAM_VTE_IDENTITY_MAX];
	char version[TAM_VTE_IDENTITY_MAX];
	/* Window title (OSC 0, 2) and working directory (OSC 7). */
	char title[TAM_VTE_TITLE_MAX];
	bool title_dirty;
	char *cwd;
	char hostname[256];
	/* Hyperlink table (OSC 8). */
	struct tam_vte_link links[TAM_VTE_LINK_MAX];
	uint32_t next_link_id;
	uint32_t link_cursor;
	uint32_t hover_link_id;
	/* Clipboard (OSC 52) policy and pending requests for the host loop. */
	enum tam_vte_osc52_policy osc52_policy;
	bool osc52_write_pending;
	bool osc52_write_clip;
	bool osc52_write_prim;
	char *osc52_write_data;
	size_t osc52_write_len;
	bool osc52_read_pending;
	bool osc52_read_prim;
	bool osc52_read_st;
	char osc52_read_target[16];
	/* Desktop notifications (OSC 777 and OSC 99). */
	struct tam_vte_notify notify;
	struct tam_vte_notify_acc notify_acc;
	/* Progress reporting (OSC 9;4). */
	enum tam_vte_progress_state progress_state;
	uint8_t progress_pct;
	bool progress_dirty;
	/* Footer row the program asked for (OSC 7777;footer, 0.3.21): drawn
	 * below the grid, outside it, so output never covers it. */
	bool footer_on;
	bool footer_dirty;
	char footer_right[TAM_VTE_FOOTER_RIGHT_MAX];
	char footer_left[TAM_VTE_FOOTER_LEFT_MAX];
	bool dirty;
	bool full_dirty;
	bool cleared;
	bool *dirty_rows;
	/* Answers to queries (DSR, DA, OSC 4/10/11/12), for the caller to write to the pty. */
	unsigned char reply[TAM_VTE_REPLY_MAX];
	size_t reply_len;
	struct tam_vte_vt vt;
};

/* Returns 0, or -1 when out of memory or the size is out of range. */
int tam_vte_term_init(struct tam_vte_term *t, int cols, int rows);
void tam_vte_term_free(struct tam_vte_term *t);
/* Name the program and version (MAJOR.MINOR.PATCH) for XTVERSION and DA2.
 * NULL or empty restores the default. The strings are copied. */
void tam_vte_term_set_identity(struct tam_vte_term *t, const char *program,
	const char *version);
/* Keeps what fits, and keeps the cursor's row on screen. */
int tam_vte_term_resize(struct tam_vte_term *t, int cols, int rows);
/* Feed what the program wrote. */
void tam_vte_term_feed(struct tam_vte_term *t, const void *data, size_t len);
/* Active kitty keyboard protocol flags for the current screen. */
unsigned tam_vte_term_kitty_kbd_flags(const struct tam_vte_term *t);
/* Set both the active and default palette (used by OSC 104 / 110-112 / RIS). */
void tam_vte_term_set_palette(struct tam_vte_term *t, const struct tam_vte_palette *pal);
void tam_vte_term_set_osc52_policy(struct tam_vte_term *t, enum tam_vte_osc52_policy policy);
/* Grapheme clusters per cell (DEC mode 2027) by default, or not. */
void tam_vte_term_set_graphemes(struct tam_vte_term *t, bool on);
/* The code points of c's cluster after c->cp: sets *out, returns how many. */
size_t tam_vte_cell_comb(const struct tam_vte_term *t, const struct tam_vte_cell *c,
	const uint32_t **out);
/* Append bytes to the PTY reply buffer (used by term.c and osc.c). */
void tam_vte_term_reply(struct tam_vte_term *t, const void *data, size_t len);
void tam_vte_term_mark_all(struct tam_vte_term *t);
/* Clear a consumed OSC 52 write request. */
void tam_vte_term_osc52_clear_write(struct tam_vte_term *t);
/* Clear a consumed desktop notification request. */
void tam_vte_term_notify_clear(struct tam_vte_term *t);
/* Look up an OSC 8 hyperlink by id or cell coordinate. */
const struct tam_vte_link *tam_vte_term_link(const struct tam_vte_term *t, uint32_t link_id);
const char *tam_vte_term_link_uri(const struct tam_vte_term *t, int x, int abs_y);

/* Scrollback navigation (primary screen only). */
void tam_vte_term_scroll_view(struct tam_vte_term *t, int delta);
void tam_vte_term_reset_view(struct tam_vte_term *t);

/* Row pointer for an absolute line index (0 = oldest scrollback row,
 * sb_len .. sb_len + rows - 1 = live screen). Sets *out_cols. */
const struct tam_vte_cell *tam_vte_term_abs_row(const struct tam_vte_term *t, int abs_y,
	int *out_cols);
/* Row pointer for visible row y (0..rows-1) accounting for view_offset. */
const struct tam_vte_cell *tam_vte_term_view_row(const struct tam_vte_term *t, int y,
	int *out_cols);

/* Dump scrollback + visible screen as UTF-8 text (trimming trailing spaces
 * per line and trailing blank lines). Caller frees the returned buffer. */
char *tam_vte_term_dump_text(const struct tam_vte_term *t, size_t *out_len);

/* Save scrollback + visible screen to path using O_WRONLY|O_CREAT|O_EXCL
 * (mode 0600). Returns 0 on success, -1 on error (with errno set). */
int tam_vte_term_save_text(const struct tam_vte_term *t, const char *path);

static inline struct tam_vte_cell *tam_vte_term_cell(const struct tam_vte_term *t, int x,
	int y)
{
	return &t->cells[(size_t)y * (size_t)t->cols + (size_t)x];
}

#endif
