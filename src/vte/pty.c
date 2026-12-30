/* The pseudo-terminal: posix_openpt for the master side, and a child that
 * starts a new session, makes the slave side its controlling terminal,
 * and runs the program. Between the two sides sits the kernel's line
 * discipline (arch/key-path.md, "the tty layer"). */
#include "tam_vte_pty.h"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <unistd.h>

#define PTY_QUEUE_MAX (1u << 20)

static void set_size(int fd, int cols, int rows, int width, int height)
{
	struct winsize ws = {
		.ws_row = (unsigned short)rows,
		.ws_col = (unsigned short)cols,
		.ws_xpixel = (unsigned short)width,
		.ws_ypixel = (unsigned short)height,
	};
	(void)ioctl(fd, TIOCSWINSZ, &ws);
}

/* In the child, between fork and exec. The calling program must have one
 * thread, so that the child may call ordinary library functions such as execvp and setenv. */
static void setup_term_env(const char *term_name);

static void child(const char *slave, const char *program, char *const argv[], const char *shell,
	const char *term_name, const char *cwd)
{
	sigset_t none;
	sigemptyset(&none);
	sigprocmask(SIG_SETMASK, &none, NULL);
	signal(SIGCHLD, SIG_DFL);
	signal(SIGPIPE, SIG_DFL);
	signal(SIGHUP, SIG_DFL);
	signal(SIGINT, SIG_DFL);
	signal(SIGQUIT, SIG_DFL);
	signal(SIGTERM, SIG_DFL);

	if (setsid() < 0)
		_exit(126);
	int fd = open(slave, O_RDWR);
	if (fd < 0)
		_exit(126);
	if (ioctl(fd, TIOCSCTTY, 0) < 0)
		_exit(126);
	if (dup2(fd, 0) < 0 || dup2(fd, 1) < 0 || dup2(fd, 2) < 0)
		_exit(126);
	if (fd > 2)
		close(fd);
	if (cwd != NULL && cwd[0] != '\0')
		(void)!chdir(cwd);
	setup_term_env(term_name);
	setenv("COLORTERM", "truecolor", 1);
	setenv("TERM_PROGRAM", program, 1);
	/* Programs may ask for a footer row with OSC 7777 (src/osc.c). */
	setenv("TAM_LAST_FOOTER", "1", 1);
	/* What runs in here decides for itself (tam_ui.h). */
	unsetenv("TAM_UI");
	unsetenv("COLUMNS");
	unsetenv("LINES");
	if (argv != NULL)
		execvp(argv[0], argv);
	else
		execl(shell, shell, (char *)NULL);
	/* stderr is the new terminal, so the message shows in the window. */
	static const char msg[] = ": cannot run the program\r\n";
	(void)!write(2, program, strlen(program));
	(void)!write(2, msg, sizeof(msg) - 1);
	_exit(127);
}

static bool terminfo_exists_in(const char *dir, const char *name)
{
	if (dir == NULL || dir[0] == '\0' || name == NULL || name[0] == '\0')
		return false;
	char path[1024];
	int n = snprintf(path, sizeof(path), "%s/%c/%s", dir, name[0], name);
	if (n <= 0 || (size_t)n >= sizeof(path))
		return false;
	return access(path, R_OK) == 0;
}

static bool terminfo_in_standard_dirs(const char *name)
{
	const char *ti = getenv("TERMINFO");
	if (ti != NULL && ti[0] != '\0')
		return terminfo_exists_in(ti, name);
	const char *dirs = getenv("TERMINFO_DIRS");
	if (dirs != NULL && dirs[0] != '\0') {
		const char *p = dirs;
		while (*p != '\0') {
			const char *colon = strchr(p, ':');
			size_t len = colon != NULL ? (size_t)(colon - p) : strlen(p);
			if (len == 0) {
				if (terminfo_exists_in("/usr/share/terminfo", name))
					return true;
			} else if (len < 1024) {
				char buf[1024];
				memcpy(buf, p, len);
				buf[len] = '\0';
				if (terminfo_exists_in(buf, name))
					return true;
			}
			if (colon == NULL)
				break;
			p = colon + 1;
		}
	}
	const char *home = getenv("HOME");
	if (home != NULL && home[0] != '\0') {
		char user_ti[1024];
		int n = snprintf(user_ti, sizeof(user_ti), "%s/.terminfo", home);
		if (n > 0 && (size_t)n < sizeof(user_ti) &&
		    terminfo_exists_in(user_ti, name))
			return true;
	}
	return terminfo_exists_in("/usr/share/terminfo", name);
}

static void setup_term_env(const char *term_name)
{
	if (term_name != NULL && term_name[0] != '\0') {
		setenv("TERM", term_name, 1);
		return;
	}
	if (terminfo_in_standard_dirs("tam-last")) {
		setenv("TERM", "tam-last", 1);
		return;
	}
	const char *home = getenv("HOME");
	if (home != NULL && home[0] != '\0') {
		char local_ti[1024];
		int n = snprintf(local_ti, sizeof(local_ti),
			"%s/.local/share/terminfo", home);
		if (n > 0 && (size_t)n < sizeof(local_ti) &&
		    terminfo_exists_in(local_ti, "tam-last")) {
			const char *cur = getenv("TERMINFO_DIRS");
			char dirs[2048];
			if (cur != NULL && cur[0] != '\0')
				snprintf(dirs, sizeof(dirs), "%s:%s", cur,
					local_ti);
			else
				snprintf(dirs, sizeof(dirs), "%s:", local_ti);
			setenv("TERMINFO_DIRS", dirs, 1);
			setenv("TERM", "tam-last", 1);
			return;
		}
	}
	setenv("TERM", "xterm-256color", 1);
}

int tam_vte_pty_spawn_in(struct tam_vte_pty *p, const char *program,
	char *const argv[], const char *term_name,
	const char *cwd, const char *shell_override, int cols, int rows,
	int width, int height, char *err, size_t errlen)
{
	memset(p, 0, sizeof(*p));
	p->master = -1;
	if (program == NULL || program[0] == '\0')
		program = "tam-vte";

	int m = posix_openpt(O_RDWR | O_NOCTTY);
	if (m < 0 || grantpt(m) != 0 || unlockpt(m) != 0) {
		snprintf(err, errlen, "cannot open a pseudo-terminal: %s",
			strerror(errno));
		if (m >= 0)
			close(m);
		return -1;
	}
	const char *name = ptsname(m);
	char slave[128];
	if (name == NULL || snprintf(slave, sizeof(slave), "%s", name) >=
	    (int)sizeof(slave)) {
		snprintf(err, errlen, "cannot name the pseudo-terminal");
		close(m);
		return -1;
	}
	set_size(m, cols, rows, width, height);
	fcntl(m, F_SETFD, FD_CLOEXEC);

	const char *shell = NULL;
	if (shell_override != NULL && shell_override[0] == '/')
		shell = shell_override;
	if (shell == NULL) {
		const char *env_shell = getenv("SHELL");
		if (env_shell != NULL && env_shell[0] == '/')
			shell = env_shell;
	}
	if (shell == NULL)
		shell = "/bin/sh";

	pid_t pid = fork();
	if (pid < 0) {
		snprintf(err, errlen, "fork: %s", strerror(errno));
		close(m);
		return -1;
	}
	if (pid == 0)
		child(slave, program, argv, shell, term_name, cwd);

	fcntl(m, F_SETFL, fcntl(m, F_GETFL) | O_NONBLOCK);
	p->master = m;
	p->pid = pid;
	return 0;
}

int tam_vte_pty_spawn(struct tam_vte_pty *p, const char *program,
	char *const argv[], const char *term_name,
	int cols, int rows, int width, int height, char *err, size_t errlen)
{
	return tam_vte_pty_spawn_in(p, program, argv, term_name, NULL, NULL, cols, rows,
		width, height, err, errlen);
}

void tam_vte_pty_resize(struct tam_vte_pty *p, int cols, int rows, int width,
	int height)
{
	/* The kernel sends SIGWINCH to the foreground process group. */
	if (p->master >= 0)
		set_size(p->master, cols, rows, width, height);
}

int tam_vte_pty_queue(struct tam_vte_pty *p, const void *data, size_t len)
{
	if (len == 0)
		return 0;
	if (p->out_len + len > PTY_QUEUE_MAX)
		return -1;
	if (p->out_len + len > p->out_cap) {
		size_t cap = p->out_cap ? p->out_cap : 4096;
		while (cap < p->out_len + len)
			cap *= 2;
		char *n = realloc(p->out, cap);
		if (n == NULL)
			return -1;
		p->out = n;
		p->out_cap = cap;
	}
	memcpy(p->out + p->out_len, data, len);
	p->out_len += len;
	return 0;
}

int tam_vte_pty_flush(struct tam_vte_pty *p)
{
	size_t done = 0;
	if (p->out_len == 0)
		return 0;
	while (done < p->out_len) {
		ssize_t n = write(p->master, p->out + done, p->out_len - done);
		if (n < 0) {
			if (errno == EINTR)
				continue;
			if (errno == EAGAIN || errno == EWOULDBLOCK)
				break;
			return -1;
		}
		done += (size_t)n;
	}
	memmove(p->out, p->out + done, p->out_len - done);
	p->out_len -= done;
	return p->out_len > 0 ? 1 : 0;
}

void tam_vte_pty_close(struct tam_vte_pty *p)
{
	if (p->master >= 0)
		close(p->master);
	p->master = -1;
	free(p->out);
	p->out = NULL;
	p->out_len = p->out_cap = 0;
}

static size_t copy_sanitized_utf8(char *dst, size_t cap, const char *src,
	size_t len)
{
	if (dst == NULL || cap == 0)
		return 0;
	size_t w = 0;
	for (size_t i = 0; i < len && w + 1 < cap; i++) {
		unsigned char c = (unsigned char)src[i];
		if (c < 0x20u || c == 0x7fu)
			continue;
		dst[w++] = (char)c;
	}
	/* Avoid splitting a multi-byte UTF-8 sequence at truncation. */
	if (w == cap - 1 && len > 0) {
		size_t k = w;
		while (k > 0 && ((unsigned char)dst[k - 1] & 0xc0u) == 0x80u)
			k--;
		if (k > 0 && (unsigned char)dst[k - 1] >= 0xc0u) {
			unsigned char lead = (unsigned char)dst[k - 1];
			size_t need = (lead & 0xe0u) == 0xc0u ? 2 :
				(lead & 0xf0u) == 0xe0u ? 3 :
				(lead & 0xf8u) == 0xf0u ? 4 : 1;
			if (w - (k - 1) < need)
				w = k - 1;
		}
	}
	dst[w] = '\0';
	return w;
}

int tam_vte_pty_read_proc_comm(pid_t pid, const char *proc_root, char *out,
	size_t cap)
{
	if (pid <= 0 || out == NULL || cap < 2)
		return -1;
	out[0] = '\0';
	const char *root = (proc_root != NULL && proc_root[0] != '\0') ?
		proc_root : "/proc";
	char path[256];
	int pn = snprintf(path, sizeof(path), "%s/%ld/comm", root, (long)pid);
	if (pn <= 0 || (size_t)pn >= sizeof(path))
		return -1;
	int fd = open(path, O_RDONLY | O_CLOEXEC);
	if (fd < 0)
		return -1;
	char buf[128];
	ssize_t n;
	do {
		n = read(fd, buf, sizeof(buf) - 1);
	} while (n < 0 && errno == EINTR);
	close(fd);
	if (n <= 0)
		return -1;
	buf[n] = '\0';
	size_t len = (size_t)n;
	while (len > 0 && (buf[len - 1] == '\n' || buf[len - 1] == '\r'))
		len--;
	size_t w = copy_sanitized_utf8(out, cap, buf, len);
	return w > 0 ? 0 : -1;
}

int tam_vte_pty_read_proc_cwd(pid_t pid, const char *proc_root, char *out,
	size_t cap)
{
	if (pid <= 0 || out == NULL || cap < 2)
		return -1;
	out[0] = '\0';
	const char *root = (proc_root != NULL && proc_root[0] != '\0') ?
		proc_root : "/proc";
	char path[256];
	int pn = snprintf(path, sizeof(path), "%s/%ld/cwd", root, (long)pid);
	if (pn <= 0 || (size_t)pn >= sizeof(path))
		return -1;
	char buf[1024];
	ssize_t n = readlink(path, buf, sizeof(buf) - 1);
	if (n <= 0)
		return -1;
	buf[n] = '\0';
	size_t w = copy_sanitized_utf8(out, cap, buf, (size_t)n);
	return w > 0 ? 0 : -1;
}

pid_t tam_vte_pty_fg_pgrp(const struct tam_vte_pty *p)
{
	if (p == NULL || p->master < 0)
		return -1;
	return tcgetpgrp(p->master);
}

bool tam_vte_pty_has_fg_child(const struct tam_vte_pty *p, char *comm_out,
	size_t comm_cap)
{
	if (comm_out != NULL && comm_cap > 0)
		comm_out[0] = '\0';
	if (p == NULL || p->master < 0 || p->pid <= 0)
		return false;
	pid_t fg = tcgetpgrp(p->master);
	if (fg <= 0 || fg == p->pid)
		return false;
	if (comm_out != NULL && comm_cap > 0) {
		if (tam_vte_pty_read_proc_comm(fg, NULL, comm_out, comm_cap) != 0)
			snprintf(comm_out, comm_cap, "running command");
	}
	return true;
}

void tam_vte_title_format_fallback(const char *program, const char *comm, const char *cwd,
	char *out, size_t cap)
{
	if (out == NULL || cap == 0)
		return;
	if (program == NULL || program[0] == '\0')
		program = "tam-vte";
	char suffix[64]; /* " — program" */
	int sn = snprintf(suffix, sizeof(suffix), " \xe2\x80\x94 %s", program);
	size_t suflen = sn < 0 ? 0 : (size_t)sn < sizeof(suffix) ?
		(size_t)sn : sizeof(suffix) - 1;

	char clean[128];
	clean[0] = '\0';
	if (comm != NULL && comm[0] != '\0') {
		(void)copy_sanitized_utf8(clean, sizeof(clean), comm,
			strlen(comm));
	} else if (cwd != NULL && cwd[0] != '\0') {
		const char *base = cwd;
		size_t clen = strlen(cwd);
		while (clen > 1 && cwd[clen - 1] == '/')
			clen--;
		if (clen == 1 && cwd[0] == '/') {
			base = "/";
		} else {
			const char *slash = NULL;
			for (size_t i = clen; i > 0; i--) {
				if (cwd[i - 1] == '/') {
					slash = cwd + i - 1;
					break;
				}
			}
			if (slash != NULL && slash[1] != '\0') {
				base = slash + 1;
				clen = (size_t)((cwd + clen) - base);
			}
		}
		(void)copy_sanitized_utf8(clean, sizeof(clean), base, clen);
	}

	if (clean[0] == '\0' || cap <= suflen + 1) {
		snprintf(out, cap, "%s", program);
		return;
	}
	size_t max_prefix = cap - suflen - 1;
	char prefix[128];
	size_t pcap = max_prefix + 1 < sizeof(prefix) ?
		max_prefix + 1 : sizeof(prefix);
	(void)copy_sanitized_utf8(prefix, pcap, clean, strlen(clean));
	if (prefix[0] == '\0') {
		snprintf(out, cap, "%s", program);
		return;
	}
	snprintf(out, cap, "%s%s", prefix, suffix);
}
