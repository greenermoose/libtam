#ifndef TAM_DBUS_H
#define TAM_DBUS_H

/* Optional libdbus-1 adapter for tam_loop (not frozen at 1.0). */

#include <dbus/dbus.h>
#include <stdint.h>
#include "tam_loop.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct tam_dbus tam_dbus_t;
typedef uint64_t tam_dbus_id_t;

enum tam_dbus_status {
    TAM_DBUS_OK,
    TAM_DBUS_REMOTE_ERROR,
    TAM_DBUS_BAD_REPLY,
    TAM_DBUS_TIMEOUT,
    TAM_DBUS_DISCONNECTED
};

/* Use the connection only on the loop thread. The loop must outlive it.
 * Opening performs the libdbus connection handshake. Calls are asynchronous.
 * All messages passed to callbacks are borrowed for the callback duration.
 * Zero is an invalid operation ID. Explicit cancel and close suppress future
 * callbacks. Both are safe in callbacks, including disconnect callbacks.
 * A disconnect completes outstanding calls and invokes the disconnect
 * callback. To reconnect, close and open a new private connection. */
typedef void (*tam_dbus_reply_fn)(enum tam_dbus_status status,
                                 DBusMessage *reply, void *data);
typedef void (*tam_dbus_signal_fn)(DBusMessage *signal, void *data);
typedef void (*tam_dbus_disconnect_fn)(void *data);
typedef DBusMessage *(*tam_dbus_object_fn)(DBusMessage *method, void *data);
typedef bool (*tam_dbus_async_fn)(DBusMessage *method, void *data);
typedef void (*tam_dbus_owner_fn)(const char *unique_name, void *data);

tam_dbus_t *tam_dbus_open(tam_loop_t *loop, DBusBusType type,
                         tam_dbus_disconnect_fn disconnected, void *data);
void tam_dbus_close(tam_dbus_t *bus);
const char *tam_dbus_unique_name(const tam_dbus_t *bus);

/* Queue a message (such as a deferred method reply or error) on the bus.
 * The caller keeps its message reference. Returns 0 on success, -1 on error. */
int tam_dbus_send(tam_dbus_t *bus, DBusMessage *message);

/* The caller keeps its message reference. Signature and match strings are
 * copied. A NULL expected sender accepts any sender of the correlated reply.
 * Errors from the bus itself are delivered even when the call was pinned. */
tam_dbus_id_t tam_dbus_call(tam_dbus_t *bus, DBusMessage *message,
                           const char *signature, const char *expected_sender,
                           int timeout_ms, tam_dbus_reply_fn done, void *data);

/* Match a signal in the bus daemon and locally. Sender is a unique name
 * or the bus daemon. Any field may be NULL to leave it unconstrained. */
tam_dbus_id_t tam_dbus_subscribe(tam_dbus_t *bus, const char *sender,
                               const char *path, const char *interface,
                               const char *member, const char *arg0,
                               tam_dbus_signal_fn fn, void *data);

/* Export a method handler at path. Return a new reply or error message
 * (consumed by the adapter), or NULL to let the default handler answer. */
tam_dbus_id_t tam_dbus_export(tam_dbus_t *bus, const char *path,
                             tam_dbus_object_fn fn, void *data);

/* Export an asynchronous method handler at path. Return true when the handler
 * claims the call (keeping a dbus_message_ref to reply later with
 * tam_dbus_send), or false to let the default handler answer. */
tam_dbus_id_t tam_dbus_export_async(tam_dbus_t *bus, const char *path,
                                   tam_dbus_async_fn fn, void *data);

/* Report initial ownership, then changes. An empty name indicates absence.
 * Name strings are borrowed. Cancel the returned ID to suppress callbacks. */
tam_dbus_id_t tam_dbus_watch_name(tam_dbus_t *bus, const char *name,
                                tam_dbus_owner_fn fn, void *data);
void tam_dbus_cancel(tam_dbus_t *bus, tam_dbus_id_t id);

#ifdef __cplusplus
}
#endif

#endif
