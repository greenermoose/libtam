# P09: Mermaid renderer fixes (0.31.x–0.32.0)

- **Status:** in progress (`0.31.5` on 2026-12-21; slices 2 and 3 not
  started)
- **Versions:** 0.31.3 to 0.32.0
- **Roadmap phase:** PH07 (renderer fixes before the 1.0 freeze; no
  public API changes)
- **Code:** `src/render/render_mermaid.c`; tests in
  `tests/test_render.c`, `test_mermaid()`

## Goal

Draw the Mermaid flowcharts in Tamlinux's own documents, such as
`tamlinux/arch/repo-map.md` and `delivery-map.md`, so they read
correctly in tam-knox and tam-view: no stray markup, no lost nodes or
edges, and an edge list that says which box builds on which.

## Why

On 2026-12-21 Fred saw `<br/>` printed inside every box of the repo
map in tam-knox. A review of the renderer then found three parser bugs
that drop nodes or edges, and edge lists that do not name the box an
edge leaves.

## Versions

Each slice is one session: code, tests, version bump, work record,
`make test`, then `make install PREFIX=$HOME/.local`.

- **0.31.3: Line breaks (done, W58).** `<br>`, `<br/>`, `<br />` break
  labels; boxes grow to fit.
- **0.31.4: Parser bugs and edge lists (done, W59).** `end` only as a
  whole word; `]` inside quoted labels; `&` between nodes; edge lists
  name both ends by the label's first line.
- **0.31.5: Parser odds and ends (done, W60).** Entity codes
  (`#quot;`, `#35;`, `#9829;`); renderer errors say `[mermaid: ...]`,
  not `[tam-view: ...]`; edge ends `--o`, `--x`, `<-->`, `o--o`,
  `x--x` and longer runs such as `--->`.
- **0.31.6: Dotted and thick edges (slice 2).** The parser already
  sets `medge.dotted` and `medge.thick`; nothing draws them. In
  `put_edge_ends`, draw the line part with `┄` for dotted and `━` for
  thick (ASCII: `.` and `=`), so `-.->` shows as `┄▶` and `==>` as
  `━▶`. A dotted or thick edge always shows its far end, as a two-way
  edge does (the `plain` test in `render_td`). Add the glyphs to the
  edge list in `try_render_lr` too. Test: `A -.-> B`, `A ==> B`,
  `A -.- B` in TD and LR, Unicode and ASCII. Check by eye:
  `repo-map.md` lines 70-71 and `delivery-map.md` line 58 render with
  dotted lines.
- **0.32.0: Subgraphs (slice 3).** Today `subgraph` and `end` lines are
  skipped, so titles are lost and a subgraph used as an edge end is a
  bare box named by its id. Default design, chosen so the slice does
  not wait on Fred:
  - Parse `subgraph id["Title"]`, `subgraph id [Title]` and
    `subgraph Title`; record each group's title and its member nodes
    (nodes first named or referenced inside it; nested groups belong
    to their parent too).
  - A group used as an edge end is drawn as a box labelled with its
    title, and edge lists name it by title:
    `[tamlinux: components.lock] (pins every repo in) ▶ [Terminal programs]`.
  - After the diagram, list each group: `Terminal programs: tam-clam,
    tam-edit, tam-view, ...` (first label line of each member).
  - Groups are not framed. Frames are an open point below.
  - Minor version: new behaviour, no API change.
  - Then raise tam-knox's libtam floor to 0.32.0 in its `Makefile`
    and `README`, bump tam-knox, `make test`, and
    `make install PREFIX=$HOME/.local` (as tam-knox W19 did).
  Test: titles in three syntaxes, membership, nested groups, a group
  as edge source and as target, and a group with no members. Check by
  eye: `repo-map.md` shows "Terminal programs" where it showed `tui`.

## Acceptance

- `make test` passes, including the new `test_mermaid()` cases.
- The repo map and delivery map in `tamlinux/arch/` render with no
  markup, every node and edge from the source, and readable edge
  lists. Fred judges this in tam-knox.

## Dependencies

None added. 0.31.5 uses `tam_utf8_encode` from `tam_uni.h`, already in
`libtam.a`.

## Risks

- Edge-operator parsing is permissive: a node id starting with `o` or
  `x` written with no space after the operator (`A---xray`) is read as
  a cross end only when no name character follows, so `A---xray`
  stays a plain edge to `xray`. Mermaid itself is ambiguous here.
- Long group member lists could be wider than the pane; wrap them as
  the Markdown renderer wraps paragraphs.

## Open points

- Frames around subgraphs in the top-down layout. Members of one group
  can sit in different layers, so a frame needs layout work; not
  planned until Fred asks.
