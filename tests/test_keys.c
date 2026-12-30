/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Key files and their reload, through libtam-tui. */
#include "tam_tui.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int failed, passed;
#define CHECK(x) do { if (x) passed++; else { failed++; \
    fprintf(stderr, "%s:%d: failed: %s\n", __FILE__, __LINE__, #x); } } while (0)

static char root[] = "/tmp/tam-keys-XXXXXX";

static void put(const char *name, const char *text)
{
    char path[512];
    snprintf(path, sizeof(path), "%s/%s", root, name);
    if (text == NULL) { unlink(path); return; }
    FILE *f = fopen(path, "w");
    if (f == NULL) { perror(path); exit(1); }
    fputs(text, f);
    fclose(f);
}

static const tam_tui_action_t view[] = {
    {"help", "Help", {"g"}, 0},
    {"update", "Update", {"Ctrl+U"}, 0},
    {"sort", "Sort", {"Ctrl+S"}, 0},
};

static const char *at(const tam_tui_actions_t *a, const char *key)
{
    tam_key_event_t ev;
    const char *id = NULL;
    if (tam_key_name_parse(key, &ev)) id = tam_tui_actions_lookup(a, "main", &ev);
    return id != NULL ? id : "";
}

static void clear(void)
{
    put("config/tamlinux/keys/standard.keys", NULL);
    put("config/tamlinux/keys/demo.keys", NULL);
    put("share/tamlinux/keys/standard.keys", NULL);
}

int main(void)
{
    char err[256];
    static const char *const dirs[] = {
        "config", "config/tamlinux", "config/tamlinux/keys", "share",
        "share/tamlinux", "share/tamlinux/keys", "run", "data",
    };
    if (mkdtemp(root) == NULL) return 1;
    for (size_t i = 0; i < sizeof(dirs) / sizeof(dirs[0]); i++) {
        char path[512];
        snprintf(path, sizeof(path), "%s/%s", root, dirs[i]);
        if (mkdir(path, 0700) != 0) return 1;
    }
    char config[512], run[512], data[512];
    snprintf(config, sizeof(config), "%s/config", root);
    snprintf(run, sizeof(run), "%s/run", root);
    snprintf(data, sizeof(data), "%s/data", root);
    setenv("XDG_CONFIG_HOME", config, 1);
    setenv("XDG_RUNTIME_DIR", run, 1);
    setenv("XDG_DATA_HOME", data, 1);
    unsetenv("TAMLINUX_ACTIONS_FILE");

    tam_tui_actions_t *a = tam_tui_actions_new("demo");
    CHECK(a != NULL && tam_tui_actions_add(a, "main", view, 3) == 0);
#define LOAD() tam_tui_actions_load(a, true, root, err, sizeof(err))
#define RELOAD() tam_tui_actions_reload(a, err, sizeof(err))

    CHECK(LOAD() == 0);
    CHECK(strcmp(at(a, "Ctrl+U"), "update") == 0);

    /* A standard key reaches a view's own key; the last line wins. */
    put("config/tamlinux/keys/standard.keys",
        "bind any Ctrl+U sort\nbind any Ctrl+U help\nbind any F5 update\n");
    CHECK(RELOAD() == 0);
    CHECK(strcmp(at(a, "Ctrl+U"), "help") == 0);
    CHECK(strcmp(at(a, "F5"), "update") == 0);
    CHECK(strcmp(at(a, "Ctrl+S"), "sort") == 0);

    /* A command this program lacks leaves the key alone. */
    put("config/tamlinux/keys/standard.keys", "bind any Ctrl+U replace\n");
    CHECK(RELOAD() == 0);
    CHECK(strcmp(at(a, "Ctrl+U"), "update") == 0);

    /* The program's file: include, then its own lines. */
    put("config/tamlinux/keys/standard.keys", "bind any F5 update\n");
    put("config/tamlinux/keys/demo.keys",
        "include standard\nbind demo F5 sort\nunbind demo Ctrl+S\n"
        "bind demo guidance-nothing sort\n");
    CHECK(RELOAD() == -1); /* a bad key, so the keys stay */
    CHECK(strstr(err, "demo.keys:4:") != NULL);
    CHECK(strcmp(at(a, "Ctrl+U"), "update") == 0);
    put("config/tamlinux/keys/demo.keys",
        "include standard\nbind demo F5 sort\nunbind demo Ctrl+S\n");
    CHECK(RELOAD() == 0);
    CHECK(strcmp(at(a, "F5"), "sort") == 0);
    CHECK(strcmp(at(a, "Ctrl+S"), "") == 0);

    /* The include comes last, so it wins. */
    put("config/tamlinux/keys/demo.keys", "bind demo F5 sort\ninclude standard\n");
    CHECK(RELOAD() == 0);
    CHECK(strcmp(at(a, "F5"), "update") == 0);

    /* Without the include, no standard keys of yours. */
    put("config/tamlinux/keys/demo.keys", "bind demo.main F6 sort\n");
    CHECK(RELOAD() == 0);
    CHECK(strcmp(at(a, "F5"), "") == 0);
    CHECK(strcmp(at(a, "F6"), "sort") == 0);

    /* The standard's name for help, and a shipped line, which leaves a
     * view's own key alone. */
    clear();
    put("share/tamlinux/keys/standard.keys",
        "bind any Ctrl+S guidance\nbind any F1 guidance\n");
    CHECK(RELOAD() == 0);
    CHECK(strcmp(at(a, "Ctrl+S"), "sort") == 0);
    CHECK(strcmp(at(a, "F1"), "help") == 0);

    /* Lines for other programs are ignored; bad lines are named. */
    clear();
    put("config/tamlinux/keys/standard.keys",
        "# note\nversion 1\nbind other F2 sort\nbogus\n");
    CHECK(RELOAD() == -1 && strstr(err, "standard.keys:4:") != NULL);
    put("config/tamlinux/keys/standard.keys", "include standard\n");
    CHECK(RELOAD() == -1 && strstr(err, "includes itself") != NULL);
    put("config/tamlinux/keys/standard.keys", "include absent\n");
    CHECK(RELOAD() == -1 && strstr(err, "absent") != NULL);
    put("config/tamlinux/keys/standard.keys", "bind any Meta+F2 sort\n");
    CHECK(RELOAD() == -1 && strstr(err, "standard.keys:1:") != NULL);

    /* Key presses outside a terminal: chords, sequences, and a key that ends
     * a sequence and counts by itself. */
    clear();
    static const tam_tui_action_t two[] = {
        {"sort", "Sort", {"z a", "Ctrl+S"}, 0},
        {"extra", "Extra", {"x"}, 0},
    };
    clear();
    CHECK(tam_tui_actions_add(a, NULL, two + 1, 1) == 0);
    CHECK(tam_tui_actions_add(a, "main", two, 1) == 0 && RELOAD() == 0);
    tam_tui_press_t press = {0};
    tam_key_event_t z, sa, u, x;
    CHECK(tam_key_name_parse("z", &z) && tam_key_name_parse("a", &sa) &&
          tam_key_name_parse("Ctrl+U", &u) && tam_key_name_parse("x", &x));
#define PRESS(k) tam_tui_actions_press(a, "main", &press, &(k))
    const char *id = PRESS(u);
    CHECK(id != NULL && strcmp(id, "update") == 0 && !tam_tui_press_waiting(&press));
    CHECK(PRESS(z) == NULL && tam_tui_press_waiting(&press));
    id = PRESS(sa);
    CHECK(id != NULL && strcmp(id, "sort") == 0 && !tam_tui_press_waiting(&press));
    CHECK(PRESS(z) == NULL);
    id = PRESS(u);
    CHECK(id != NULL && strcmp(id, "update") == 0 && !tam_tui_press_waiting(&press));
    CHECK(PRESS(sa) == NULL && !tam_tui_press_waiting(&press));
    CHECK(tam_tui_actions_press(a, "main", NULL, &u) == NULL);

    const tam_tui_action_t *list[8];
    CHECK(tam_tui_actions_list(a, "main", list, 8) == 4);
    CHECK(strcmp(list[2]->id, "sort") == 0 && strcmp(list[3]->id, "extra") == 0);
    CHECK(tam_tui_actions_list(a, "main", list, 2) == 2);
    CHECK(tam_tui_actions_list(NULL, "main", list, 8) == 0);

    /* Telling programs to reload. */
    clear();
    int fd = tam_tui_keys_watch(a);
    CHECK(fd >= 0);
    CHECK(!tam_tui_keys_signaled(a, fd));
    CHECK(tam_tui_keys_signal("other") == 0 && !tam_tui_keys_signaled(a, fd));
    CHECK(tam_tui_keys_signal("demo") == 0 && tam_tui_keys_signaled(a, fd));
    CHECK(tam_tui_keys_signal("demo") == 0 && tam_tui_keys_signaled(a, fd));
    CHECK(tam_tui_keys_signal(NULL) == 0 && tam_tui_keys_signaled(a, fd));
    CHECK(tam_tui_keys_signal("../x") == -1);
    close(fd);

    tam_tui_actions_free(a);
    char command[600];
    snprintf(command, sizeof(command), "rm -rf -- '%s'", root);
    if (system(command) != 0) failed++;
    printf("test_keys: %d passed, %d failed\n", passed, failed);
    return failed != 0;
}
