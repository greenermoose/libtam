/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "tam_dbus.h"

#include <assert.h>
#include <stdlib.h>
#include <signal.h>
#include <unistd.h>
#include <string.h>

struct test {
    tam_loop_t *loop;
    tam_dbus_t *bus;
    DBusConnection *peer;
    DBusMessage *delayed;
    DBusMessage *async_req;
    unsigned ticks, replies, owners, losses, async_calls;
};

static const char name[] = "org.tamlinux.DBusTest";

static DBusHandlerResult mock(DBusConnection *connection, DBusMessage *request, void *data)
{
    (void)connection;
    struct test *test = data;
    if (!dbus_message_is_method_call(request, name, "Delayed"))
        return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
    if (test->delayed)
        dbus_message_unref(test->delayed);
    test->delayed = dbus_message_ref(request);
    return DBUS_HANDLER_RESULT_HANDLED;
}

static tam_dbus_id_t call(struct test *test, const char *destination,
                          const char *member, const char *signature, int timeout,
                          tam_dbus_reply_fn callback)
{
    bool daemon = !strcmp(destination, DBUS_SERVICE_DBUS);
    DBusMessage *message = dbus_message_new_method_call(destination,
        daemon ? DBUS_PATH_DBUS : "/test", daemon ? DBUS_INTERFACE_DBUS : name, member);
    assert(message);
    tam_dbus_id_t id = tam_dbus_call(test->bus, message, signature, destination,
                                     timeout, callback, test);
    dbus_message_unref(message);
    assert(id);
    return id;
}

static void check_bad_reply(enum tam_dbus_status result, DBusMessage *message, void *data)
{
    struct test *test = data;
    assert(result == TAM_DBUS_BAD_REPLY && message);
    test->replies++;
}

static void check_timeout(enum tam_dbus_status result, DBusMessage *message, void *data)
{
    (void)message;
    struct test *test = data;
    assert(result == TAM_DBUS_TIMEOUT && test->ticks > 3);
    test->replies++;
}

static void cancelled(enum tam_dbus_status result, DBusMessage *message, void *data)
{
    (void)result;
    (void)message;
    (void)data;
    abort();
}

static void check_disconnect(enum tam_dbus_status result, DBusMessage *message, void *data)
{
    (void)message;
    struct test *test = data;
    assert(result == TAM_DBUS_DISCONNECTED);
    test->replies++;
}

static void connection_lost(void *data)
{
    struct test *test = data;
    assert(test->replies == 3);
    test->losses++;
    tam_dbus_close(test->bus);
    test->bus = NULL;
}

static void owner_changed(const char *owner, void *data)
{
    struct test *test = data;
    assert(test->owners == 1 ? !*owner : *owner == ':');
    if (++test->owners == 3) {
        tam_dbus_close(test->bus);
        test->bus = NULL;
    }
}

static bool tick(void *data)
{
    struct test *test = data;
    test->ticks++;
    dbus_connection_read_write_dispatch(test->peer, 0);
    return true;
}

static DBusConnection *peer(void)
{
    DBusConnection *connection = dbus_bus_get_private(DBUS_BUS_SESSION, NULL);
    assert(connection);
    dbus_connection_set_exit_on_disconnect(connection, FALSE);
    assert(dbus_bus_request_name(connection, name, DBUS_NAME_FLAG_DO_NOT_QUEUE, NULL) ==
           DBUS_REQUEST_NAME_REPLY_PRIMARY_OWNER);
    return connection;
}

static bool async_handler(DBusMessage *request, void *data)
{
    struct test *test = data;
    if (!dbus_message_is_method_call(request, name, "Hold"))
        return false;
    test->async_req = dbus_message_ref(request);
    test->async_calls++;
    return true;
}

static bool send_async_reply(void *data)
{
    struct test *test = data;
    assert(test->async_req);
    DBusMessage *reply = dbus_message_new_method_return(test->async_req);
    const char *ok = "deferred-ok";
    assert(reply && dbus_message_append_args(reply, DBUS_TYPE_STRING, &ok, DBUS_TYPE_INVALID));
    assert(tam_dbus_send(test->bus, reply) == 0);
    dbus_message_unref(reply);
    dbus_message_unref(test->async_req);
    test->async_req = NULL;
    return false;
}

static void wait_count(struct test *test, unsigned *counter, unsigned expected)
{
    for (unsigned i = 0; *counter < expected && i < 500; ++i)
        assert(tam_loop_iterate(test->loop, 10) == 0);
    assert(*counter == expected);
}

int main(void)
{
    struct test test = { .loop = tam_loop_new(), .peer = peer() };
    test.bus = tam_dbus_open(test.loop, DBUS_BUS_SESSION, NULL, NULL);
    assert(test.bus);
    assert(dbus_connection_add_filter(test.peer, mock, &test, NULL));
    assert(tam_loop_timer(test.loop, 1, tick, &test) > 0);
    assert(tam_dbus_watch_name(test.bus, name, owner_changed, &test));
    assert(tam_dbus_export_async(test.bus, "/async", async_handler, &test));
    const char *bus_unique = tam_dbus_unique_name(test.bus);
    assert(bus_unique && *bus_unique == ':');
    DBusMessage *hold = dbus_message_new_method_call(bus_unique, "/async", name, "Hold");
    assert(hold);
    DBusPendingCall *hold_pending = NULL;
    assert(dbus_connection_send_with_reply(test.peer, hold, &hold_pending, 2000) && hold_pending);
    dbus_message_unref(hold);
    wait_count(&test, &test.async_calls, 1);
    assert(tam_loop_timer(test.loop, 10, send_async_reply, &test) > 0);
    for (unsigned i = 0; !dbus_pending_call_get_completed(hold_pending) && i < 500; ++i)
        assert(tam_loop_iterate(test.loop, 10) == 0);
    assert(dbus_pending_call_get_completed(hold_pending));
    DBusMessage *hold_reply = dbus_pending_call_steal_reply(hold_pending);
    const char *hold_val = NULL;
    assert(hold_reply &&
           dbus_message_get_type(hold_reply) == DBUS_MESSAGE_TYPE_METHOD_RETURN &&
           dbus_message_get_args(hold_reply, NULL, DBUS_TYPE_STRING, &hold_val, DBUS_TYPE_INVALID) &&
           strcmp(hold_val, "deferred-ok") == 0);
    dbus_message_unref(hold_reply);
    dbus_pending_call_unref(hold_pending);
    call(&test, DBUS_SERVICE_DBUS, "ListNames", "u", 1000, check_bad_reply);
    const char *unique = dbus_bus_get_unique_name(test.peer);
    tam_dbus_cancel(test.bus, call(&test, unique, "Delayed", "", 1000, cancelled));
    call(&test, unique, "Delayed", "", 50, check_timeout);
    wait_count(&test, &test.replies, 2);
    assert(test.delayed);
    DBusMessage *late = dbus_message_new_method_return(test.delayed);
    assert(late && dbus_connection_send(test.peer, late, NULL));
    dbus_message_unref(late);
    dbus_message_unref(test.delayed);
    wait_count(&test, &test.owners, 1);
    assert(dbus_bus_release_name(test.peer, name, NULL) == DBUS_RELEASE_NAME_REPLY_RELEASED);
    wait_count(&test, &test.owners, 2);
    DBusConnection *replacement = peer();
    wait_count(&test, &test.owners, 3);
    assert(!test.bus);
    const char *daemon = getenv("TAM_TEST_DBUS_PID");
    if (daemon) {
        char *end;
        long pid = strtol(daemon, &end, 10);
        assert(!*end && pid > 1 && (long)(pid_t)pid == pid);
        test.bus = tam_dbus_open(test.loop, DBUS_BUS_SESSION, connection_lost, &test);
        assert(test.bus);
        call(&test, dbus_bus_get_unique_name(replacement), "Delayed", "", 1000,
             check_disconnect);
        assert(kill((pid_t)pid, SIGTERM) == 0);
        wait_count(&test, &test.losses, 1);
        assert(!test.bus);
    }
    dbus_connection_close(replacement);
    dbus_connection_unref(replacement);
    dbus_connection_close(test.peer);
    dbus_connection_unref(test.peer);
    tam_loop_free(test.loop);
    return 0;
}
