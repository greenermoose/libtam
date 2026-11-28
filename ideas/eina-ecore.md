# EFL: Eina and Ecore

Evaluated from EFL documentation and `tam-atom/ideas/efl.md` (2026-11-28).
Starter/documentation notes. While `tam-atom` studied EFL's full widget
stack, `Eina` and `Ecore` are EFL's non-graphical C foundation and main
loop—directly relevant to `libtam`.

## What it is

- **Language:** C.
- **License:** LGPLv2.1 / BSD-2-Clause.
- **Size:** `Eina` (~70k lines) and `Ecore` (~60k lines), part of the
  larger EFL repository.
- **Scope:** `Eina` provides data structures (stringshare, inlist,
  array, hash, strbuf, slice, memory pools, logging); `Ecore` provides
  the main loop (fd handlers, timers, idle enterers, job queue,
  exe/child watchers, signal events).

## Ideas worth taking

- **The `Ecore` idle-enterer / deferred-job pattern** (adopt, P05).
  Events (input, socket reads, timers) run first and mark state dirty;
  deferred jobs run once just before `poll()` sleeps. `tam-atom`
  already proved this in `atom_loop` (~200 lines) for layout and
  redrawing, and CLI/TUI/daemon programs benefit from the same
  coalescing pattern.
- **Explicit, non-owning slices (`Eina_Slice` / `Eina_Rw_Slice`)**
  (adopt, P06). Passing `{ const char *ptr; size_t len; }` by value
  avoids `strlen` rescans, allows NUL-free substrings during parsing
  (INI, JSON, records, Wayland/IPC lines), and eliminates temporary
  allocations.
- **Modular layer separation** (adopt, principle). `Eina` (data &
  utilities) sits strictly below `Ecore` (event loop), which sits
  strictly below graphical layers. `libtam` follows this exact layering:
  core primitives -> `tam_loop` -> `tam-atom` (graphical).
- **String interning (`Eina_Stringshare`)** (consider, P06). Useful if
  `tam-atom` themes or `fred.*` apps hold many repeated style/icon keys;
  only add if profiling shows real duplication after `tam_map` lands.

## Things to avoid

- **`Eo` runtime object model and `Eolian` code generation.** Adds
  indirection, build-time codegen, and hidden lifetimes. Plain C17
  structs and explicit `destroy`/`free` functions are cleaner.
- **Global init/shutdown reference-counted singletons (`eina_init`,
  `ecore_init`, `ecore_main_loop_begin`).** `libtam` functions work
  without global initialization and pass explicit loop/arena handles.
- **Background animator threads and hidden worker threads.** A core
  library should never spawn threads behind the caller's back; `tam_loop`
  stays single-threaded and deterministic.
- **Dozens of overlapping container types (`Eina_List`, `Eina_Inlist`,
  `Eina_Array`, `Eina_Inarray`, `Eina_Clist`, `Eina_Rbtree`).** Keep
  `libtam` focused on the two workhorses: `tam_vec` and `tam_map`, plus
  `tam_arena`.

## Where to look

- `tam-atom/ideas/efl.md` and `tam-atom/src/loop/` (`atom_loop`)
- EFL docs: `Eina_Slice`, `Ecore_Main_Loop` (fd handlers, timers,
  idle enterers)
