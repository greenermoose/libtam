#include "tam_portal.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <time.h>
#include <unistd.h>
#include <errno.h>
#include <stdatomic.h>
#include <dbus/dbus.h>
#include "tam_internal.h"

char *tam_portal_uri_to_path(const char *uri) {
    if (!uri) { errno = EINVAL; return NULL; }
    const char *p = uri;
    if (strncmp(p, "file://", 7) == 0) {
        p += 7;
        /* Only a local host names a file on this machine. */
        if (strncmp(p, "localhost/", 10) == 0) p += 9;
        if (*p != '/') { errno = EINVAL; return NULL; }
    }

    size_t len = strlen(p);
    char *out = malloc(len + 1);
    if (!out) return NULL;

    size_t o = 0;
    for (size_t i = 0; i < len; i++) {
        if (p[i] == '%' && i + 2 < len) {
            int h1 = tam__hex_val(p[i + 1]);
            int h2 = h1 >= 0 ? tam__hex_val(p[i + 2]) : -1;
            if (h1 >= 0 && h2 >= 0) {
                char c = (char)((h1 << 4) | h2);
                if (c == '\0') {
                    free(out);
                    errno = EINVAL;
                    return NULL;
                }
                out[o++] = c;
                i += 2;
                continue;
            }
        }
        out[o++] = p[i];
    }
    out[o] = '\0';
    return out;
}

static void append_dict_string(DBusMessageIter *dict_iter, const char *key, const char *val) {
    DBusMessageIter entry_iter, var_iter;
    dbus_message_iter_open_container(dict_iter, DBUS_TYPE_DICT_ENTRY, NULL, &entry_iter);
    dbus_message_iter_append_basic(&entry_iter, DBUS_TYPE_STRING, &key);
    dbus_message_iter_open_container(&entry_iter, DBUS_TYPE_VARIANT, "s", &var_iter);
    dbus_message_iter_append_basic(&var_iter, DBUS_TYPE_STRING, &val);
    dbus_message_iter_close_container(&entry_iter, &var_iter);
    dbus_message_iter_close_container(dict_iter, &entry_iter);
}

static void append_dict_bool(DBusMessageIter *dict_iter, const char *key, dbus_bool_t val) {
    DBusMessageIter entry_iter, var_iter;
    dbus_message_iter_open_container(dict_iter, DBUS_TYPE_DICT_ENTRY, NULL, &entry_iter);
    dbus_message_iter_append_basic(&entry_iter, DBUS_TYPE_STRING, &key);
    dbus_message_iter_open_container(&entry_iter, DBUS_TYPE_VARIANT, "b", &var_iter);
    dbus_message_iter_append_basic(&var_iter, DBUS_TYPE_BOOLEAN, &val);
    dbus_message_iter_close_container(&entry_iter, &var_iter);
    dbus_message_iter_close_container(dict_iter, &entry_iter);
}

static void append_filters(DBusMessageIter *dict_iter, const char *extensions) {
    if (!extensions || !*extensions) return;

    /* Parse space-separated extensions */
    char *ext_copy = strdup(extensions);
    if (!ext_copy) return;

    char **exts = NULL;
    size_t count = 0;
    size_t cap = 0;

    char *saveptr = NULL;
    char *token = strtok_r(ext_copy, " \t\r\n", &saveptr);
    while (token) {
        while (*token == '.') token++;
        if (*token) {
            if (count >= cap) {
                cap = cap ? cap * 2 : 8;
                char **next_exts = realloc(exts, cap * sizeof(char *));
                if (!next_exts) break;
                exts = next_exts;
            }
            char *clean_ext = strdup(token);
            if (clean_ext) {
                for (char *c = clean_ext; *c; c++) *c = (char)tolower((unsigned char)*c);
                exts[count++] = clean_ext;
            }
        }
        token = strtok_r(NULL, " \t\r\n", &saveptr);
    }
    free(ext_copy);

    if (count == 0) {
        free(exts);
        return;
    }

    /* Build label: "*.ext1 *.ext2 ..." */
    size_t label_len = 0;
    for (size_t i = 0; i < count; i++) {
        label_len += strlen(exts[i]) + 3;
    }
    char *label = malloc(label_len + 1);
    if (!label) {
        for (size_t i = 0; i < count; i++) free(exts[i]);
        free(exts);
        return;
    }
    label[0] = '\0';
    for (size_t i = 0; i < count; i++) {
        if (i > 0) strcat(label, " ");
        strcat(label, "*.");
        strcat(label, exts[i]);
    }

    /* 1. filters: a(sa(us)) */
    {
        DBusMessageIter entry_iter, var_iter, filter_arr_iter, filter_struct_iter, pat_arr_iter;
        const char *key = "filters";
        const char *lbl = label;
        dbus_message_iter_open_container(dict_iter, DBUS_TYPE_DICT_ENTRY, NULL, &entry_iter);
        dbus_message_iter_append_basic(&entry_iter, DBUS_TYPE_STRING, &key);
        dbus_message_iter_open_container(&entry_iter, DBUS_TYPE_VARIANT, "a(sa(us))", &var_iter);
        dbus_message_iter_open_container(&var_iter, DBUS_TYPE_ARRAY, "(sa(us))", &filter_arr_iter);
        dbus_message_iter_open_container(&filter_arr_iter, DBUS_TYPE_STRUCT, NULL, &filter_struct_iter);
        dbus_message_iter_append_basic(&filter_struct_iter, DBUS_TYPE_STRING, &lbl);
        dbus_message_iter_open_container(&filter_struct_iter, DBUS_TYPE_ARRAY, "(us)", &pat_arr_iter);

        for (size_t i = 0; i < count; i++) {
            char pat_lower[128], pat_upper[128];
            snprintf(pat_lower, sizeof(pat_lower), "*.%s", exts[i]);
            snprintf(pat_upper, sizeof(pat_upper), "*.%s", exts[i]);
            for (char *c = pat_upper + 2; *c; c++) *c = (char)toupper((unsigned char)*c);

            dbus_uint32_t type = 0;
            const char *pat_l = pat_lower;
            DBusMessageIter p_struct_l;
            dbus_message_iter_open_container(&pat_arr_iter, DBUS_TYPE_STRUCT, NULL, &p_struct_l);
            dbus_message_iter_append_basic(&p_struct_l, DBUS_TYPE_UINT32, &type);
            dbus_message_iter_append_basic(&p_struct_l, DBUS_TYPE_STRING, &pat_l);
            dbus_message_iter_close_container(&pat_arr_iter, &p_struct_l);

            const char *pat_u = pat_upper;
            DBusMessageIter p_struct_u;
            dbus_message_iter_open_container(&pat_arr_iter, DBUS_TYPE_STRUCT, NULL, &p_struct_u);
            dbus_message_iter_append_basic(&p_struct_u, DBUS_TYPE_UINT32, &type);
            dbus_message_iter_append_basic(&p_struct_u, DBUS_TYPE_STRING, &pat_u);
            dbus_message_iter_close_container(&pat_arr_iter, &p_struct_u);
        }

        dbus_message_iter_close_container(&filter_struct_iter, &pat_arr_iter);
        dbus_message_iter_close_container(&filter_arr_iter, &filter_struct_iter);
        dbus_message_iter_close_container(&var_iter, &filter_arr_iter);
        dbus_message_iter_close_container(&entry_iter, &var_iter);
        dbus_message_iter_close_container(dict_iter, &entry_iter);
    }

    /* 2. current_filter: (sa(us)) */
    {
        DBusMessageIter entry_iter, var_iter, filter_struct_iter, pat_arr_iter;
        const char *key = "current_filter";
        const char *lbl = label;
        dbus_message_iter_open_container(dict_iter, DBUS_TYPE_DICT_ENTRY, NULL, &entry_iter);
        dbus_message_iter_append_basic(&entry_iter, DBUS_TYPE_STRING, &key);
        dbus_message_iter_open_container(&entry_iter, DBUS_TYPE_VARIANT, "(sa(us))", &var_iter);
        dbus_message_iter_open_container(&var_iter, DBUS_TYPE_STRUCT, NULL, &filter_struct_iter);
        dbus_message_iter_append_basic(&filter_struct_iter, DBUS_TYPE_STRING, &lbl);
        dbus_message_iter_open_container(&filter_struct_iter, DBUS_TYPE_ARRAY, "(us)", &pat_arr_iter);

        for (size_t i = 0; i < count; i++) {
            char pat_lower[128], pat_upper[128];
            snprintf(pat_lower, sizeof(pat_lower), "*.%s", exts[i]);
            snprintf(pat_upper, sizeof(pat_upper), "*.%s", exts[i]);
            for (char *c = pat_upper + 2; *c; c++) *c = (char)toupper((unsigned char)*c);

            dbus_uint32_t type = 0;
            const char *pat_l = pat_lower;
            DBusMessageIter p_struct_l;
            dbus_message_iter_open_container(&pat_arr_iter, DBUS_TYPE_STRUCT, NULL, &p_struct_l);
            dbus_message_iter_append_basic(&p_struct_l, DBUS_TYPE_UINT32, &type);
            dbus_message_iter_append_basic(&p_struct_l, DBUS_TYPE_STRING, &pat_l);
            dbus_message_iter_close_container(&pat_arr_iter, &p_struct_l);

            const char *pat_u = pat_upper;
            DBusMessageIter p_struct_u;
            dbus_message_iter_open_container(&pat_arr_iter, DBUS_TYPE_STRUCT, NULL, &p_struct_u);
            dbus_message_iter_append_basic(&p_struct_u, DBUS_TYPE_UINT32, &type);
            dbus_message_iter_append_basic(&p_struct_u, DBUS_TYPE_STRING, &pat_u);
            dbus_message_iter_close_container(&pat_arr_iter, &p_struct_u);
        }

        dbus_message_iter_close_container(&filter_struct_iter, &pat_arr_iter);
        dbus_message_iter_close_container(&var_iter, &filter_struct_iter);
        dbus_message_iter_close_container(&entry_iter, &var_iter);
        dbus_message_iter_close_container(dict_iter, &entry_iter);
    }

    free(label);
    for (size_t i = 0; i < count; i++) free(exts[i]);
    free(exts);
}

static const char portal_name[] = "org.freedesktop.portal.Desktop";
static const char request_iface[] = "org.freedesktop.portal.Request";

static void set_error(tam_portal_file_result_t *r, const char *msg) {
    free(r->error_message);
    r->error_message = strdup(msg && *msg ? msg : "Desktop portal error");
    r->status = 2;
}

static bool add_response_match(DBusConnection *conn, const char *path, DBusError *err) {
    char rule[512];
    int n = snprintf(rule, sizeof(rule),
                     "type='signal',sender='%s',interface='%s',member='Response',path='%s'",
                     portal_name, request_iface, path);
    if (n < 0 || (size_t)n >= sizeof(rule)) return false;
    dbus_bus_add_match(conn, rule, err);
    return !dbus_error_is_set(err);
}

/* Ask the portal to close a request whose dialog is still open. */
static void close_request(DBusConnection *conn, const char *path) {
    DBusMessage *m = dbus_message_new_method_call(portal_name, path, request_iface, "Close");
    if (!m) return;
    dbus_message_set_no_reply(m, TRUE);
    (void)dbus_connection_send(conn, m, NULL);
    dbus_message_unref(m);
    dbus_connection_flush(conn);
}

/* Collect the "uris" entry of a Response's results. False when memory ran
 * out; the URIs read so far stay in *uris for the caller to free. */
static bool read_uris(DBusMessageIter *results, char ***uris, size_t *count) {
    size_t cap = 0;
    while (dbus_message_iter_get_arg_type(results) == DBUS_TYPE_DICT_ENTRY) {
        DBusMessageIter entry;
        dbus_message_iter_recurse(results, &entry);
        const char *key = NULL;
        if (dbus_message_iter_get_arg_type(&entry) == DBUS_TYPE_STRING)
            dbus_message_iter_get_basic(&entry, &key);
        dbus_message_iter_next(&entry);
        if (key && strcmp(key, "uris") == 0 &&
            dbus_message_iter_get_arg_type(&entry) == DBUS_TYPE_VARIANT) {
            DBusMessageIter var, arr;
            dbus_message_iter_recurse(&entry, &var);
            if (dbus_message_iter_get_arg_type(&var) == DBUS_TYPE_ARRAY) {
                dbus_message_iter_recurse(&var, &arr);
                while (dbus_message_iter_get_arg_type(&arr) == DBUS_TYPE_STRING) {
                    const char *uri = NULL;
                    dbus_message_iter_get_basic(&arr, &uri);
                    if (*count >= cap) {
                        size_t next_cap = cap ? cap * 2 : 8;
                        char **next = tam_reallocarray(*uris, next_cap, sizeof(char *));
                        if (!next) return false;
                        *uris = next;
                        cap = next_cap;
                    }
                    char *copy = strdup(uri ? uri : "");
                    if (!copy) return false;
                    (*uris)[(*count)++] = copy;
                    dbus_message_iter_next(&arr);
                }
            }
        }
        dbus_message_iter_next(results);
    }
    return true;
}

/* Turn the picked URIs into paths. Every URI must be a local file:// URI:
 * a pick never comes back with a missing path. */
static void take_paths(tam_portal_file_result_t *r, char **uris, size_t count) {
    char **paths = calloc(count + 1, sizeof(char *));
    if (!paths) {
        set_error(r, "Out of memory reading the file chooser response");
        return;
    }
    for (size_t i = 0; i < count; i++) {
        if (strncmp(uris[i], "file://", 7) == 0) paths[i] = tam_portal_uri_to_path(uris[i]);
        if (!paths[i]) {
            bool oom = strncmp(uris[i], "file://", 7) == 0 && errno == ENOMEM;
            for (size_t j = 0; j < i; j++) free(paths[j]);
            free(paths);
            set_error(r, oom ? "Out of memory reading the file chooser response"
                             : "The file chooser returned a file that is not on this machine");
            return;
        }
    }
    r->paths = paths;
    r->count = count;
    r->status = 0;
}

tam_portal_file_result_t tam_portal_file_choose(const tam_portal_file_options_t *options) {
    static atomic_uint calls;
    tam_portal_file_result_t result;
    memset(&result, 0, sizeof(result));
    result.status = 2; /* Default to error */

    const char *title = (options && options->title) ? options->title : "Select file";
    bool multiple = options ? options->multiple : false;
    bool directory = options ? options->directory : false;
    const char *extensions = options ? options->extensions : NULL;
    int timeout_ms = (options && options->timeout_ms > 0) ? options->timeout_ms : 600000;

    DBusError err;
    dbus_error_init(&err);
    DBusConnection *conn = NULL;
    DBusMessage *msg = NULL;
    char *handle = NULL; /* the request path the portal answers on */
    char *portal = NULL; /* the portal's unique bus name */
    char **uris = NULL;
    size_t uri_count = 0;

    /* A private connection: the caller's shared one, and any messages
     * waiting on it, are never touched, and the bus drops the match rules
     * when this connection closes. */
    conn = dbus_bus_get_private(DBUS_BUS_SESSION, &err);
    if (!conn || dbus_error_is_set(&err)) {
        set_error(&result, dbus_error_is_set(&err) ? err.message
                                                   : "Failed to connect to D-Bus session bus");
        goto out;
    }
    dbus_connection_set_exit_on_disconnect(conn, FALSE);

    const char *unique_name = dbus_bus_get_unique_name(conn);
    if (!unique_name) {
        set_error(&result, "Failed to get D-Bus unique name");
        goto out;
    }

    /* Normalize unique name: skip ':' and replace '.' with '_' */
    const char *p_unique = unique_name;
    if (*p_unique == ':') p_unique++;
    char sender_norm[128];
    snprintf(sender_norm, sizeof(sender_norm), "%s", p_unique);
    for (char *c = sender_norm; *c; c++) {
        if (*c == '.') *c = '_';
    }

    char token[64];
    snprintf(token, sizeof(token), "tamlinux%ld_%u", (long)getpid(),
             atomic_fetch_add(&calls, 1u) + 1u);

    char predicted[256];
    snprintf(predicted, sizeof(predicted), "/org/freedesktop/portal/desktop/request/%s/%s", sender_norm, token);

    /* Subscribe up-front to the predicted response signal */
    if (!add_response_match(conn, predicted, &err)) {
        set_error(&result, dbus_error_is_set(&err) ? err.message : "Failed to watch the portal request");
        goto out;
    }

    /* Prepare OpenFile method call */
    msg = dbus_message_new_method_call(portal_name, "/org/freedesktop/portal/desktop",
                                       "org.freedesktop.portal.FileChooser", "OpenFile");
    if (!msg) {
        set_error(&result, "Out of memory creating D-Bus message");
        goto out;
    }

    DBusMessageIter args_iter;
    dbus_message_iter_init_append(msg, &args_iter);

    const char *parent_window = "";
    dbus_message_iter_append_basic(&args_iter, DBUS_TYPE_STRING, &parent_window);
    dbus_message_iter_append_basic(&args_iter, DBUS_TYPE_STRING, &title);

    DBusMessageIter dict_iter;
    dbus_message_iter_open_container(&args_iter, DBUS_TYPE_ARRAY, "{sv}", &dict_iter);

    append_dict_string(&dict_iter, "handle_token", token);
    append_dict_bool(&dict_iter, "multiple", multiple ? TRUE : FALSE);

    if (directory) {
        append_dict_bool(&dict_iter, "directory", TRUE);
    } else if (extensions && *extensions) {
        append_filters(&dict_iter, extensions);
    }

    dbus_message_iter_close_container(&args_iter, &dict_iter);

    /* Send method call synchronously */
    DBusMessage *reply = dbus_connection_send_with_reply_and_block(conn, msg, 10000, &err);
    if (!reply || dbus_error_is_set(&err)) {
        if (reply) dbus_message_unref(reply);
        set_error(&result, dbus_error_is_set(&err) ? err.message : "Portal OpenFile method call failed");
        goto out;
    }

    /* Only the portal that answered OpenFile may answer the request. */
    const char *reply_sender = dbus_message_get_sender(reply);
    if (reply_sender) portal = strdup(reply_sender);

    /* Extract actual request handle returned by OpenFile */
    DBusMessageIter reply_iter;
    if (dbus_message_iter_init(reply, &reply_iter) &&
        dbus_message_iter_get_arg_type(&reply_iter) == DBUS_TYPE_OBJECT_PATH) {
        const char *h = NULL;
        dbus_message_iter_get_basic(&reply_iter, &h);
        if (h) handle = strdup(h);
    } else {
        handle = strdup(predicted);
    }
    dbus_message_unref(reply);
    if (!reply_sender) {
        set_error(&result, "The portal reply has no sender");
        goto out;
    }
    if (!portal || !handle) {
        set_error(&result, "Out of memory reading the portal reply");
        goto out;
    }

    /* Older portals return a handle other than the predicted one. */
    if (strcmp(handle, predicted) != 0 && !add_response_match(conn, handle, &err))
        dbus_error_free(&err);

    /* Wait for the Response signal until the timeout. */
    bool got_response = false;
    bool complete = true;
    dbus_uint32_t response_code = 1;
    int64_t start = tam_monotonic_ms();

    while (!got_response) {
        int64_t elapsed = tam_monotonic_ms() - start;
        if (elapsed >= timeout_ms) {
            close_request(conn, handle);
            set_error(&result, "Timed out waiting for file chooser response");
            break;
        }

        DBusMessage *incoming = dbus_connection_pop_message(conn);
        if (!incoming) {
            int64_t wait_step = timeout_ms - elapsed;
            if (wait_step > 250) wait_step = 250;
            if (!dbus_connection_read_write(conn, (int)wait_step)) {
                set_error(&result, "D-Bus connection lost");
                break;
            }
            incoming = dbus_connection_pop_message(conn);
        }
        if (!incoming) continue;

        const char *sig_path = dbus_message_get_path(incoming);
        const char *sig_sender = dbus_message_get_sender(incoming);
        if (dbus_message_is_signal(incoming, request_iface, "Response") &&
            sig_sender && strcmp(sig_sender, portal) == 0 && sig_path &&
            (strcmp(sig_path, handle) == 0 || strcmp(sig_path, predicted) == 0)) {
            got_response = true;
            DBusMessageIter sig_iter;
            if (dbus_message_iter_init(incoming, &sig_iter) &&
                dbus_message_iter_get_arg_type(&sig_iter) == DBUS_TYPE_UINT32) {
                dbus_message_iter_get_basic(&sig_iter, &response_code);
                dbus_message_iter_next(&sig_iter);
                if (response_code == 0 &&
                    dbus_message_iter_get_arg_type(&sig_iter) == DBUS_TYPE_ARRAY) {
                    DBusMessageIter results;
                    dbus_message_iter_recurse(&sig_iter, &results);
                    complete = read_uris(&results, &uris, &uri_count);
                }
            }
        }
        dbus_message_unref(incoming);
    }

    if (got_response) {
        if (response_code != 0 || uri_count == 0) {
            result.status = 1; /* Nothing picked / cancelled */
        } else if (!complete) {
            set_error(&result, "Out of memory reading the file chooser response");
        } else {
            take_paths(&result, uris, uri_count);
        }
    }

out:
    for (size_t i = 0; i < uri_count; i++) free(uris[i]);
    free(uris);
    free(handle);
    free(portal);
    if (msg) dbus_message_unref(msg);
    if (conn) {
        dbus_connection_close(conn);
        dbus_connection_unref(conn);
    }
    dbus_error_free(&err);
    if (result.status != 2) {
        free(result.error_message);
        result.error_message = NULL;
    }
    return result;
}

void tam_portal_file_result_free(tam_portal_file_result_t *res) {
    if (!res) return;
    if (res->paths) {
        for (size_t i = 0; i < res->count; i++) {
            free(res->paths[i]);
        }
        free(res->paths);
        res->paths = NULL;
    }
    if (res->error_message) {
        free(res->error_message);
        res->error_message = NULL;
    }
    res->count = 0;
    res->status = 0;
}
