# P11: Low-level graphics in libtam

- **Status:** done 2026-12-25. LG01 (`0.41.0`), LG02 (tam-atom `0.6.17`),
  LG03 (`0.42.0`), LG04 (`0.43.0`), LG05 (`0.43.1`, tam-atom `0.6.19`)
  and LG06 (tam-last `0.3.27`) are done, and Fred has tried each on screen.
- **Versions:** 0.41.0 onward. If 1.0.0 comes first, the slices become
  additive 1.x releases.

## Goal

Keep one copy of the low-level graphics code that `tam-atom`, `tam-last` and
`tam-balm` need. Today most of it exists two or three times.

## Decision

Fred, 2026-12-25: "yes, put the low-level code in libtam and update P09".

- **libtam** has the Wayland wire, TrueType and filling, and keymaps.
- **tam-atom** has windows, text layout, themes and widgets.
- The code goes in optional archives. `libtam.a` does not change, so the 1.0
  freeze does not wait for this plan.

This replaces the older rule that no pixel or font code belongs here, and
settles the open point in tam-atom's P09.

## Slices

### LG01: One font archive (0.41.0)

- **Status:** done 2026-12-25, [W76](../work/W76-font-archive)
- **Do:** Make `libtam-font.a` from the TrueType and filling code in
  `libtam-vte.a` and `tam-atom`. Keep tam-atom's kerning and polygon filling.
- **Check:** make test. tam-atom, tam-last and tam-balm build against it.

### LG02: tam-atom uses libtam-font

- **Status:** done 2026-12-25, in tam-atom 0.6.17
- **Needs:** LG01
- **Do:** Delete tam-atom's `ttf.c`, `kern.c`, `raster.c` and their headers.
- **Check:** tam-atom's tests pass with the same pixels.

### LG03: One key map (0.42.0)

- **Status:** done 2026-12-25, [W77](../work/W77-keyboard-state)
- **Do:** Move the key state and layout lookup that `libtam-vte.a` and
  tam-atom share into `libtam-keymap.a` as `tam_kbd`. Read the layouts from
  the tables already there. The xterm and kitty encoders stay in
  `libtam-vte.a`. The old `tam_vte_` and `atom_` names stay as aliases until
  their programs change over.
- **Check:** Compare every key, layout and modifier state before and after.

### LG04: Wire tables and client tests (0.43.0)

- **Status:** done 2026-12-25, [W78](../work/W78-wire-client)
- **Do:** Generate tables for the protocols tam-atom speaks and libtam-wire
  lacks: cursor-shape, primary-selection, text-input, layer-shell and
  keyboard-shortcuts-inhibit. Cursor-shape needs tablet-v2 as well.
- **Left:** tam-pane has generated copies of these six and can drop them.
- **Check:** Client tests for who closes a received descriptor, for reuse of
  an object id after `delete_id`, and for buffer release.

### LG05: tam-atom uses libtam-wire (0.43.1)

- **Status:** done 2026-12-25 in tam-atom 0.6.19 (its W53) and here in
  [W79](../work/W79-wire-hangup). Fred tried it in tam-keys the same day:
  "works well".
- **Needs:** LG04
- **Do:** Replace tam-atom's `conn.c` and `proto.c`. Windows and shared-memory
  buffers stay in tam-atom.
- **Check:** tam-atom's tests, its headless check, and a trial by Fred.

### LG06: tam-last has no copies

- **Status:** done 2026-12-25 in tam-last 0.3.27 (its W46), with tam-atom
  0.6.20 and tam-bud 0.107.1. Fred tried it the same day: "works well".
- **Needs:** LG03, LG05
- **Do:** Remove tam-last's `conn.c`, `proto.c`, `shm.c` and `window.c`.
- **Check:** tam-last's tests and a trial by Fred.

## Risks

- **The wire port is a rewrite, not a rename.** `libtam-wire.a` sends typed
  arguments through tables; the copies write words by hand. Port one program
  at a time and keep its old version installable.
- **Font structs are public.** Programs are linked statically and rebuilt with
  libtam, so a field can still be added before 1.0.

## Open points

- Settled in LG06: tam-last takes its window code from tam-atom. Nine tenths
  of its own was the same.
