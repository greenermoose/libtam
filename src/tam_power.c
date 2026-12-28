#define _POSIX_C_SOURCE 200809L

#include <stdlib.h>
#include <string.h>

#include <tam_dbus.h>
#include <tam_power.h>

#define PROPERTIES "org.freedesktop.DBus.Properties"

enum { ENDPOINTS = 2, RETRY_MS = 1000, RETRY_LIMIT_MS = 30000 };

/* The daemon's present name and the one it had before. Each is followed on a
 * connection of its own, so that losing one does not lose the other. */
static const struct {
    const char *name, *path;
} known[ENDPOINTS] = {
    { "org.freedesktop.UPower.PowerProfiles", "/org/freedesktop/UPower/PowerProfiles" },
    { "net.hadess.PowerProfiles", "/net/hadess/PowerProfiles" },
};

struct endpoint {
    struct tam_power *power;
    size_t which;
    tam_dbus_t *bus;
    int retry;
    uint64_t retry_ms;
    char *owner;
    tam_dbus_id_t signal;
};

struct tam_power {
    tam_loop_t *loop;
    tam_power_fn changed;
    void *data;
    struct endpoint endpoints[ENDPOINTS];
    struct endpoint *selected;
    struct tam_power_profiles current;
    tam_dbus_id_t fetch, change;
    bool dirty;
};

static bool connect_endpoint(void *data);

static int profile_rank(const char *name)
{
    static const char *const ranks[TAM_POWER_PROFILES] = {
        "power-saver", "balanced", "performance"
    };
    for (int i = 0; i < TAM_POWER_PROFILES; ++i)
        if (strcmp(name, ranks[i]) == 0)
            return i;
    return -1;
}

static bool child(DBusMessageIter *from, int type, DBusMessageIter *into)
{
    if (dbus_message_iter_get_arg_type(from) != type)
        return false;
    dbus_message_iter_recurse(from, into);
    return true;
}

static const char *string(DBusMessageIter *iter)
{
    const char *text = NULL;
    if (dbus_message_iter_get_arg_type(iter) == DBUS_TYPE_STRING)
        dbus_message_iter_get_basic(iter, &text);
    return text;
}

static bool member(DBusMessageIter dict, const char *key, DBusMessageIter *value)
{
    DBusMessageIter pair;
    for (; child(&dict, DBUS_TYPE_DICT_ENTRY, &pair);
         dbus_message_iter_next(&dict)) {
        const char *name = string(&pair);
        if (name && strcmp(name, key) == 0 && dbus_message_iter_next(&pair))
            return child(&pair, DBUS_TYPE_VARIANT, value);
    }
    return false;
}

static tam_dbus_id_t call(struct endpoint *to, DBusMessage *message,
    const char *reply, int timeout_ms, tam_dbus_reply_fn done)
{
    if (!message)
        return 0;
    tam_dbus_id_t id = tam_dbus_call(to->bus, message, reply, to->owner,
        timeout_ms, done, to->power);
    dbus_message_unref(message);
    return id;
}

static void publish(struct tam_power *power, const struct tam_power_profiles *next)
{
    if (memcmp(&power->current, next, sizeof *next) == 0)
        return;
    power->current = *next;
    if (power->changed)
        power->changed(power->data);
}

static void profiles_reply(enum tam_dbus_status status, DBusMessage *message,
    void *data)
{
    struct tam_power *power = data;
    power->fetch = 0;
    DBusMessageIter args, props, profile, list, row, name;
    struct tam_power_profiles next = {0};
    const char *offered[TAM_POWER_PROFILES] = {0};
    const bool read = status == TAM_DBUS_OK &&
        dbus_message_iter_init(message, &args) &&
        child(&args, DBUS_TYPE_ARRAY, &props);
    if (read && member(props, "ActiveProfile", &profile)) {
        const char *active = string(&profile);
        if (active && profile_rank(active) >= 0)
            strcpy(next.active, active);
    }
    if (read && member(props, "Profiles", &profile) &&
        child(&profile, DBUS_TYPE_ARRAY, &list)) {
        for (size_t n = 0; n < 32 && child(&list, DBUS_TYPE_ARRAY, &row);
             ++n, dbus_message_iter_next(&list)) {
            const char *text = member(row, "Profile", &name) ? string(&name) : NULL;
            const int rank = text ? profile_rank(text) : -1;
            if (rank >= 0)
                offered[rank] = text;
        }
    }
    for (size_t i = 0; i < TAM_POWER_PROFILES; ++i)
        if (offered[i])
            strcpy(next.names[next.count++], offered[i]);
    /* The callback may close us, so nothing is touched after it. */
    if (power->dirty)
        tam_power_refresh(power);
    if (read)
        publish(power, &next);
}

void tam_power_refresh(tam_power_t *power)
{
    struct endpoint *from = power ? power->selected : NULL;
    if (!from || !from->owner || power->fetch)
        return;
    power->dirty = false;
    DBusMessage *message = dbus_message_new_method_call(from->owner,
        known[from->which].path, PROPERTIES, "GetAll");
    const char *interface = known[from->which].name;
    if (message && !dbus_message_append_args(message, DBUS_TYPE_STRING,
            &interface, DBUS_TYPE_INVALID)) {
        dbus_message_unref(message);
        return;
    }
    power->fetch = call(from, message, "a{sv}", 2000, profiles_reply);
}

static void profiles_signal(DBusMessage *message, void *data)
{
    (void)message;
    struct endpoint *from = data;
    if (from->power->selected != from)
        return;
    from->power->dirty = from->power->fetch != 0;
    tam_power_refresh(from->power);
}

static void cancel_calls(struct tam_power *power)
{
    if (power->selected && power->selected->bus) {
        tam_dbus_cancel(power->selected->bus, power->fetch);
        tam_dbus_cancel(power->selected->bus, power->change);
    }
    power->fetch = power->change = 0;
}

static void owner_changed(const char *owner, void *data)
{
    struct endpoint *service = data;
    struct tam_power *power = service->power;
    bool reset = power->selected == service;
    if (reset)
        cancel_calls(power);
    if (service->bus)
        tam_dbus_cancel(service->bus, service->signal);
    free(service->owner);
    service->owner = *owner ? strdup(owner) : NULL;
    service->signal = service->owner && service->bus ?
        tam_dbus_subscribe(service->bus, service->owner,
            known[service->which].path, PROPERTIES, "PropertiesChanged",
            known[service->which].name, profiles_signal, service) : 0;
    struct endpoint *next = power->endpoints[0].owner ? &power->endpoints[0] :
        power->endpoints[1].owner ? &power->endpoints[1] : NULL;
    if (next != power->selected) {
        cancel_calls(power);
        reset = true;
    }
    power->selected = next;
    if (reset) {
        tam_power_refresh(power);
        publish(power, &(struct tam_power_profiles){0});
    }
}

static void retry_endpoint(struct endpoint *service)
{
    if (service->retry)
        return;
    service->retry = tam_loop_timer(service->power->loop, service->retry_ms,
        connect_endpoint, service);
    if (service->retry < 0)
        service->retry = 0;
    service->retry_ms = service->retry_ms < RETRY_LIMIT_MS / 2 ?
        service->retry_ms * 2 : RETRY_LIMIT_MS;
}

static void disconnected(void *data)
{
    struct endpoint *service = data;
    tam_dbus_close(service->bus);
    service->bus = NULL;
    retry_endpoint(service);
    owner_changed("", service);
}

static bool connect_endpoint(void *data)
{
    struct endpoint *service = data;
    service->retry = 0;
    service->bus = tam_dbus_open(service->power->loop, DBUS_BUS_SYSTEM,
        disconnected, service);
    if (!service->bus || !tam_dbus_watch_name(service->bus,
            known[service->which].name, owner_changed, service)) {
        tam_dbus_close(service->bus);
        service->bus = NULL;
        retry_endpoint(service);
    } else {
        service->retry_ms = RETRY_MS;
    }
    return false;
}

tam_power_t *tam_power_open(tam_loop_t *loop, tam_power_fn changed, void *data)
{
    struct tam_power *power = loop ? calloc(1, sizeof *power) : NULL;
    if (!power)
        return NULL;
    power->loop = loop;
    power->changed = changed;
    power->data = data;
    for (size_t i = 0; i < ENDPOINTS; ++i) {
        power->endpoints[i] = (struct endpoint){
            .power = power, .which = i, .retry_ms = RETRY_MS
        };
        connect_endpoint(&power->endpoints[i]);
    }
    return power;
}

void tam_power_close(tam_power_t *power)
{
    if (!power)
        return;
    for (size_t i = 0; i < ENDPOINTS; ++i) {
        tam_loop_timer_cancel(power->loop, power->endpoints[i].retry);
        tam_dbus_close(power->endpoints[i].bus);
        free(power->endpoints[i].owner);
    }
    free(power);
}

const struct tam_power_profiles *tam_power_current(const tam_power_t *power)
{
    static const struct tam_power_profiles none;
    return power ? &power->current : &none;
}

static void change_done(enum tam_dbus_status status, DBusMessage *message,
    void *data)
{
    (void)status;
    (void)message;
    struct tam_power *power = data;
    power->change = 0;
    power->dirty = power->fetch != 0;
    tam_power_refresh(power);
}

bool tam_power_set(tam_power_t *power, const char *profile)
{
    struct endpoint *to = power ? power->selected : NULL;
    if (!to || power->change || !profile || profile_rank(profile) < 0)
        return false;
    DBusMessage *message = dbus_message_new_method_call(to->owner,
        known[to->which].path, PROPERTIES, "Set");
    if (!message)
        return false;
    const char *interface = known[to->which].name, *key = "ActiveProfile";
    DBusMessageIter args, variant = DBUS_MESSAGE_ITER_INIT_CLOSED;
    dbus_message_iter_init_append(message, &args);
    if (!dbus_message_iter_append_basic(&args, DBUS_TYPE_STRING, &interface) ||
        !dbus_message_iter_append_basic(&args, DBUS_TYPE_STRING, &key) ||
        !dbus_message_iter_open_container(&args, DBUS_TYPE_VARIANT, "s", &variant) ||
        !dbus_message_iter_append_basic(&variant, DBUS_TYPE_STRING, &profile) ||
        !dbus_message_iter_close_container(&args, &variant)) {
        dbus_message_iter_abandon_container_if_open(&args, &variant);
        dbus_message_unref(message);
        return false;
    }
    dbus_message_set_allow_interactive_authorization(message, TRUE);
    power->change = call(to, message, "", 3000, change_done);
    return power->change != 0;
}
