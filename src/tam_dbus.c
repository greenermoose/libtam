/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "tam_dbus.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct watch {
    struct watch *next;
    DBusWatch *watch;
};

struct bus_timeout {
    struct bus_timeout *next;
    tam_dbus_t *bus;
    DBusTimeout *timeout;
    int timer;
};

struct operation {
    struct operation *next;
    tam_dbus_t *bus;
    tam_dbus_id_t id;
    DBusPendingCall *pending;
    tam_dbus_reply_fn reply;
    tam_dbus_signal_fn signal;
    tam_dbus_owner_fn owner;
    tam_dbus_object_fn object;
    tam_dbus_async_fn async_object;
    tam_dbus_id_t lookup;
    void *data;
    char *signature;
    char *fields[5];
    char *rule;
};

struct tam_dbus {
    tam_loop_t *loop;
    DBusConnection *connection;
    struct watch *watches;
    struct bus_timeout *timeouts;
    struct operation *operations;
    tam_dbus_id_t last_id;
    tam_dbus_disconnect_fn disconnected;
    void *data;
    int dispatch_timer;
    unsigned depth;
    bool closing;
    bool lost;
    bool failed;
};

static void destroy(tam_dbus_t *bus);
static void schedule_dispatch(tam_dbus_t *bus);

static void leave(tam_dbus_t *bus)
{
    if (--bus->depth == 0 && bus->closing)
        destroy(bus);
}

static enum tam_dbus_status reply_status(const struct operation *op,
                                        DBusMessage *message)
{
    if (!message || dbus_message_is_error(message, DBUS_ERROR_DISCONNECTED))
        return TAM_DBUS_DISCONNECTED;
    if (dbus_message_is_error(message, DBUS_ERROR_NO_REPLY) ||
        dbus_message_is_error(message, DBUS_ERROR_TIMEOUT))
        return TAM_DBUS_TIMEOUT;
    if (op->fields[0] && !dbus_message_has_sender(message, op->fields[0]) &&
        !(dbus_message_get_type(message) == DBUS_MESSAGE_TYPE_ERROR &&
          dbus_message_has_sender(message, DBUS_SERVICE_DBUS)))
        return TAM_DBUS_BAD_REPLY;
    if (dbus_message_get_type(message) == DBUS_MESSAGE_TYPE_ERROR)
        return TAM_DBUS_REMOTE_ERROR;
    return dbus_message_has_signature(message, op->signature) ?
        TAM_DBUS_OK : TAM_DBUS_BAD_REPLY;
}

static void complete(struct operation *op, DBusMessage *message,
                     enum tam_dbus_status status)
{
    tam_dbus_t *bus = op->bus;
    tam_dbus_reply_fn done = op->reply;
    void *data = op->data;
    tam_dbus_cancel(bus, op->id);
    if (done)
        done(status, message, data);
}

static void pending_ready(DBusPendingCall *pending, void *data)
{
    struct operation *op = data;
    tam_dbus_t *bus = op->bus;
    if (bus->closing)
        return;
    DBusMessage *message = dbus_pending_call_steal_reply(pending);
    complete(op, message, reply_status(op, message));
    if (message)
        dbus_message_unref(message);
}

static void disconnected(tam_dbus_t *bus)
{
    if (bus->lost || bus->closing)
        return;
    bus->lost = true;
    while (!bus->closing) {
        struct operation *op = bus->operations;
        while (op && !op->pending)
            op = op->next;
        if (!op)
            break;
        complete(op, NULL, TAM_DBUS_DISCONNECTED);
    }
    if (!bus->closing && bus->disconnected)
        bus->disconnected(bus->data);
}

static bool dispatch(void *data)
{
    tam_dbus_t *bus = data;
    bus->dispatch_timer = 0;
    ++bus->depth;
    if (!bus->failed) {
        for (unsigned i = 0; i < 32 && !bus->closing && !bus->lost; ++i) {
            if (dbus_connection_dispatch(bus->connection) != DBUS_DISPATCH_DATA_REMAINS)
                break;
        }
    }
    if (bus->failed || !dbus_connection_get_is_connected(bus->connection))
        disconnected(bus);
    else if (dbus_connection_get_dispatch_status(bus->connection) != DBUS_DISPATCH_COMPLETE)
        schedule_dispatch(bus);
    leave(bus);
    return false;
}

static void schedule_dispatch(tam_dbus_t *bus)
{
    if (!bus->dispatch_timer && !bus->closing && !bus->lost) {
        int id = tam_loop_timer(bus->loop, 1, dispatch, bus);
        if (id > 0)
            bus->dispatch_timer = id;
        else
            bus->failed = true;
    }
}

static void status_changed(DBusConnection *connection, DBusDispatchStatus status,
                           void *data)
{
    (void)connection;
    if (status != DBUS_DISPATCH_COMPLETE)
        schedule_dispatch(data);
}

static void fd_ready(int fd, unsigned events, void *data)
{
    tam_dbus_t *bus = data;
    unsigned flags = 0;
    if (events & TAM_FD_ERROR)
        flags |= DBUS_WATCH_ERROR | DBUS_WATCH_HANGUP;
    if (events & TAM_FD_READ)
        flags |= DBUS_WATCH_READABLE;
    if (events & TAM_FD_WRITE)
        flags |= DBUS_WATCH_WRITABLE;

    ++bus->depth;
    /* Handling either direction can toggle or remove the other watch. */
    const unsigned directions[] = { DBUS_WATCH_READABLE, DBUS_WATCH_WRITABLE };
    for (unsigned i = 0; i < 2 && !bus->closing; ++i) {
        for (struct watch *w = bus->watches; w; w = w->next) {
            if (dbus_watch_get_unix_fd(w->watch) != fd ||
                !dbus_watch_get_enabled(w->watch) ||
                !(dbus_watch_get_flags(w->watch) & directions[i]))
                continue;
            unsigned active = flags & (directions[i] | DBUS_WATCH_ERROR | DBUS_WATCH_HANGUP);
            if (active && !dbus_watch_handle(w->watch, active))
                bus->failed = true;
            break;
        }
    }
    if (bus->failed)
        disconnected(bus);
    else if (!bus->closing &&
             (!dbus_connection_get_is_connected(bus->connection) ||
              dbus_connection_get_dispatch_status(bus->connection) != DBUS_DISPATCH_COMPLETE))
        schedule_dispatch(bus);
    leave(bus);
}

static bool update_fd(tam_dbus_t *bus, int fd)
{
    unsigned events = 0;
    for (struct watch *w = bus->watches; w; w = w->next) {
        if (dbus_watch_get_unix_fd(w->watch) != fd || !dbus_watch_get_enabled(w->watch))
            continue;
        unsigned flags = dbus_watch_get_flags(w->watch);
        if (flags & DBUS_WATCH_READABLE)
            events |= TAM_FD_READ;
        if (flags & DBUS_WATCH_WRITABLE)
            events |= TAM_FD_WRITE;
    }
    if (events && !bus->closing)
        return tam_loop_watch(bus->loop, fd, events, fd_ready, bus) == 0;
    tam_loop_unwatch(bus->loop, fd);
    return true;
}

static dbus_bool_t add_watch(DBusWatch *watch, void *data)
{
    tam_dbus_t *bus = data;
    struct watch *entry = malloc(sizeof *entry);
    if (!entry)
        return FALSE;
    *entry = (struct watch){ bus->watches, watch };
    bus->watches = entry;
    if (update_fd(bus, dbus_watch_get_unix_fd(watch)))
        return TRUE;
    bus->watches = entry->next;
    free(entry);
    return FALSE;
}

static void toggle_watch(DBusWatch *watch, void *data)
{
    tam_dbus_t *bus = data;
    if (!update_fd(bus, dbus_watch_get_unix_fd(watch))) {
        bus->failed = true;
        schedule_dispatch(bus);
    }
}

static void remove_watch(DBusWatch *watch, void *data)
{
    tam_dbus_t *bus = data;
    struct watch **link = &bus->watches;
    while (*link && (*link)->watch != watch)
        link = &(*link)->next;
    if (*link) {
        struct watch *entry = *link;
        *link = entry->next;
        free(entry);
        toggle_watch(watch, bus);
    }
}

static bool timeout_ready(void *data)
{
    struct bus_timeout *entry = data;
    tam_dbus_t *bus = entry->bus;
    ++bus->depth;
    bool ok = dbus_timeout_handle(entry->timeout);
    /* Handling the timeout may have freed entry and cancelled this timer. */
    if (!ok) {
        bus->failed = true;
        disconnected(bus);
    } else if (!bus->closing &&
               dbus_connection_get_dispatch_status(bus->connection) != DBUS_DISPATCH_COMPLETE) {
        schedule_dispatch(bus);
    }
    bool repeat = ok && !bus->closing;
    leave(bus);
    return repeat;
}

static bool update_timeout(struct bus_timeout *entry)
{
    tam_loop_timer_cancel(entry->bus->loop, entry->timer);
    entry->timer = 0;
    if (!dbus_timeout_get_enabled(entry->timeout) || entry->bus->closing)
        return true;
    int ms = dbus_timeout_get_interval(entry->timeout);
    entry->timer = tam_loop_timer(entry->bus->loop, ms > 0 ? (uint64_t)ms : 1,
                                  timeout_ready, entry);
    return entry->timer > 0;
}

static dbus_bool_t add_timeout(DBusTimeout *timeout, void *data)
{
    tam_dbus_t *bus = data;
    struct bus_timeout *entry = malloc(sizeof *entry);
    if (!entry)
        return FALSE;
    *entry = (struct bus_timeout){ bus->timeouts, bus, timeout, 0 };
    if (!update_timeout(entry)) {
        free(entry);
        return FALSE;
    }
    bus->timeouts = entry;
    return TRUE;
}

static void toggle_timeout(DBusTimeout *timeout, void *data)
{
    tam_dbus_t *bus = data;
    for (struct bus_timeout *entry = bus->timeouts; entry; entry = entry->next) {
        if (entry->timeout != timeout)
            continue;
        if (!update_timeout(entry)) {
            bus->failed = true;
            schedule_dispatch(bus);
        }
        return;
    }
}

static void remove_timeout(DBusTimeout *timeout, void *data)
{
    tam_dbus_t *bus = data;
    struct bus_timeout **link = &bus->timeouts;
    while (*link && (*link)->timeout != timeout)
        link = &(*link)->next;
    if (*link) {
        struct bus_timeout *entry = *link;
        *link = entry->next;
        tam_loop_timer_cancel(bus->loop, entry->timer);
        free(entry);
    }
}

static DBusHandlerResult filter(DBusConnection *connection, DBusMessage *message,
                                void *data)
{
    tam_dbus_t *bus = data;
    if (dbus_message_is_signal(message, DBUS_INTERFACE_LOCAL, "Disconnected")) {
        disconnected(bus);
        return DBUS_HANDLER_RESULT_HANDLED;
    }
    if (!bus->closing && !bus->lost &&
        dbus_message_get_type(message) == DBUS_MESSAGE_TYPE_METHOD_CALL) {
        for (struct operation *op = bus->operations; op; op = op->next) {
            if ((!op->object && !op->async_object) ||
                !dbus_message_has_path(message, op->fields[1]))
                continue;
            if (op->async_object) {
                return op->async_object(message, op->data) ?
                    DBUS_HANDLER_RESULT_HANDLED :
                    DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
            }
            DBusMessage *reply = op->object(message, op->data);
            if (!reply)
                return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
            if (!bus->closing && !dbus_message_get_no_reply(message))
                dbus_connection_send(connection, reply, NULL);
            dbus_message_unref(reply);
            return DBUS_HANDLER_RESULT_HANDLED;
        }
    }
    if (dbus_message_get_type(message) != DBUS_MESSAGE_TYPE_SIGNAL)
        return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
    const char *values[] = { dbus_message_get_sender(message),
        dbus_message_get_path(message), dbus_message_get_interface(message),
        dbus_message_get_member(message), NULL };
    DBusMessageIter iter;
    if (dbus_message_iter_init(message, &iter) &&
        dbus_message_iter_get_arg_type(&iter) == DBUS_TYPE_STRING)
        dbus_message_iter_get_basic(&iter, &values[4]);
    tam_dbus_id_t before = 0;
    bool called = false;
    while (!bus->closing && !bus->lost) {
        struct operation *op = bus->operations;
        for (; op; op = op->next) {
            if (!op->signal || (called && op->id >= before))
                continue;
            size_t i = 0;
            while (i < 5 && (!op->fields[i] ||
                   (values[i] && !strcmp(op->fields[i], values[i]))))
                ++i;
            if (i == 5)
                break;
        }
        if (!op)
            break;
        before = op->id;
        called = true;
        op->signal(message, op->owner ? op : op->data);
    }
    return called ? DBUS_HANDLER_RESULT_HANDLED : DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
}

static struct operation *new_operation(tam_dbus_t *bus)
{
    if (!bus || bus->closing || bus->lost) {
        errno = ENOTCONN;
        return NULL;
    }
    if (bus->last_id == UINT64_MAX) {
        errno = EOVERFLOW;
        return NULL;
    }
    struct operation *op = calloc(1, sizeof *op);
    if (op) {
        op->id = ++bus->last_id;
        op->bus = bus;
        op->next = bus->operations;
        bus->operations = op;
    }
    return op;
}

static DBusMessage *daemon_call(const char *member, const char *arg)
{
    DBusMessage *message = dbus_message_new_method_call(DBUS_SERVICE_DBUS,
        DBUS_PATH_DBUS, DBUS_INTERFACE_DBUS, member);
    if (message && !dbus_message_append_args(message, DBUS_TYPE_STRING, &arg,
                                              DBUS_TYPE_INVALID)) {
        dbus_message_unref(message);
        message = NULL;
    }
    return message;
}

static bool change_match(tam_dbus_t *bus, const char *method, const char *rule)
{
    DBusMessage *message = daemon_call(method, rule);
    if (!message)
        return false;
    dbus_message_set_no_reply(message, TRUE);
    bool ok = dbus_connection_send(bus->connection, message, NULL);
    dbus_message_unref(message);
    return ok;
}

void tam_dbus_cancel(tam_dbus_t *bus, tam_dbus_id_t id)
{
    if (!bus || !id)
        return;
    struct operation **link = &bus->operations;
    while (*link && (*link)->id != id)
        link = &(*link)->next;
    struct operation *op = *link;
    if (!op)
        return;
    *link = op->next;
    if (op->pending) {
        dbus_pending_call_cancel(op->pending);
        dbus_pending_call_unref(op->pending);
    }
    tam_dbus_cancel(bus, op->lookup);
    if (op->rule && !bus->closing && !bus->lost)
        change_match(bus, "RemoveMatch", op->rule);
    free(op->rule);
    free(op->signature);
    for (size_t i = 0; i < 5; ++i)
        free(op->fields[i]);
    free(op);
}

tam_dbus_id_t tam_dbus_call(tam_dbus_t *bus, DBusMessage *message,
                           const char *signature, const char *expected_sender,
                           int timeout_ms, tam_dbus_reply_fn done, void *data)
{
    if (!message || dbus_message_get_type(message) != DBUS_MESSAGE_TYPE_METHOD_CALL ||
        dbus_message_get_no_reply(message) || !signature ||
        !dbus_signature_validate(signature, NULL) || timeout_ms <= 0 ||
        timeout_ms == DBUS_TIMEOUT_INFINITE) {
        errno = EINVAL;
        return 0;
    }
    struct operation *op = new_operation(bus);
    if (!op)
        return 0;
    op->signature = strdup(signature);
    op->fields[0] = expected_sender ? strdup(expected_sender) : NULL;
    op->reply = done;
    op->data = data;
    int error = ENOMEM;
    tam_dbus_id_t id = op->id;
    if (op->signature && (!expected_sender || op->fields[0]) &&
        dbus_connection_send_with_reply(bus->connection, message, &op->pending, timeout_ms)) {
        if (!op->pending)
            error = ENOTCONN;
        else if (dbus_pending_call_set_notify(op->pending, pending_ready, op, NULL))
            return id;
    }
    tam_dbus_cancel(bus, id);
    errno = error;
    return 0;
}

tam_dbus_id_t tam_dbus_subscribe(tam_dbus_t *bus, const char *sender,
                               const char *path, const char *interface,
                               const char *member, const char *arg0,
                               tam_dbus_signal_fn fn, void *data)
{
    if (!fn || (sender && (!dbus_validate_bus_name(sender, NULL) ||
        (*sender != ':' && strcmp(sender, DBUS_SERVICE_DBUS)))) ||
        (path && !dbus_validate_path(path, NULL)) ||
        (interface && !dbus_validate_interface(interface, NULL)) ||
        (member && !dbus_validate_member(member, NULL)) ||
        (arg0 && (strlen(arg0) > 255 || strpbrk(arg0, "'\\") ||
                  !dbus_validate_utf8(arg0, NULL)))) {
        errno = EINVAL;
        return 0;
    }
    struct operation *op = new_operation(bus);
    if (!op)
        return 0;
    const char *keys[] = { "sender", "path", "interface", "member", "arg0" };
    const char *values[] = { sender, path, interface, member, arg0 };
    char rule[1024] = "type='signal'";
    size_t len = strlen(rule);
    int error = ENOMEM;
    for (size_t i = 0; i < 5; ++i) {
        if (!values[i])
            continue;
        op->fields[i] = strdup(values[i]);
        if (!op->fields[i])
            goto fail;
        int n = snprintf(rule + len, sizeof rule - len, ",%s='%s'", keys[i], values[i]);
        if (n < 0 || (size_t)n >= sizeof rule - len) {
            error = E2BIG;
            goto fail;
        }
        len += (size_t)n;
    }
    char *owned_rule = strdup(rule);
    if (!owned_rule || !change_match(bus, "AddMatch", owned_rule)) {
        free(owned_rule);
        goto fail;
    }
    op->rule = owned_rule;
    op->signal = fn;
    op->data = data;
    return op->id;
fail:
    tam_dbus_cancel(bus, op->id);
    errno = error;
    return 0;
}

tam_dbus_id_t tam_dbus_export(tam_dbus_t *bus, const char *path,
                             tam_dbus_object_fn fn, void *data)
{
    if (!path || !dbus_validate_path(path, NULL) || !fn) {
        errno = EINVAL;
        return 0;
    }
    struct operation *op = new_operation(bus);
    if (!op)
        return 0;
    op->fields[1] = strdup(path);
    if (!op->fields[1]) {
        tam_dbus_cancel(bus, op->id);
        return 0;
    }
    op->object = fn;
    op->data = data;
    return op->id;
}

tam_dbus_id_t tam_dbus_export_async(tam_dbus_t *bus, const char *path,
                                   tam_dbus_async_fn fn, void *data)
{
    if (!path || !dbus_validate_path(path, NULL) || !fn) {
        errno = EINVAL;
        return 0;
    }
    struct operation *op = new_operation(bus);
    if (!op)
        return 0;
    op->fields[1] = strdup(path);
    if (!op->fields[1]) {
        tam_dbus_cancel(bus, op->id);
        return 0;
    }
    op->async_object = fn;
    op->data = data;
    return op->id;
}

const char *tam_dbus_unique_name(const tam_dbus_t *bus)
{
    if (!bus || bus->closing || !bus->connection)
        return NULL;
    return dbus_bus_get_unique_name(bus->connection);
}

int tam_dbus_send(tam_dbus_t *bus, DBusMessage *message)
{
    if (!bus || bus->closing || bus->lost || !bus->connection || !message) {
        errno = !bus || !message ? EINVAL : ENOTCONN;
        return -1;
    }
    if (!dbus_connection_send(bus->connection, message, NULL)) {
        errno = ENOMEM;
        return -1;
    }
    schedule_dispatch(bus);
    return 0;
}

static void report_owner(struct operation *op, const char *owner)
{
    if (!*owner || (*owner == ':' && dbus_validate_bus_name(owner, NULL)))
        op->owner(owner, op->data);
}

static void owner_changed(DBusMessage *signal, void *data)
{
    struct operation *op = data;
    const char *name, *old, *owner;
    if (!dbus_message_has_signature(signal, "sss") ||
        !dbus_message_get_args(signal, NULL, DBUS_TYPE_STRING, &name,
            DBUS_TYPE_STRING, &old, DBUS_TYPE_STRING, &owner, DBUS_TYPE_INVALID))
        return;
    tam_dbus_cancel(op->bus, op->lookup);
    op->lookup = 0;
    report_owner(op, owner);
}

static void owner_initial(enum tam_dbus_status status, DBusMessage *message, void *data)
{
    struct operation *op = data;
    const char *owner = "";
    op->lookup = 0;
    if (status == TAM_DBUS_OK &&
        !dbus_message_get_args(message, NULL, DBUS_TYPE_STRING, &owner, DBUS_TYPE_INVALID))
        return;
    if (status != TAM_DBUS_DISCONNECTED)
        report_owner(op, owner);
}

tam_dbus_id_t tam_dbus_watch_name(tam_dbus_t *bus, const char *name,
                                tam_dbus_owner_fn fn, void *data)
{
    if (!name || !fn || !dbus_validate_bus_name(name, NULL)) {
        errno = EINVAL;
        return 0;
    }
    tam_dbus_id_t id = tam_dbus_subscribe(bus, DBUS_SERVICE_DBUS, DBUS_PATH_DBUS,
        DBUS_INTERFACE_DBUS, "NameOwnerChanged", name, owner_changed, data);
    if (!id)
        return 0;
    struct operation *op = bus->operations;
    op->owner = fn;
    DBusMessage *message = daemon_call("GetNameOwner", name);
    if (message) {
        op->lookup = tam_dbus_call(bus, message, "s", DBUS_SERVICE_DBUS, 2000,
                                   owner_initial, op);
        dbus_message_unref(message);
    }
    if (op->lookup)
        return id;
    tam_dbus_cancel(bus, id);
    return 0;
}

tam_dbus_t *tam_dbus_open(tam_loop_t *loop, DBusBusType type,
                         tam_dbus_disconnect_fn on_disconnect, void *data)
{
    if (!loop || (type != DBUS_BUS_SESSION && type != DBUS_BUS_SYSTEM)) {
        errno = EINVAL;
        return NULL;
    }
    tam_dbus_t *bus = calloc(1, sizeof *bus);
    if (!bus)
        return NULL;
    bus->loop = loop;
    bus->data = data;
    bus->disconnected = on_disconnect;
    bus->connection = dbus_bus_get_private(type, NULL);
    if (!bus->connection) {
        free(bus);
        errno = ENOTCONN;
        return NULL;
    }
    dbus_connection_set_exit_on_disconnect(bus->connection, FALSE);
    dbus_connection_set_max_message_size(bus->connection, 16 * 1024 * 1024);
    dbus_connection_set_max_received_size(bus->connection, 32 * 1024 * 1024);
    if (!dbus_connection_add_filter(bus->connection, filter, bus, NULL)) {
        dbus_connection_close(bus->connection);
        dbus_connection_unref(bus->connection);
        free(bus);
        errno = ENOMEM;
        return NULL;
    }
    if (!dbus_connection_set_watch_functions(bus->connection, add_watch,
        remove_watch, toggle_watch, bus, NULL) ||
        !dbus_connection_set_timeout_functions(bus->connection, add_timeout,
        remove_timeout, toggle_timeout, bus, NULL)) {
        tam_dbus_close(bus);
        errno = ENOMEM;
        return NULL;
    }
    dbus_connection_set_dispatch_status_function(bus->connection, status_changed, bus, NULL);
    if (dbus_connection_get_dispatch_status(bus->connection) != DBUS_DISPATCH_COMPLETE)
        schedule_dispatch(bus);
    return bus;
}

static void destroy(tam_dbus_t *bus)
{
    while (bus->operations)
        tam_dbus_cancel(bus, bus->operations->id);
    dbus_connection_set_dispatch_status_function(bus->connection, NULL, NULL, NULL);
    dbus_connection_set_watch_functions(bus->connection, NULL, NULL, NULL, NULL, NULL);
    dbus_connection_set_timeout_functions(bus->connection, NULL, NULL, NULL, NULL, NULL);
    dbus_connection_remove_filter(bus->connection, filter, bus);
    dbus_connection_close(bus->connection);
    dbus_connection_unref(bus->connection);
    free(bus);
}

void tam_dbus_close(tam_dbus_t *bus)
{
    if (!bus || bus->closing)
        return;
    bus->closing = true;
    tam_loop_timer_cancel(bus->loop, bus->dispatch_timer);
    if (!bus->depth)
        destroy(bus);
}
