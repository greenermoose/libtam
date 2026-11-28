# P03: Queued requests (on Fred's word)

- **Status:** not started (deferred until Fred chooses what comes next)
- **Versions:** 0.19.x+ (unassigned)

## Goal

Track candidate `libtam` platform and terminal additions requested by
Tamlinux programs that wait for Fred's direction before work begins.

## Versions

- **Kitty keyboard protocol in `tam_key`:** CSI u decoding, release
  events, and flags query so Tamlinux terminal programs can receive every
  key cleanly from `tam-last`.
- **Shared Wayland wire and evdev keymaps:** Candidate shared module for
  `tam-pane` (server side, its P6), `tam-atom` (client side, `src/wl/`
  and `src/keys/`, lifted from `tam-last`), and `tam-last` (planned to
  build on `tam-atom`'s layers in `tam-atom` PH09). Not before Tamlinux
  0.7.0 (Fred, 2026-11-25). With `tam-atom` now holding the client copy,
  Fred will decide when `tam-pane` P6 starts whether the shared wire and
  keymap layer stays in `tam-atom` or moves into `libtam`.
- **Console display hardware gates (`docs/display.md`):** Physical
  multi-monitor trial and physical fbcon/VT/desktop handoff requiring
  Fred at the hardware.

## Acceptance

Defined per item when Fred authorizes it; every new module must pass
`make test` (ASan/UBSan), `tests/check-headers.sh`, and `tests/deps.sh`.

## Dependencies

Core additions must keep `libtam.a` libc-only; anything needing external
libraries goes in its own archive.

## Risks

Prematurely extracting shared wire/keymap code before `tam-pane` P6 and
`tam-atom` PH09 stabilize their interfaces.

## Open points

- Which queued item (if any) Fred wants started next.
- Whether the shared Wayland wire and evdev keymap layer belongs in
  `libtam` (shared with `tam-pane`) or stays in `tam-atom` (shared with
  `tam-last` in `tam-atom` PH09).
