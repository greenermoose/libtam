# tam-atom: How the Widget Toolkit Changes the Game for libtam

Read from `tam-atom` source and architecture docs (`README`,
`ROADMAP.md`, `arch/libtam-boundary.md`, `arch/layers.md`,
`arch/dependencies.md`, `plans/P08-fred-apps.md`, `plans/P09-one-stack.md`)
on 2026-11-28.

## What it is

- **Language:** C17, depending only on `libc`, `libm`, and `libtam.a`.
- **License:** GPLv3.
- **Size:** ~8k lines at 0.1.0, growing cleanly across `loop`, `draw`,
  `font`, `theme`, `keys`, `wl`, and `ui` layers.
- **Scope:** Tamlinux's native Wayland widget toolkit, replacing EFL,
  GTK, Qt, and Quickshell for `tam-keys`, the nine `fred.*` desktop
  apps, and eventually sharing lower layers with `tam-last`.

## How tam-atom changes the game for libtam

Before `tam-atom`, `libtam` served mostly CLI commands, TUI tools
(`tam-edit`, `tam-view`, `tam-knox`, `tam-clam`), system probes, and
small daemons. GUI applications pulled in EFL, Qt/Quickshell, or GLib
for their event loops, JSON parsing, timers, containers, and file
watching.

With `tam-atom`, **GUI applications are now pure C17 programs linking
only `libc`, `libm`, `libtam.a`, and `libatom.a`.** That changes
`libtam`'s role in five concrete ways:

1. **One non-graphical foundation for the entire desktop.**
   `tam-atom/arch/libtam-boundary.md` states the rule cleanly:
   *anything a command-line program could want goes in `libtam`;
   anything about pixels, fonts, windows, or widgets goes in
   `tam-atom`.* Every missing non-graphical primitive in `libtam` now
   forces `tam-atom`, `tam-keys`, or each of the nine `fred.*` apps to
   reinvent it.
2. **A shared event loop (`atom_loop` -> `tam_loop`) is now urgent.**
   `tam-atom` already built a ~200-line `poll()` loop with fd watches,
   monotonic timers, and deferred/idle jobs (`src/loop/`). It uses
   nothing graphical. Promoting that design into `libtam` (P05) and
   adding `signalfd` signal watchers, `pidfd` child-exit watchers, and
   `inotify` file watchers gives `tam-atom`, `tam-clam`, `tam-pane`,
   `tam-last`, and every daemon one zero-idle-CPU loop.
3. **Structured data, arenas, and containers are no longer optional.**
   The nine `fred.*` apps (`fred.weather`, `fred.tides`, `fred.agents`,
   `fred.clock`, `fred.keyboard`, `fred.sysinfo`, `fred.monitor`,
   `fred.workspaces`, `fred.tamversion`) plus `tam-keys` and `tam-atom` themes need:
   - **Bounded JSON reading (`tam_json`):** `libtam` already writes JSON
     (`tam_str_cat_json*`), but weather/tide/agent/IPC consumers need a
     bounded, libc-only JSON reader/tokenizer (P06).
   - **Compact containers & arenas (`tam_arena`, `tam_slice`, `tam_vec`,
     `tam_map`):** Replaces ad-hoc dynamic arrays, linear scans, and
     fragile cleanup ladders in both GUI apps and CLI tools (P06).
   - **Strict parsing & time/calendar helpers (`tam_parse_*`,
     `tam_time`):** Locale-independent number/boolean parsing for INI,
     sysfs, JSON, and themes (P04), plus ISO-8601 and civil calendar
     math for `fred.clock`, `fred.tides`, and `tam-atom`'s calendar
     widget (P06).
   - **File watching (`tam_watch` over `inotify`):** Needed for live
     theme/config reload in `tam-atom` PH07 and config-watching daemons
     (P05).
4. **The Wayland wire & evdev keymaps boundary has shifted.**
   Previously, `libtam` P3 queued a shared Wayland wire and evdev
   keymaps module for `tam-pane` (server) and `tam-last` (client). Now
   `tam-atom` has already lifted `tam-last`'s `src/wl/` and `src/keys/`,
   and `tam-atom` PH09 plans to put `tam-last` onto `tam-atom`'s layers.
   That leaves a clean architectural decision for Fred when `tam-pane`
   P6 starts: keep client Wayland/keymaps in `tam-atom` (with `tam-last`
   linking `libatom.a`), or extract a shared wire/keymap archive into
   `libtam` for `tam-pane`, `tam-atom`, and `tam-last` together.
5. **Cross-libc portability (Arch glibc + Void glibc/musl + Alpine musl)
   now underpins the whole GUI stack.**
   `tam-atom` explicitly targets both glibc and musl (`-D_XOPEN_SOURCE=700`
   in `tam-atom/arch/dependencies.md`). Every portability and safety
   guarantee `libtam` provides in P04 directly protects every GUI app
   built on `tam-atom`.

## Ideas worth taking

- **The `atom_loop` design: `poll()`, monotonic timers, deferred jobs**
  (adopt, P05). ~200 lines, zero idle CPU, deferred/idle jobs run once
  before sleeping, and explicit loop handles (no global singleton).
  Two parts do not carry over unchanged (2026-11-28 review, read from
  `tam-atom/include/atom/loop.h`): the tables are fixed at 32 fds, 32
  timers and 32 jobs inside `struct atom_loop`, so a full table fails a
  watch; and the struct is public, so callers can see and depend on its
  layout. `tam_loop` keeps the API shape but grows its tables and keeps
  the struct opaque, so `tam-atom` moves over by renaming calls.
- **Strict layer boundary and static-archive dead-code stripping**
  (adopt, principle). Keeping `libtam.a` as small, independent `.c`
  files means CLI tools never pay for `tam_json`, `tam_loop`, or
  `tam_time` unless they call them.
- **Dependency ledger (`arch/dependencies.md`) and `deps.sh` check**
  (adopt, P04). Verifying with `readelf -d` that core test binaries
  need only `libc` (and `libm` where expected) prevents accidental
  dependency creep.
- **Explicit `PHxx` / `Pxx` roadmap and 1.0 API freeze discipline**
  (adopt, P07). Aligning `libtam` 1.0 with `tam-atom` 1.0 gives
  Tamlinux a frozen, documented C17 base stack.

## Things to avoid

- **Pulling graphical concerns into `libtam`.** Pixels, damage lists,
  TrueType rasterization, themes, and widgets stay in `tam-atom`.
  (Changed 2026-12-25: Fred moved TrueType and filling here, plan P11.)
- **Breaking `tam-atom` or existing CLI callers during promotion.**
  When `tam_loop` lands in `libtam` (P05), `tam-atom` can migrate its
  `src/loop/` onto `tam_loop` cleanly in its own slice without forcing
  a flag-day rewrite.
- **Prematurely moving `src/wl/` or `src/keys/` before `tam-pane` P6.**
  Keep the Wayland wire and evdev keymap decision deferred in P03 until
  both server and client interfaces stabilize.

## Where to look

- `tam-atom/arch/libtam-boundary.md`
- `tam-atom/arch/layers.md` and `tam-atom/src/loop/`
- `tam-atom/arch/dependencies.md` and `tam-atom/tests/deps.sh`
- `tam-atom/plans/P08-fred-apps.md` and `tam-atom/plans/P09-one-stack.md`
