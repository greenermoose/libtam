# GIO

Reviewed against upstream API documentation and libtam's public headers
on 2026-11-30. Check the upstream implementation before turning a candidate
into a plan.

## What it is

- **Language and license.** C, LGPL-2.1-or-later.
- **Size and scope.** A full library within GLib, with separate families for
  files and volumes, streams, networking, D-Bus, settings, application
  integration, and asynchronous operations. Its core uses GLib and GObject.
  [GIO reference](https://docs.gtk.org/gio/)

## Ideas worth taking

- **Completion on the caller's loop (adopt, already present in P05).**
  `GTask` delivers the result in the main context captured at start.
  `tam_exec_start` already delivers its result on the explicitly supplied
  `tam_loop_t`. Use that explicit loop and a typed result for future async
  APIs. Specify setup failure, callback lifetime, result ownership, and
  whether cancellation delivers a callback. Early `tam_exec_finish`
  suppresses completion and reaps the child. Preserve that contract.
  [GTask](https://docs.gtk.org/gio/class.Task.html) · [libtam API](../include/tam.h)
- **Bounded, cancellable directory batches (consider).** GIO lets a caller
  ask for the next batch of entries asynchronously. A GUI file browser could
  render each batch as it arrives and cancel the scan on navigation. A batch
  limit bounds the entries held per request. Directory reads and metadata
  calls can still block, so deferring them onto `tam_loop` would not keep the
  UI responsive. Start with a file-browser caller and check whether a
  worker or helper process is needed before making a shared API.
  [GFileEnumerator batches](https://docs.gtk.org/gio/method.FileEnumerator.next_files_async.html)
- **Pollable cancellation (consider).** `GCancellable` can expose a readable
  descriptor so a blocked poll wakes when the caller cancels. This fits
  `tam_loop_watch` if a real operation needs cancellation across threads or
  several fd-driven steps. Existing timers, deferred jobs, and subprocesses
  already have operation-specific controls. Define which effects can still
  happen after cancellation and who owns the descriptor and result.
  [GCancellable poll integration](https://docs.gtk.org/gio/method.Cancellable.make_pollfd.html) · [libtam loop](../include/tam_loop.h)
- **Detect stale saves (consider).** `g_file_replace_contents` accepts an
  optional expected entity tag and can return the new tag. An editor or
  settings tool could use that pattern to detect an intervening edit.
  `tam_fs_write_atomic` already provides atomic replacement and a separate
  durability result. A version check followed by `rename` still has a race
  with independent writers. Require a concrete caller and define the writer
  coordination before promising protection from lost updates.
  [GFile replacement](https://docs.gtk.org/gio/method.File.replace_contents.html) · [libtam API](../include/tam.h)
- **Time-based watch rate limits (consider at the caller first).**
  `GFileMonitor` can limit consecutive notifications for the same file.
  `tam_watch` already coalesces changes per loop iteration, survives atomic
  replacement, and signals when an inotify overflow requires a rescan. A
  caller that measures excessive reloads across iterations can use a
  one-shot `tam_loop` timer to debounce them.
  [GFileMonitor](https://docs.gtk.org/gio/class.FileMonitor.html) · [libtam watch](../include/tam_watch.h)

## Things to avoid

- **General VFS and backend plug-ins (reject for libtam core).** Remote
  paths, mounts, authentication, and backend discovery bring a service
  lifecycle and failure modes far beyond local filesystem helpers.
- **A generic task or object hierarchy (reject for libtam core).** Plain C
  callbacks, typed results, and an explicit loop already serve async exec.
  An object model would add ownership and dispatch machinery to simple calls.
- **A desktop service dependency in the core archive (reject).** Desktop
  integration can follow the existing `libtam-portal` boundary, where the
  file chooser helper carries its own D-Bus dependency.
  [Portal API](../include/tam_portal.h)

## Where to look

- Upstream GLib `gio/gtask.c` and `gio/gcancellable.c` for completion and
  cancellation races, plus `gio/glocalfileoutputstream.c` for local replace
  behavior. [GLib source tree](https://gitlab.gnome.org/GNOME/glib/-/tree/main/gio)
- libtam's [P05 event loop plan](../plans/P05-event-loop.md) and
  [async exec implementation](../src/tam_exec_async.c) for the existing
  callback and teardown model.
