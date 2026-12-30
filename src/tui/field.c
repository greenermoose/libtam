/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The one-line editor of a prompt: cursor, words, selection, clipboard, undo. */
#include "internal.h"

#include <stdlib.h>
#include <string.h>

static size_t next_at(const tui_field_t *f, size_t at)
{
    if (at >= f->len) return f->len;
    size_t n = tam_uni_grapheme_next(f->text + at, f->len - at);
    return at + (n != 0 ? n : 1);
}

static size_t prev_at(const tui_field_t *f, size_t at)
{
    size_t from = 0;
    while (from < at) {
        size_t next = next_at(f, from);
        if (next >= at) break;
        from = next;
    }
    return from;
}

/* Letters, digits and anything beyond ASCII. */
static bool word_byte(char c)
{
    unsigned char b = (unsigned char)c;
    return b >= 0x80 || (b >= '0' && b <= '9') || (b >= 'a' && b <= 'z') ||
           (b >= 'A' && b <= 'Z');
}

static size_t word_left(const tui_field_t *f, size_t at)
{
    while (at > 0 && !word_byte(f->text[at - 1])) at--;
    while (at > 0 && word_byte(f->text[at - 1])) at--;
    return at;
}

static size_t word_right(const tui_field_t *f, size_t at)
{
    while (at < f->len && !word_byte(f->text[at])) at++;
    while (at < f->len && word_byte(f->text[at])) at++;
    return at;
}

/* ---- Undo ------------------------------------------------------------- */

static void stack_clear(tui_snap_t *stack, int *n)
{
    while (*n > 0) free(stack[--*n].text);
}

/* Remember the line. The oldest goes when the stack is full; with no memory
 * the change simply cannot be undone. */
static void stack_push(tui_snap_t *stack, int *n, const tui_field_t *f)
{
    char *text = malloc(f->len + 1);
    if (text == NULL) return;
    memcpy(text, f->text, f->len + 1);
    if (*n == TUI_UNDO) {
        free(stack[0].text);
        memmove(stack, stack + 1, (TUI_UNDO - 1) * sizeof(*stack));
        --*n;
    }
    stack[(*n)++] = (tui_snap_t){text, f->len, f->cur};
}

static bool stack_pop(tui_snap_t *from, int *nfrom, tui_snap_t *to, int *nto,
                      tui_field_t *f)
{
    if (*nfrom == 0) return false;
    stack_push(to, nto, f);
    tui_snap_t s = from[--*nfrom];
    memcpy(f->text, s.text, s.len + 1);
    f->len = s.len;
    f->cur = f->anchor = s.cur;
    free(s.text);
    return true;
}

void tui_field_mark_undo(tui_field_t *f)
{
    stack_push(f->undo, &f->nundo, f);
    stack_clear(f->redo, &f->nredo);
}

/* ---- Changing --------------------------------------------------------- */

static void cut_range(tui_field_t *f, size_t from, size_t to)
{
    memmove(f->text + from, f->text + to, f->len - to + 1);
    f->len -= to - from;
    f->cur = f->anchor = from;
}

static bool delete_selection(tui_field_t *f)
{
    if (f->cur == f->anchor) return false;
    size_t from = f->cur < f->anchor ? f->cur : f->anchor;
    size_t to = f->cur < f->anchor ? f->anchor : f->cur;
    cut_range(f, from, to);
    return true;
}

void tui_field_insert(tui_field_t *f, const char *s, size_t len)
{
    delete_selection(f);
    size_t limit = f->limit != 0 ? f->limit : TAM_TUI_PROMPT_MAX;
    size_t room = limit - f->len;
    if (len > room) { /* never half a character */
        len = room;
        while (len > 0 && ((unsigned char)s[len] & 0xC0) == 0x80) len--;
    }
    memmove(f->text + f->cur + len, f->text + f->cur, f->len - f->cur + 1);
    for (size_t i = 0; i < len; i++) {
        unsigned char c = (unsigned char)s[i];
        f->text[f->cur + i] = c < 0x20 || c == 0x7F ? ' ' : s[i];
    }
    f->len += len;
    f->cur += len;
    f->anchor = f->cur;
}

void tui_field_set(tui_field_t *f, const char *s)
{
    f->len = f->cur = f->anchor = 0;
    f->text[0] = '\0';
    if (s != NULL) tui_field_insert(f, s, strlen(s));
}

void tui_field_free(tui_field_t *f)
{
    stack_clear(f->undo, &f->nundo);
    stack_clear(f->redo, &f->nredo);
}

/* Put the selection, or the whole line, on the clipboard. */
static void copy(const tui_field_t *f, tui_text_t *clipboard)
{
    size_t from = f->cur < f->anchor ? f->cur : f->anchor;
    size_t to = f->cur < f->anchor ? f->anchor : f->cur;
    if (from == to) from = 0, to = f->len;
    char *data = malloc(to - from + 1);
    if (data == NULL) return;
    memcpy(data, f->text + from, to - from);
    data[to - from] = '\0';
    free(clipboard->data);
    clipboard->data = data;
    clipboard->len = to - from;
}

static int move(tui_field_t *f, size_t to, bool extend)
{
    f->cur = to;
    if (!extend) f->anchor = to;
    return TUI_FIELD_MOVED;
}

int tui_field_paste(tui_field_t *f, const tui_text_t *clipboard)
{
    if (clipboard->len == 0) return TUI_FIELD_SAME;
    tui_field_mark_undo(f);
    tui_field_insert(f, clipboard->data, clipboard->len);
    return TUI_FIELD_CHANGED;
}

static int erase(tui_field_t *f, size_t to)
{
    if (f->cur == f->anchor && to == f->cur) return TUI_FIELD_SAME;
    tui_field_mark_undo(f);
    if (!delete_selection(f)) {
        if (to < f->cur) cut_range(f, to, f->cur);
        else cut_range(f, f->cur, to);
    }
    return TUI_FIELD_CHANGED;
}

int tui_field_key(tui_field_t *f, const tam_key_event_t *key,
                  tui_text_t *clipboard)
{
    bool shift = (key->mods & TAM_MOD_SHIFT) != 0;
    bool ctrl = (key->mods & TAM_MOD_CTRL) != 0;
    bool alt = (key->mods & TAM_MOD_ALT) != 0;
    bool word = ctrl || alt;
    switch (key->type) {
    case TAM_KEY_LEFT:
        return move(f, ctrl ? word_left(f, f->cur) : prev_at(f, f->cur), shift);
    case TAM_KEY_RIGHT:
        return move(f, ctrl ? word_right(f, f->cur) : next_at(f, f->cur),
                    shift);
    case TAM_KEY_HOME:
        return move(f, 0, shift);
    case TAM_KEY_END:
        return move(f, f->len, shift);
    case TAM_KEY_BACKSPACE:
        return erase(f, word ? word_left(f, f->cur) : prev_at(f, f->cur));
    case TAM_KEY_DELETE:
        return erase(f, word ? word_right(f, f->cur) : next_at(f, f->cur));
    case TAM_KEY_CHAR:
        break;
    default:
        return TUI_FIELD_SAME;
    }

    uint32_t cp = key->codepoint;
    if (!ctrl && !alt) {
        char utf8[4];
        size_t n = tam_utf8_encode(cp, utf8);
        if (n == 0 || cp < 0x20) return TUI_FIELD_SAME;
        /* One undo step for a run of typing, a new one at each word. */
        if (!f->typing || cp == ' ' || f->cur != f->anchor)
            tui_field_mark_undo(f);
        tui_field_insert(f, utf8, n);
        return TUI_FIELD_TYPED;
    }
    if (alt && !ctrl) { /* the console's word moves */
        if (cp == ',') return move(f, word_left(f, f->cur), false);
        if (cp == '.') return move(f, word_right(f, f->cur), false);
        return TUI_FIELD_SAME;
    }
    switch (cp) {
    case 'a':
        f->anchor = 0;
        f->cur = f->len;
        return TUI_FIELD_MOVED;
    case 'c':
        copy(f, clipboard);
        return TUI_FIELD_COPIED;
    case 'x':
        copy(f, clipboard);
        if (f->len == 0) return TUI_FIELD_SAME;
        tui_field_mark_undo(f);
        if (!delete_selection(f)) cut_range(f, 0, f->len);
        return TUI_FIELD_CUT;
    case 'v':
        return tui_field_paste(f, clipboard);
    case 'z':
        return stack_pop(f->undo, &f->nundo, f->redo, &f->nredo, f)
                   ? TUI_FIELD_CHANGED : TUI_FIELD_SAME;
    case 'y':
        return stack_pop(f->redo, &f->nredo, f->undo, &f->nundo, f)
                   ? TUI_FIELD_CHANGED : TUI_FIELD_SAME;
    case 'k':
        if (f->len == 0) return TUI_FIELD_SAME;
        tui_field_mark_undo(f);
        cut_range(f, 0, f->len);
        return TUI_FIELD_CHANGED;
    default:
        return TUI_FIELD_SAME;
    }
}
