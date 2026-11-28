# P04: Portability and safety (0.16.x)

- **Status:** not started (planned; awaits Fred's word)
- **Versions:** 0.16.0 to 0.16.2

## Goal

Guarantee that `libtam` (and `tam-atom` on top of it) compiles and behaves
identically across Arch Linux (glibc), Void Linux (glibc and musl), and
Alpine Linux (musl) with zero compatibility shims, and add the checked
arithmetic, memory hygiene, and strict parsing primitives that standard C
lacks (`ideas/distro-toolchains.md`, `ideas/bsd-libc.md`,
`ideas/iso-c-and-posix.md`).

## Versions

- **0.16.0: Cross-libc portability audit and dependency ledger**
  - Audit all `src/` files for glibc-only assumptions (`strerror_r`,
    `basename`, large stack frames exceeding musl's 128 KiB thread
    stack, missing `syscall(SYS_...)` fallbacks).
  - Add `arch/dependencies.md` and a `tests/deps.sh` check (modeled on
    `tam-atom/tests/deps.sh`) verifying with `readelf -d` that core test
    binaries link only `libc`.
  - Verify clean compilation under `-D_FORTIFY_SOURCE=2` and add a
    musl-target build check where a musl toolchain or container is
    available.
- **0.16.1: Checked arithmetic, memory hygiene, and randomness**
  - Add `tam_chk.h` with overflow-checked integer arithmetic matching
    C23 `<stdckdint.h>` semantics (`tam_add_overflow`, `tam_sub_overflow`,
    `tam_mul_overflow`) and `TAM_ARRAY_LEN`.
  - Add `tam_reallocarray`, `tam_memzero` (`explicit_bzero` /
    `memset_explicit` with volatile barrier fallback),
    `tam_timingsafe_eq`, and `tam_random_bytes` (wrapping Linux
    `getrandom(2)` with `EINTR` retry).
- **0.16.2: Strict, locale-independent parsing (`tam_parse.h`)**
  - Add `tam_parse_i64`, `tam_parse_u64`, `tam_parse_f64`, and
    `tam_parse_bool` (inspired by OpenBSD `strtonum` and systemd
    `parse-util`): reject empty strings, leading/trailing garbage, and
    overflow, always using C-locale rules regardless of `LC_NUMERIC`.

## Acceptance

- `make test` passes under ASan and UBSan and under `-D_FORTIFY_SOURCE=2`.
- `tests/check-headers.sh` passes for every public header under strict C11.
- `tests/deps.sh` confirms core test binaries depend only on `libc`.
- No references to `argp.h`, `obstack.h`, `fts.h`, `error.h`,
  `execinfo.h`, or `libbsd` anywhere in `libtam`.

## Dependencies

Core `libtam.a` remains libc-only. No external libraries added.

## Risks

- **Subtle musl/glibc divergence not caught on Arch alone.** Mitigate by
  keeping a strict portability checklist and testing against musl
  (Alpine/Void or `musl-gcc`) before closing 0.16.0.
- **Locale-independent float parsing accuracy.** Avoid hand-rolling
  decimal-to-binary float conversion unless bounded; use `strtod_l` with
  a cached `C` locale (`newlocale(LC_NUMERIC_MASK, "C", 0)`) where
  supported by both glibc and musl.

## Open points

- Whether internal `src/*.c` files (never public headers) may use
  `__attribute__((cleanup))` RAII macros for complex cleanup paths.
