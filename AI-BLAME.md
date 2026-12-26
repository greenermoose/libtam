# AI blame

This file says how libtam records which AI did what: which harness and
model did each piece of work, what it was asked, and which commits came
of it. The repository follows the
[Tamlinux AI blame standard](https://github.com/greenermoose/tamlinux/blob/main/work/ai-blame-standard.md).

Work is handed from session to session in `work/`, as `work/README-work`
describes:

- `work/WHATNOW` says what was just done and what comes next, in detail.
  A new session reads it first.
- Each work session has one plain-text record, `work/W<number>-<name>`.
  It names the AI harness and model with the version checked at the
  time, quotes the prompts that steered the work, lists its commits, and
  says what failed.
- Commits made with AI help carry `Co-authored-by:`, `AI-Tool:` and
  `AI-Model:` trailers, so `git log` and `git blame` show which AI wrote
  each line.
- Transcripts are kept privately by the author.

## Before 2026-11-17

Until 2026-11-17 this repository kept its session records in `docs/ai/`.
They are now in `work/history/`, unchanged apart from links rewritten to
their new paths. The record of that period follows as it was.

2026-11-13: Codex CLI `0.169.0` (`gpt-6.1-sol`) converts tracked README files to plain text and updates their consumers. [Record](work/history/2026-11-13-plain-readmes.md).

2026-11-12: OpenCode `2.2.5` (`big-pickle`) adds the terminal foundation in libtam 0.7.0: `tam_uni`, `tam_key` and `tam_tty`. [Record](work/history/2026-11-12-terminal-foundation.md).

2026-11-11: Codex CLI `0.167.1` (`gpt-6.1-sol`) — library defect tracker. [Record](work/history/2026-11-11-defect-tracker.md).

2026-11-11: Codex CLI `0.167.0` (`gpt-6.1-sol`) adds the shared bundle startup guard in libtam 0.6.0. [Record](work/history/2026-11-11-bundle-startup-guard.md).

Records describe AI-assisted changes from their introduction onward; they do
not reconstruct authorship for earlier commits. Transcripts remain private.

| Tool | Verified version | Model | Date |
| --- | --- | --- | --- |
| Codex CLI | 0.164.0 | gpt-6.1-sol | 2026-10-25 |
| Google Antigravity | 2.0 | Gemini 3.8 Flash | 2026-10-26 |
| Claude Code | 2.1.321 | claude-opus-5-5 | 2026-11-09 |
| OpenCode | 2.2.5 | big-pickle | 2026-11-12 |

| Date | Milestone | Record |
| --- | --- | --- |
| 2026-10-25 | Optional DRM inspection/routing analysis; core/display build separation | [Session](work/history/2026-10-25-monitor-feasibility.md) |
| 2026-10-25 | Foreground VT/seat access, owned restoration and guarded atomic transactions | [Session](work/history/2026-10-25-monitor-ownership.md) |
| 2026-10-26 | Console framebuffer mapping, targeted atomic blank/wake and VT console control | [Session](work/history/2026-10-26-console-fb-and-wake.md) |
| 2026-11-09 | 0.5.0: SHA-256, sorted walk, line records and tree operations for `tam-bundle` | [Session](work/history/2026-11-09-file-bundle-primitives.md) |
| 2026-11-09 | 0.5.1: debug information independent of the build directory | [Session](work/history/2026-11-09-reproducible-debug-paths.md) |

2026-10-25: Codex CLI `0.164.0` (`gpt-6.1-sol`) implements validated recovery
of surviving captured console outputs after retained-output disconnect/removal.
Physical recovery and deployment remain separate gates.
[Session](work/history/2026-10-25-monitor-unplug.md).

2026-10-26: Google Antigravity (`Gemini 3.8 Flash`) implements console framebuffer mapping,
DRM GETFB2 geometry verification, targeted atomic blank/wake state transitions and TIOCLINUX VT
console blank/wake ioctls (display API 0.4.0).
[Session](work/history/2026-10-26-console-fb-and-wake.md).

2026-10-27: Codex CLI `0.164.0` (`gpt-6.1-terra`) worked on display recovery classification. [Session](work/history/2026-10-27-monitor-integration.md).

## Since 2026-11-17

Harness and model are checked at the time of each session; session records
in `work/` carry the prompts and the outcome.

2026-11-30: OpenCode `2.2.5` (`big-pickle`) develops libtam 0.20.8:
`man3` reference pages and runnable examples for the public modules and
archives, plus the B7 split-key timeout fix. Three OpenCode general
subagents wrote disjoint page and example groups under the parent
session's instructions. [Record](work/W37-0.20.8).

2026-11-30: Claude Code `2.1.332` (Claude Opus 5.5) took over the 0.20.8
session when OpenCode ran out of tokens: wrote the missing terminal
example, fixed the system example and a man page, aged held key
sequences in the fuzz target, installed the build and ran the consumer
checks. [Record](work/W37-0.20.8).

2026-11-30: Codex `0.172.0` (`gpt-6.2-sol`) reviewed GIO and GDBus against
libtam's existing APIs and wrote the two ideas notes.
[Record](work/W38-gio-gdbus-ideas).

2026-12-02: Codex `0.172.0` (`gpt-6.2-sol`) added the optional native
D-Bus adapter and its tests. [Record](work/W39-native-dbus).

2026-12-08: Antigravity CLI `1.5.26` (planned on Claude Opus 5.5 Medium,
implemented on `gemini-4-neon-medium`) added the experimental libc-only
`libtam-wire.a` Wayland wire core (`0.27.0`) with ASan/UBSan, zero-alloc,
map-cap, and real libwayland 1.26 interop tests. [Record](work/W47-wire-core).

2026-12-08: Cursor `3.33.23` (Composer / Grok Build) added the libc-only
Wayland XML protocol scanner (`tools/gen-wire-protocol`) and checked-in
core `wayland.xml` `tam_wire_interface` tables (`0.28.0`).
[Record](work/W48-wire-protocol-scanner).

2026-12-19: Claude Code `2.1.353` (Claude Opus 5.5) added the shared Compose
and dead-key matcher and its table compiler (`0.31.0`).
[Record](work/W56-compose-matcher).

2026-12-20: Claude Code `2.1.353` (Claude Opus 5.5) added Compose rules for
38 Latin alphabets (`0.31.2`). [Record](work/W57-latin-compose).

2026-12-21: Claude Code `2.1.353` (Claude Opus 5.5) made the Mermaid
renderer break labels at `<br/>` (`0.31.3`).
[Record](work/W58-mermaid-line-breaks).

2026-12-21: Claude Code `2.1.353` (Claude Opus 5.5) fixed three Mermaid
parser bugs and made edge lists name both ends (`0.31.4`).
[Record](work/W59-mermaid-parser-and-edges).

2026-12-21: Claude Code `2.1.353` (Claude Opus 5.5) added Mermaid entity
codes, `--o`/`--x`/`<-->` edge ends and the Mermaid renderer plan P09
(`0.31.5`). [Record](work/W60-mermaid-slice-1).

2026-12-21: Antigravity CLI `1.6.1` (`gemini-neon-medium`) drew dotted and
thick Mermaid edges in TD and LR layouts (`0.31.7`).
[Record](work/W61-mermaid-slice-2).

2026-12-21: Antigravity CLI `1.6.1` (`gemini-neon-medium`) added Mermaid
subgraph titles, group edge-end labels, and wrapped member lists (`0.32.0`).
[Record](work/W62-mermaid-slice-3).

2026-12-21: Antigravity CLI `1.6.1` (`gemini-neon-medium`) extended
grapheme-aware layout to streamed terminal sources, horizontal scroll/chop,
`tam_render_label`, `tam_html_document_open`, and Markdown/HTML table cell
wrapping (`0.32.1`). [Record](work/W63-grapheme-render-layout).

2026-12-21: Antigravity CLI `1.6.1` (`gemini-neon-medium`) completed the
P07 pre-freeze review (`R6`), added `tam_keymap(3)` and `tam_session(3)`,
updated `man3`/README/dependency/plan docs, fixed a parallel-Make race on
`build/.*flags.tmp`, and verified all four target distributions (`0.32.1`).
[Record](work/W64-p07-review-and-docs).

2026-12-26: Claude Code `2.1.358` (`claude-sonnet-5-6`) built `libtam-tui.a`,
the screen, lists and status line of P12 (`0.44.0`), with its tests, man page
and example, and verified `make test-distros`.
[Record](work/W84-terminal-interface-lists).
