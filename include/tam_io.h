#ifndef TAM_IO_H
#define TAM_IO_H

/* Small I/O helpers (tam_io). Part of libtam.a; included by tam.h. */

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Write all `len` bytes to `fd`. Retries on EINTR, waits with poll when a
 * non-blocking descriptor would block, and treats a write of zero bytes as
 * EIO. 0, or -1 with errno; some bytes may have been written. */
int tam_write_all(int fd, const void *buf, size_t len);

/* Read the first line of a small regular file, such as a sysfs or /proc
 * attribute, into buf without the newline, trimmed of spaces, tabs and
 * carriage returns at both ends. An empty line gives "". 0, or -1 with
 * errno: ERANGE when the line does not fit in `size` (nothing is cut
 * short), EINVAL for an embedded NUL or a FIFO or device, EISDIR for a
 * directory, or the underlying open or read error. */
int tam_read_line(const char *path, char *buf, size_t size);

#ifdef __cplusplus
}
#endif

#endif
