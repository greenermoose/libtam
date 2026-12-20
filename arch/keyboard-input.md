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

## Baseline

`tests/data/compose-sequences.txt` was recorded from the tam-atom 0.5.3
and tam-last 0.3.14 matchers, which agreed on every line. It covers every
rule and every proper prefix, with an invalid key, repeated Compose, a
missing symbol and reset. `make test-keymap` replays it.
