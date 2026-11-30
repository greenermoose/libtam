#include "tam_portal.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <poll.h>
#include <signal.h>
#include <time.h>
#include <unistd.h>
#include <sys/wait.h>
#include <dbus/dbus.h>

static void test_portal(void) {
    /* Test URI percent decoding and conversion */
    char *p1 = tam_portal_uri_to_path("file:///home/fred/test%20file.txt");
    assert(p1 && strcmp(p1, "/home/fred/test file.txt") == 0);
    free(p1);

    char *p2 = tam_portal_uri_to_path("file://localhost/tmp/hello%2C%20world%21");
    assert(p2 && strcmp(p2, "/tmp/hello, world!") == 0);
    free(p2);

    char *p3 = tam_portal_uri_to_path("/regular/path");
    assert(p3 && strcmp(p3, "/regular/path") == 0);
    free(p3);

    assert(tam_portal_uri_to_path(NULL) == NULL);
    /* Another host and an encoded NUL are refused. */
    assert(tam_portal_uri_to_path("file://example.com/etc/hosts") == NULL);
    assert(tam_portal_uri_to_path("file:///tmp/a%00b") == NULL);
    char *p4 = tam_portal_uri_to_path("file:///tmp/100%");
    assert(p4 && strcmp(p4, "/tmp/100%") == 0);
    free(p4);

    /* Test result freeing with NULL and allocated buffers */
    tam_portal_file_result_t dummy;
    memset(&dummy, 0, sizeof(dummy));
    dummy.status = 2;
    dummy.error_message = strdup("Test error message");
    dummy.count = 2;
    dummy.paths = calloc(3, sizeof(char *));
    dummy.paths[0] = strdup("/path/one");
    dummy.paths[1] = strdup("/path/two");
    tam_portal_file_result_free(&dummy);
    assert(dummy.paths == NULL);
    assert(dummy.error_message == NULL);
    assert(dummy.count == 0);

    /* Also verify result_free handles NULL safely */
    tam_portal_file_result_free(NULL);

    printf("  [PASS] test_portal\n");
}

/* tam_portal_uri_to_path on seeded random URIs built from the characters
 * that matter to it. (tests/fuzz.c stays libc-only, so the portal archive,
 * which needs D-Bus, is exercised here.) */
static void test_uri_to_path_random(void) {
    static const char *const heads[] = {"file://", "file:///", "file://localhost/",
                                        "file://localhost", "file://host/", "/", ""};
    static const char alphabet[] = "%%%0aAfF2/x:. \x01\xc3\xa9";
    uint64_t seed = 0x7a31f00d20261129ull;
    char uri[96];
    for (int round = 0; round < 20000; round++) {
        seed = seed * 6364136223846793005ull + 1442695040888963407ull;
        const char *head = heads[(seed >> 33) % (sizeof heads / sizeof heads[0])];
        size_t n = strlen(head);
        memcpy(uri, head, n);
        size_t body = (size_t)((seed >> 40) % 48);
        for (size_t i = 0; i < body; i++) {
            seed = seed * 6364136223846793005ull + 1442695040888963407ull;
            uri[n++] = alphabet[(seed >> 33) % (sizeof alphabet - 1)];
        }
        uri[n] = '\0';
        errno = 0;
        char *path = tam_portal_uri_to_path(uri);
        bool remote = strncmp(uri, "file://", 7) == 0 && uri[7] != '/' &&
                      strncmp(uri + 7, "localhost/", 10) != 0;
        if (remote) assert(path == NULL && errno == EINVAL);
        if (path) {
            /* Decoding only shortens, and never yields a NUL byte. */
            assert(strlen(path) <= n);
            assert(strncmp(uri, "file://", 7) != 0 || path[0] == '/');
            free(path);
        } else {
            assert(errno == EINVAL || errno == ENOMEM);
        }
    }
    printf("  [PASS] test_uri_to_path_random\n");
}

/* ---- tam_portal_file_choose against a fake portal ------------------------
 * Run only on a private bus (make test starts one with dbus-run-session and
 * sets TAM_PORTAL_TEST_BUS): the fake portal takes the portal's bus name.
 * The dialog title tells the fake portal what to answer. */

static const char portal_name[] = "org.freedesktop.portal.Desktop";
static const char request_iface[] = "org.freedesktop.portal.Request";

static void pause_ms(long ms) {
    struct timespec ts = {ms / 1000, (ms % 1000) * 1000000L};
    nanosleep(&ts, NULL);
}

static void send_response(DBusConnection *conn, const char *dest, const char *path,
                          dbus_uint32_t code, const char *const *uris, size_t n) {
    DBusMessage *m = dbus_message_new_signal(path, request_iface, "Response");
    assert(m);
    dbus_message_set_destination(m, dest);
    DBusMessageIter it, dict, entry, var, arr;
    dbus_message_iter_init_append(m, &it);
    dbus_message_iter_append_basic(&it, DBUS_TYPE_UINT32, &code);
    dbus_message_iter_open_container(&it, DBUS_TYPE_ARRAY, "{sv}", &dict);
    if (n > 0) {
        const char *key = "uris";
        dbus_message_iter_open_container(&dict, DBUS_TYPE_DICT_ENTRY, NULL, &entry);
        dbus_message_iter_append_basic(&entry, DBUS_TYPE_STRING, &key);
        dbus_message_iter_open_container(&entry, DBUS_TYPE_VARIANT, "as", &var);
        dbus_message_iter_open_container(&var, DBUS_TYPE_ARRAY, "s", &arr);
        for (size_t i = 0; i < n; i++)
            dbus_message_iter_append_basic(&arr, DBUS_TYPE_STRING, &uris[i]);
        dbus_message_iter_close_container(&var, &arr);
        dbus_message_iter_close_container(&entry, &var);
        dbus_message_iter_close_container(&dict, &entry);
    }
    dbus_message_iter_close_container(&it, &dict);
    dbus_connection_send(conn, m, NULL);
    dbus_message_unref(m);
    dbus_connection_flush(conn);
}

static void fake_open_file(DBusConnection *conn, DBusMessage *msg) {
    const char *sender = dbus_message_get_sender(msg);
    const char *title = "";
    const char *token = "";
    DBusMessageIter it, dict;
    assert(dbus_message_iter_init(msg, &it));
    dbus_message_iter_next(&it); /* parent window */
    dbus_message_iter_get_basic(&it, &title);
    dbus_message_iter_next(&it);
    dbus_message_iter_recurse(&it, &dict);
    while (dbus_message_iter_get_arg_type(&dict) == DBUS_TYPE_DICT_ENTRY) {
        DBusMessageIter entry, var;
        const char *key = NULL;
        dbus_message_iter_recurse(&dict, &entry);
        dbus_message_iter_get_basic(&entry, &key);
        dbus_message_iter_next(&entry);
        dbus_message_iter_recurse(&entry, &var);
        if (strcmp(key, "handle_token") == 0) dbus_message_iter_get_basic(&var, &token);
        dbus_message_iter_next(&dict);
    }

    char norm[128];
    snprintf(norm, sizeof norm, "%s", sender + 1);
    for (char *c = norm; *c; c++)
        if (*c == '.') *c = '_';
    char path[256];
    snprintf(path, sizeof path, "/org/freedesktop/portal/desktop/request/%s/%s", norm, token);

    DBusMessage *reply = dbus_message_new_method_return(msg);
    const char *pp = path;
    dbus_message_append_args(reply, DBUS_TYPE_OBJECT_PATH, &pp, DBUS_TYPE_INVALID);
    dbus_connection_send(conn, reply, NULL);
    dbus_message_unref(reply);
    dbus_connection_flush(conn);

    static const char *const picked[] = {"file:///tmp/a%20b", "file:///tmp/c"};
    if (strcmp(title, "pick") == 0) {
        send_response(conn, sender, path, 0, picked, 2);
    } else if (strcmp(title, "nonfile") == 0) {
        static const char *const mixed[] = {"file:///tmp/ok", "https://example.com/x"};
        send_response(conn, sender, path, 0, mixed, 2);
    } else if (strcmp(title, "cancel") == 0) {
        send_response(conn, sender, path, 1, NULL, 0);
    } else if (strcmp(title, "forge") == 0) {
        /* Another connection on the bus answers first. */
        DBusConnection *forger = dbus_bus_get_private(DBUS_BUS_SESSION, NULL);
        assert(forger);
        dbus_connection_set_exit_on_disconnect(forger, FALSE);
        static const char *const forged[] = {"file:///forged"};
        send_response(forger, sender, path, 0, forged, 1);
        dbus_connection_close(forger);
        dbus_connection_unref(forger);
        pause_ms(100);
        static const char *const real[] = {"file:///real"};
        send_response(conn, sender, path, 0, real, 1);
    } else if (strncmp(title, "shared:", 7) == 0) {
        /* A message for the caller's own shared connection. */
        DBusMessage *ping = dbus_message_new_signal("/org/example", "org.example.Test", "Ping");
        dbus_message_set_destination(ping, title + 7);
        dbus_connection_send(conn, ping, NULL);
        dbus_message_unref(ping);
        dbus_connection_flush(conn);
        pause_ms(50);
        send_response(conn, sender, path, 0, picked, 2);
    }
    /* "timeout": no answer. */
}

static void run_fake_portal(int ready_fd, int note_fd) {
    DBusConnection *conn = dbus_bus_get_private(DBUS_BUS_SESSION, NULL);
    if (!conn) _exit(1);
    dbus_connection_set_exit_on_disconnect(conn, FALSE);
    int r = dbus_bus_request_name(conn, portal_name, DBUS_NAME_FLAG_DO_NOT_QUEUE, NULL);
    if (write(ready_fd, r == DBUS_REQUEST_NAME_REPLY_PRIMARY_OWNER ? "R" : "F", 1) != 1) _exit(1);
    if (r != DBUS_REQUEST_NAME_REPLY_PRIMARY_OWNER) _exit(1);
    while (dbus_connection_read_write(conn, -1)) {
        DBusMessage *m;
        while ((m = dbus_connection_pop_message(conn)) != NULL) {
            if (dbus_message_is_method_call(m, "org.freedesktop.portal.FileChooser", "OpenFile"))
                fake_open_file(conn, m);
            else if (dbus_message_is_method_call(m, request_iface, "Close") &&
                     write(note_fd, "C", 1) != 1)
                _exit(1);
            dbus_message_unref(m);
        }
    }
    _exit(0);
}

static tam_portal_file_result_t choose(const char *title, int timeout_ms) {
    tam_portal_file_options_t o = {.title = title, .timeout_ms = timeout_ms};
    return tam_portal_file_choose(&o);
}

static void test_portal_bus(void) {
    int ready[2], note[2];
    assert(pipe(ready) == 0 && pipe(note) == 0);
    pid_t pid = fork();
    assert(pid >= 0);
    if (pid == 0) {
        close(ready[0]);
        close(note[0]);
        run_fake_portal(ready[1], note[1]);
    }
    close(ready[1]);
    close(note[1]);
    char c = 0;
    assert(read(ready[0], &c, 1) == 1);
    if (c != 'R') {
        fprintf(stderr, "the fake portal could not take %s\n", portal_name);
        abort();
    }

    /* A pick: every path present, the array NULL-terminated. */
    tam_portal_file_result_t r = choose("pick", 5000);
    assert(r.status == 0 && r.count == 2 && r.error_message == NULL);
    assert(strcmp(r.paths[0], "/tmp/a b") == 0 && strcmp(r.paths[1], "/tmp/c") == 0);
    assert(r.paths[2] == NULL);
    tam_portal_file_result_free(&r);

    /* A URI that is not a local file is an error, not a pick with a hole. */
    r = choose("nonfile", 5000);
    assert(r.status == 2 && r.paths == NULL && r.count == 0 && r.error_message != NULL);
    tam_portal_file_result_free(&r);

    r = choose("cancel", 5000);
    assert(r.status == 1 && r.paths == NULL && r.error_message == NULL);
    tam_portal_file_result_free(&r);

    /* An answer from a connection other than the portal is ignored. */
    r = choose("forge", 5000);
    assert(r.status == 0 && r.count == 1 && strcmp(r.paths[0], "/real") == 0);
    tam_portal_file_result_free(&r);

    /* A message waiting on the program's shared connection survives. */
    DBusConnection *shared = dbus_bus_get(DBUS_BUS_SESSION, NULL);
    assert(shared);
    dbus_connection_set_exit_on_disconnect(shared, FALSE);
    char title[256];
    snprintf(title, sizeof title, "shared:%s", dbus_bus_get_unique_name(shared));
    r = choose(title, 5000);
    assert(r.status == 0 && r.count == 2);
    tam_portal_file_result_free(&r);
    bool pinged = false;
    for (int i = 0; i < 20 && !pinged; i++) {
        DBusMessage *m = dbus_connection_pop_message(shared);
        if (!m) {
            dbus_connection_read_write(shared, 100);
            continue;
        }
        pinged = dbus_message_is_signal(m, "org.example.Test", "Ping");
        dbus_message_unref(m);
    }
    assert(pinged);
    dbus_connection_unref(shared);

    /* On timeout the dialog is closed. */
    r = choose("timeout", 300);
    assert(r.status == 2 && r.paths == NULL && r.error_message != NULL);
    tam_portal_file_result_free(&r);
    struct pollfd pfd = {.fd = note[0], .events = POLLIN};
    assert(poll(&pfd, 1, 2000) == 1 && read(note[0], &c, 1) == 1 && c == 'C');

    kill(pid, SIGTERM);
    int status;
    assert(waitpid(pid, &status, 0) == pid);
    close(ready[0]);
    close(note[0]);
    printf("  [PASS] test_portal_bus\n");
}

int main(int argc, char **argv) {
    if (argc > 1 && strcmp(argv[1], "--bus") == 0) {
        const char *bus = getenv("TAM_PORTAL_TEST_BUS");
        if (bus == NULL || strcmp(bus, "private") != 0) {
            fprintf(stderr, "--bus takes the portal's bus name; run it only on a "
                            "private bus (TAM_PORTAL_TEST_BUS=private under dbus-run-session)\n");
            return 2;
        }
        printf("Running libtam-portal bus tests...\n");
        test_portal_bus();
        printf("All libtam-portal bus tests passed successfully!\n");
        return 0;
    }
    printf("Running libtam-portal tests...\n");
    test_portal();
    test_uri_to_path_random();
    printf("All libtam-portal tests passed successfully!\n");
    return 0;
}
