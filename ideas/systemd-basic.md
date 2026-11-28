# systemd (`src/basic/` and `sd-event`)

Evaluated from upstream `systemd` design and `sd-event` manual pages
(2026-11-28). Starter/documentation notes.

## What it is

- **Language:** C (GNU C11/C17).
- **License:** LGPLv2.1+.
- **Size:** `src/basic/` alone is ~100k+ lines; `sd-event` is ~5k lines.
- **Scope:** Linux-native system utilities (`fd-util`, `fileio`,
  `path-util`, `parse-util`, `strv`, `hashmap`, `pidfd`) and a full
  `epoll`-based event loop (`sd-event`) supporting IO, timers, signals,
  child processes, inotify, and deferred/post/exit handlers.

## Ideas worth taking

- **Linux fd-first event loop sources (`sd-event`)** (adopt, P05).
  `sd-event` unifies IO, monotonic timers, signals (`signalfd`), child
  exits (`pidfd`), filesystem events (`inotify`), and deferred/idle jobs
  under one loop API. `tam_loop` (P05) should adopt this exact source
  taxonomy—implemented cleanly over `poll()` in a few hundred lines.
- **Strict, typed `parse-util` helpers (`safe_atou64`, `parse_boolean`)**
  (adopt, P04). Rejecting whitespace, trailing characters, and overflow
  by default eliminates a whole class of config and CLI bugs.
- **Descriptor-relative and `O_CLOEXEC`-everywhere hygiene (`fd-util`)**
  (adopt, already in `tam_fs` / `tam_fs_tree`, keep as rule). Every fd
  opened by `libtam` uses `O_CLOEXEC` and `dirfd`-relative operations
  where possible to prevent TOCTOU races and fd leaks into children.
- **The `sd_notify` protocol without libsystemd** (consider, P03). The
  readiness message is one `sendmsg()` of `READY=1` to the `AF_UNIX`
  datagram socket in `$NOTIFY_SOCKET` (an `@` prefix means the abstract
  namespace). Implementing it in libc keeps libsystemd out of the core,
  and the same call can serve s6's notification fd
  (`ideas/skalibs.md`).
- **`_cleanup_` (`__attribute__((cleanup))`) RAII macros** (consider,
  internal only). Extremely effective at preventing leak paths in
  complex functions inside `libtam`'s own `.c` files; keep out of public
  ISO C17 headers so strict C17 consumers never depend on GNU
  attributes.

## Things to avoid

- **Switching `libtam`'s error convention to negative `-errno`.**
  `systemd` returns `-errno` directly (`-ENOENT`), which is clean on its
  own, but `libtam` already standardized on `-1` with `errno` set (and
  `NULL` with `errno` for pointers) across every module and consumer
  (P01). Mixing two conventions in one library would be a serious
  footgun.
- **glibc-only assumptions.** `systemd` explicitly refuses to support
  musl and uses glibc extensions freely (`argp`, `error.h`, `qsort_r`,
  `malloc_usable_size`, GNU `strerror_r`). `libtam` must remain 100%
  clean on both glibc and musl.
- **Monolithic internal coupling and D-Bus/polkit creep.** Even small
  `systemd` utilities tend to pull in large shared internal libraries.
  `libtam.a` stays libc-only; D-Bus stays isolated in `libtam-portal.a`.
- **Priority-queued `epoll` complexity for small apps.** `sd-event`
  handles thousands of fds with priority queues and coalesced timers.
  Tamlinux programs watch a handful of fds; a small `poll()` loop
  (like `tam-atom`'s `atom_loop`) is simpler, faster to audit, and
  zero-overhead.

## Where to look

- `systemd` man pages: `sd-event(3)`, `sd_event_add_io(3)`,
  `sd_event_add_child(3)`, `sd_event_add_inotify(3)`
- `systemd` `src/basic/parse-util.h`, `src/basic/fd-util.h`
