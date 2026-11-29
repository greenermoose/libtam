# libtam Dependencies

All `libtam` libraries are installed as static archives (`.a`). Programs link
only the archives and object files they use.

## Runtime and link dependencies by archive

| Archive | Stability | Runtime / link dependencies | Build-time headers |
| --- | --- | --- | --- |
| `libtam.a` | Default (freezes at 1.0) | `libc` only (glibc or musl) | C17 compiler, Linux UAPI headers (`linux/fs.h`, `sys/syscall.h`) |
| `libtam-render.a` | Default (freezes at 1.0) | `libtam.a` (`libc` only) | Same as `libtam.a` |
| `libtam-portal.a` | Default (freezes at 1.0) | `libtam.a`, `libdbus-1` (`dbus-1`) | `pkg-config`, `dbus-1` headers |
| `libtam-display.a` | Experimental (optional) | `libtam.a` (`libc`), `libdrm` ioctl structs only | `pkg-config`, `libdrm` headers |
| `libtam-display-session.a` | Experimental (optional) | `libtam-display.a`, `libsystemd` | `pkg-config`, `libdrm`, `libsystemd` headers |

Core and render dependency discipline is enforced automatically by
`tests/deps.sh` in `make test`, which runs `readelf -d` on every core and
render test binary and fails if any shared library outside `libc` (plus
dynamic linker and active sanitizer runtimes) appears in `NEEDED`.

## Build tools

- C17 compiler (`gcc` or `clang`; GCC 15+ defaults to `gnu23`, so headers are
  verified under both `-std=c17` and `-std=c23`).
- `make`, `ar`, `install`, `pkg-config`, POSIX `/bin/sh`.
- `readelf` (from `binutils`), used by `tests/deps.sh`.

## Test-only dependencies

- **Rootless Podman (`extra/podman`)** and the digest-pinned **Alpine 3.23**
  container image (`tests/musl/Containerfile`, `tests/musl/README`) for
  `make test-musl`. Never runs under Docker or as root. Not required for
  plain `make test`.
  - Inside the Alpine container: `build-base`, `linux-headers`,
    `fortify-headers`, `dbus-dev`, `pkgconf`.
- **AFL++ (`extra/afl++`, optional)** for manual fuzzing against
  `tests/fuzz.c --target=<ini|rec|key|b64|parse> @@` using `tests/fuzz-corpus/`.
  Not required for `make test`.
