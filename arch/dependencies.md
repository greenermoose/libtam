# libtam Dependencies

All `libtam` libraries are installed as static archives (`.a`). Programs link
only the archives and object files they use.

## Runtime and link dependencies by archive

| Archive | Stability | Runtime / link dependencies | Build-time headers |
| --- | --- | --- | --- |
| `libtam.a` | Default (freezes at 1.0) | `libc` only (glibc or musl) | C17 compiler, Linux UAPI headers (`linux/fs.h`, `sys/syscall.h`) |
| `libtam-render.a` | Default (freezes at 1.0) | `libtam.a`, `libtam-actions.a`, `libtam-keymap.a` (`libc` only) | Same as `libtam.a` |
| `libtam-portal.a` | Default (freezes at 1.0) | `libtam.a`, `libdbus-1` (`dbus-1`) | `pkg-config`, `dbus-1` headers |
| `libtam-dbus.a` | Default, optional (not frozen at 1.0) | `libtam.a`, `libdbus-1` (`dbus-1`) | `pkg-config`, `dbus-1` headers |
| `libtam-display.a` | Experimental (optional) | `libtam.a` (`libc` only) | Linux kernel `<drm/...>` UAPI headers (no `libdrm`) |
| `libtam-display-session.a` | Experimental (optional) | `libtam-display.a`, `libsystemd` or `libelogind` | `pkg-config`, `libsystemd` or `libelogind` headers |
| `libtam-kms.a` | Experimental (optional) | `libc` only (glibc or musl) | Linux kernel `<drm/...>` and `<linux/netlink.h>` UAPI headers (no `libdrm`) |
| `libtam-keymap.a` | Experimental (optional) | `libc` only (glibc or musl) | C17 compiler; build-time `tools/gen-compose.lua` compiles `layouts/compose` |
| `libtam-font.a` | Experimental (installed by default, not frozen at 1.0) | `libc`, `libm` (part of the C library) | C17 compiler |
| `libtam-vte.a` | Experimental (installed by default, not frozen at 1.0) | `libtam.a`, `libtam-keymap.a`, `libm` (part of the C library) | C17 compiler |
| `libtam-tui.a` | Experimental (installed by default, not frozen at 1.0) | `libtam.a` (`libc` only) | C17 compiler |
| `libtam-session.a` | Experimental (optional) | `libc` only (glibc or musl) | C17 compiler (direct logind D-Bus wire client; no `libdbus-1`/`libsystemd`) |
| `libtam-wire.a` | Experimental (optional) | `libc` only (glibc or musl) | C17 compiler; build-time `tools/gen-wire-protocol` (libc-only) regenerates checked-in tables from `protocols/*.xml` (`make wire-tables`) |
| `lua/tam/*.lua` | Shared Lua 5.5 library (not frozen at 1.0) | Lua 5.5 (`lua` or `tam-moon`) with `ffi`/`bit` | Installed to `$(PREFIX)/share/tamlinux/lua/tam/` via `make install-lua` |

Core and render dependency discipline is enforced automatically by
`tests/check-source.lua deps` in `make test`, which runs `readelf -d` on every core and
render test binary and fails if any shared library outside `libc` (plus
dynamic linker and active sanitizer runtimes) appears in `NEEDED`.

## Build tools

- C17 compiler (`gcc` or `clang`; GCC 15+ defaults to `gnu23`, so headers are
  verified under both `-std=c17` and `-std=c23`).
- `make`, `ar`, `install`, `pkg-config`, POSIX `/bin/sh`, `lua` (`LUA ?= lua`,
  Lua 5.5 with `ffi`/`bit` modules, or `tam-moon`).
- `readelf` (from `binutils`), used by `tests/check-source.lua deps`.

## Test-only dependencies

- **Rootless Podman (`extra/podman`)** and digest-pinned container images for
  cross-distro builds (`make test-musl`, `make test-void-glibc`,
  `make test-void-musl`, `make test-distros`). Never runs under Docker or as
  root. Not required for plain `make test`.
  - Alpine 3.23 (`tests/musl/`): `build-base`, `linux-headers`,
    `fortify-headers`, `dbus-dev`, `pkgconf`, plus `tam-moon` built from
    `TAM_MOON_DIR` (`../tam-moon` by default) to run `make all test-c`.
  - Void glibc (`tests/void-glibc/`) and Void musl (`tests/void-musl/`):
    `gcc`, `make`, `binutils`, `pkgconf`, `dbus-devel`, `linux-headers`, `tar`,
    plus `tam-moon` built from `TAM_MOON_DIR` to run `make all test-c`.
- **`gcov` (from `gcc`) and `lua`** for `make coverage` branch-coverage
  reports (`tools/coverage-report.lua`). Not required for plain `make test`.
- **AFL++ (`extra/afl++`, optional)** for manual fuzzing against
  `tests/fuzz.c --target=<ini|rec|key|b64|parse|uni|json|time|jtree|link|md|html|mmd> @@` using
  `tests/fuzz-corpus/`. Not required for `make test`.
- **`wayland-client` and `wayland-server` (optional, test-only)** for
  `make test-wire-interop` (`tests/test_wire_interop.c`), which verifies
  wire interoperability against real libwayland. Skipped if `pkg-config`
  cannot find them; `libtam-wire.a` itself links `libc` only.
- **Pinned `protocols/wayland.xml`** is the input to
  `tools/gen-wire-protocol`; `make check-wire-protocol` fails if the
  checked-in `src/tam_wire_protocol_gen.c` /
  `include/tam_wire_protocol.h` drift from a fresh generation.
