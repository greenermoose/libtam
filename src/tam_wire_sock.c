/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Wayland Unix socket helpers: listen with .lock flock (libwayland stale-socket
 * rules), connect ($WAYLAND_SOCKET then $XDG_RUNTIME_DIR/$WAYLAND_DISPLAY),
 * and SO_PEERCRED. */
#include "tam_wire_internal.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

static int try_bind_socket(const char *runtime_dir, const char *name,
                           int *lock_fd_out, struct tam_wire_error *err)
{
	struct sockaddr_un addr;
	memset(&addr, 0, sizeof(addr));
	addr.sun_family = AF_UNIX;

	int n = snprintf(addr.sun_path, sizeof(addr.sun_path), "%s/%s",
	                 runtime_dir, name);
	if (n < 0 || (size_t)n >= sizeof(addr.sun_path)) {
		tam_wire_set_err(err, TAM_WIRE_INVALID, ENAMETOOLONG, 0,
		                 "Wayland socket path too long");
		return -1;
	}

	char lock_path[sizeof(addr.sun_path) + 8];
	int ln = snprintf(lock_path, sizeof(lock_path), "%s.lock", addr.sun_path);
	if (ln < 0 || (size_t)ln >= sizeof(lock_path)) {
		tam_wire_set_err(err, TAM_WIRE_INVALID, ENAMETOOLONG, 0,
		                 "Wayland lock path too long");
		return -1;
	}

	int lock_fd = open(lock_path, O_CREAT | O_CLOEXEC | O_RDWR, 0640);
	if (lock_fd < 0) {
		tam_wire_set_err(err, TAM_WIRE_IO, errno, 0,
		                 "cannot open lock file %s: %s",
		                 lock_path, strerror(errno));
		return -1;
	}

	if (flock(lock_fd, LOCK_EX | LOCK_NB) < 0) {
		int e = errno;
		close(lock_fd);
		tam_wire_set_err(err, TAM_WIRE_IO, e, 0,
		                 "socket %s is locked by another compositor",
		                 name);
		return -2; /* busy, caller may try next wayland-N */
	}

	/* Lock held: if a stale socket exists (without an active lock holder),
	 * remove it before binding, matching libwayland's wl_socket_lock. */
	struct stat st;
	if (lstat(addr.sun_path, &st) == 0) {
		if (!S_ISSOCK(st.st_mode)) {
			close(lock_fd);
			tam_wire_set_err(err, TAM_WIRE_IO, EEXIST, 0,
			                 "%s exists and is not a socket",
			                 addr.sun_path);
			return -2;
		}
		unlink(addr.sun_path);
	}

	int sfd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
	if (sfd < 0) {
		int e = errno;
		close(lock_fd);
		tam_wire_set_err(err, TAM_WIRE_IO, e, 0,
		                 "socket: %s", strerror(e));
		return -1;
	}

	socklen_t slen = (socklen_t)(offsetof(struct sockaddr_un, sun_path) +
	                             strlen(addr.sun_path) + 1u);
	if (bind(sfd, (struct sockaddr *)&addr, slen) < 0) {
		int e = errno;
		close(sfd);
		close(lock_fd);
		tam_wire_set_err(err, TAM_WIRE_IO, e, 0,
		                 "bind %s: %s", addr.sun_path, strerror(e));
		return -1;
	}

	if (listen(sfd, 128) < 0) {
		int e = errno;
		unlink(addr.sun_path);
		close(sfd);
		close(lock_fd);
		tam_wire_set_err(err, TAM_WIRE_IO, e, 0,
		                 "listen %s: %s", addr.sun_path, strerror(e));
		return -1;
	}

	*lock_fd_out = lock_fd;
	return sfd;
}

int tam_wire_listen(const char *name_or_null, char *name_out, size_t name_cap,
                    int *lock_fd_out, struct tam_wire_error *err)
{
	if (lock_fd_out == NULL) {
		tam_wire_set_err(err, TAM_WIRE_INVALID, EINVAL, 0,
		                 "lock_fd_out is required");
		return -1;
	}
	*lock_fd_out = -1;

	const char *runtime_dir = getenv("XDG_RUNTIME_DIR");
	if (runtime_dir == NULL || runtime_dir[0] == '\0') {
		tam_wire_set_err(err, TAM_WIRE_INVALID, ENOENT, 0,
		                 "XDG_RUNTIME_DIR is not set");
		return -1;
	}

	if (name_or_null != NULL && name_or_null[0] != '\0') {
		int sfd = try_bind_socket(runtime_dir, name_or_null,
		                          lock_fd_out, err);
		if (sfd < 0)
			return -1;
		if (name_out != NULL && name_cap > 0u)
			snprintf(name_out, name_cap, "%s", name_or_null);
		return sfd;
	}

	for (int i = 1; i <= 32; i++) {
		char candidate[32];
		snprintf(candidate, sizeof(candidate), "wayland-%d", i);
		int sfd = try_bind_socket(runtime_dir, candidate,
		                          lock_fd_out, err);
		if (sfd >= 0) {
			if (name_out != NULL && name_cap > 0u)
				snprintf(name_out, name_cap, "%s", candidate);
			return sfd;
		}
		if (sfd == -1)
			return -1;
	}

	tam_wire_set_err(err, TAM_WIRE_LIMIT, EADDRINUSE, 0,
	                 "no free Wayland display socket (wayland-1..32)");
	return -1;
}

int tam_wire_connect(struct tam_wire_error *err)
{
	const char *sock_env = getenv("WAYLAND_SOCKET");
	if (sock_env != NULL && sock_env[0] != '\0') {
		char *end = NULL;
		errno = 0;
		long val = strtol(sock_env, &end, 10);
		if (errno != 0 || end == sock_env || *end != '\0' ||
		    val < 0 || val > INT_MAX) {
			tam_wire_set_err(err, TAM_WIRE_INVALID, EINVAL, 0,
			                 "invalid WAYLAND_SOCKET value");
			return -1;
		}
		int fd = (int)val;
		unsetenv("WAYLAND_SOCKET");
		int flags = fcntl(fd, F_GETFL);
		if (flags < 0 ||
		    fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0 ||
		    fcntl(fd, F_SETFD, FD_CLOEXEC) < 0) {
			tam_wire_set_err(err, TAM_WIRE_IO, errno, 0,
			                 "fcntl WAYLAND_SOCKET fd %d: %s",
			                 fd, strerror(errno));
			return -1;
		}
		return fd;
	}

	const char *name = getenv("WAYLAND_DISPLAY");
	if (name == NULL || name[0] == '\0')
		name = "wayland-0";

	struct sockaddr_un addr;
	memset(&addr, 0, sizeof(addr));
	addr.sun_family = AF_UNIX;

	int n;
	if (name[0] == '/') {
		n = snprintf(addr.sun_path, sizeof(addr.sun_path), "%s", name);
	} else {
		const char *dir = getenv("XDG_RUNTIME_DIR");
		if (dir == NULL || dir[0] == '\0') {
			tam_wire_set_err(err, TAM_WIRE_INVALID, ENOENT, 0,
			                 "XDG_RUNTIME_DIR is not set");
			return -1;
		}
		n = snprintf(addr.sun_path, sizeof(addr.sun_path), "%s/%s",
		             dir, name);
	}
	if (n < 0 || (size_t)n >= sizeof(addr.sun_path)) {
		tam_wire_set_err(err, TAM_WIRE_INVALID, ENAMETOOLONG, 0,
		                 "Wayland socket path too long");
		return -1;
	}

	int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
	if (fd < 0) {
		tam_wire_set_err(err, TAM_WIRE_IO, errno, 0,
		                 "socket: %s", strerror(errno));
		return -1;
	}

	socklen_t slen = (socklen_t)(offsetof(struct sockaddr_un, sun_path) +
	                             strlen(addr.sun_path) + 1u);
	if (connect(fd, (struct sockaddr *)&addr, slen) < 0) {
		int e = errno;
		close(fd);
		tam_wire_set_err(err, TAM_WIRE_IO, e, 0,
		                 "cannot connect to %s: %s",
		                 addr.sun_path, strerror(e));
		return -1;
	}

	int flags = fcntl(fd, F_GETFL);
	if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0) {
		int e = errno;
		close(fd);
		tam_wire_set_err(err, TAM_WIRE_IO, e, 0,
		                 "fcntl O_NONBLOCK: %s", strerror(e));
		return -1;
	}

	return fd;
}

int tam_wire_peer_cred(int fd, pid_t *pid, uid_t *uid, gid_t *gid)
{
	if (fd < 0)
		return -1;
	struct ucred cred;
	socklen_t len = sizeof(cred);
	if (getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &cred, &len) < 0)
		return -1;
	if (pid != NULL)
		*pid = cred.pid;
	if (uid != NULL)
		*uid = cred.uid;
	if (gid != NULL)
		*gid = cred.gid;
	return 0;
}
