# P03: Queued requests (on Fred's word)

- **Status:** not started (deferred until Fred chooses what comes next)
- **Versions:** unassigned; each item lands as an additive `1.x` release
  or in its own experimental archive, so none blocks the 1.0 freeze
- **Roadmap phase:** PH08 (was PH06; Fred moved it after the freeze on
  2026-11-28)

## Goal

Track candidate `libtam` platform, terminal and command-line additions
requested by Tamlinux programs that wait for Fred's direction before
work begins.

## Versions

- **Kitty keyboard protocol in `tam_key`:** CSI u decoding, release
  events, and flags query so Tamlinux terminal programs can receive every
  key cleanly from `tam-last`.
- **tam-pane P6 platform layers.** Not before Tamlinux 0.7.0 (Fred,
  2026-11-25). tam-pane's plan (`tam-pane/plans/P6-own-the-stack.md`)
  gives libtam three separate deliveries, each an experimental archive
  until tam-pane and tam-atom both run on it (`ideas/input-and-wire.md`):
  - **Input and keymaps** (tam-pane 0.5.x):
    - Evdev device discovery and key repeat.
    - A compact keymap format compiled at build time, matching
      xkbcommon's modifier state rules.
    - A reviewable quirks file in `tam_rec` format.
  - **Wayland wire** (tam-pane 0.7.x, `libtam-wire.a` — **0.28.0 scanner done**):
    - Socket, message framing, object ids and fd passing (`libtam-wire.a`
      core landed in `0.27.0`, libc-only, ASan/UBSan + real libwayland
      1.26 interop tests).
    - Protocol scanner (`tools/gen-wire-protocol`) generating checked-in
      `tam_wire_interface` tables from `protocols/wayland.xml` landed in
      `0.28.0` (`test_wire_protocol` + `--check`). Extension protocol XML
      stubs wait for the tam-pane 0.8.x cutover.
    - The socket fd is exposed to `tam_loop` (P05). Seed:
      `tam-atom/src/wl/conn.c`.
    - Decision (Fred, 2026-12-08): `libtam` owns the shared Wayland wire
      as experimental `libtam-wire.a`; `tam-atom` migrates later.
      [P11](P11-low-level-graphics.md) has the slices.
  - **Compositor display mode** (tam-pane 0.7.x): a new layer beside
    `tam_display` with device control, buffer allocation, page flips,
    vblank events, cursor planes, mode setting and hotplug (libtam review
    R2 lists what `tam_display` lacks today).
- **Command-line options (`tam_args`).** One declarative option table
  per command, giving shared error messages, `--` handling and `--help`
  output (`ideas/busybox-and-toybox.md`). Evidence: about 126 hand-written
  `strcmp(argv[i], ...)` comparisons across 12 consumers and one `getopt`
  user. Needs a tam-idol convention for options and help text first,
  because it changes every command's behaviour.
- **Daemon readiness (`tam_notify_ready`).** One call that does what the
  supervisor asked for: the `sd_notify` datagram to `$NOTIFY_SOCKET`
  (systemd, Arch) or a newline to a notification fd (Alpine, Gentoo, Void).
  Libc only (`ideas/systemd-basic.md`, `ideas/skalibs.md`).
- **Console display hardware gates (`docs/display.md`):** Physical
  multi-monitor trial and physical fbcon/VT/desktop handoff requiring
  Fred at the hardware.

## Keyboard actions

Moved to [P10](P10-keyboard-actions.md) on 2026-12-21, with versions.

## Acceptance

Defined per item when Fred authorizes it; every new module must pass
`make test` (ASan/UBSan), P04's Alpine container and OOM harness,
`tests/check-headers.sh`, and `tests/deps.sh`.

## Dependencies

Core additions must keep `libtam.a` libc-only; anything needing external
libraries goes in its own archive. The tam-pane layers are libc and
kernel headers only by design, but still start as separate archives.

## Risks

- Prematurely extracting shared wire/keymap code before `tam-pane` P6
  and `tam-atom` PH09 stabilize their interfaces.
- The input layer's device quirks growing without review; keep them in
  the data file, one line per device, each with the reason.

## Open points

- Which queued item (if any) Fred wants started next.
- Whether `tam_args` should wait for a tam-idol option convention, or
  help define one.
