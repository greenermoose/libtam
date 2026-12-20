# Sharing Compose rules in libtam-keymap

Proposal, 2026-12-19. No library API changed with this note.

A dead acute followed by e and the sequence Compose, apostrophe, e
both produce é. That calculation only needs symbols and a small amount
of caller-owned state. It works without a display, event loop or widget.
The existing keymap library already produces the input symbols.

## Suggested boundary

Keep one reviewed text table in libtam. Generate a private constant table
at build time using the existing Lua tools. Compile it in a separate
archive member so clients that only need keymaps pay no Compose cost.
Keep the sequence cursor in each caller's context. Share immutable rules.

Provide initialize, reset, active and feed operations. Accept a keysym,
including Multi_key and dead keys. Return idle, pending, completed or
cancelled, with a Unicode scalar on completion. Distinguish a literal
apostrophe from a dead acute. Leave key release, repeat, cancellation
policy, UTF-8 encoding and insertion to the caller.

## Migration

First compare both existing layouts/compose files and both matchers.
The tables were identical on 2026-12-19. Record parity tests for every
sequence and prefix, including repeats of Compose, invalid continuations,
spacing accents, case, independent contexts and reset. Keep the old APIs
through adapters while tam-atom, tam-last and tam-twig migrate separately.
Remove the duplicate generators only after all consumers agree. Keep
terminal escape decoding in tam_key separate from symbol composition.
