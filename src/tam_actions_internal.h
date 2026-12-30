/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Internal definitions shared across libtam-actions compilation units. */
#ifndef TAM_ACTIONS_INTERNAL_H
#define TAM_ACTIONS_INTERNAL_H

#include "tam_actions.h"

#include <stddef.h>
#include <stdint.h>

/* Special X11 keysym for Sys_Req / SysRq (not in tam_keymap_syms.c). */
#define TAM_ACTIONS_KEYSYM_SYS_REQ 0xff15u

struct tam_act_trig_buf {
	enum tam_action_trigger_kind kind;
	bool replace;
	char *file;
	uint32_t line;
	uint32_t file_idx;
	struct tam_action_key chord;
	struct tam_action_sequence sequence;
	struct tam_action_compose compose;
	char *token;
	bool removed; /* suppressed by unbind or replace */
};

struct tam_act_entry_buf {
	char *id;
	char *title;
	char *context;
	enum tam_action_kind kind;
	bool disabled;
	bool replace;
	bool from_bind;
	bool has_explicit_title;
	char *file;
	uint32_t line;
	uint32_t file_idx;
	struct tam_act_trig_buf *triggers;
	size_t trigger_count;
	size_t trigger_cap;
	char *text;
	size_t text_len;
	uint32_t text_line;
	char **argv;
	size_t argc;
	struct tam_action_key forward;
};

struct tam_act_unbind {
	char *context;
	enum tam_action_trigger_kind kind;
	char *file;
	uint32_t line;
	uint32_t file_idx;
	struct tam_action_key chord;
	struct tam_action_sequence sequence;
	struct tam_action_compose compose;
	char *token;
};

struct tam_act_parsed_file {
	char *path;
	uint32_t file_idx;
	uint32_t major;
	uint32_t minor;
	struct tam_act_entry_buf *entries;
	size_t entry_count;
	size_t entry_cap;
	struct tam_act_unbind *unbinds;
	size_t unbind_count;
	size_t unbind_cap;
};

/* Key files folded into one action source (tam_actions_keys.c). */
struct tam_act_keys_origin {
	char file[256];
	uint32_t line;
};

struct tam_act_keys {
	char *data;
	size_t len;
	struct tam_act_keys_origin *origin; /* of line i + 2 of `data` */
	size_t count;
	struct tam_action_key *broad; /* keys set for the whole program */
	size_t broad_count;
};

/* Built-in view bindings that such keys take over. */
struct tam_act_cut {
	const char *program;
	const char *path; /* the folded source */
	const struct tam_action_key *keys;
	size_t count;
};

int tam_act_keys_fold(const char *program, const char *shipped_dir,
	const char *user_dir, const char *const *commands,
	size_t command_count, bool text_input, const char *legacy,
	const char *legacy_source, struct tam_act_keys *out,
	struct tam_action_diag_list *diags);
int tam_act_load_program_keys(const char *program,
	const struct tam_action_source *base, const char *prefix,
	const char *const *commands, size_t command_count, bool text_input,
	const char *legacy, const char *legacy_source, bool user,
	tam_actions_t **out, struct tam_action_diag_list *diags);
void tam_act_keys_remap(const struct tam_act_keys *keys, const char *path,
	struct tam_action_diag_list *diags);
void tam_act_keys_free(struct tam_act_keys *keys);

struct tam_act_suppression {
	char *context; /* e.g. "tam-clif.prompt" */
	enum tam_action_trigger_kind kind;
	struct tam_action_key chord;
	struct tam_action_sequence sequence;
	struct tam_action_compose compose;
	char *token;
};

struct tam_actions {
	char sha256_hex[65];
	struct tam_action_entry *entries;
	size_t count;
	struct tam_act_suppression *suppressions;
	size_t suppression_count;
	/* Backing storage freed in tam_actions_free() */
	struct tam_action_trigger **trig_arrays;
	char ***argv_arrays;
	char **owned_strs;
	size_t owned_str_count;
	size_t owned_str_cap;
};

/* --- Diagnostics helper (tam_actions_check.c) --- */
int tam_act_diag_add(struct tam_action_diag_list *list,
	enum tam_action_diag_level level, enum tam_action_diag_code code,
	const char *file, uint32_t line,
	const char *other_file, uint32_t other_line,
	const char *fmt, ...);

/* --- Key helpers (tam_actions_key.c) --- */
bool tam_act_key_eq(const struct tam_action_key *a,
	const struct tam_action_key *b);
bool tam_act_key_is_reserved(const char *context,
	const struct tam_action_key *key);
bool tam_act_key_is_meta_in_app(const char *context,
	const struct tam_action_key *key);
bool tam_act_key_too_many_mods(const struct tam_action_key *key);
int tam_act_format_compose_sym(tam_keysym_t sym, char *buf, size_t cap);

/* --- Parser (tam_actions_parse.c) --- */
int tam_act_parse_file(const char *path, uint32_t file_idx,
	const char *data, size_t len,
	struct tam_act_parsed_file *out,
	struct tam_action_diag_list *diags);
void tam_act_parsed_file_free(struct tam_act_parsed_file *pf);
void tam_act_entry_buf_free(struct tam_act_entry_buf *e);
void tam_act_unbind_free(struct tam_act_unbind *u);

/* --- Templates (tam_actions_expand.c) --- */
struct tam_act_template_error {
	enum tam_action_diag_code code;
	size_t offset; /* byte in the body where the bad field starts */
	char message[128];
};
/* 0 if `body` parses and cannot expand past the body bound. */
int tam_act_template_check(const char *body, size_t len,
	struct tam_act_template_error *err);

/* --- Context helpers (tam_actions_check.c) --- */
bool tam_act_valid_id(const char *s, size_t len);
bool tam_act_valid_context(const char *s, size_t len);
bool tam_act_context_app_default(const char *ctx, char *buf, size_t cap);
bool tam_act_contexts_overlap(const char *a, const char *b, bool is_chord);

#endif /* TAM_ACTIONS_INTERNAL_H */
