/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Bytes in, events out: keys through the action table, the mouse through the
 * parts of the last frame. Nothing here waits or times anything. */
#include "internal.h"

#include <errno.h>
#include <string.h>

#define WHEEL_ROWS 3

void tam_tui_use(tam_tui_t *t, const tam_tui_actions_t *a, const char *view)
{
    if (t == NULL) return;
    if (t->actions != a) t->shown.len = 0;
    if (t->actions != a || t->view == NULL || view == NULL ||
        strcmp(t->view, view) != 0)
        t->pending[0] = '\0';
    t->actions = a;
    t->view = view;
}

const char *tam_tui_hints(tam_tui_t *t)
{
    if (t == NULL) return "";
    const tam_tui_action_t *list[64];
    size_t n = tui_actions_list(t->actions, t->view, list, 64), len = 0;
    t->hints[0] = '\0';
    /* The view's own first: the status line drops hints from the last. */
    for (size_t i = 0; i < n; i++) {
        char key[TUI_PENDING];
        if (!(list[i]->flags & TAM_TUI_HINT) ||
            !tam_tui_actions_key(t->actions, t->view, list[i]->id, key,
                                 sizeof(key)))
            continue;
        int m = snprintf(t->hints + len, sizeof(t->hints) - len, "%s%s %s",
                         len > 0 ? "  " : "", key, list[i]->title);
        if (m < 0 || (size_t)m >= sizeof(t->hints) - len) {
            t->hints[len] = '\0';
            break;
        }
        len += (size_t)m;
    }
    return t->hints;
}

int tam_tui_feed(tam_tui_t *t, const void *data, size_t len)
{
    if (t == NULL) {
        errno = EINVAL;
        return -1;
    }
    return tam_key_feed(&t->keys, data, len);
}

bool tam_tui_waiting(const tam_tui_t *t)
{
    return t != NULL && !t->keys.in_paste && tam_key_pending(&t->keys) > 0;
}

/* "help" and "commands" open here, so that they are alike everywhere. */
int tui_act(tam_tui_t *t, const char *id, bool clicked, tam_tui_event_t *ev)
{
    int rc = 0;
    if (strcmp(id, "help") == 0) rc = tam_tui_help(t);
    else if (strcmp(id, "commands") == 0) rc = tam_tui_menu(t, true);
    else {
        ev->type = TAM_TUI_EVENT_ACTION;
        ev->action = id;
        ev->clicked = clicked;
        return 1;
    }
    if (rc < 0) return 0;
    ev->type = TAM_TUI_EVENT_REDRAW;
    return 1;
}

static int key_event(tam_tui_t *t, const tam_key_event_t *key,
                     tam_tui_event_t *ev)
{
    bool prefix = false;
    const char *id = tui_actions_match(t->actions, t->view, t->pending, key,
                                       &prefix);
    if (id == NULL && !prefix && t->pending[0] != '\0') {
        /* The key ends the sequence and counts by itself. */
        t->pending[0] = '\0';
        id = tui_actions_match(t->actions, t->view, NULL, key, &prefix);
    }
    if (prefix && id == NULL) {
        if (!tui_key_spec(key, t->pending, sizeof(t->pending)))
            t->pending[0] = '\0';
        return 0;
    }
    t->pending[0] = '\0';
    ev->key = *key;
    if (id != NULL) return tui_act(t, id, false, ev);
    if (key->type != TAM_KEY_CHAR ||
        (key->mods != 0 && !(t->editor_input && key->mods == TAM_MOD_SHIFT)))
        return 0;
    ev->type = TAM_TUI_EVENT_TEXT;
    ev->codepoint = key->codepoint;
    return 1;
}

static void scroll(const tui_region_t *r, long delta)
{
    if (r->kind == TAM_TUI_HIT_VIEW)
        tam_tui_view_scroll(r->target, r->count, delta);
    else
        tam_tui_list_scroll(r->target, r->count, delta);
}

/* The part under the pointer: the last drawn is on top. */
static const tui_region_t *region_at(const tam_tui_t *t, int row, int col)
{
    for (size_t i = t->shown.len; i-- > 0;) {
        const tui_region_t *r = &t->shown.items[i];
        if (row >= r->at.row && row - r->at.row < r->at.rows &&
            col >= r->at.col && col - r->at.col < r->at.cols)
            return r;
    }
    return NULL;
}

int tam_tui_hover(tam_tui_t *t, bool on)
{
    if (t == NULL) {
        errno = EINVAL;
        return -1;
    }
    if (t->suspended) {
        errno = EBUSY;
        return -1;
    }
    /* A program that left the mouse alone still does. */
    if (t->tty != NULL && t->tty->mouse_on &&
        tam_tty_mouse_motion(t->tty, on) < 0)
        return -1;
    t->hover = on;
    t->over = NULL;
    return 0;
}

static int hover_event(tam_tui_t *t, const tam_key_event_t *m,
                       tam_tui_event_t *ev)
{
    if (!t->hover || m->button != TAM_MOUSE_NONE || t->modal != NULL) return 0;
    const tui_region_t *r = region_at(t, m->row - 1, m->col - 1);
    if (r == NULL || r->front ||
        (r->kind != TAM_TUI_HIT_ROW && r->kind != TAM_TUI_HIT_VIEW)) {
        t->over = NULL;
        return 0;
    }
    if (t->over == r->target && t->over_index == r->index) return 0;
    t->over = r->target;
    t->over_index = r->index;
    if (r->kind == TAM_TUI_HIT_ROW)
        tam_tui_list_set(r->target, r->count, r->index);
    ev->type = TAM_TUI_EVENT_HOVER;
    ev->target = r->target;
    ev->index = r->index;
    return 1;
}

static int mouse_event(tam_tui_t *t, const tam_key_event_t *m,
                       tam_tui_event_t *ev)
{
    if (m->motion && !m->release) return hover_event(t, m, ev);
    if (m->release || m->motion || m->button == TAM_MOUSE_MIDDLE) return 0;
    const tui_region_t *r = region_at(t, m->row - 1, m->col - 1);
    if (t->modal != NULL) return tui_modal_click(t, r, m, ev);
    if (r == NULL || r->front) return 0;

    if (m->button == TAM_MOUSE_WHEEL_UP ||
        m->button == TAM_MOUSE_WHEEL_DOWN) {
        if (r->kind != TAM_TUI_HIT_ROW && r->kind != TAM_TUI_HIT_LIST &&
            r->kind != TAM_TUI_HIT_VIEW)
            return 0;
        scroll(r, m->button == TAM_MOUSE_WHEEL_UP ? -WHEEL_ROWS : WHEEL_ROWS);
        ev->type = TAM_TUI_EVENT_SCROLL;
        ev->target = r->target;
        ev->clicked = true;
        return 1;
    }
    if (m->button != TAM_MOUSE_LEFT && m->button != TAM_MOUSE_RIGHT) return 0;
    t->pending[0] = '\0';
    ev->clicked = true;
    ev->target = r->target;
    ev->index = r->index;
    switch (r->kind) {
    case TAM_TUI_HIT_ROW: {
        tam_tui_list_t *list = r->target;
        bool again = r->focused && list->current == r->index;
        tam_tui_list_set(list, r->count, r->index);
        t->over = r->target;
        t->over_index = r->index;
        if (m->button == TAM_MOUSE_RIGHT) {
            if (tam_tui_menu(t, false) < 0) return 0;
            /* The program still learns that the row moved. */
            ev->type = TAM_TUI_EVENT_FOCUS;
            return 1;
        }
        if (again) return tui_act(t, "open", true, ev);
        ev->type = TAM_TUI_EVENT_FOCUS;
        return 1;
    }
    case TAM_TUI_HIT_LIST:
    case TAM_TUI_HIT_VIEW:
        if (m->button != TAM_MOUSE_LEFT) return 0;
        ev->index = SIZE_MAX;
        ev->type = TAM_TUI_EVENT_FOCUS;
        return 1;
    case TAM_TUI_HIT_TAB:
        if (m->button != TAM_MOUSE_LEFT) return 0;
        ev->type = TAM_TUI_EVENT_TAB;
        return 1;
    case TAM_TUI_HIT_ACTION:
        if (m->button != TAM_MOUSE_LEFT) return 0;
        return tui_act(t, r->action, true, ev);
    default:
        return 0;
    }
}

/* One decoded key. 1 when it makes an event. */
static int handle(tam_tui_t *t, const tam_key_event_t *key,
                  tam_tui_event_t *ev)
{
    memset(ev, 0, sizeof(*ev));
    if (key->type == TAM_KEY_MOUSE) {
        int handled = mouse_event(t, key, ev);
        if (handled || !t->editor_input || t->modal != NULL ||
            key->button == TAM_MOUSE_MIDDLE)
            return handled;
        ev->type = TAM_TUI_EVENT_MOUSE;
        ev->key = *key;
        return 1;
    }
    if (t->capture_key && key->type != TAM_KEY_PASTE &&
        key->type != TAM_KEY_PASTE_BEGIN && key->type != TAM_KEY_PASTE_END) {
        t->capture_key = false;
        ev->type = TAM_TUI_EVENT_KEY;
        ev->key = *key;
        return 1;
    }
    if (t->modal != NULL) return tui_modal_key(t, key, ev);
    switch (key->type) {
    case TAM_KEY_PASTE_BEGIN:
    case TAM_KEY_PASTE_END:
        t->pending[0] = '\0';
        if (t->editor_input) {
            ev->type = key->type == TAM_KEY_PASTE_BEGIN
                ? TAM_TUI_EVENT_PASTE_BEGIN : TAM_TUI_EVENT_PASTE_END;
            return 1;
        }
        return 0;
    case TAM_KEY_PASTE:
        ev->type = TAM_TUI_EVENT_PASTE;
        ev->text = key->text;
        ev->len = key->len;
        return 1;
    default:
        return key_event(t, key, ev);
    }
}

void tam_tui_capture_key(tam_tui_t *t)
{
    if (t != NULL) t->capture_key = true;
}

int tam_tui_next(tam_tui_t *t, tam_tui_event_t *ev)
{
    if (t == NULL || ev == NULL) {
        errno = EINVAL;
        return -1;
    }
    tam_key_event_t key;
    int rc;
    for (;;) {
        bool bs = t->ctrl_backspace && !t->keys.in_paste &&
                  t->keys.len > 0 && t->keys.buf[0] == 0x08;
        rc = tam_key_next(&t->keys, &key);
        if (rc != 1) break;
        if (bs && key.type == TAM_KEY_BACKSPACE) key.mods |= TAM_MOD_CTRL;
        if (handle(t, &key, ev) == 1) return 1;
    }
    memset(ev, 0, sizeof(*ev));
    return rc < 0 ? -1 : 0;
}

int tam_tui_timeout(tam_tui_t *t, tam_tui_event_t *ev)
{
    if (t == NULL || ev == NULL) {
        errno = EINVAL;
        return -1;
    }
    tam_key_event_t key;
    if (tam_key_timeout(&t->keys, &key) == 1 && handle(t, &key, ev) == 1)
        return 1;
    return tam_tui_next(t, ev);
}
