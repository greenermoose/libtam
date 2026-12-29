# GDBus

Reviewed upstream API documentation, libtam's portal implementation, and
tam-dock's tray code on 2026-11-30. Check upstream implementation details
before turning a candidate into a plan. See [GIO](gio.md) for the wider library.

## What it is

- **Language and license.** C, part of GLib, LGPL-2.1-or-later.
- **Size and scope.** A subsystem of GIO covering connections, async calls,
  signal subscriptions, name watches, proxies, object export, and test buses.
  It uses GIO streams and implements D-Bus transport and authentication.
  `libtam-portal` uses `libdbus` for its FileChooser integration.
  [GDBus overview](https://docs.gtk.org/gio/migrating-gdbus.html) · [Portal implementation](../src/tam_portal.c)

## Ideas worth taking

- **Tie cached state to the service owner (consider).** A caller uses a
  well-known bus name to locate a service, while messages identify its
  current connection by a unique name. `g_bus_watch_name` reports an initial
  state and then appearance and disappearance. `GDBusProxy` invalidates its
  property cache on owner loss and reloads it when a new owner appears.
  For a long-lived tray client, use owner changes to clear state cached for
  the old owner and rebuild it from the new one. Discard queued replies
  and signals from the previous owner. For a one-shot request, libtam
  already pins the portal response to the unique sender that answered
  `OpenFile` (P07, 0.20.5).
  [Name watches](https://docs.gtk.org/gio/func.bus_watch_name.html) · [Proxy behavior](https://docs.gtk.org/gio/class.DBusProxy.html) · [P07](../plans/P07-api-freeze.md)
- **Validate replies at the boundary and bound the wait (adopt for future
  D-Bus call sites).** GDBus accepts an expected reply signature and a call
  timeout. Use explicit signatures and typed C results for specific services,
  then validate values inside containers before passing them to callers.
  Distinguish a remote error, a malformed reply, a timeout, and cancellation.
  Cancelling the local wait can still leave a remote operation running.
  A service with an explicit cancellation method, such as the portal's
  `Request.Close`, can be asked to stop its work.
  [Async calls](https://docs.gtk.org/gio/method.DBusConnection.call.html) · [libdbus pending calls](https://dbus.freedesktop.org/doc/api/html/group__DBusPendingCall.html) · [Portal implementation](../src/tam_portal.c)
- **Make subscription teardown explicit (consider).** GDBus guarantees
  that unsubscribing on the subscribing thread suppresses further signal
  callbacks, while cleanup of queued work can still require iterating the
  context. For any `tam_loop` adapter, specify when callbacks stop and when
  their data can be reclaimed. Cover teardown with dispatch queued and
  teardown from inside a callback.
  [Subscribe](https://docs.gtk.org/gio/method.DBusConnection.signal_subscribe.html) · [Unsubscribe](https://docs.gtk.org/gio/method.DBusConnection.signal_unsubscribe.html)
- **Drive D-Bus from the existing event loop (consider).** tam-dock's tray
  currently pumps a GLib context every 100 ms and makes several synchronous
  calls. If the tray needs a native adapter, prototype a bounded async call
  and a signal watch using libdbus fd watches, timeouts, and dispatch status
  on `tam_loop`. Measure idle wakeups and UI latency with a slow service
  before deciding whether to share the adapter. The blocking portal helper
  has its own connection and can keep its current API.
  [libdbus loop integration](https://dbus.freedesktop.org/doc/api/html/group__DBusConnection.html) · [libtam loop](../include/tam_loop.h)
- **Exercise service lifecycles on a private bus (adopt, already present
  in P07).** `GTestDBus` provides an isolated bus. libtam already runs its
  fake portal with `dbus-run-session`. Reuse that fixture pattern for a
  future adapter to cover owner replacement, a late reply after timeout,
  and disconnect with an outstanding call.
  [GTestDBus](https://docs.gtk.org/gio/class.TestDBus.html) · [Portal bus test](../tests/run-native.lua)

## Things to avoid

- **A GDBus clone in `libtam.a` (reject).** A second transport, authentication
  implementation, generic value system, and proxy hierarchy would add a
  large maintenance surface. The existing `libtam-portal` archive shows how
  to keep a D-Bus dependency with the consumers that need it.
- **A proxy and property cache for every service (reject as a default).**
  Long-lived clients can benefit from a cache. A one-shot operation has a
  simpler lifecycle with a direct call and a narrowly scoped subscription.
  [GDBusProxy](https://docs.gtk.org/gio/class.DBusProxy.html)

## Where to look

- Upstream `gio/gdbusnamewatching.c`, `gio/gdbusproxy.c`, and
  `gio/gdbusconnection.c` for owner transitions and callback lifetime.
  [GLib source tree](https://gitlab.gnome.org/GNOME/glib/-/tree/main/gio)
- `tam-dock/src/tray-widget.c`, especially `start_bus`, `pump_bus`,
  `load_registered`, and `stop_bus`, for a concrete long-lived client.
- libtam's [portal implementation](../src/tam_portal.c) and
  [fake portal tests](../tests/test_tam_portal.c) for a one-shot client.
