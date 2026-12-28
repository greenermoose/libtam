# B1: `tam_display_state_blank` exceeds 4 KiB stack frame limit

- **Status:** Confirmed
- **Severity:** low
- **Affected versions:** 0.4.1 (`libtam-display.a`, experimental)
- **Fixed in:**
- **Reported:** 2026-11-28, agy (during PH03 / P04 `0.16.0` frame-size audit)

## What happens

Compiling `src/tam_display_atomic.c` with `-Wframe-larger-than=4096` reports:

    src/tam_display_atomic.c:507:1: warning: the frame size of 4192 bytes is larger than 4096 bytes [-Wframe-larger-than=]

## What should happen

Every function in `libtam` (including the experimental display archives)
should stay at or below the 4 KiB stack frame budget for musl's 128 KiB
default thread stack.

## Steps to reproduce

```sh
cc -O2 -D_FORTIFY_SOURCE=3 -Wframe-larger-than=4096 -Iinclude \
  $(pkg-config --cflags-only-I libdrm) -std=c17 -D_GNU_SOURCE \
  -c src/tam_display_atomic.c -o /dev/null
```

## Cause

`tam_display_state_blank` allocates two `struct tam_display_plan` instances
(`plan` and `requested`) plus `const char *combined[TAM_DISPLAY_MAX_OBJECTS]`
on the stack simultaneously.

## Fix and verification

Deferred out of `0.16.0` per `plans/P04-portability-and-safety.md` (Risks):
`-Wframe-larger-than=4096` is enforced on `libtam.a`, `libtam-portal.a`, and
`libtam-render.a` first. Shrink or heap-allocate the scratch plan/pointer
array in `tam_display_state_blank` when next touching `libtam-display.a`,
then remove `flags-tam_display_atomic` from the `Makefile`. Since 0.51.3 the
limit covers every other display source.
