# Compose rules in libtam-keymap

In libtam 0.31.0, on `dev` since 2026-12-19. Callers move one at a time.

A dead acute followed by e and the sequence Compose, apostrophe, e
both produce é. That calculation only needs symbols and a small amount
of caller-owned state. It works without a display, event loop or widget.

## Boundary

`layouts/compose` is the one reviewed rule table.
`tools/gen-compose.lua` compiles it at build time into a private constant
table and rejects duplicate rules and rules that can never complete.
`src/tam_keymap_compose.c` is its own archive member, so clients that
only need keymaps do not link the rules.

`tam_compose_init`, `_reset`, `_active` and `_feed` work on a
`struct tam_compose` that each input context owns. Feed takes a keysym,
including `Multi_key` and dead keys. It reports idle, pending, completed
or cancelled, with a Unicode scalar on completion. A literal apostrophe
is not a dead acute. A keysym that no rule accepts cancels the sequence,
so callers must not feed modifier keys.

Key release, repeat, UTF-8 encoding and insertion belong to the caller.
So does the choice to use or drop the key that cancelled a sequence.
Terminal escape decoding stays separate, in `tam_key`.

## Latin alphabets

Since 0.31.2 the letters of 38 Latin alphabets can be typed with the mark
first. tam-pane needs that order, because a letter after Caps Lock means
regular Caps Lock. `tests/test_gen_compose.lua` lists the alphabets and
checks every letter.

    '  acute         `  grave         ^  circumflex    ~  tilde
    "  diaeresis     <  caron         (  breve         *  ring
    ,  cedilla       ;  comma below   =  double acute  -  macron
    .  dot above     !  dot below     ?  hook above    +  horn

A comma or semicolon under a, e, i, o or u makes an ogonek. A dot turns
i into ı and I into İ. Vietnamese takes the tone first, then the shape:
', ^, e makes ế.

    /s ß   /a æ   /e œ   /o ø   /l ł   /d đ   /h ħ   /t ŧ   /n ŋ   /p þ
    &d ð   &e ə

These follow the X11 Compose file where it has a rule. The breve, /s,
/a, /e, /n, /p and & are ours. Letters outside those alphabets, such as
the Hausa ɓ and the Ewe ɛ, have no rule yet.

## Whole strings and user rules

Since 0.38.0 `tam_compose_text_feed()` returns UTF-8 text of up to 40,000
bytes, from the built-in table and from the caller's rules. It has its own
state, `struct tam_compose_text`; `tam_compose_feed()` and its struct are
unchanged. `libtam-keymap` does not depend on `libtam-actions`:
`tam_actions_compose_load()` in the latter turns loaded actions into rules.

- A user rule follows the Compose key (`compose # #` is Compose, #, #)
  unless it begins with `Multi_key` or a supported dead key.
- The rules stay prefix-free. Two user rules may not clash. A clash with a
  built-in rule needs `replace`, which hides every built-in it clashes with.
- A symbol the matcher could never receive is refused.

## Baseline

`tests/data/compose-sequences.txt` was recorded from the tam-atom 0.5.3
and tam-last 0.3.14 matchers, which agreed on every line. It covers every
rule and every proper prefix, with an invalid key, repeated Compose, a
missing symbol and reset. `make test-keymap` replays it.

# Keyboard action files in libtam-actions

In libtam 0.35.0 (`libtam-actions.a`, P10 KB08), outside the 1.0 freeze.

Every Tamlinux program that reads or writes keyboard actions (`tam-pane`,
`tam-macro`, `tam-input`, `tam-keys`, `tam-clam`, `tam-clif`) shares one
line-oriented file format specified in `tam-idol` `arch/keyboard-actions.md`
(KB07, 1.9.0). `libtam-actions.a` owns parsing, key normalization,
drop-in shadowing, conflict and prefix validation, lookup, and
preservation-first editing without Wayland, UI, Lua, or `libxkbcommon`.

## Boundary

- `include/tam_actions.h` declares the public API; `libtam-actions.a`
  links against `libtam-keymap.a` and `libtam.a` (libc-only).
- `src/tam_actions_key.c` normalizes modifiers (`Meta+Ctrl+Alt+Shift`),
  punctuation, common aliases (`Enter`, `Esc`, `PageUp`, `PageDown`,
  `SysRq`), physical `code:9..255` specs, and keysyms through
  `tam_keysym_from_name()`, providing `tam-macro` key identity parity
  without `libxkbcommon`.
- `src/tam_actions_parse.c` parses bounded files (`<= 1 MiB`, no NUL,
  CRLF normalized), `version`, `action ... end`, literal heredoc blocks,
  `bind`/`unbind` shorthands, template variable checks (`${date}`,
  `${time}`), and forward-compatible `x-<ns>.<key>` / `version 1.<minor>`
  fields.
- `src/tam_actions_check.c` implements `local:`-over-`sys:` basename
  shadowing, lexicographical drop-in ordering, context overlap and
  `replace`/`unbind` checks (reporting `file:line` for both sides of
  conflicts), SHA-256 content digests, and chord, sequence-prefix, and
  substring search lookups.
- `src/tam_actions_write.c` edits or removes one `action <id> ... end`
  block at a time, preserving all untouched bytes and unknown extension
  lines verbatim, and validates before atomic file replacement.
- `tests/data/actions-fixtures/` carries the 25 normative KB07 fixtures
  from `tam-idol` 1.9.0, replayed by `make test-actions` under ASan+UBSan.
