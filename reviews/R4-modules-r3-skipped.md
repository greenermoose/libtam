# R4: the modules R3 did not read, at 0.20.2

- **Date:** 2026-11-29
- **Reviewer:** Claude Code 2.1.332, Claude Opus 5.5 (claude-opus-5-5)
- **Revision:** libtam `d499689` (VERSION 0.20.2)
- **Scope:** read in full: tam_portal, tam_tty, tam_key, tam_pager,
  tam_uni (logic, not tables), tam_parse, tam_sv, tam_path, tam_walk,
  tam_fs_tree, tam_ini, tam_b64, tam_sha256, tam_rec, tam_chk,
  tam_cultivar, tam_term, tam_vt and the rest of tam_watch. Read in part:
  render/ (render.c buffers and entry points, render_md.c inline code,
  render_html.c tags and tables, render_mermaid.c layering, source.c,
  layout.c escaping and links) and the experimental display archives
  (kernel-supplied counts and buffers). Measured: renderer running time
  on adversarial inputs, recursion depth, and 20,000 rounds of an ad-hoc
  ASan/UBSan fuzz of tam_render_source plus styled row layout. A
  `gcc -fanalyzer` pass over render/, tam_portal and the display code.

## Summary

The core modules are in good shape. tam_uni passes the Unicode grapheme
conformance file, and tam_sv, tam_chk, tam_sha256, tam_path, tam_watch
and tam_tty showed no defects. The display code bounds every count and
buffer it takes from the kernel. Layout keeps document bytes away from
the terminal: in the fuzz run no raw control byte reached a row, and
link URLs pass tam_osc8_url_safe.

The renderers, which parse untrusted documents, are the weak spot. They
have no fuzz target, a nested Markdown link crashes them by stack
overflow (B5), two scanners are quadratic (B4), and nested HTML tables
leak memory (B6). The portal shares the process's D-Bus connection and
can report a pick with no paths. The rest are low-severity gaps worth
settling before the 1.0.0 freeze.

## Findings

### 1. Nested Markdown links overflow the stack (critical)

- **Where:** `src/render/render_md.c` inline_md, which recurses into
  every link label, image label and emphasis span with no depth limit
- **What:** `[` x N, `x`, then `](u)` x N recurses N deep. Rendering
  crashes the viewer (tam-view, tam-knox) with SIGSEGV.
- **Evidence:** N = 50,000 renders; N = 200,000 (1 MB, well under
  TAM_RENDER_MAX_INPUT of 16 MiB) dumps core on an 8 MiB stack. On a
  musl thread (128 KiB stack) a few KB would do.
- **Fix:** pass a depth to inline_md and render deeper spans as plain
  text (for example past 32 levels); add a renderer fuzz target.
- **Status:** became B5; fixed in 0.20.3

### 2. Quadratic scans in the HTML and Markdown renderers (medium)

- **Where:** `src/render/render_html.c`, the tag scanner, which rescans
  to the end of the input for every `<` that has no `>`;
  `src/render/render_md.c` inline_md, which does the same for every `[`
  with no matching `]`; `src/render/render_mermaid.c`, which walks every
  node and edge once per layer
- **What:** a file of repeated `<` (HTML) or `[` (Markdown) takes time
  proportional to the square of its size.
- **Evidence:** 10, 20 and 40 KB of `<` take 0.035, 0.139 and 0.557 s;
  `[` in Markdown takes the same. That extrapolates to about six minutes
  for 1 MB and about a day at the 16 MiB cap. A Mermaid chain of 8,000
  nodes takes 0.35 s, so about half a minute for 1 MB.
- **Fix:** remember that no `>` (or matching `]`) exists past a point
  and emit the rest as text; layer Mermaid nodes with one pass over
  edges.
- **Status:** became B4; fixed in 0.20.3 (the Mermaid search also
  recursed once per node; that is fixed with B5)

### 3. Nested HTML tables leak and drop the outer table (low)

- **Where:** `src/render/render_html.c`, `<table>` handling
- **What:** a `<table>` inside an open table resets the table struct
  without freeing it, so the outer rows leak and their text is lost.
  Cells are stored only on `</td>` or `</th>`, so HTML that omits those
  optional end tags renders empty tables.
- **Evidence:** LeakSanitizer in the fuzz run (render_html.c:511, the
  row realloc).
- **Fix:** free or flush the open table first; treat a new `<td>`,
  `<th>` or `<tr>`, and `</tr>` or `</table>`, as closing an open cell.
- **Status:** became B6; fixed in 0.20.3

### 4. The portal uses the shared session-bus connection (medium)

- **Where:** `src/tam_portal.c` tam_portal_file_choose
- **What:** dbus_bus_get() returns the process-wide shared connection.
  The wait loop pops every incoming message and discards those that are
  not its Response, so a program that also uses libdbus loses its own
  messages. The match rules are never removed, so repeated calls pile
  them up on the bus.
- **Fix:** use dbus_bus_get_private() and close it, or remove the match
  rules and leave other messages queued.
- **Status:** fixed in 0.20.5 (private connection, closed after use)

### 5. A pick can come back with no paths (low)

- **Where:** `src/tam_portal.c`
- **What:** status 0 ("picked") is set before the paths array is built.
  If calloc fails, or a URI is not a local `file://` URI
  (tam_portal_uri_to_path returns NULL), the caller gets a pick with
  NULL entries. tam-file-select then exits "picked" and prints nothing.
  The response's sender is not checked either, so a same-user process
  can forge a reply. And on timeout the dialog stays open, because
  Request.Close is never sent.
- **Fix:** report an error (status 2) when any path is missing; check
  dbus_message_get_sender against the portal's owner; call Close on
  timeout.
- **Status:** fixed in 0.20.5 (the sender must be the bus name that
  answered OpenFile)

### 6. Ctrl with \ ] ^ _ decodes to the wrong characters (low)

- **Where:** `src/tam_key.c` byte_event
- **What:** bytes 0x1C-0x1F map to `'a' + (b - 1)`, that is `|`, `}`,
  `~` and DEL, not `\`, `]`, `^` and `_`. tam_key_name_parse patches
  only Ctrl+\ (to `|`), so bindings named Ctrl+], Ctrl+^ and Ctrl+_ never
  match a key press, and Ctrl+_ formats as "Ctrl+U+007F".
- **Fix:** map 0x1C-0x1F to `b + 0x40` and drop the `|` special case in
  parse and format. tam-clam's test (`tests/test_edit.c:145`) expects
  `|` for Ctrl+\, so the change must land with a tam-clam update.
- **Status:** fixed in 0.20.6, with tam-clam 0.4.4

### 7. A partial escape sequence is never flushed (low)

- **Where:** `src/tam_key.c` tam_key_timeout
- **What:** only a lone ESC is released on timeout. After Alt+[ (ESC
  `[`) the parser waits for a final byte, so the next key is swallowed
  into the sequence: Alt+[ then `A` reads as Up.
- **Fix:** on timeout, release any incomplete sequence as Alt+second
  byte (or ESC) and the rest as text.
- **Status:** fixed in 0.20.6 (released one event per call)

### 8. Modified F1-F4 are dropped (low)

- **Where:** `src/tam_key.c` csi_event
- **What:** xterm sends Ctrl+F1 as `CSI 1;5P` (and Q, R, S for F2-F4).
  csi_event has no P, Q, R or S final, so these keys are discarded.
- **Fix:** handle finals P, Q, R and S in csi_event, with modifiers.
- **Status:** fixed in 0.20.6

### 9. Logging writes INFO and DEBUG to stdout (low)

- **Where:** `src/tam_term.c`, `include/tam.h`
- **What:** undocumented. In a command whose stdout carries data, a log
  line corrupts the output. Each line takes three separate writes, so
  lines from threads can interleave.
- **Fix:** document it, or send every level to stderr (a behaviour
  change to decide before 1.0.0); format each line in one buffer.
- **Status:** fixed in 0.20.4 (Fred chose stderr for every level)

### 10. Smaller gaps (low)

- tam_ini uses isspace(), which depends on the locale, against the rule
  in WHATNOW that the locale never decides machine behaviour; use the
  ASCII set that tam_sv uses.
- tam_fs_remove_tree does not re-check, after openat, that the
  top-level directory is the one it lstat'ed (children are checked).
- tam_fs_lock polls every 50 ms while it waits, about 20 wake-ups a
  second.
- tam_fs_walk stops the whole walk with ENOENT when an entry disappears
  between readdir and fstatat; undocumented.
- tam_parse_f64 rejects subnormal results as ERANGE (glibc sets ERANGE
  on underflow), so the valid double 4.9e-324 does not parse.
- tam_pager_format_footer replaces C0 and DEL but keeps C1 controls
  (UTF-8 U+0080-U+009F).
- tam_b64_decode accepts non-canonical trailing bits ("QR==" decodes
  like "QQ==").
- tmpfile() spools get FD_CLOEXEC only after opening, so a fork in
  another thread can inherit them.
- Several functions return -1 or NULL on bad arguments without setting
  errno: tam_tty_*, tam_key_feed and tam_key_next, tam_xdg_path,
  tam_xdg_search, tam_rec_cat and tam_ini_parse_string.
- The fuzz harness covers ini, rec, key, b64, parse, uni, json and time,
  but no renderer, tam_portal_uri_to_path or tam_uri_resolve_local.
  (Renderers: md, html and mmd targets added in 0.20.3.)
- **Status:** all fixed in 0.20.7. Fred chose that tam_fs_walk skips a
  vanished entry and that tam_b64_decode refuses non-canonical input.
  tam_uri_resolve_local has a uri fuzz target; tam_portal_uri_to_path is
  checked on seeded random URIs in tests/test_tam_portal.c, since the
  fuzz binary links only libc.

## Limits

render/layout.c, render.c (tables, wrapping, anchors), render_md.c
block structure and render_mermaid.c drawing were checked by the fuzz
run and spot reading, not line by line. The fuzz driver was ad hoc
(20,000 rounds of token soup up to about 3 KB), not coverage-guided.
The display archives were read for bounds on kernel data, not for
modesetting logic. Running time was measured on Arch glibc only.
