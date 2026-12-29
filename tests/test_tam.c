#include "tam.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <assert.h>
#include <sys/resource.h>
#include <unistd.h>
#include <time.h>
#include <sys/stat.h>
#include <errno.h>
#include <signal.h>
#include <fcntl.h>
#include <stdint.h>
#include <sys/wait.h>

static void test_version(void) {
    const char *v = tam_version();
    assert(v != NULL);
    assert(strcmp(v, TAM_VERSION_STRING) == 0);
    printf("  [PASS] test_version: %s\n", v);
}

static void test_str(void) {
    tam_str_t s = tam_str_new("Hello");
    assert(tam_str_len(s) == 5);
    assert(strcmp(s, "Hello") == 0);

    s = tam_str_cat(s, ", ");
    s = tam_str_cat(s, "Tamlinux!");
    assert(tam_str_len(s) == 16);
    assert(strcmp(s, "Hello, Tamlinux!") == 0);

    s = tam_str_cat_printf(s, " Ver: %d.%d", 0, 1);
    assert(strstr(s, "Ver: 0.1") != NULL);

    tam_str_t trimmed = tam_str_new("  \t padded text \n ");
    trimmed = tam_str_trim(trimmed, " \t\n\r");
    assert(strcmp(trimmed, "padded text") == 0);
    tam_str_free(trimmed);

    tam_str_free(s);

    /* Edge cases: trim to nothing, trim "", length helpers, clear, dup. */
    tam_str_t e = tam_str_new("");
    e = tam_str_trim(e, " ");
    assert(e && tam_str_len(e) == 0 && e[0] == '\0');
    e = tam_str_cat(e, "   ");
    e = tam_str_trim(e, " ");
    assert(tam_str_len(e) == 0);
    e = tam_str_cat_len(e, "ab\0cd", 5);
    assert(tam_str_len(e) == 5 && memcmp(e, "ab\0cd", 5) == 0);
    tam_str_t d = tam_str_dup(e);
    assert(d && tam_str_len(d) == 5 && memcmp(d, "ab\0cd", 6) == 0);
    tam_str_clear(e);
    assert(tam_str_len(e) == 0 && e[0] == '\0' && tam_str_avail(e) >= 5);
    tam_str_free(d);
    tam_str_t n = tam_str_new_len("xyz", 2);
    assert(n && strcmp(n, "xy") == 0);
    tam_str_free(n);

    /* An impossible size fails with ENOMEM and leaves the string intact. */
    errno = 0;
    tam_str_t big = tam_str_cat_len(e, "x", SIZE_MAX - 8);
    assert(big == NULL && errno == ENOMEM);
    e = tam_str_cat(e, "kept");
    assert(e && strcmp(e, "kept") == 0);
    assert(tam_str_new_len(NULL, SIZE_MAX - 4) == NULL);
    tam_str_free(e);
    printf("  [PASS] test_str\n");
}

static void test_fs_read_kinds(void) {
    char dir[] = "/tmp/test_tam_read.XXXXXX";
    assert(mkdtemp(dir));
    char path[256];

    /* /proc files report size 0 but have contents. */
    size_t len = 0;
    char *proc = tam_fs_read("/proc/self/status", 0, &len);
    assert(proc && len > 0 && strstr(proc, "Name:"));
    free(proc);

    /* A FIFO is refused at once instead of blocking. */
    snprintf(path, sizeof path, "%s/fifo", dir);
    assert(mkfifo(path, 0600) == 0);
    errno = 0;
    assert(tam_fs_read(path, 0, &len) == NULL && errno == EINVAL);
    unlink(path);

    /* A directory is refused. */
    errno = 0;
    assert(tam_fs_read(dir, 0, &len) == NULL && errno == EISDIR);

    /* The cap. */
    snprintf(path, sizeof path, "%s/capped", dir);
    assert(tam_fs_write_atomic(path, "0123456789", 10, 0, 0600) == 0);
    errno = 0;
    assert(tam_fs_read(path, 9, &len) == NULL && errno == EFBIG);
    char *ok = tam_fs_read(path, 10, &len);
    assert(ok && len == 10 && strcmp(ok, "0123456789") == 0);
    free(ok);
    unlink(path);

    /* A missing file keeps open's errno. */
    snprintf(path, sizeof path, "%s/missing", dir);
    errno = 0;
    assert(tam_fs_read(path, 0, &len) == NULL && errno == ENOENT);

    /* A pipe through tam_fd_read_all. */
    int fds[2];
    assert(pipe(fds) == 0);
    assert(write(fds[1], "piped", 5) == 5);
    close(fds[1]);
    char *piped = tam_fd_read_all(fds[0], 0, &len);
    assert(piped && len == 5 && strcmp(piped, "piped") == 0);
    free(piped);
    close(fds[0]);
    assert(pipe(fds) == 0);
    assert(write(fds[1], "toolong", 7) == 7);
    close(fds[1]);
    errno = 0;
    assert(tam_fd_read_all(fds[0], 3, &len) == NULL && errno == EFBIG);
    close(fds[0]);

    rmdir(dir);
    printf("  [PASS] test_fs_read_kinds\n");
}

static void test_write_atomic_modes(void) {
    char dir[] = "/tmp/test_tam_write.XXXXXX";
    assert(mkdtemp(dir));
    char path[256], link[256], real[256];
    struct stat st;

    /* KEEP_MODE keeps an executable script executable and a private file
     * private; without it the given mode applies. */
    snprintf(path, sizeof path, "%s/script", dir);
    assert(tam_fs_write_atomic(path, "#!/bin/sh\n", 10, 0, 0755) == 0);
    assert(tam_fs_write_atomic(path, "#!/bin/sh\n:\n", 12, TAM_FS_KEEP_MODE, 0644) == 0);
    assert(stat(path, &st) == 0 && (st.st_mode & 0777) == 0755);
    assert(tam_fs_write_atomic(path, "x", 1, 0, 0644) == 0);
    assert(stat(path, &st) == 0 && (st.st_mode & 0777) == 0644);
    snprintf(real, sizeof real, "%s/private", dir);
    assert(tam_fs_write_atomic(real, "s", 1, 0, 0600) == 0);
    assert(tam_fs_write_atomic(real, "t", 1, TAM_FS_KEEP_MODE, 0644) == 0);
    assert(stat(real, &st) == 0 && (st.st_mode & 0777) == 0600);
    /* A new file under KEEP_MODE takes the given mode. */
    snprintf(path, sizeof path, "%s/fresh", dir);
    assert(tam_fs_write_atomic(path, "f", 1, TAM_FS_KEEP_MODE, 0640) == 0);
    assert(stat(path, &st) == 0 && (st.st_mode & 0777) == 0640);
    unlink(path);

    /* Writing through a symbolic link changes its target, not the link. */
    snprintf(link, sizeof link, "%s/link", dir);
    assert(symlink("private", link) == 0);
    assert(tam_fs_write_atomic(link, "via link", 8, TAM_FS_KEEP_MODE, 0644) == 0);
    assert(lstat(link, &st) == 0 && S_ISLNK(st.st_mode));
    size_t len = 0;
    char *got = tam_fs_read(real, 0, &len);
    assert(got && strcmp(got, "via link") == 0);
    free(got);
    assert(stat(real, &st) == 0 && (st.st_mode & 0777) == 0600);

    /* A dangling link creates its target. */
    snprintf(path, sizeof path, "%s/dangling", dir);
    assert(symlink("created", path) == 0);
    assert(tam_fs_write_atomic(path, "new", 3, 0, 0600) == 0);
    snprintf(real, sizeof real, "%s/created", dir);
    got = tam_fs_read(real, 0, &len);
    assert(got && strcmp(got, "new") == 0);
    free(got);
    unlink(real);
    unlink(path);

    /* REPLACE_LINK replaces the link itself. */
    assert(tam_fs_write_atomic(link, "plain", 5, TAM_FS_REPLACE_LINK, 0600) == 0);
    assert(lstat(link, &st) == 0 && S_ISREG(st.st_mode));
    snprintf(real, sizeof real, "%s/private", dir);
    got = tam_fs_read(real, 0, &len);
    assert(got && strcmp(got, "via link") == 0);
    free(got);

    /* A link loop fails with ELOOP and nothing is written. */
    snprintf(path, sizeof path, "%s/loop", dir);
    assert(symlink("loop", path) == 0);
    errno = 0;
    assert(tam_fs_write_atomic(path, "x", 1, 0, 0600) == -1 && errno == ELOOP);
    unlink(path);

    unlink(link);
    unlink(real);
    snprintf(path, sizeof path, "%s/script", dir);
    unlink(path);
    rmdir(dir);
    printf("  [PASS] test_write_atomic_modes\n");
}

static void test_fs(void) {
    const char *test_path = "/tmp/test_tam_fs.txt";
    const char *data = "Tamlinux atomic write test data\n";
    size_t len = strlen(data);

    assert(tam_fs_write_atomic(test_path, data, len, 0, 0644) == 0);
    assert(tam_fs_file_exists(test_path));

    size_t read_len = 0;
    char *content = tam_fs_read(test_path, 0, &read_len);
    assert(content != NULL);
    assert(read_len == len);
    assert(strcmp(content, data) == 0);

    free(content);
    unlink(test_path);
    assert(!tam_fs_file_exists(test_path));
    printf("  [PASS] test_fs\n");
}

static int ini_callback(void *user, const char *section, const char *name, const char *value) {
    int *count = (int *)user;
    (*count)++;
    if (strcmp(section, "desktop") == 0 && strcmp(name, "mode") == 0) {
        assert(strcmp(value, "windows") == 0);
    }
    return 0;
}

static int ini_copy_value(void *user, const char *section, const char *name,
                          const char *value) {
    (void)section;
    (void)name;
    snprintf(user, 32, "%s", value);
    return 0;
}

static int ini_stop_at_b(void *user, const char *section, const char *name,
                         const char *value) {
    (void)user; (void)section; (void)value;
    return strcmp(name, "b") == 0;
}

static void test_ini(void) {
    const char *ini_data =
        "# Tamlinux configuration\n"
        "[desktop]\n"
        "mode = windows\n"
        "monitors = 3\n"
        "[theme]\n"
        "variant = dark\n";

    int count = 0;
    int res = tam_ini_parse_string(ini_data, ini_callback, &count);
    assert(res == 0);
    assert(count == 3);

    /* Errors: parsing continues, the first error line is returned, and a
     * bad section's keys are not passed on. */
    char long_section[200];
    memset(long_section, 's', sizeof long_section);
    long_section[0] = '[';
    long_section[sizeof long_section - 2] = ']';
    long_section[sizeof long_section - 1] = '\0';
    char bad[512];
    snprintf(bad, sizeof bad,
             "[desktop]\n"
             "mode = windows\n"
             "stray words\n"         /* line 3: no separator */
             "%s\n"                  /* line 4: section name too long */
             "hidden = 1\n"
             "[unclosed\n"           /* line 6 */
             "also = hidden\n"
             "[theme]\n"
             "variant: dark\n",
             long_section);
    count = 0;
    assert(tam_ini_parse_string(bad, ini_callback, &count) == 3);
    assert(count == 2);

    /* Only ASCII spaces are trimmed: a value's non-breaking space stays. */
    char nbsp_value[32] = "";
    assert(tam_ini_parse_string("k = \xc2\xa0x\xc2\xa0\v\n", ini_copy_value, nbsp_value) == 0);
    assert(strcmp(nbsp_value, "\xc2\xa0x\xc2\xa0") == 0);
    errno = 0;
    assert(tam_ini_parse_string(NULL, ini_callback, &count) == -1 && errno == EINVAL);

    /* A handler's non-zero return stops at its line. */
    assert(tam_ini_parse_string("a=1\nb=2\n", ini_stop_at_b, NULL) == 2);

    /* Reading a file. */
    const char *path = "/tmp/test_tam_ini.ini";
    assert(tam_fs_write_atomic(path, ini_data, strlen(ini_data), 0, 0600) == 0);
    count = 0;
    assert(tam_ini_parse_file(path, ini_callback, &count) == 0 && count == 3);
    unlink(path);
    assert(tam_ini_parse_file(path, ini_callback, &count) == -1);
    printf("  [PASS] test_ini\n");
}

static void test_exec(void) {
    const char *const argv_echo[] = {"echo", "tamlinux-exec-ok", NULL};
    tam_exec_result_t r1 = tam_exec(argv_echo, 2000);
    assert(r1.exit_code == 0);
    assert(!r1.timed_out);
    assert(strstr(r1.stdout_buf, "tamlinux-exec-ok") != NULL);
    tam_exec_result_free(&r1);

    /* Test timeout: run sleep 5 with 100ms timeout */
    const char *const argv_sleep[] = {"sleep", "5", NULL};
    tam_exec_result_t r2 = tam_exec(argv_sleep, 100);
    assert(r2.timed_out);
    tam_exec_result_free(&r2);

    /* A program that closes its output and keeps running is waited for
     * without waking every few milliseconds (a pidfd, not polling): the
     * caller sleeps until it exits, and a deadline still ends it. */
    const char *const argv_quiet[] = {"sh", "-c", "exec >&- 2>&-; sleep 0.3; exit 3", NULL};
    struct rusage before, after;
    getrusage(RUSAGE_SELF, &before);
    tam_exec_result_t rq = tam_exec(argv_quiet, 5000);
    getrusage(RUSAGE_SELF, &after);
    assert(rq.exit_code == 3 && !rq.timed_out);
    assert(after.ru_nvcsw - before.ru_nvcsw < 20);
    tam_exec_result_free(&rq);
    const char *const argv_linger[] = {"sh", "-c", "exec >&- 2>&-; sleep 5", NULL};
    long long t0 = tam_monotonic_ms();
    tam_exec_result_t rl = tam_exec(argv_linger, 200);
    assert(rl.timed_out && tam_monotonic_ms() - t0 < 2000);
    tam_exec_result_free(&rl);

    /* A missing program reports ENOENT, apart from a real exit 127. */
    const char *const argv_missing[] = {"/nonexistent/tam-no-such-program", NULL};
    tam_exec_result_t r3 = tam_exec(argv_missing, 2000);
    assert(r3.exit_code == 127 && r3.error == ENOENT);
    tam_exec_result_free(&r3);
    const char *const argv_127[] = {"sh", "-c", "exit 127", NULL};
    tam_exec_result_t r4 = tam_exec(argv_127, 2000);
    assert(r4.exit_code == 127 && r4.error == 0);
    tam_exec_result_free(&r4);

    /* A caller's blocked and ignored signals do not reach the child. */
    sigset_t block, old;
    sigemptyset(&block);
    sigaddset(&block, SIGTERM);
    sigaddset(&block, SIGUSR1);
    sigprocmask(SIG_BLOCK, &block, &old);
    void (*old_int)(int) = signal(SIGINT, SIG_IGN);
    const char *const argv_sig[] = {"sh", "-c",
        "grep -E '^(SigBlk|SigIgn):' /proc/self/status", NULL};
    tam_exec_result_t r5 = tam_exec(argv_sig, 2000);
    assert(r5.exit_code == 0);
    char *blk = strstr(r5.stdout_buf, "SigBlk:");
    assert(blk && strncmp(blk, "SigBlk:\t0000000000000000", 24) == 0);
    char *ign = strstr(r5.stdout_buf, "SigIgn:");
    /* SIGINT is signal 2, bit 1 of the mask. */
    assert(ign);
    unsigned long long ign_mask = strtoull(ign + 7, NULL, 16);
    assert((ign_mask & (1ull << (SIGINT - 1))) == 0);
    tam_exec_result_free(&r5);
    signal(SIGINT, old_int);
    sigprocmask(SIG_SETMASK, &old, NULL);

    printf("  [PASS] test_exec\n");
}

/* A child that writes many small pieces over about a second must finish:
 * libtam 0.3.0 charged 100 ms per poll and killed it early. */
/* A caller that has closed descriptors 0-2, as a daemon may, still gives
 * the program working standard streams, and exec failures are still
 * reported (B2). Runs in a forked child that reports one byte through a
 * pipe opened before the close. */
static void test_exec_closed_stdio(void) {
    int rep[2];
    assert(pipe2(rep, O_CLOEXEC) == 0);
    pid_t pid = fork();
    assert(pid >= 0);
    if (pid == 0) {
        close(0);
        close(1);
        close(2);
        char ok = 1;
        const char *const both[] = {"sh", "-c", "printf out; printf err >&2", NULL};
        tam_exec_result_t r = tam_exec(both, 5000);
        ok &= r.exit_code == 0 && strcmp(r.stdout_buf, "out") == 0 &&
              strcmp(r.stderr_buf, "err") == 0;
        tam_exec_result_free(&r);

        tam_exec_opts_t o = {.timeout_ms = 5000, .input = "in", .input_len = 2};
        const char *const cat[] = {"cat", NULL};
        r = tam_exec_opts(cat, &o);
        ok &= r.exit_code == 0 && strcmp(r.stdout_buf, "in") == 0;
        tam_exec_result_free(&r);

        const char *const missing[] = {"/nonexistent/tam-closed-stdio", NULL};
        errno = 0;
        ok &= tam_spawn_detached(missing) == -1 && errno == ENOENT;
        int code = 0;
        errno = 0;
        ok &= tam_run_foreground(missing, &code) == -1 && errno == ENOENT;
        _exit(write(rep[1], &ok, 1) == 1 ? 0 : 1);
    }
    close(rep[1]);
    char ok = 0;
    assert(read(rep[0], &ok, 1) == 1 && ok == 1);
    close(rep[0]);
    int st = 0;
    assert(waitpid(pid, &st, 0) == pid && WIFEXITED(st) && WEXITSTATUS(st) == 0);
}

static void test_exec_chatty(void) {
    const char *const argv[] = {"sh", "-c",
        "i=0; while [ $i -lt 200 ]; do echo $i; sleep 0.005; i=$((i+1)); done", NULL};
    tam_exec_result_t r = tam_exec(argv, 5000);
    assert(!r.timed_out);
    assert(r.exit_code == 0);
    assert(strstr(r.stdout_buf, "199\n") != NULL);
    tam_exec_result_free(&r);
}

static long long ms_now(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void test_exec_opts(void) {
    test_exec_chatty();

    /* Standard input is /dev/null by default, never the caller's terminal. */
    const char *const cat[] = {"cat", NULL};
    tam_exec_result_t r1 = tam_exec(cat, 2000);
    assert(!r1.timed_out && r1.exit_code == 0 && r1.stdout_len == 0);
    tam_exec_result_free(&r1);

    /* Supplied input reaches the child, even more than a pipe buffer holds. */
    size_t big = 300000;
    char *data = malloc(big);
    assert(data);
    for (size_t i = 0; i < big; i++) data[i] = (char)('a' + i % 26);
    tam_exec_opts_t o2 = { .timeout_ms = 5000, .input = data, .input_len = big };
    tam_exec_result_t r2 = tam_exec_opts(cat, &o2);
    assert(!r2.timed_out && r2.exit_code == 0);
    assert(r2.stdout_len == big && memcmp(r2.stdout_buf, data, big) == 0);
    tam_exec_result_free(&r2);

    /* A child that ignores its input exits cleanly; no SIGPIPE in the caller. */
    const char *const truebin[] = {"true", NULL};
    tam_exec_result_t r3 = tam_exec_opts(truebin, &o2);
    assert(!r3.timed_out && r3.exit_code == 0);
    tam_exec_result_free(&r3);
    free(data);

    /* The output cap stops a runaway child quickly and keeps what fits. */
    const char *const yes[] = {"yes", NULL};
    tam_exec_opts_t o4 = { .timeout_ms = 5000, .max_output = 10000 };
    long long t0 = ms_now();
    tam_exec_result_t r4 = tam_exec_opts(yes, &o4);
    assert(r4.truncated && !r4.timed_out && r4.exit_code == -1);
    assert(r4.stdout_len == 10000);
    assert(ms_now() - t0 < 2000);
    tam_exec_result_free(&r4);

    /* A child that closes its output but keeps running is still bounded. */
    const char *const silent[] = {"sh", "-c", "exec >&- 2>&-; sleep 5", NULL};
    t0 = ms_now();
    tam_exec_result_t r5 = tam_exec(silent, 300);
    assert(r5.timed_out && r5.exit_code == -1);
    assert(ms_now() - t0 < 2000);
    tam_exec_result_free(&r5);

    /* A timeout kills helpers the child started, which hold its output open. */
    const char *const group[] = {"sh", "-c", "sleep 5 & sleep 5; wait", NULL};
    t0 = ms_now();
    tam_exec_result_t r6 = tam_exec(group, 300);
    assert(r6.timed_out);
    assert(ms_now() - t0 < 2000);
    tam_exec_result_free(&r6);

    /* A missing program reports 127. */
    const char *const missing[] = {"tamlinux-no-such-program", NULL};
    tam_exec_result_t r7 = tam_exec(missing, 2000);
    assert(r7.exit_code == 127 && !r7.timed_out);
    tam_exec_result_free(&r7);

    printf("  [PASS] test_exec_opts\n");
}

static void test_paths(void) {
    char *p;
    p = tam_path_join("/a/b", "c"); assert(strcmp(p, "/a/b/c") == 0); free(p);
    p = tam_path_join("/a/b/", "/c"); assert(strcmp(p, "/a/b/c") == 0); free(p);
    p = tam_path_join("/", "c"); assert(strcmp(p, "/c") == 0); free(p);
    p = tam_path_join("/a", ""); assert(strcmp(p, "/a") == 0); free(p);

    p = tam_path_join_under("/k", "shell/pipes.html");
    assert(p && strcmp(p, "/k/shell/pipes.html") == 0); free(p);
    p = tam_path_join_under("/k", "a..b/c"); assert(p != NULL); free(p);
    assert(tam_path_join_under("/k", "../etc/passwd") == NULL);
    assert(tam_path_join_under("/k", "a/../../b") == NULL);
    assert(tam_path_join_under("/k", "a/..") == NULL);
    assert(tam_path_join_under("/k", "/etc/passwd") == NULL);
    assert(tam_path_join_under("/k", "") == NULL);

    setenv("LIBTAM_TEST_KEPT", "a b", 1);
    unsetenv("LIBTAM_TEST_GONE");
    const char *const keys[] = { "LIBTAM_TEST_GONE", "LIBTAM_TEST_KEPT", NULL };
    char **env = tam_env_closed(keys);
    assert(env && strcmp(env[0], "/usr/bin/env") == 0 && strcmp(env[1], "-i") == 0);
    char *path = tam_command_path();
    assert(path && strncmp(env[2], "PATH=", 5) == 0 && strcmp(env[2] + 5, path) == 0);
    free(path);
    assert(strcmp(env[3], "LIBTAM_TEST_KEPT=a b") == 0 && env[4] == NULL);
    tam_env_free(env);

    setenv("TAMLINUX_PLUGINS_DIR", "relative", 1);
    assert(tam_plugin_helper("p", "bin/x") == NULL);
    setenv("TAMLINUX_PLUGINS_DIR", "/usr", 1);
    p = tam_plugin_helper("bin", "env"); assert(p && strcmp(p, "/usr/bin/env") == 0); free(p);
    assert(tam_plugin_helper("bin", "no-such-helper") == NULL);
    assert(tam_plugin_helper("bin", "/env") == NULL);
    unsetenv("TAMLINUX_PLUGINS_DIR");

    char tmpl[] = "/tmp/libtam-test-XXXXXX";
    char *root = mkdtemp(tmpl);
    assert(root);
    char *deep = tam_path_join(root, "x/y/z");
    assert(tam_fs_mkdir_p(deep, 0700));
    assert(tam_fs_mkdir_p(deep, 0700));
    free(deep);

    setenv("XDG_STATE_HOME", root, 1);
    p = tam_xdg_path(TAM_XDG_STATE, "tam", "level", true);
    char *want = tam_path_join(root, "tamlinux/tam/level");
    assert(p && strcmp(p, want) == 0);
    free(want);
    free(p);
    p = tam_xdg_path(TAM_XDG_STATE, "tam", NULL, false);
    struct stat st;
    assert(p && stat(p, &st) == 0 && S_ISDIR(st.st_mode) && (st.st_mode & 0777) == 0700);
    free(p);
    assert(tam_xdg_path(TAM_XDG_STATE, "tam", "../escape", false) == NULL);
    assert(tam_xdg_path(TAM_XDG_STATE, "a/b", NULL, false) == NULL);

    /* A relative base is ignored, as the XDG specification says. */
    setenv("XDG_STATE_HOME", "relative", 1);
    setenv("HOME", root, 1);
    p = tam_xdg_path(TAM_XDG_STATE, "tam", NULL, false);
    want = tam_path_join(root, ".local/state/tamlinux/tam");
    assert(p && strcmp(p, want) == 0);
    free(want);
    free(p);
    unsetenv("XDG_RUNTIME_DIR");
    assert(tam_xdg_path(TAM_XDG_RUNTIME, "tam", NULL, false) == NULL);

    const char *const rm[] = {"rm", "-rf", root, NULL};
    tam_exec_result_t r = tam_exec(rm, 5000);
    tam_exec_result_free(&r);
    printf("  [PASS] test_paths\n");
}

static void test_json(void) {
    tam_str_t s = tam_str_new("{\"v\":\"");
    s = tam_str_cat_json(s, "a\"b\\c\nd\te\x01" "f caf\xc3\xa9");
    s = tam_str_cat(s, "\"}");
    assert(strcmp(s, "{\"v\":\"a\\\"b\\\\c\\nd\\te\\u0001f caf\xc3\xa9\"}") == 0);
    tam_str_free(s);
    printf("  [PASS] test_json\n");
}

/* Run the logging calls with stdout and stderr on pipes; return what
 * stderr received, and check stdout received nothing. */
static char *capture_logs(bool journal) {
    int out[2], err[2];
    assert(pipe(out) == 0 && pipe(err) == 0);
    int saved_out = dup(STDOUT_FILENO), saved_err = dup(STDERR_FILENO);
    assert(saved_out >= 0 && saved_err >= 0);
    fflush(stdout);
    fflush(stderr);
    assert(dup2(out[1], STDOUT_FILENO) >= 0 && dup2(err[1], STDERR_FILENO) >= 0);
    close(out[1]);
    close(err[1]);
    char stream[64] = "";
    if (journal) {
        struct stat st;
        assert(fstat(STDERR_FILENO, &st) == 0);
        snprintf(stream, sizeof stream, "%llu:%llu",
                 (unsigned long long)st.st_dev, (unsigned long long)st.st_ino);
        setenv("JOURNAL_STREAM", stream, 1);
    } else {
        setenv("JOURNAL_STREAM", "1:2", 1); /* another stream: ignored */
    }

    char long_msg[3001];
    memset(long_msg, 'x', sizeof long_msg - 1);
    long_msg[sizeof long_msg - 1] = '\0';
    tam_log_set_level(TAM_LOG_INFO);
    tam_log_debug("filtered");
    errno = EXDEV;
    tam_log_info("info %d", 2);
    assert(errno == EXDEV);
    tam_log_warn("warn");
    tam_log_error("%s", long_msg);
    tam_log_set_level(TAM_LOG_DEBUG);
    tam_log_debug("dbg");
    tam_log_set_level(TAM_LOG_WARN);
    unsetenv("JOURNAL_STREAM");

    fflush(stdout);
    assert(dup2(saved_out, STDOUT_FILENO) >= 0 && dup2(saved_err, STDERR_FILENO) >= 0);
    close(saved_out);
    close(saved_err);
    char probe;
    assert(read(out[0], &probe, 1) == 0); /* nothing went to stdout */
    close(out[0]);
    size_t len = 0;
    char *got = tam_fd_read_all(err[0], 0, &len);
    close(err[0]);
    assert(got != NULL && strlen(got) == len);
    return got;
}

/* Every level goes to stderr in one line per call, with journal
 * priorities when stderr is the journal stream. */
static void test_log_streams(void) {
    char *plain = capture_logs(false);
    assert(strncmp(plain, "[INFO] info 2\n[WARN] warn\n[ERROR] ", 34) == 0);
    const char *err_line = plain + 34;
    assert(strspn(err_line, "x") == 3000 && strcmp(err_line + 3000, "\n[DEBUG] dbg\n") == 0);
    free(plain);

    char *journal = capture_logs(true);
    assert(strncmp(journal, "<6>info 2\n<4>warn\n<3>", 21) == 0);
    assert(strspn(journal + 21, "x") == 3000 && strcmp(journal + 21 + 3000, "\n<7>dbg\n") == 0);
    free(journal);
}

static void test_logging_and_fs_errors(void) {
    /* Exercise tam_term.c logging levels and NULL-format guard quietly. */
    int saved_out = dup(STDOUT_FILENO);
    int saved_err = dup(STDERR_FILENO);
    int devnull = open("/dev/null", O_WRONLY);
    assert(saved_out >= 0 && saved_err >= 0 && devnull >= 0);
    fflush(stdout);
    fflush(stderr);
    assert(dup2(devnull, STDOUT_FILENO) >= 0);
    assert(dup2(devnull, STDERR_FILENO) >= 0);
    close(devnull);

    tam_log_set_level(TAM_LOG_DEBUG);
    tam_log_debug("dbg %d", 1);
    tam_log_info("info %d", 2);
    tam_log_warn("warn %d", 3);
    tam_log_error("err %d", 4);
    tam_log_info(NULL);
    tam_log_set_level(TAM_LOG_ERROR);
    tam_log_debug("filtered");
    tam_log_info("filtered");
    tam_log_warn("filtered");
    tam_log_set_level(TAM_LOG_WARN);

    fflush(stdout);
    fflush(stderr);
    assert(dup2(saved_out, STDOUT_FILENO) >= 0);
    assert(dup2(saved_err, STDERR_FILENO) >= 0);
    close(saved_out);
    close(saved_err);

    test_log_streams();

    /* tam_fs_mkdir_p / tam_fs_sync_dir* errno contracts. */
    errno = 0;
    assert(!tam_fs_mkdir_p(NULL, 0700) && errno == EINVAL);
    errno = 0;
    assert(!tam_fs_mkdir_p("", 0700) && errno == EINVAL);
    errno = 0;
    assert(!tam_fs_sync_dir(NULL) && errno == EINVAL);

    char tmpl[] = "/tmp/libtam-fserr-XXXXXX";
    char *root = mkdtemp(tmpl);
    assert(root);
    char *reg = tam_path_join(root, "plain");
    assert(tam_fs_write_atomic(reg, "hi", 2, 0, 0600) == 0);
    errno = 0;
    assert(!tam_fs_mkdir_p(reg, 0700) && errno == ENOTDIR);
    char *under_reg = tam_path_join(reg, "child");
    errno = 0;
    assert(!tam_fs_mkdir_p(under_reg, 0700) && errno == ENOTDIR);
    errno = 0;
    assert(!tam_fs_sync_dir(reg) && errno == ENOTDIR);
    errno = 0;
    assert(!tam_fs_sync_dirat(AT_FDCWD, reg) && errno == ENOTDIR);
    char *missing = tam_path_join(root, "nope");
    errno = 0;
    assert(!tam_fs_sync_dir(missing) && errno == ENOENT);
    free(missing);
    free(under_reg);
    free(reg);

    /* tam_fd_read_all on non-blocking pipe (EAGAIN -> poll) and bad fd. */
    errno = 0;
    assert(tam_fd_read_all(-1, 0, NULL) == NULL && errno == EBADF);
    int pfd[2];
    assert(pipe(pfd) == 0);
    int fl = fcntl(pfd[0], F_GETFL);
    assert(fl >= 0 && fcntl(pfd[0], F_SETFL, fl | O_NONBLOCK) == 0);
    pid_t pid = fork();
    assert(pid >= 0);
    if (pid == 0) {
        close(pfd[0]);
        struct timespec ts = { 0, 20 * 1000 * 1000 };
        nanosleep(&ts, NULL);
        ssize_t w = write(pfd[1], "async-pipe", 10);
        (void)w;
        close(pfd[1]);
        _exit(0);
    }
    close(pfd[1]);
    size_t got_len = 0;
    char *got = tam_fd_read_all(pfd[0], 0, &got_len);
    close(pfd[0]);
    int status = 0;
    assert(waitpid(pid, &status, 0) == pid);
    assert(got && got_len == 10 && strcmp(got, "async-pipe") == 0);
    free(got);

    const char *const rm[] = {"rm", "-rf", root, NULL};
    tam_exec_result_t r = tam_exec(rm, 5000);
    tam_exec_result_free(&r);
    printf("  [PASS] test_logging_and_fs_errors\n");
}

int main(void) {
    printf("Running libtam test suite...\n");
    tam_log_set_level(TAM_LOG_WARN);

    test_version();
    test_str();
    test_fs();
    test_fs_read_kinds();
    test_write_atomic_modes();
    test_ini();
    test_exec();
    test_exec_closed_stdio();
    test_exec_opts();
    test_paths();
    test_json();
    test_logging_and_fs_errors();

    printf("All libtam tests passed successfully!\n");
    return 0;
}
