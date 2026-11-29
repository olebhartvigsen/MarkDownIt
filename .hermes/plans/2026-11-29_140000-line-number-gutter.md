# Line numbers: one shared gutter for the source view, the JSON tree and a CSV table

**Owner requirement (2026-11-29):** line numbers are always shown whenever
a source view is displayed, with no setting to turn them off. There is
not a source gutter, a JSON gutter and a CSV gutter: one shared component
serves all three, so both ports draw the same numbers in the same place.

## Status in this commit

- Built: `src/linegutter.*`, the shared component, with portable tests.
- Wired: the JSON tree (`src/layout/json_tree_layout.cpp`). Both ports
  draw it through the same display list. The json-tree and json-find QA
  states photograph it on both ports, so the column is proven in the
  walk without a new state.
- Wired: the source view (`src/document_renderer.cpp`, the one frame both
  ports draw through), always on with no setting. `linegutter::
  MarksForSourceLines` numbers each source line once, on the display line
  it begins on. The text column starts after the column and wraps at the
  narrowed width.
- Not wired yet: the CSV table. The step below is the work left, with the
  rules already decided.

## Pixels and layout entries that moved, and why

The source view's text column narrows by the gutter width, so every QA
state that shows a source view moves on both ports. These are the
recorded changes, not tolerance changes:

- QA captures: the `source` state on both ports, and the mac
  `keys-source` state. The text of the whole frame shifts right by the
  column width and the wrap width shrinks by the same amount. The crop
  rectangle each state logs is unchanged; the content inside it moved.
- Layout dump (`tests/layout-golden/layout-golden.json`): unchanged. The
  dump walks markdown documents in the rendered view, and the source view
  is not one of its cases.
- No tolerance in the capture comparison was touched.

## The component

`linegutter::Measure(maxLine, metrics, engine, zoom)` answers the column:
its width is the width of `maxLine`'s digits in the code face plus one
gap on each side, so the width is fixed for the whole document and does
not move while scrolling; `DigitsFor(9)` is 1 and `DigitsFor(10)` is 2,
so the column widens by one digit when the count crosses a power of ten.

`linegutter::Append(metrics, marks, ...)` emits one text item per drawn
row, right aligned in the column. A `Mark` carries the source line and
the row's top and height; the component never computes a line itself.

The gutter is display only. Its items carry no source offset and no
source length, they are not in the node list, they never enter the caret
records, and the copy path copies the buffer, so a search for a number
cannot hit a line number and a copy never contains one.

## Rules the three viewers must meet

- **Source lines, not display indices.** A number is the 1 based line of
  the buffer the row starts on. A filter that hides CSV rows does not
  renumber the survivors, and a folded JSON node takes its children's
  numbers with it because their rows are gone.
- **CSV: a row is not always one line.** A quoted field may hold a
  newline, so a row's number is the line where the row **starts**: a row
  spanning three lines shows only its first. The reader already records
  each field's source range (`csv::CellSource`, plan 2026-11-29), so the
  row's start is `sources[r][0].start`; the number must travel on the
  table node (`TableRow::sourceLine`), not be recomputed by a painter.
- **JSON: every drawn line shows its line.** A row wraps onto more than
  one display line and still shows the first source line it came from,
  the way the tree row itself starts there.
- **Alignment.** The gutter narrows the text column, so the text starts
  after `metrics.width`. Everything that reads an x from either side
  (the caret records, TableX, hit tests) must read the same inset, or a
  click and its wash disagree by the column.
- **Clicks.** A press inside the gutter behaves like a press left of the
  text today (the Word style line selection), and it never selects a
  number, because the number has no source offset.
- **Source view always.** No preference, no toggle, in every source
  state, including the source view of a CSV or JSON document.

## Work left

1. Source view, both ports. The source view is one monospaced block, and
   its drawing is per shell today (`src/app.cpp`, the mac content view).
   Compute the marks from the buffer's lines in shared code
   (`SourceLineMarks`), hand the offset to the drawing path, and let the
   existing caret and hit test rules read the inset. This moves pixels on
   both ports in every state that shows a source view: that is intended,
   and the capture baseline for those states is expected to change.
2. CSV table. `csvdoc::BuildDocument` sets `TableRow::sourceLine` from
   the row's first field start; `LayoutTableBlock` reserves the gutter
   and shifts `colXs[0]` by the width, and the layout dump's geometry
   changes deliberately, so its golden is regenerated with the reason
   recorded, not edited.
3. Capture states: a `linenumbers` state photographing the source view of
   the long fixture, plus the existing csv-tree states once the CSV and
   tree gutters are in, so the walk proves the column on both ports.
