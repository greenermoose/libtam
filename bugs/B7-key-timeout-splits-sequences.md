# B7: the escape timeout breaks up a sequence split across reads

- **Status:** Fix available (fixed in dev; consumer checks pass; not
  yet accepted)
- **Severity:** medium
- **Affected versions:** 0.20.6 and 0.20.7
- **Fixed in:** 0.20.8 (W37)
- **Reported:** 2026-11-29, Claude Opus 5.5
- **Found by:** the libtam 0.20.7 consumer upgrade (work/W36), with
  tam-edit's `make test-pty`

## What happens

Since 0.20.6, tam_key_timeout releases an unfinished `ESC [` or `ESC O`
as Alt+[ or Alt+O and gives the bytes after it as text (review R4,
finding 7). The consumers call it after a short wait: tam-edit, tam-clam
and tam-file use 50 ms. If a terminal's escape sequence reaches the
program in two reads more than 50 ms apart, the start of the sequence is
broken up and the rest arrives as typing. A slow or lossy SSH link,
mosh or a busy pty can split a sequence like this.

- **Bracketed paste.** A paste-start marker split as `ESC [ 2 0` and
  `0 ~` is read as Alt+[, then `2`, `0`, `0`, `~` and the pasted text,
  typed. In tam-edit, the file gets `200~` plus the paste, and the
  closing `ESC [ 2 0 1 ~` adds `201~`. In tam-clam, the pasted text is
  typed, not pasted, so each pasted CR runs the line at once. Bracketed
  paste exists to stop exactly that.
- **Any CSI key.** An arrow key split as `ESC [` and `A` reads as Alt+[
  and then the letter A.

Under 0.15.2 to 0.20.5, the same input waited for the rest of the
sequence and decoded correctly.

## What should happen

A sequence whose bytes arrive late still decodes as one key or one
paste. The R4 finding 7 fix stays: Alt+[ typed by a person, followed by
`A` some time later, does not read as Up.

## Steps to reproduce

1. Library level, with no consumer involved. Feed `"\x1b[20"`, call
   tam_key_timeout until it returns 0, then feed `"0~hi\x1b[201~"` and
   drain with tam_key_next.
   - 0.20.7 gives `Alt+[`, `2`, `0` (from the timeout), then `0`, `~`,
     `h`, `i`. The paste end is dropped.
   - 0.15.2 gives nothing on the timeout (4 bytes stay pending), then
     PASTE_BEGIN, PASTE, PASTE_END.
   - Feeding `"\x1b["`, timing out, then `"A"` gives `Alt+[` and `Shift+A`
     on 0.20.7, and `Up` on 0.15.2.
2. tam-edit (`~/Code/tamlinux/tam-edit`, 1.2.0, dev `9593a7f`): run
   `make test-pty` against an installed libtam 0.20.7. It fails in
   `test_pty_standard_keys` (`tests/test_pty_smoke.py:459`). The test
   sends `\x1b[20`, waits until the pty is idle (150 ms), then sends
   `0~new\nline\x1b[2`, waits, then `01~`. It saves and expects
   `new\nline\n`. It gets:

       AssertionError: ('linux', '200~new\nline201~\n')

   The same checkout passes `make test-pty` against libtam 0.15.2
   (`[PASS] Standard shortcuts, OSC 52, console clipboard and split paste
   framing`). `make test` and `make test-asan` pass on both. The
   0.20.6 release notes say tam-edit passed its tests, but `make
   test-pty` was not among them.
3. tam-clam (`~/Code/tamlinux/tam-clam`, 0.4.4, dev `8cdc7ab`). Run
   `tam-clam --norc` in a pty. Write `\x1b[20`, wait 150 ms, then
   write `0~echo first\rtouch FILE\r\x1b[201~`.
   - 0.20.7 runs the first line at once (`tam-clam: 200~echo: command
     not found`). The second line is lost.
   - 0.15.2 inserts both lines into the buffer as a paste and waits for
     Enter.
   - A paste whose marker arrives in one read behaves correctly on both.

## Cause

`src/tam_key.c:399`, tam_key_timeout, as changed in 0.20.6 (`b550943`):
an incomplete head starting `ESC [` or `ESC O` is released on the first
timeout call. The parser has one timeout, and the caller chooses how
long it is. It serves two different needs:

- A lone ESC must be released quickly, so Esc feels immediate. The
  consumers use 50 ms, which `include/tam_key.h:110` also suggests.
- An unfinished CSI or SS3 should only be given up after a much longer
  silence, because a person typing Alt+[ and then another key is rare,
  while a sequence split by the transport is ordinary.

0.15.2 picked the second need and never gave up (finding 7). 0.20.6
picked the first need for both cases.

## Proposed fix

Preferred: two timeouts inside libtam, with no change for callers.

- Record in tam_key_parser_t the tam_monotonic_ms() time of the last
  tam_key_feed that left bytes pending.
- tam_key_timeout releases a lone ESC (or ESC plus cut-off UTF-8) as it
  does now.
- An unfinished `ESC [` or `ESC O` head, or a cut-off UTF-8 sequence, is
  released only once the head has waited at least a sequence timeout,
  say `TAM_KEY_SEQ_TIMEOUT_MS` = 500 or 1000. Before that it returns 0
  and keeps the bytes.
- Every consumer already polls with a 50 ms timeout while
  `tam_key_pending() > 0`, so it keeps calling tam_key_timeout until the
  longer wait has passed. That is at most about 20 wake-ups, only while
  a sequence is unfinished.
- Finding 7 stays fixed: Alt+[ followed by A after the sequence timeout
  is Alt+[ then A.
- The tam_key_timeout signature is unchanged. Only the release time
  grows, so this respects "never flip semantics under the same
  signature" (work/WHATNOW).
- Add the library-level reproducer above to tests/test_terminal.c and
  run tam-edit's `make test-pty` and tam-clam's `make test` as consumer
  checks.

Also worth doing, whichever option is chosen: never release a pending
prefix of the paste-start marker (`ESC [ 2`, `ESC [ 2 0`, `ESC [ 2 0 0`)
on the short timeout. Losing paste framing is the worst outcome here,
and in tam-clam it runs commands.

Alternatives:

- **Report how long to wait.** Add `int tam_key_wait_ms(const
  tam_key_parser_t *p, int esc_ms)`, which returns esc_ms for a lone
  ESC and the sequence timeout for an unfinished CSI or SS3. Consumers
  use it as their poll timeout. This works, but every consumer must
  change, and it adds API during the PH07 freeze.
- **Revert to the 0.20.5 behaviour.** This brings finding 7 back
  (Alt+[ then A reads as Up). It is only acceptable if Fred prefers that
  trade-off.
- **Change only the consumers,** for example by calling tam_key_timeout
  only when one byte is pending. This needs the private
  tam_key_parser_t fields, and has to be done again in each consumer.
  Rejected.

## Consumers affected

All consumers that call tam_key_timeout, as listed below:

| Consumer | Location | Evidence |
| --- | --- | --- |
| tam-edit | `src/main.c:441` | Failing `make test-pty` |
| tam-clam | `src/edit/edit.c:1196` | Pty probe above |
| tam-file | `src/main.c:181` | Code inspection |
| tam-knox | `src/workbench.c:3743` | Code inspection |
| tam-view | `src/pager.c:2438` | Code inspection |
| tam-clif | `src/session.c:205` | Code inspection |
| tamlinux tam-meter | `src/commands/tam-meter/live.c:282` | Code inspection; only acts on Esc |

The fix in libtam reaches each of them by rebuilding. None needs its own
bug record (see IN THIS REPOSITORY in README-bugs).

## Fix and verification

W37 took the preferred two-timeout fix, without changing the public
`tam_key_timeout` signature. `tam_key_parser_t` gained a private
`pending_at` timestamp, set by `tam_key_feed` when bytes are added.
`include/tam_key.h` exports `TAM_KEY_SEQ_TIMEOUT_MS` as 1000 ms.

`tam_key_timeout` still releases a lone ESC at the caller's short
timeout. An unfinished CSI or SS3 (`ESC [`, `ESC O`), including a
paste marker, and a cut UTF-8 sequence are held until 1000 ms have
passed since the last feed. Before that the call returns 0 and keeps
the bytes. Consumers already poll while bytes are pending, so they
need no change.

`tests/test_terminal.c` adds the library reproducer from this record:
the split paste marker yields PASTE_BEGIN, PASTE and PASTE_END; the
split `ESC [` then `A` yields Up. It also ages the timestamp directly
to check that the older Alt+[ and U+FFFD timeout behaviour stays.
`make test-terminal` passes on 2026-11-30; no real sleep is needed.

`tests/fuzz.c` drains the parser at the end of `fuzz_key`; it now ages
a held sequence past the timeout before that drain, as the unit test
does. Without that, `make test` failed on the fuzz assertion that
nothing stays pending.

The consumers keep polling at 50 ms while `tam_key_pending` is above
zero (checked in tam-edit, tam-clam, tam-file, tam-knox, tam-view,
tam-clif and tam-meter), so a held sequence is released on time and no
consumer needs a change. A buffer filled with an over-long CSI does not
stall: `tam_key_next` already gives that up as text.

Consumer checks on 2026-11-30, against the 0.20.8 development install
in `~/.local`:

- tam-edit 1.3.2 (dev `3ab4794`), rebuilt: `make test-pty` passes,
  including `Standard shortcuts, OSC 52, console clipboard and split
  paste framing`, the check that failed on 0.20.7. `make test` passes.
- tam-clam 0.4.7 (dev `84b10ec`), rebuilt: the step 3 pty probe keeps
  both pasted lines in the buffer and runs nothing. `make test` passes.

The fix is in `dev`, not accepted or shipped.
