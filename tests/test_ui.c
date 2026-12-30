/* Tests for tam_ui: every rule for text or a window, in the order they
 * apply, with the environment supplied here. */
#include "tam_ui.h"

#include "check.h"
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

static char root[] = "/tmp/tam-ui-XXXXXX";
static char ini[256];

struct vars {
	const char *term_program, *term, *display, *runtime, *parent, *ssh;
};

static const char *look(void *ctx, const char *name)
{
	const struct vars *v = ctx;
	if (strcmp(name, "TERM_PROGRAM") == 0) return v->term_program;
	if (strcmp(name, "TERM") == 0) return v->term;
	if (strcmp(name, "WAYLAND_DISPLAY") == 0) return v->display;
	if (strcmp(name, "XDG_RUNTIME_DIR") == 0) return v->runtime;
	if (strcmp(name, "TAM_UI") == 0) return v->parent;
	if (strcmp(name, "SSH_CONNECTION") == 0) return v->ssh;
	return NULL;
}

static void settings(const char *text)
{
	unlink(ini);
	if (text == NULL) return;
	FILE *f = fopen(ini, "w");
	if (f == NULL) exit(1);
	fputs(text, f);
	fclose(f);
}

static char note[128];

static bool gives(struct vars v, tam_ui_t ask, bool in, bool out,
	tam_ui_t want, tam_ui_reason_t why)
{
	const tam_ui_where_t w = { .program = "tam-view", .ask = ask, .in_tty = in,
		.out_tty = out, .env = look, .ctx = &v, .settings = ini };
	tam_ui_reason_t got_why;
	tam_ui_t got = tam_ui_choose(&w, &got_why, note, sizeof(note));
	if (got == want && got_why == why) return true;
	fprintf(stderr, "  got %d because %d; want %d because %d\n", (int)got,
		(int)got_why, (int)want, (int)why);
	return false;
}

int main(void)
{
	if (mkdtemp(root) == NULL) return 1;
	snprintf(ini, sizeof(ini), "%s/interface.ini", root);
	struct sockaddr_un at = { .sun_family = AF_UNIX };
	snprintf(at.sun_path, sizeof(at.sun_path), "%s/wayland-1", root);
	int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
	if (fd < 0 || bind(fd, (struct sockaddr *)&at, sizeof(at)) != 0) return 1;

	const struct vars last = { .term_program = "tam-last", .term = "tam-last",
		.display = "wayland-1", .runtime = root };
	struct vars v;

	/* Typed in tam-last on the desktop. */
	CHECK(gives(last, TAM_UI_AUTO, true, true, TAM_UI_GUI, TAM_UI_BY_DEFAULT));
	CHECK(note[0] == '\0');
	v = last; v.term = "xterm-256color";
	CHECK(gives(v, TAM_UI_AUTO, true, true, TAM_UI_GUI, TAM_UI_BY_DEFAULT));
	v = last; v.display = at.sun_path; v.runtime = NULL;
	CHECK(gives(v, TAM_UI_AUTO, true, true, TAM_UI_GUI, TAM_UI_BY_DEFAULT));

	/* The options win, except that text never goes into a file or pipe. */
	CHECK(gives(last, TAM_UI_TUI, true, true, TAM_UI_TUI, TAM_UI_BY_OPTION));
	CHECK(gives(last, TAM_UI_TUI, true, false, TAM_UI_PLAIN, TAM_UI_BY_REDIRECT));
	v = (struct vars){ .term = "linux" };
	CHECK(gives(v, TAM_UI_GUI, true, true, TAM_UI_GUI, TAM_UI_BY_OPTION));
	CHECK(gives(v, TAM_UI_GUI, false, false, TAM_UI_GUI, TAM_UI_BY_OPTION));

	/* Scripts, agents and pagers never open a window, whatever is set. */
	settings("default = gui\ntam-view = gui\n");
	v = last; v.parent = "gui";
	CHECK(gives(v, TAM_UI_AUTO, true, false, TAM_UI_PLAIN, TAM_UI_BY_REDIRECT));
	CHECK(gives(v, TAM_UI_AUTO, false, false, TAM_UI_PLAIN, TAM_UI_BY_REDIRECT));
	CHECK(gives(v, TAM_UI_AUTO, false, true, TAM_UI_TUI, TAM_UI_BY_REDIRECT));

	/* Other terminals, whatever is set. */
	v = last; v.term_program = "tam-balm";
	CHECK(gives(v, TAM_UI_AUTO, true, true, TAM_UI_TUI, TAM_UI_BY_TERMINAL));
	v = last; v.term_program = NULL;
	CHECK(gives(v, TAM_UI_AUTO, true, true, TAM_UI_TUI, TAM_UI_BY_TERMINAL));
	v = last; v.term_program = "tmux";
	CHECK(gives(v, TAM_UI_AUTO, true, true, TAM_UI_TUI, TAM_UI_BY_TERMINAL));
	static const char *const terms[] = { "linux", "dumb", "tmux-256color", "screen" };
	for (size_t i = 0; i < sizeof(terms) / sizeof(terms[0]); i++) {
		v = last; v.term = terms[i];
		CHECK(gives(v, TAM_UI_AUTO, true, true, TAM_UI_TUI, TAM_UI_BY_TERMINAL));
	}
	v = last; v.ssh = "10.0.0.2 40000 10.0.0.1 22";
	CHECK(gives(v, TAM_UI_AUTO, true, true, TAM_UI_TUI, TAM_UI_BY_TERMINAL));
	settings(NULL);

	/* No compositor: unset, gone, or not a socket. */
	v = last; v.display = NULL;
	CHECK(gives(v, TAM_UI_AUTO, true, true, TAM_UI_TUI, TAM_UI_BY_NO_DESKTOP));
	v = last; v.display = "wayland-9";
	CHECK(gives(v, TAM_UI_AUTO, true, true, TAM_UI_TUI, TAM_UI_BY_NO_DESKTOP));
	v = last; v.runtime = NULL;
	CHECK(gives(v, TAM_UI_AUTO, true, true, TAM_UI_TUI, TAM_UI_BY_NO_DESKTOP));
	settings("");
	v = last; v.display = ini;
	CHECK(gives(v, TAM_UI_AUTO, true, true, TAM_UI_TUI, TAM_UI_BY_NO_DESKTOP));

	/* The program that started this one. */
	settings("tam-view = gui\n");
	v = last; v.parent = "tui";
	CHECK(gives(v, TAM_UI_AUTO, true, true, TAM_UI_TUI, TAM_UI_BY_PARENT));
	settings("tam-view = tui\n");
	v = last; v.parent = "gui"; v.term_program = NULL;
	CHECK(gives(v, TAM_UI_AUTO, true, true, TAM_UI_GUI, TAM_UI_BY_PARENT));
	v.display = NULL;
	CHECK(gives(v, TAM_UI_AUTO, true, true, TAM_UI_TUI, TAM_UI_BY_NO_DESKTOP));
	v = last; v.parent = "window";
	CHECK(gives(v, TAM_UI_AUTO, true, true, TAM_UI_TUI, TAM_UI_BY_SETTING));

	/* The settings file. */
	settings("# mine\ndefault = tui\n");
	CHECK(gives(last, TAM_UI_AUTO, true, true, TAM_UI_TUI, TAM_UI_BY_SETTING));
	settings("tam-view = gui\ndefault = tui\n");
	CHECK(gives(last, TAM_UI_AUTO, true, true, TAM_UI_GUI, TAM_UI_BY_SETTING));
	settings("tam-view = tui\ntam-view = gui\n");
	CHECK(gives(last, TAM_UI_AUTO, true, true, TAM_UI_GUI, TAM_UI_BY_SETTING));
	settings("tam-edit = tui\n[other]\ntam-view = tui\n");
	CHECK(gives(last, TAM_UI_AUTO, true, true, TAM_UI_GUI, TAM_UI_BY_DEFAULT));
	CHECK(gives(last, TAM_UI_GUI, true, true, TAM_UI_GUI, TAM_UI_BY_OPTION));

	/* A damaged one is reported, and what it does say still counts. */
	settings("tam-view = window\ndefault = tui\n");
	CHECK(gives(last, TAM_UI_AUTO, true, true, TAM_UI_TUI, TAM_UI_BY_SETTING));
	CHECK(strcmp(note, "interface.ini: tam-view must be tui or gui") == 0);
	settings("nonsense\n");
	CHECK(gives(last, TAM_UI_AUTO, true, true, TAM_UI_GUI, TAM_UI_BY_DEFAULT));
	CHECK(strcmp(note, "interface.ini: cannot read line 1") == 0);
	settings(NULL);
	CHECK(mkdir(ini, 0700) == 0);
	CHECK(gives(last, TAM_UI_AUTO, true, true, TAM_UI_GUI, TAM_UI_BY_DEFAULT));
	CHECK(strncmp(note, "cannot read interface.ini", 25) == 0);
	CHECK(rmdir(ini) == 0);

	/* The process's own variables and file, with nothing to report to. */
	char dir[300], file[340];
	snprintf(dir, sizeof(dir), "%s/tamlinux", root);
	snprintf(file, sizeof(file), "%s/interface.ini", dir);
	CHECK(mkdir(dir, 0700) == 0);
	FILE *f = fopen(file, "w");
	CHECK(f != NULL && fputs("tam-view = tui\n", f) >= 0 && fclose(f) == 0);
	setenv("XDG_CONFIG_HOME", root, 1);
	setenv("XDG_RUNTIME_DIR", root, 1);
	setenv("WAYLAND_DISPLAY", "wayland-1", 1);
	setenv("TERM_PROGRAM", "tam-last", 1);
	setenv("TERM", "tam-last", 1);
	unsetenv("SSH_CONNECTION");
	unsetenv("TAM_UI");
	tam_ui_where_t own = { .program = "tam-view", .in_tty = true, .out_tty = true };
	CHECK(tam_ui_choose(&own, NULL, NULL, 0) == TAM_UI_TUI);
	own.program = NULL;
	CHECK(tam_ui_choose(&own, NULL, NULL, 0) == TAM_UI_GUI);
	CHECK(tam_ui_pass_on(TAM_UI_TUI) == 0 && strcmp(getenv("TAM_UI"), "tui") == 0);
	CHECK(tam_ui_choose(&own, NULL, NULL, 0) == TAM_UI_TUI);
	CHECK(tam_ui_pass_on(TAM_UI_GUI) == 0 && strcmp(getenv("TAM_UI"), "gui") == 0);
	errno = 0;
	CHECK(tam_ui_pass_on(TAM_UI_PLAIN) == -1 && errno == EINVAL);
	CHECK(tam_ui_choose(NULL, NULL, NULL, 0) == TAM_UI_PLAIN);

	tam_ui_t ask = TAM_UI_AUTO;
	CHECK(tam_ui_option("--gui", &ask) && ask == TAM_UI_GUI);
	CHECK(tam_ui_option("--tui", &ask) && ask == TAM_UI_TUI);
	CHECK(!tam_ui_option("--guide", &ask) && !tam_ui_option("tui", &ask) &&
		!tam_ui_option(NULL, &ask) && ask == TAM_UI_TUI);

	unlink(file); rmdir(dir); unlink(at.sun_path); close(fd); rmdir(root);
	CHECK_DONE("test_ui");
}
