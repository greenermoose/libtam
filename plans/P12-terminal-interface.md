# P12: One terminal interface

- **Status:** `0.44.0` (screen, lists, status line) and `0.45.0` (menus,
  prompts, mouse) built 2026-12-26. Next is `tam-file` on them (NB06). Fred
  approved the look on 2026-12-26.
- **Versions:** `0.44.0` (screen, lists, status line), `0.45.0` (menus,
  prompts, mouse)

## Goal

Every Tamlinux terminal program has the same lists, menus, prompts,
status line, colors and mouse behavior, from one library.

The programs: `tam-file`, `tam-view`, `tam-dump`, `tam-knox`, `tam-grid`,
`tam-edit`, `tam-clif` and a terminal mode for `tam-math`.

## The look

These are mock-ups of `tam-file` at 80 columns.

Browsing. The row under `>` is also shown in reverse video.

```text
 tam-file   /home/sam/Documents
   ..             │   drafts/            │ notes.md
   Desktop/       │ > notes.md           │ 2.1 KiB, changed today
 > Documents/     │ * report.pdf         │
   Downloads/     │ * budget.csv         │ # Meeting notes
   Music/         │   photo.jpg          │
   Pictures/      │                      │ Bring the drawings.
                  │                      │
 2 marked   2/5   sort: name         g Help  q Quit  Ctrl+E Commands   v0.3.0
```

The menu for one row, from a right click or `Ctrl+E`.

```text
 tam-file   /home/sam/Documents
   ..             │   drafts/            │ notes.md
   Desktop/       │ > notes.md ┌─ notes.md ───────────────────┐
 > Documents/     │ * report.p │ Type to narrow: _            │
   Downloads/     │ * budget.c │ > Open                 Enter │
   Music/         │   photo.jp │   Copy                Ctrl+C │
   Pictures/      │            │   Cut                 Ctrl+X │
                  │            │   Mark                     v │
                  │            └──────────────────────────────┘
 2 marked   2/5   sort: name         g Help  q Quit  Ctrl+E Commands   v0.3.0
```

A prompt takes the bottom row. A list being searched stays visible.

```text
 tam-file   /home/sam/Documents
   ..             │ > report.pdf         │ report.pdf
   Desktop/       │                      │ 84 KiB, changed Monday
 > Documents/     │                      │
 Find: rep_                                    1 of 5   Enter Keep  Esc Cancel
```

A question before something is lost, and an error. `No` is the default.

```text
 Delete 2 marked files?                                      [ Yes ]  [> No <]
```

```text
 Cannot open secret.txt: permission denied                          Esc Close
```

With `NO_COLOR` the layout is the same, drawn with reverse, bold and
underline. Where line characters cannot be drawn, `|`, `-` and `+` are
used.

## What the programs do today

From reading the code. Nothing was run.

| Program | Drawing | Prompts and menus | Mouse |
| --- | --- | --- | --- |
| `tam-file` | writes each line, full redraw | ASCII only, no cursor | none |
| `tam-view` | inline pager, no alternate screen | pager prompts | none |
| `tam-dump` | rewrites rows | footer prompt, help overlay | none |
| `tam-knox` | own frame string, panes, tabs | windows, palette, bar | none |
| `tam-grid` | own cell grid, not `tam_tty` | prompt with history, palette | none |
| `tam-edit` | own cell grid, themes | prompt, palette, completion | yes |
| `tam-clif` | boxed panes | two rows: status and hints | none |
| `tam-math` | no terminal mode | | |

Already shared: `tam_tty`, `tam_key` (`tam-grid` uses neither),
`tam_uni`, the pager footer in `tam_pager.h`, and box characters in
`tam_render.h`.

`tam-file` draws its list from the first entry with no scroll offset, so
the cursor leaves the screen in a long folder. The shared list fixes it.

## Decisions in this design

Fred approved the look, and these with it, on 2026-12-26.

### Screen

- One title row: program name, then the location or tabs.
- One bottom row: state on the left, hints and version on the right.
  Prompts, questions and errors take this row. There is no second hint
  row; the help (`g`) holds the rest.
- Panes are divided by one line, not boxed. Boxes are only for menus and
  help.
- The focused pane's current row is reverse video with `>`. In other
  panes it has `>` only. Marked rows have `*`. Color is never the only
  sign.
- When columns run short, side panes close before text is cut. Below
  20 by 5 the program says the window is too small.

### Colors

Programs name a role, never a color: text, dim, title, current, marked,
accent, warning, error, match, border. There are three sets: 256 colors,
the eight colors of the Linux console, and none. `tam-edit` keeps its
syntax colors, and a theme's `statusline` still applies.

### Keys

The `tam-idol` keybinding standard applies. The library adds these for
every list and view:

| Key | Action |
| --- | --- |
| `Up` `Down`, `k` `j` | move one row |
| `PageUp` `PageDown`, `b` `Space` | move one page |
| `Home` `End` | first, last |
| `Enter` | open |
| `Right` `Left` | open or close a branch; else next or previous column |
| `v` | mark or unmark the row |
| `Ctrl+F`, `/`, then `n` `N` | find; next and previous |
| `Tab`, `Shift+Tab` or `Alt+I` | next or previous pane |
| `Alt+1` to `Alt+0`, `Alt+P` `Alt+N` | choose a tab |
| `g`; `Ctrl+G` where `g` is typed text | help, and nothing else |
| `Ctrl+E` | commands |
| `Escape` | close the overlay, prompt or search. Never quits |
| `q`; `Ctrl+Q` where `q` is typed text | leave the view in front; quit from the first one |

Plain letters work only where no text is being typed. In a find, lists
narrow to the matching rows and documents jump to the match. `Alt+[` is
not used, because it begins the terminal's own key codes.

### Mouse

- Every visible control takes a click: rows, tabs, menu entries, hints,
  `Yes` and `No`, buttons.
- A click moves the current row. A click on the current row opens it.
  There is no timed double click.
- A right click opens the row's menu. In a text field it pastes.
- The wheel scrolls what is under the pointer.
- From `0.46.0` a program can ask to follow the pointer (`tam_tui_hover`):
  the row under it becomes the current row, so one click opens it. Only
  `tam-file` asks, for Fred's column design of 2026-12-26.
- There is no middle click. In `tam-balm`, `Shift` keeps the mouse for
  marking screen text. Check `tam-last` in `0.45.0`.
- `tam-view` asks for the mouse only when it fills the screen. A short
  document that returns to the shell leaves the terminal's mouse alone.

### Prompts and questions

- One line editor: cursor movement, word jumps, `Ctrl+A`, copy, cut,
  paste, undo, redo, `Ctrl+K`, history on `Up` and `Down`, completion on
  `Tab`.
- A question takes `y`, `n`, `Enter` for the marked answer, or `Escape`.
  Where data can be lost or mail sent, `No` is marked. Pasted text never
  answers a question.

## The library

A new archive, `libtam-tui.a`, with `include/tam_tui.h`. It needs libc and
`libtam.a`; from `0.45.0` also `libtam-actions.a` and `libtam-keymap.a`.
It stays outside the 1.0 freeze so it can change while programs move to
it. `0.44.0` adds a role the design did not list, for the status line, lets
a program define roles of its own, and reads no keys: a list or view is
moved by calls.

The program keeps its own event loop. It passes input bytes in and takes
events out: an action, an opened row, a finished prompt. The library
starts no timers.

```c
/* 0.44.0: screen, lists and status line */
tam_tui_open, _close, _suspend, _resume, _resize
tam_tui_frame_begin, _frame_end          /* writes only changed cells */
tam_tui_put, _fill, _cursor              /* rectangle and color role */
tam_tui_split, _tabs
tam_tui_list_*   /* rows by callback; columns, marks, tree depth */
tam_tui_view_*   /* lines by callback; scroll, match, spans */
tam_tui_status   /* left, hints, version */
tam_tui_status_format    /* into a buffer, for inline pagers */

/* 0.45.0: menus, prompts and mouse */
tam_tui_actions  /* one table: keys, hints, menus, help, --binds */
tam_tui_feed     /* bytes in, events out */
tam_tui_prompt_*, _confirm, _menu_*, _help, _buttons, _hit
```

Rules for the code:

- All text is made safe as it is drawn: control bytes from a file name or
  a message never reach the terminal. Widths come from `tam_uni`.
- Lists and views hold no copy of the data, so a large file or mailbox
  costs no extra memory.
- A failed allocation returns an error and leaves the screen usable.
- User bindings come from the shared action files, with contexts named
  `<program>.<view>`. Each program says how its old settings carry over.

### As built in 0.45.0

- `tam_tui_feed` takes bytes and `tam_tui_next` gives events. A question
  drops keys that arrive before it is drawn.
- `help` and `commands` open inside the library. A prompt's editing keys
  are fixed; the action files rebind a program's actions only.
- The library fixes a fault in `libtam-actions` that refused a user's
  `replace` when the built-in entries were in one order.
- Mouse marking with `Shift`: `tam-last`'s button handler skips mouse
  reporting while `Shift` is held. Read in its source, not tried by hand.

## What each program needs

| Program | Shared parts | Stays its own |
| --- | --- | --- |
| `tam-file` | tabs, panes, lists, marks, menu, find, questions | scanning, preview |
| `tam-view` | status text, prompts, help, roles | streaming pager, marks, follow |
| `tam-dump` | tabs, lists, status, prompts, help | hex grid, sparkline |
| `tam-knox` | tabs, splits, tree, lists, views, menus, help | graph, diffs |
| `tam-grid` | screen, status, prompt history, menu, help | sheet table, plots |
| `tam-edit` | screen, tabs, splits, prompt, completion, menu | text, syntax |
| `tam-clif` | tabs, panes, lists, views, prompts, questions | threads, compose |
| `tam-math` | field, view (tape), buttons, menu, help | the engine |

Left out: images and pixel graphics, a form widget with several fields
(`tam-clif` composes with one prompt at a time), scroll bars, and dragging
pane borders. Text selection by dragging stays in `tam-edit`.

## Proposed key changes

Each needs a recorded migration note when its program moves.

| Program | Now | Becomes | Why |
| --- | --- | --- | --- |
| `tam-file` | `Ctrl+P` asks for a path | `Ctrl+O` | `Ctrl+P` is Pause |
| `tam-file` | `Ctrl+O` opens the entry | `Enter` only | `Ctrl+O` asks what to open |
| `tam-file` | `Ctrl+S` changes the sort | `s` | `Ctrl+S` is Save |
| `tam-file` | `/` finds, `Ctrl+F` filters | both narrow the list | one meaning |
| `tam-file` | `g g` goes to the first row | `Home`; `g` opens help | one meaning |
| `tam-file` | `G`, `h`, `l` move | `End`, `Left`, `Enter` | not copying Vim |
| `tam-file` | `q` is not bound | `q` quits | decided 2026-12-26 |
| `tam-view` | `Ctrl+C` cancels | `Escape` or `Ctrl+\` | `Ctrl+C` is Copy |
| `tam-grid` | `Space` opens commands | `Ctrl+E`; `Space` pages | one meaning |
| `tam-grid` | `Ctrl+H` opens help | `g`, `Ctrl+G` | `Ctrl+H` is Backspace |
| `tam-grid` | `Ctrl+U` clears a prompt | `Ctrl+K` | `Ctrl+U` is Update |
| `tam-grid` | `Ctrl+W` deletes a word | `Ctrl+Backspace` | reserved key |
| `tam-grid` | `Ctrl+A`, `Ctrl+E` in a prompt | `Home`, `End` | standard |
| `tam-knox` | `g` opens help | kept | one meaning |
| `tam-dump` | `g` goes to an offset | another key | `g` is help |
| `tam-clif` | `g`, `G` go to the first and last message | `Home`, `End` | `g` is help |
| `tam-edit` | `Alt+T` changes tabs | `Alt+P` `Alt+N` as well | one meaning |

This list comes from key tables and a partial reading. The key checker
(NB05) audits every program and completes it.

## Versions

### 0.44.0 (NB03): screen, lists and status line

- Screen, roles, splits, tabs, list, view, status line.
- Checks: tests draw into memory and compare cells at 80 by 24, 40 by 12
  and 20 by 5, in all three color sets and in ASCII. A second frame with
  no change writes nothing. A list of 100000 rows scrolls and keeps the
  current row visible. Hostile names draw as safe text. `make test`
  passes, with sanitizers, on the four distribution targets.

### 0.45.0 (NB04): menus, prompts and mouse

- Actions table, input, prompt, question, menu, help, buttons, hit test.
- Checks: every action runs by key and, where visible, by click, from the
  same table. Paste cannot answer a question. A split or cut key sequence
  decodes as before. A test in a pseudo-terminal resizes, suspends,
  resumes and leaves the terminal as it was. `man` page and examples.

### `tam-file` on it (NB06)

- The mock-ups above, keeping all that `0.2.6` does, plus scrolling.
- Checks: every task by keyboard and every control by mouse in
  `tam-balm` and `tam-last`; every task by keyboard on the console. No
  private list, menu or status code is left.

### 0.58.0: editable terminal surfaces

- Styled document cells can use RGB, palette colors and italics. The
  shared screen still clips and diffs graphemes and applies the terminal's
  color set.
- An editor can handle document mouse events and grouped paste, provide
  its clipboard and completion candidates, and submit typed commands
  from the shared menu. Repeated questions can offer an explicit All.
- Editable programs can layer legacy bindings between shipped and user
  key files while leaving bare letters available for typing.

## Dependencies

`libtam-tui.a` adds no outside dependency. Record it in
`arch/dependencies.md` with `0.44.0`.

## Risks

- `tam-view` and `tam-edit` have working drawing code that the shared
  parts could make worse. They take only the parts that fit, and keep
  their tests.
- Changed keys break habits. Fred sees the list before any program moves.

## Decided by Fred

2026-12-27: `g` always means help. A plain `g` opens it wherever letters
are not typed, and `Ctrl+G` where they are. `q` quits the same way. These
are our own keys, not Vim's, so `g g`, `G`, `h` and `l` are gone. `j` and
`k` stay.

2026-12-26:

- One title row and one bottom row are enough. Try it, and update this
  plan if it is not.
- A click on the current row opens it.
- `q` quits `tam-file`, as long as nothing else there uses the key. Nothing
  does today. In a find, filter or prompt, `q` is typed text.

## Open points

- None.
