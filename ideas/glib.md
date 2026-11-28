# GLib

Evaluated from GLib 2.x upstream documentation and known design
(2026-11-28). Starter/documentation notes. GLib is the explicit
anti-bloat foil named in `libtam/README`.

## What it is

- **Language:** C.
- **License:** LGPLv2.1+.
- **Size:** ~350k+ lines across `libglib`, `libgobject`, `libgio`, and
  `libgmodule`, plus transitive dependencies (`libffi`, `pcre2`, `zlib`,
  `libmount`, `libselinux`).
- **Scope:** General-purpose C utility library, runtime object/type
  system (`GObject`), virtual filesystem and D-Bus/networking (`GIO`),
  and main loop (`GMainContext`).

## Ideas worth taking

- **Explicit, reusable core data types (`GString`, `GBytes`,
  `GHashTable`, `GArray`)** (adopt concept, P06). GLib proved that C
  programs—especially GUI apps—constantly need four things beyond libc:
  a dynamic string (`tam_str`), an immutable byte/string slice
  (`tam_slice`), a dynamic array (`tam_vec`), and a hash table
  (`tam_map`). Providing small, libc-only versions removes the main
  reason C apps reach for GLib.
- **Source-driven `GMainContext` poll integration** (adopt concept,
  P05). Expressing timers, fds, and idle callbacks as uniform event
  sources that sleep in `poll()` until ready is clean and keeps idle
  CPU at zero.
- **Structured error propagation (`GError` concept)** (already adapted
  as `errno` + optional error structs like `tam_rec_error_t` and
  `tam_exec_result_t.error`). Keep `errno` for OS/simple calls and
  stack-allocated error structs for parsers (`tam_rec`, `tam_json`)
  without heap-allocating error objects.

## Things to avoid

- **Abort-on-OOM (`g_malloc`).** GLib terminates the process when
  allocation fails, making graceful recovery or bounded-memory testing
  impossible. `libtam` always checks allocation results, leaves caller
  state intact on failure, and returns `NULL` / `-1` with `ENOMEM`.
- **Runtime type and object system (`GObject` / `GType`).** Heavy
  boilerplate, runtime casting, reference-counting cycles, and opaque
  control flow. Both `libtam` and `tam-atom` use plain C17 structs and
  function pointers.
- **Global default singletons (`g_main_context_default()`).** Hidden
  global state makes unit testing and multi-loop isolation harder.
  `tam_loop` passes an explicit `tam_loop_t *` handle.
- **Pulling in `pcre2`, `libffi`, `zlib`, and `GIO` into a foundation
  library.** Violates sub-megabyte RSS and instant cold-start goals.
- **Reinventing every standard C type (`gint`, `gchar`, `gboolean`,
  `gpointer`).** C17 already has `<stdint.h>`, `<stdbool.h>`, and
  `size_t`. Never alias standard C types.

## Where to look

- GLib Reference Manual: `GHashTable`, `GBytes`, `GMainContext`
- `libtam/README` (Vision & Anti-Bloat Philosophy)
