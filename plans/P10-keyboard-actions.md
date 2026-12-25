# P10: Keyboard actions, keymap reading and text expansion

- **Status:** done 2026-12-24. KB16 (`0.34.0`), KB08 (`0.35.0`), KB17
  (`0.38.0`) and KB21 (`0.39.0`) are done.
- **Versions:** 0.34.0 to 0.39.0. If 1.0.0 comes first, the same slices
  become additive 1.x releases.

`0.39.1` fixes the KB08 writer: comments inside an edited action block are
kept ([W74](../work/W74-writer-comments)).

## Goal

Give every program one parser, checker and writer for keyboard actions,
one reader for our own keymaps, and whole-string Compose results.

## Design

- Actions live in a new `libtam-actions.a`. Keymaps and Compose stay in
  `libtam-keymap.a`. Both are outside the 1.0 freeze, so this work does
  not delay it.
- Data is bounded, literal and never run. No Wayland, UI or Lua.
- Callers own reload, focus and delivery. The library owns meaning.
- Key names come from `tam_keysym_from_name`; terminal events keep using
  `tam_key_name_parse`. Physical codes stay separate.

## Slices

One prompt does one slice. Take the first `todo` slice whose needs are done.
The [slice
order](https://github.com/greenermoose/tamlinux/blob/dev/plans/P40-keyboard-actions.md#slice-order)
covers the other repositories. If other work has taken a version, use the
next free one and keep the KB number.

### KB08 — Parse, check and write action files (0.35.0)

- **Status:** done 2026-12-24, 0.35.0
- **Who:** agent
- **Needs:** KB07
- **Claim:** include/tam_actions.h, src/tam_actions*.c, tests/, man/man3/,
  Makefile, arch/keyboard-input.md
- **Do:** Build a separate libtam-actions.a, outside the 1.0 freeze. Parse
  bounded input, normalize keys through libtam-keymap, find conflicts and
  ambiguous prefixes, and report file and line for both sides. Look up by
  chord, by sequence prefix and by search. The writer changes one entry and
  keeps comments, order and unknown newer fields. No Wayland, UI or Lua.
- **Check:** make test, make test-keymap, a test target for the new archive
  under ASan and UBSan, and make check-man.
- **Done when:** Every KB07 fixture gives the expected result. Editing one
  entry leaves all other bytes unchanged. Every key name that tam-macro
  accepts or refuses today gives the same answer without libxkbcommon.

### KB16 — Read back the keymaps we write (0.34.0)

- **Status:** done 2026-12-24, 0.34.0
- **Who:** agent
- **Needs:** none
- **Claim:** include/tam_keymap.h, src/tam_keymap_xkb.c, tests/,
  man/man3/tam_keymap.3
- **Do:** Recover layouts, variants and options from text written by
  tam_keymap_to_xkb_v1. Compile them, write the text again and accept only
  an exact match. Bound the size and treat the text as hostile. This is step
  1 of Tamlinux P39.
- **Check:** make test-keymap under ASan and UBSan, with truncated,
  oversized and foreign keymaps.
- **Done when:** Every built-in layout, pair and option survives the round
  trip. Anything else is refused with no change to the caller's map.

### KB17 — Let Compose produce whole strings (0.38.0)

- **Status:** done 2026-12-24, 0.38.0
- **Who:** agent
- **Needs:** KB08
- **Claim:** include/tam_keymap.h, src/tam_keymap_compose.c,
  include/tam_actions.h, src/, tests/, man/man3/tam_compose.3
- **Do:** Add a call that returns a bounded UTF-8 string and accepts user
  sequences from the actions file. Keep the one-character call. Refuse a
  user sequence that is a prefix of another, or extends one, unless it
  explicitly replaces the built-in rule.
- **Check:** make test-keymap. Replay tests/data/compose-sequences.txt
  through both calls.
- **Done when:** Both calls agree on every recorded sequence and prefix. A
  family emoji comes out whole. Two contexts typed in turn do not mix.

### KB21 — Match typed tokens and expand templates (0.39.0)

- **Status:** done 2026-12-24, 0.39.0
- **Who:** agent
- **Needs:** KB08
- **Claim:** include/tam_actions.h, src/tam_actions*.c, tests/, man/man3/
- **Do:** Given text before the cursor, report a whole-token match and the
  exact bytes to replace. Parse templates with default, mirrored and choice
  fields, a final cursor and D328's closed variable list. Start with date
  and time; clipboard and selection wait for Fred. Text is never run.
- **Check:** The libtam-actions test target under ASan and UBSan, with
  Unicode boundaries and hostile input.
- **Done when:** Tokens match only at word boundaries. Unknown variables,
  bad fields and overlong results fail with file and line. The clock is
  passed in, so tests repeat exactly.
- **Settled here:** a token follows a space or ASCII punctuation; `${`
  has no escape; identical repeated definitions mirror (the KB07 example
  has one) and differing ones are refused; limits are field numbers 1 to
  99, 64 occurrences and 32 choices. Bad fields use the `syntax-error`
  code. See `man/man3/tam_actions.3`.

## Acceptance

Each slice also passes `make test`, `tests/check-headers.sh` and
`tests/deps.sh`. Run `make test-distros` before a consumer pins it.

## Dependencies

None beyond libc.

## Risks

- The writer could damage a hand-edited file. It changes one entry and
  must leave all other bytes alone.

## Open points

None. File syntax is settled in tam-idol KB07.
