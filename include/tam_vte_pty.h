/* The pseudo-terminal pair and the program running on it. */
#ifndef TAM_VTE_PTY_H
#define TAM_VTE_PTY_H

#include <stdbool.h>
#include <stddef.h>
#include <sys/types.h>

struct tam_vte_pty {
	int master;
	pid_t pid;
	/* Bytes waiting to be written to the program (keys, replies). */
	char *out;
	size_t out_len, out_cap;
};

/* Start argv (NULL: shell_override, else $SHELL, else /bin/sh) on a new pty
 * of the given size, optionally chdir'ing into cwd in the child.
 * program is the terminal's own name, set as TERM_PROGRAM (NULL: tam-vte).
 * term_name overrides $TERM when non-NULL and non-empty; otherwise tam-last
 * is used when its terminfo entry is installed, falling back to xterm-256color.
 * Never mutates the parent process's environment or cwd.
 * Returns 0, or -1 with a message in err. */
int tam_vte_pty_spawn_in(struct tam_vte_pty *p, const char *program,
	char *const argv[], const char *term_name,
	const char *cwd, const char *shell_override, int cols, int rows,
	int width, int height, char *err, size_t errlen);
int tam_vte_pty_spawn(struct tam_vte_pty *p, const char *program,
	char *const argv[], const char *term_name,
	int cols, int rows, int width, int height, char *err, size_t errlen);
void tam_vte_pty_resize(struct tam_vte_pty *p, int cols, int rows, int width,
	int height);
/* Queue bytes for the program; returns -1 when the queue is full (1 MiB). */
int tam_vte_pty_queue(struct tam_vte_pty *p, const void *data, size_t len);
/* Write what is queued without blocking: 0 done, 1 more left, -1 error. */
int tam_vte_pty_flush(struct tam_vte_pty *p);
void tam_vte_pty_close(struct tam_vte_pty *p);

/* Read and sanitize <proc_root>/<pid>/comm (proc_root NULL uses "/proc").
 * Strips control characters and NUL-terminates within cap. Returns 0 or -1. */
int tam_vte_pty_read_proc_comm(pid_t pid, const char *proc_root, char *out,
	size_t cap);

/* Read and sanitize <proc_root>/<pid>/cwd symlink target (proc_root NULL uses "/proc").
 * Strips control characters and NUL-terminates within cap. Returns 0 or -1. */
int tam_vte_pty_read_proc_cwd(pid_t pid, const char *proc_root, char *out,
	size_t cap);

/* Foreground process group id for p->master, or -1 if unavailable. */
pid_t tam_vte_pty_fg_pgrp(const struct tam_vte_pty *p);

/* True when p->master has a foreground process group distinct from p->pid.
 * Writes sanitized process name (or "running command") into comm_out if non-NULL. */
bool tam_vte_pty_has_fg_child(const struct tam_vte_pty *p, char *comm_out,
	size_t comm_cap);

/* Format a length-bounded, control-char-sanitized fallback window title:
 * "<comm> - program", else "<short-cwd> - program", else program. */
void tam_vte_title_format_fallback(const char *program, const char *comm, const char *cwd,
	char *out, size_t cap);

#endif
