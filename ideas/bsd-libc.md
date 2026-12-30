# BSD libc (OpenBSD / FreeBSD / NetBSD) and libbsd

Evaluated from OpenBSD/FreeBSD manual pages and `libbsd` documentation
(2026-11-28). Starter/documentation notes.

## What it is

- **Language:** C.
- **License:** ISC / BSD-2-Clause / BSD-3-Clause.
- **Size:** Full OS C libraries; `libbsd` is a ~15k-line Linux wrapper
  exposing selected BSD functions.
- **Scope:** POSIX plus a famous set of security-hardened string,
  allocation, parsing, randomness, and intrusive data-structure idioms
  (especially from OpenBSD).
- **Address:** OpenBSD `https://www.openbsd.org/`; FreeBSD
  `https://www.freebsd.org/`; NetBSD `https://www.netbsd.org/`;
  `libbsd` `https://libbsd.freedesktop.org/`.
- **Latest release:** OpenBSD 8.0 (2026-10-20); FreeBSD 15.2-RELEASE
  (announced 2026-12-15); NetBSD 11.1 (2026-11-02); `libbsd` 0.12.2
  (2024-03-18). The three BSD systems each released in late 2026;
  `libbsd`'s last tarball is from 2024.
- **Rechecked:** 2026-12-29, OpenBSD 8.0 / FreeBSD 15.2 / NetBSD 11.1 /
  libbsd 0.12.2

## Ideas worth taking

- **`reallocarray` and `recallocarray`** (adopt, P04). Overflow-checked
  `nmemb * size` allocation (`reallocarray` is now in POSIX.1-2024,
  glibc, and musl; `recallocarray` also zeros new memory and wipes
  shrunk/moved old memory). A tiny `tam_reallocarray` / checked alloc
  helper prevents integer-overflow heap corruption everywhere.
- **`strtonum`-style strict integer parsing** (adopt, P04). OpenBSD's
  `strtonum(nptr, minval, maxval, &errstr)` proved that `strtol` is too
  error-prone for everyday C. `libtam` should provide `tam_parse_i64`,
  `tam_parse_u64`, `tam_parse_f64`, and `tam_parse_bool` that reject
  empty strings, trailing garbage, whitespace surprises, and out-of-range
  values with clear `errno` / error reporting.
- **`explicit_bzero` and `timingsafe_memcmp`** (adopt, P04). Essential
  hygiene for wiping secrets (`tam_memzero`) and comparing digests/tokens
  in constant time (`tam_timingsafe_eq`), costing ~20 lines of C with
  zero dependencies.
- **`arc4random_buf` / `getentropy` simplicity** (adopt, P04). Callers
  should never open `/dev/urandom` manually or handle partial reads. A
  small `tam_random_bytes` over Linux `getrandom(2)` (with `EINTR` retry)
  gives CSPRNG bytes in one call.
- **Privilege-reduction mindset (`pledge` / `unveil`)** (consider,
  future). Linux does not have `pledge`/`unveil`, but Landlock and
  `PR_SET_NO_NEW_PRIVS` offer a similar spirit for Tamlinux daemons and
  `fred.*` apps. Keep on the radar after P06.
- **`err` / `warn` concise diagnostic ergonomics** (already covered by
  `tam_log_*`).

## Things to avoid

- **Linking `libbsd` as a runtime dependency.** Pulling in `libbsd`
  violates `libtam`'s libc-only core rule and varies across Arch, Void,
  and Alpine. Implement the 3–4 tiny helpers directly in `libtam`.
- **Unchecked `strlcpy` / `strlcat` silent truncation.** `strlcpy`
  prevents buffer overruns, but ignoring its return value silently
  corrupts paths and commands. Prefer `tam_str` (dynamic) or checked
  builders that fail explicitly on truncation.
- **Macro-heavy `sys/queue.h` and `sys/tree.h` in public headers.**
  While fast internally, giant macro-generated intrusive trees are hard
  to read and debug, and `sys/tree.h` is not in glibc or musl by
  default. Prefer small, readable C17 structs and functions (`tam_vec`,
  `tam_map`).

## Where to look

- OpenBSD man pages: `reallocarray(3)`, `strtonum(3)`,
  `explicit_bzero(3)`, `timingsafe_memcmp(3)`, `arc4random(3)`
- `libtam/include/tam_io.h` and `libtam/include/tam.h` (for error
  convention alignment)
