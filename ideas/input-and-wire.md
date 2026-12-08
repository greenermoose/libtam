# libinput, libxkbcommon, and libwayland

Documentation and design notes (2026-11-28); clones are kept at
`~/Code/libxkbcommon` and `~/Code/wayland` (listed in `ideas/sources`),
but they were not read for this note. Added by the 2026-11-28 review of
the W19 survey because tam-pane's P6 plan (`tam-pane/plans/P6-own-the-stack.md`)
gives libtam three large jobs these libraries do today:

- evdev input with device discovery, compiled keymaps and key repeat (tam-pane 0.5.x)
- a Wayland wire implementation with its own protocol scanner (0.6.x)
- a compositor display mode with page flips and vblank events (0.7.x)

Fred decided on 2026-11-25 that this waits until after Tamlinux 0.7.0.

## What it is

- **libinput:** C, MIT. Turns evdev devices into pointer, keyboard,
  touch and gesture events; the bulk of it is device quirks (`quirks/`
  data files), acceleration profiles, palm and tap handling.
- **libxkbcommon:** C, MIT. Compiles XKB keymap sources into a keymap,
  tracks modifier and group state, and maps key codes to keysyms and
  UTF-8. Also parses compose files.
- **libwayland:** C, MIT. The Wayland wire protocol: socket, message
  framing, object ids, fd passing over `SCM_RIGHTS`, and `wayland-scanner`,
  which turns protocol XML into C stubs.

## Ideas worth taking

- **Quirks as data, not code** (consider, PH08 / P03). libinput keeps
  per-device fixes in text files matched by vendor and product ids.
  tam-pane's P6 plan says to "start with the devices on Fred's machines
  and record the quirks we add"; a small `tam_rec`-format quirks file
  keeps those fixes reviewable.
- **Compile keymaps ahead of time** (consider, PH08 / P03). xkbcommon
  parses XKB sources at run time; tam-pane P6 already chose a compact
  compiled format generated at build time. xkbcommon's state machine
  (`xkb_state_update_key`, latched and locked modifiers) is still the
  behaviour to match.
- **Keep the wire layer fd-transparent** (consider, PH08 / P03).
  libwayland's connection buffers fds alongside bytes; any libtam wire
  module must expose its socket fd to `tam_loop` (P05) and never hide it.
- **Generate protocol stubs from XML with our own scanner** (landed,
  `libtam` 0.28.0 / W48). `tools/gen-wire-protocol` emits checked-in
  `tam_wire_interface` tables from `protocols/wayland.xml`, as with the
  Unicode tables (`ideas/unicode-text.md`).

## Things to avoid

- **Putting any of this in `libtam.a` before it is proven.** Each is a
  large, fast-moving module. Follow the display precedent: a separate
  experimental archive (for example `libtam-input.a`, `libtam-wire.a`)
  outside the 1.0 freeze until tam-pane and tam-atom both run on it.
- **libwayland's dispatch-queue threading model.** Tamlinux programs are
  single-threaded loops.
- **Re-deciding the client side.** tam-atom already holds client wire
  and evdev keymap code (`src/wl/`, `src/keys/`, lifted from tam-last);
  the open question is only where the shared copy lives (P03 open point).

## Where to look

- `tam-pane/plans/P6-own-the-stack.md`
- `tam-atom/arch/libtam-boundary.md` ("Possible moves later")
- `~/Code/libxkbcommon/src/state.c`, `~/Code/wayland/src/connection.c`
- libinput: `quirks/` and its "Device quirks" documentation
