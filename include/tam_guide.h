#ifndef TAM_GUIDE_H
#define TAM_GUIDE_H
#include "tam_tui.h"

/* Strings and action tables remain owned by the caller. */
typedef struct {
    const char *program, *version, *context, *intro;
    const tam_tui_actions_t *actions;
    const char *view, *window_view;
    /* Optional context-specific rows, also usable without an action table. */
    const tam_tui_action_t *extra;
    size_t count;
    /* For a lock or authentication surface: no offline page is offered, so
     * the Guide reads no file and starts no program. */
    bool self_contained;
} tam_guide_t;

void tam_tui_actions_each(const tam_tui_actions_t *, const char *view, bool own_only,
    void (*visit)(void *, const tam_tui_action_t *, const char *), void *data);
typedef void (*tam_guide_row_fn)(void *, const char *keys, const char *title);
/* Visit effective bindings, including aliases. Row strings last one call. */
size_t tam_guide_rows(const tam_guide_t *, const char *query,
                      tam_guide_row_fn, void *);
bool tam_guide_matches(const char *text, const char *query);
/* Read a program article via the installed offline reader. Caller frees.
 * Never call from an authentication or privileged surface. */
char *tam_guide_article(const char *program);
#endif
