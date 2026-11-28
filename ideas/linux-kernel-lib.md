# Linux kernel library helpers: overflow.h, kstrtox, seq_buf

Notes from the Linux kernel's `include/linux/overflow.h`,
`lib/kstrtox.c`, `include/linux/seq_buf.h` and their kernel-doc
comments (2026-11-28). Documentation notes: the local `~/Code/linux` is
a partial tree (only `drivers/`), so these were not read from that
clone. Added by the 2026-11-28 review of the W19 survey.

## What it is

- **Language:** C (GNU C11), GPL-2.0.
- **Scope:** the kernel cannot use libc, so it keeps its own small,
  heavily used helpers for size arithmetic, number parsing and bounded
  formatting. They are tuned by years of real bugs in drivers and sysfs.

## Ideas worth taking

- **Saturating size arithmetic: `size_mul`, `size_add`, `struct_size`,
  `array_size`** (adopt, P04). Instead of returning an overflow flag,
  these return `SIZE_MAX` on overflow, so the following allocation simply
  fails. `kmalloc(struct_size(p, items, n))` cannot be tricked into a
  short buffer. libtam should offer both shapes: `tam_add_overflow` /
  `tam_mul_overflow` (C23 `ckd_*` semantics, for code that must report)
  and `tam_size_mul` / `tam_size_add` / `tam_struct_size` (saturating,
  for allocation sizes) in `tam_chk.h`. `tam_vec`, `tam_arena`,
  `tam_str` and `tam_fs_read` all compute allocation sizes.
- **`kstrto*`: strict parsing with one allowed trailing newline**
  (adopt, P04). `kstrtoull()` rejects leading whitespace, signs where
  they do not belong, trailing garbage and overflow (`-EINVAL`,
  `-ERANGE`), but accepts exactly one `\n` before the terminator,
  because sysfs writes and reads end with one. libtam reads sysfs and
  `/proc` all the time (`tam_read_line`, `tam_vt.c:145`,
  `tam_display_fbcon.c:42`); `tam_parse_*` should take a flag for that one
  newline instead of making every caller trim.
- **`seq_buf` / `scnprintf`: bounded formatting that reports what it
  wrote** (consider, P07). `scnprintf` returns the bytes actually
  written, not the bytes it wanted, so `p += scnprintf(p, end - p, ...)`
  loops cannot run past the end. libtam's dynamic `tam_str_cat_printf`
  covers most callers; a fixed-buffer builder helps code that must not
  allocate (signal paths, the terminal restore).
- **`container_of` and `ARRAY_SIZE` with type checks** (adopt, P04).
  The kernel's `ARRAY_SIZE` refuses a pointer at compile time. A
  `TAM_ARRAY_LEN` that does the same with `_Static_assert` and
  `__builtin_types_compatible_p` (GCC and Clang) catches the classic
  `sizeof(ptr)` mistake.

## Things to avoid

- **`-errno` returns.** Natural in the kernel; libtam keeps `-1` and
  `errno` (`ideas/systemd-basic.md`).
- **Statement-expression macros in public headers.** Much of
  `overflow.h` relies on GNU `({ ... })`. libtam's public headers stay
  ISO C17 (and C23-clean); use inline functions per type, and keep GNU
  builtins behind `#if defined(__GNUC__)` with a portable fallback.
- **Intrusive `list_head` everywhere.** Fine in the kernel, but libtam
  keeps the container set to `tam_vec` and `tam_map`
  (`ideas/ccan-and-small-c.md`).

## Where to look

- Kernel: `include/linux/overflow.h` (`size_mul`, `struct_size`),
  `lib/kstrtox.c` (`_kstrtoull`, newline handling),
  `include/linux/seq_buf.h`, `include/linux/array_size.h`
- `libtam/src/tam_key.c:468,478`, `src/tam_vt.c:145`,
  `src/tam_display_fbcon.c:42` (current `strtol`/`strtoul` sites)
