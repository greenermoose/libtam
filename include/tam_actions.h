/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Experimental shared parser, validator, lookup engine, and preservation-first
 * writer for Tamlinux keyboard action files (not frozen at 1.0).
 *
 * Self-contained C17+C23 header: no Wayland, UI, Lua, or libxkbcommon. */
#ifndef TAM_ACTIONS_H
#define TAM_ACTIONS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>

#include <tam_keymap.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Normative format bounds (tam-idol KB07, arch/keyboard-actions.md). */
#define TAM_ACTIONS_MAX_FILE_SIZE      (1024u * 1024u)
#define TAM_ACTIONS_MAX_ID             64u
#define TAM_ACTIONS_MAX_TITLE          512u
#define TAM_ACTIONS_MAX_TOKEN          64u
#define TAM_ACTIONS_MAX_STEPS          8u
#define TAM_ACTIONS_MIN_COMPOSE_STEPS  2u
#define TAM_ACTIONS_MAX_BODY           40000u
#define TAM_ACTIONS_MAX_FIELDS         64u
#define TAM_ACTIONS_MAX_CHOICES        32u
#define TAM_ACTIONS_KNOWN_MAJOR        1u
#define TAM_ACTIONS_KNOWN_MINOR        0u

/* Canonical modifier bits (printed in Meta+Ctrl+Alt+Shift order). */
enum tam_action_mod {
	TAM_ACTION_MOD_META  = 1u << 0,
	TAM_ACTION_MOD_CTRL  = 1u << 1,
	TAM_ACTION_MOD_ALT   = 1u << 2,
	TAM_ACTION_MOD_SHIFT = 1u << 3
};

/* Normalized key or chord.
 * Either `keycode != 0` (physical XKB keycode 9..255 from `code:<N>`)
 * or `keysym != TAM_KEYSYM_NO_SYMBOL` (normalized keysym). */
struct tam_action_key {
	uint32_t mods;
	tam_keysym_t keysym;
	uint32_t keycode;
};

enum tam_action_trigger_kind {
	TAM_ACTION_TRIGGER_CHORD = 0,
	TAM_ACTION_TRIGGER_SEQUENCE,
	TAM_ACTION_TRIGGER_COMPOSE,
	TAM_ACTION_TRIGGER_TOKEN
};

struct tam_action_sequence {
	struct tam_action_key steps[TAM_ACTIONS_MAX_STEPS];
	uint8_t count;
};

struct tam_action_compose {
	tam_keysym_t syms[TAM_ACTIONS_MAX_STEPS];
	uint8_t count;
};

struct tam_action_trigger {
	enum tam_action_trigger_kind kind;
	bool replace;
	const char *file;
	uint32_t line;
	struct tam_action_key chord;
	struct tam_action_sequence sequence;
	struct tam_action_compose compose;
	const char *token;
};

enum tam_action_kind {
	TAM_ACTION_TEXT = 0,
	TAM_ACTION_TEMPLATE,
	TAM_ACTION_COMMAND,
	TAM_ACTION_FORWARD
};

struct tam_action_entry {
	const char *id;
	const char *title;
	const char *context;
	enum tam_action_kind kind;
	bool disabled;
	const char *file;
	uint32_t line;
	const struct tam_action_trigger *triggers;
	size_t trigger_count;
	const char *text;
	size_t text_len;
	uint32_t text_line; /* line in `file` where the text starts */
	const char *const *argv;
	size_t argc;
	struct tam_action_key forward;
};

enum tam_action_diag_level {
	TAM_ACTION_DIAG_WARN = 0,
	TAM_ACTION_DIAG_ERROR
};

enum tam_action_diag_code {
	TAM_ACTION_OK = 0,
	TAM_ACTION_WARN_TOO_MANY_MODIFIERS,
	TAM_ACTION_ERR_MISSING_VERSION,
	TAM_ACTION_ERR_UNKNOWN_VERSION,
	TAM_ACTION_ERR_SYNTAX,
	TAM_ACTION_ERR_UNKNOWN_FIELD,
	TAM_ACTION_ERR_UNTERMINATED_BLOCK,
	TAM_ACTION_ERR_MISSING_CONTEXT,
	TAM_ACTION_ERR_MISSING_ACTION,
	TAM_ACTION_ERR_MULTIPLE_ACTIONS,
	TAM_ACTION_ERR_DUPLICATE_ID,
	TAM_ACTION_ERR_TRIGGER_CONFLICT,
	TAM_ACTION_ERR_AMBIGUOUS_PREFIX,
	TAM_ACTION_ERR_RESERVED_KEY,
	TAM_ACTION_ERR_META_IN_APP,
	TAM_ACTION_ERR_TOKEN_REQUIRES_TEXT,
	TAM_ACTION_ERR_COMPOSE_REQUIRES_TEXT,
	TAM_ACTION_ERR_UNKNOWN_VARIABLE,
	TAM_ACTION_ERR_LIMIT_EXCEEDED,
	TAM_ACTION_ERR_IO,
	TAM_ACTION_ERR_NOMEM
};

struct tam_action_diag {
	enum tam_action_diag_level level;
	enum tam_action_diag_code code;
	char file[256];
	uint32_t line;
	char other_file[256];
	uint32_t other_line;
	char message[256];
};

struct tam_action_diag_list {
	struct tam_action_diag *items;
	size_t count;
	size_t error_count;
	size_t warn_count;
};

enum tam_action_layer_kind {
	TAM_ACTION_LAYER_SYSTEM = 0,
	TAM_ACTION_LAYER_LOCAL  = 1,
	TAM_ACTION_LAYER_USER   = 2
};

/* One input file or in-memory buffer to load.
 * When `data != NULL`, `data` (`len` bytes) is parsed instead of reading `path`
 * from disk; `path` is still used for diagnostics and drop-in basename
 * shadowing. */
struct tam_action_source {
	enum tam_action_layer_kind layer;
	const char *path;
	const char *data;
	size_t len;
};

typedef struct tam_actions tam_actions_t;

enum tam_action_seq_match {
	TAM_ACTION_SEQ_NONE = 0,
	TAM_ACTION_SEQ_PREFIX,
	TAM_ACTION_SEQ_EXACT
};

struct tam_action_seq_next {
	struct tam_action_key next_key;
	const struct tam_action_entry *entry;
};

/* Trigger description for tam_actions_write_entry_*.
 * `spec` is the raw text after the trigger keyword (e.g. "Meta+Alt+m",
 * "m s", "minus minus greater", ":sig"). */
struct tam_action_write_trigger {
	enum tam_action_trigger_kind kind;
	const char *spec;
	bool replace;
};

struct tam_action_write_spec {
	const char *id;
	bool replace;
	const char *title;   /* NULL to omit title line */
	const char *context;
	const struct tam_action_write_trigger *triggers;
	size_t trigger_count;
	enum tam_action_kind kind;
	const char *text;    /* for TEXT and TEMPLATE */
	size_t text_len;     /* 0 means strlen(text) when text != NULL */
	const char *const *argv; /* for COMMAND (argc elements) */
	size_t argc;
	const char *forward; /* for FORWARD (raw keyspec) */
	bool disabled;
};

/* --- Diagnostics --- */

const char *tam_actions_diag_code_name(enum tam_action_diag_code code);
void tam_action_diag_list_free(struct tam_action_diag_list *list);

/* --- Key normalization (zero heap allocations, no libxkbcommon) --- */

/* Parse a chord or single key (e.g. "Meta+Alt+/", "Ctrl+S", "code:38").
 * Returns 0 on success, -1 with errno=EINVAL on invalid syntax or bare
 * modifier key. */
int tam_actions_parse_key(const char *spec, struct tam_action_key *out);

/* Format a normalized key in canonical order ("Meta+Ctrl+Alt+Shift+<Key>").
 * Returns length written (excluding NUL), or -1 if invalid or buf too small. */
int tam_actions_format_key(const struct tam_action_key *key,
	char *buf, size_t cap);

/* Parse one Compose symbol token (case-sensitive XKB name or single printable
 * character). Returns 0 on success, -1 on failure. */
int tam_actions_parse_compose_sym(const char *tok, tam_keysym_t *out);

/* Normalize a single primary key name matching tam-macro's identity rules
 * without libxkbcommon: accepts punctuation, Enter/Esc/PageUp/PageDown/SysRq,
 * code:9..255, and XKB keysym names; rejects modifiers and unknown keys.
 * Writes the canonical XKB keysym name (or "code:<N>") to `buf`.
 * Returns length written (excluding NUL), or -1 on failure. */
int tam_actions_key_identity(const char *key, char *buf, size_t cap);

/* --- Loading, layering, and introspection --- */

/* Load, shadow, merge, and validate `sources`.
 * On error, `*out` is left unchanged, `diags` (if non-NULL) receives all
 * diagnostics, and -1 is returned. On success (even with warnings), `*out`
 * receives the new action set and 0 is returned. */
int tam_actions_load_sources(const struct tam_action_source *sources,
	size_t count, tam_actions_t **out, struct tam_action_diag_list *diags);

/* Scan `sys_dir` (*.actions), `local_dir` (*.actions), and `user_file`
 * (any may be NULL or absent) and load them via tam_actions_load_sources(). */
int tam_actions_load_dirs(const char *sys_dir, const char *local_dir,
	const char *user_file, tam_actions_t **out,
	struct tam_action_diag_list *diags);

/* Load from standard Tamlinux locations:
 *   <prefix>/share/tamlinux/actions.d/ (.actions files)
 *   $XDG_DATA_HOME/tamlinux/actions.d/ (.actions files)
 *   $TAMLINUX_ACTIONS_FILE or $XDG_CONFIG_HOME/tamlinux/actions
 * If `prefix` is NULL, defaults to "/usr/lib/tamlinux/current". */
int tam_actions_load_default(const char *prefix, tam_actions_t **out,
	struct tam_action_diag_list *diags);

/* The same with a program's built-in bindings (`base`: data in memory, in
 * the system layer) under the files. Name it so that it sorts first, such as
 * "00-builtin-<app>.actions". NULL is tam_actions_load_default. */
int tam_actions_load_default_over(const struct tam_action_source *base,
	const char *prefix, tam_actions_t **out,
	struct tam_action_diag_list *diags);

/* A program's keys: `base` (its built-in bindings, or NULL), then its key
 * files, then the action files as tam_actions_load_default reads them.
 *
 * Key files are <prefix>/share/tamlinux/keys/<name>.keys and, read after it,
 * $XDG_CONFIG_HOME/tamlinux/keys/<name>.keys. The loader reads <program>, or
 * "standard" when the program has no file. Their lines are "include NAME",
 * "bind PROGRAM KEY COMMAND" and "unbind PROGRAM KEY"; PROGRAM may be "any",
 * and "program.view" names one view. The last definition of a key wins, and
 * one of yours for a whole program also takes the key from its views.
 *
 * `commands` lists the program's command names, or is NULL. A line for "any"
 * that names another command is skipped; a line naming the program is an
 * error. */
int tam_actions_load_program(const char *program,
	const struct tam_action_source *base, const char *prefix,
	const char *const *commands, size_t command_count,
	tam_actions_t **out, struct tam_action_diag_list *diags);

void tam_actions_free(tam_actions_t *set);

/* Lowercase 64-char SHA-256 hex digest over the effective loaded files. */
void tam_actions_sha256_hex(const tam_actions_t *set, char hex_out[65]);

size_t tam_actions_count(const tam_actions_t *set);
const struct tam_action_entry *tam_actions_get(const tam_actions_t *set,
	size_t index);
const struct tam_action_entry *tam_actions_find_id(const tam_actions_t *set,
	const char *id);

/* --- Lookups --- */

/* Look up an enabled entry bound to `chord` in `context` (falling back to
 * `<app>.default` when `context` is `<app>.<subcontext>`). */
const struct tam_action_entry *tam_actions_lookup_chord(
	const tam_actions_t *set, const char *context,
	const struct tam_action_key *chord);

/* Look up a sequence prefix or exact match in `context` (with `<app>.default`
 * fallback). On PREFIX, fills up to `next_cap` entries in `next_out` and sets
 * `*next_count_out` to the total number of distinct next keys. */
enum tam_action_seq_match tam_actions_lookup_sequence(
	const tam_actions_t *set, const char *context,
	const struct tam_action_key *steps, size_t step_count,
	const struct tam_action_entry **exact_out,
	struct tam_action_seq_next *next_out, size_t next_cap,
	size_t *next_count_out);

/* Case-insensitive substring search across title, ID, and formatted triggers.
 * If `context != NULL`, restricts matches to `context` (and `<app>.default`).
 * Returns total matches found (fills up to `results_cap` in `results_out`). */
size_t tam_actions_search(const tam_actions_t *set, const char *context,
	const char *query, const struct tam_action_entry **results_out,
	size_t results_cap);

/* --- Typed tokens and templates --- */

struct tam_action_token_match {
	const struct tam_action_entry *entry;
	const struct tam_action_trigger *trigger;
	size_t start; /* byte offset in `before` */
	size_t len;   /* bytes to replace, ending at the cursor */
};

/* Find the longest enabled `editor` token that ends `before` (the `len`
 * bytes of text before the cursor) and starts a word: it follows a space or
 * ASCII punctuation. Pass `at_start` true only when `before` begins where the
 * document does; otherwise a token at offset 0 does not match. `out` borrows
 * from `set` and is unchanged when the result is false. */
bool tam_actions_lookup_token(const tam_actions_t *set, const char *before,
	size_t len, bool at_start, struct tam_action_token_match *out);

/* One occurrence of a tabstop. Occurrences with one number mirror each
 * other and share `choices`. */
struct tam_action_field {
	unsigned number; /* 1..99; visit in ascending order */
	size_t start;    /* byte offset in the expansion's text */
	size_t len;
	const char *const *choices; /* NULL unless a choice field */
	size_t choice_count;
};

struct tam_action_expansion {
	char *text; /* NUL-terminated */
	size_t len;
	struct tam_action_field *fields; /* in text order */
	size_t field_count;
	size_t cursor; /* byte offset of ${0}, else `len` */
};

/* Expand a `template` entry, or copy a `text` entry literally. `now` is the
 * local time used for ${date} (YYYY-MM-DD) and ${time} (HH:MM). Nothing is
 * run. Returns 0, or -1 with errno set, `out` unchanged and, for a bad
 * template, one diagnostic in `diags` naming the file and line. */
int tam_actions_expand(const struct tam_action_entry *entry,
	const struct tm *now, struct tam_action_expansion *out,
	struct tam_action_diag_list *diags);
void tam_actions_expansion_free(struct tam_action_expansion *x);

/* --- Compose rules (libtam-keymap) --- */

/* The set's Compose actions as a rule set for tam_compose_text_feed(). */
struct tam_actions_compose {
	struct tam_compose_rules rules;
	struct tam_compose_user_rule *user; /* owned */
};

/* Take every enabled `text` entry in context `compose` with `compose`
 * triggers. `out` borrows from `set`, which must outlive it. On a refused
 * rule returns -1 with errno set, leaves `out` unchanged and adds one
 * diagnostic naming the file and line. */
int tam_actions_compose_load(const tam_actions_t *set,
	struct tam_actions_compose *out, struct tam_action_diag_list *diags);
void tam_actions_compose_free(struct tam_actions_compose *c);

/* --- Preservation-first writer --- */

/* Replace `action <id> ... end` in `src` or append a new block, preserving all
 * bytes outside the edited block as well as any `x-*` / unknown newer-minor
 * extension lines inside it. Caller frees `*out_buf`. Returns 0 or -1. */
int tam_actions_write_entry_buf(const char *src, size_t src_len,
	const struct tam_action_write_spec *spec,
	char **out_buf, size_t *out_len);

/* Remove `action <id> ... end` from `src`, preserving all other bytes.
 * Returns 0 on success (including if `id` was absent), or -1 on error. */
int tam_actions_remove_entry_buf(const char *src, size_t src_len,
	const char *id, char **out_buf, size_t *out_len);

/* Read `path` (if it exists), edit or append `spec`, validate the resulting
 * file, and write atomically via tam_fs_write_atomic(). Returns 0 or -1. */
int tam_actions_write_entry_file(const char *path,
	const struct tam_action_write_spec *spec,
	struct tam_action_diag_list *diags);

/* Read `path`, remove `action <id>`, validate, and write atomically. */
int tam_actions_remove_entry_file(const char *path, const char *id,
	struct tam_action_diag_list *diags);

#ifdef __cplusplus
}
#endif

#endif /* TAM_ACTIONS_H */
