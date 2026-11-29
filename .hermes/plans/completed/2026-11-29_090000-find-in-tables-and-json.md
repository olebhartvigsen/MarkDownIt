# Find in table and JSON documents, implementation plan

**Status (2026-11-29): complete.**
Both halves landed. The CSV half is in `dfdc68f` (the table scope filter sees
what `csvdoc::BuildDocument` draws) with the reproduction in `797a53c` and the
QA state in `44f558b`. The JSON half, which this plan left queued because the
view was about to change shape, landed right after the tree did: `b18651f`
lets Find see the JSON tree and photographs a folded node, over the fold state
from `909199e` and `jsontree::VisibleRows`. `needsTextDocument` is gone from
`src/commandstate.cpp`, so Find, Find Next, Find Previous and Replace are not
refused for a table or a JSON document. The contract is held by
`tests/find_table_test.cpp`: the visible cell is found, a filtered row is not,
a doubled quote keeps its offsets, the BOM and a multibyte cell do not shift
them, an expanded JSON value is found, a collapsed node is not, and the fence
and the indent are not searched. The `csv-find` and `json-find` states run on
both walks with their counts asserted in both smoke scripts.

*Earlier status, as recorded then: the "JSON: queued, not built here" section
below is kept unchanged and is now history.*

**Goal:** Find works in a CSV table and in the JSON view. The user reported
one symptom for both: "Find should work in csv and json mode."

**Stance:** the search logic does not move. `FindReplaceState`
(`src/findstate.h`) keeps working in document byte offsets and keeps
asking a `FindScopeFilter` which bytes take part. What changes is what the
caller can answer for the two document kinds that do not draw running
paragraph text.

---

## What is wrong today

Find is refused before it runs, and where it is not refused it has no
source map to search.

1. **The command gate.** `commands::Enabled` (`src/commandstate.cpp`)
   refuses every requirement that carries `needsTextDocument` while
   `ctx.tableDocument` or `ctx.jsonDocument` is set. Find, Find Next,
   Find Previous and Replace all carry it, so Ctrl+F is greyed in both
   modes. The comment beside the flag says a table "paints its own cells,
   so a match would land nowhere". That is no longer true: the shared
   renderer paints search washes per table cell and per code card
   (`DocumentRenderer::PaintTableRowHighlights`,
   `DocumentRenderer::PaintBlockHighlights`).

2. **The CSV source map.** `csvdoc::BuildDocument` fills `TableCell::text`
   and nothing else. `src/dom.h` gives a cell `srcOffset`, `srcEnd` and a
   per code unit map (`u16ToSrc`), and the Markdown parser fills all three.
   The CSV bridge leaves them at zero, so `layout::AppendCellMapping`
   (`src/layout/selection_rects.h`) starts every cell at byte 0 and walks
   its text from there. Every drawn cell therefore claims the first bytes
   of the file. Measured on the code before the fix, with a three row
   table: every cell reported `src=0..0`, and
   `LayoutCache::RangeIsRendered` answered false for the visible word
   "Odense". The scope filter is exactly that call, so the match count for
   text plainly on screen was zero, and a caret for a cell landed at the
   top of the file.

3. **The JSON view.** A standalone `.json` file is currently
   pretty-printed into a synthetic ` ```json ` fence, so it is a code
   block and its rendered bytes do map back to the buffer (measured:
   `RangeIsRendered` answers true for a key inside the fence). The only
   thing that blocks Find there is the command gate. The view is about to
   change shape (see the queued work below), so this plan does not build
   a search path for the current fence and then throw it away.

## Owner decision: what Find may search

Find searches **only what the page displays**.

- A row a CSV column filter has hidden is **not** searched. Its text is
  still in the file, but the reader cannot see it, and a count that
  includes invisible rows is a count the reader cannot check. The owner's
  reason: what is filtered away is not shown, so it is not searchable.
- A navigation step must never land on a hidden row. Navigation moves
  through the match list, and the match list is built from displayed
  text, so this follows from the same rule; the test pins it.
- The same rule applies to the JSON view when it gains collapsible
  nodes: a collapsed subtree is not displayed and is not searched.

The rule costs nothing to enforce in CSV because filtering happens in the
node list: `csvdoc::BuildDocument` builds the table from
`csvfilter::VisibleRows`, so a hidden row has no cells and no drawn text,
and `RangeIsRendered` cannot answer true for its bytes. One thing did
need wiring: after a filter change the shells reparse, and a find bar
that was already open kept its old match list until the next keystroke.

## Work

1. Reproduction, portable, in `tests/find_table_test.cpp`: a CSV document
   whose search text is a visible cell, counted through the same scope
   filter the shells use. Committed skipped, with the reason, so the
   build stays green; the fix commit removes the skip.
2. The CSV fix, shared code only:
   - `csv::Reader` records where each field's drawn text came from, and
     `csv::Table` carries that per cell as `CellSource` (`start`, `end`,
     and a per byte end map for the rare cell whose text is not one
     contiguous run, which is a doubled quote inside quotes).
   - `csvdoc::BuildDocument` copies those offsets into
     `TableCell::srcOffset`, `srcEnd` and, only when the cell has a gap,
     `u16ToSrc` / `u16ToSrcEnd`.
   - `commands::Enabled` stops refusing Find for a table or JSON
     document. The `needsTextDocument` requirement is deleted; a table
     cell and a code card both draw the text a match lands on.
   - Both shells refresh an open find bar after a reparse, so a filter
     change cannot leave the count pointing at a row that is gone.
3. Tests for the contract: the visible cell is found, navigation lands
   inside it, the wash is painted in the cell, a filtered row's text is
   not counted, and a quoted cell with a doubled quote keeps the right
   offsets after the gap.
4. QA capture: a `csv-find` state on both walks, opening
   `tests/fixtures/table-long.csv` and searching a word that is visible
   in a cell.

## JSON: queued, not built here

The next task changes the JSON view: collapsible nodes, no code block
wrapper, and a `.json` entry in the Open dialog on both ports. The search
must land in the commit right after that view exists, and the rule it has
to meet is already decided:

- The view builds a `Document` whose nodes cover only what is expanded.
  The scope filter then needs no special case, exactly like CSV: a
  collapsed subtree must not be in the node list, so its bytes are not
  mapped to drawn text and `RangeIsRendered` cannot accept them.
- If the view keeps collapsed content in the node list and only skips
  drawing it, that is the bug to avoid: a match would count text the
  reader cannot see and a caret would land on nothing. The renderer's
  drawn-line records are the source of truth, so the collapsed subtree
  must either leave the node list or leave the caret records.
- The fence markers and the synthetic ` ```json ` wrapper are hidden
  syntax and must stay unsearchable; the code mapping already excludes
  them, and whatever replaces the fence has to keep that property.
- No collapse state exists today, so there is nothing to instrument in
  the current view, and no test is added for the fence it is about to
  lose.

## Verification

- Local: the portable suite builds with g++ and the fake text engine, so
  the counts and the geometry are the same on both runners.
- CI: `tools/check_alignment.sh` green before a push, then both test
  targets on the Windows and macOS runners, read back on the pushed
  commit's head SHA.
