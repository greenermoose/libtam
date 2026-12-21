# P09: Mermaid renderer fixes (0.31.x–0.32.0)

- **Status:** done (`0.32.0` on 2026-12-21; awaiting Fred's look in tam-knox)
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
- **0.31.7: Dotted and thick edges (done, W61; `0.31.6` was taken by
  the `libelogind` pkg-config fallback `1940050`).** `put_edge_ends`
  draws `┄` for dotted and `━` for thick (ASCII: `.` and `=`), so
  `-.->` shows as `┄▶` and `==>` as `━▶`. Dotted and thick edges always
  show their far end in `render_td`, and `try_render_lr` lists
  non-plain edges with their glyphs below the diagram. Verified on TD
  and LR (Unicode and ASCII) and by eye on `repo-map.md` lines 70-71
  and `delivery-map.md` line 58.
- **0.32.0: Subgraphs (done, W62).** Parses `subgraph id["Title"]`,
  `subgraph id [Title]` and `subgraph Title` (decoding `<br>` and entity
  codes), recording each group's title and member nodes (nodes first
  named or referenced inside it; nested groups' nodes belong to their
  enclosing parents too, bounded at depth 64). A group used as an edge
  end is labelled with its title in both the diagram box and edge lists
  (while groups not used as edge ends do not create orphan boxes). Below
  the diagram, each group lists its members wrapped to the pane width
  (`Title: m1, m2, ...`, or `Title: (none)` when empty). Rebuilt and
  installed `tam-knox` 1.1.13 on `libtam` 0.32.0 in `~/.local/bin`.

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
