# Line numbers: one shared gutter for the source view, the JSON tree and a CSV table

**Owner requirement (2026-11-29):** line numbers are always shown whenever
a source view is displayed, with no setting to turn them off. There is
not a source gutter, a JSON gutter and a CSV gutter: one shared component
serves all three, so both ports draw the same numbers in the same place.

**Status (2026-11-29): complete.**
The shared component is `src/linegutter.*` (`a4891af`) with
`tests/linegutter_test.cpp` on both runners. It is wired in all four places:
the JSON tree (`linegutter::Append` in `src/layout/json_tree_layout.cpp:136`,
`a4891af`), the source view (`linegutter::MarksForSourceLines` in
`src/document_renderer.cpp:856`, `751b7fe`, repaired in `438797e`, `22c576e`),
the CSV table (`TableRow::sourceLine` from `csvdoc::BuildDocument:267`, the
column reserved in `src/layout/table_layout.cpp:735`, `28e9d2e`), and the
rendered document behind the setting (`AppSettings::documentLineNumbers`,
`BuildDocumentLineMarks` in `src/document_renderer.cpp:886`). The setting is
stored as `DocumentLineNumbers` in `src/settings_win.cpp:48` and
`documentLineNumbers` in `src/macos/settings_mac.cpp:291`, off by default, with
`3dd7498` for the checkbox rows and `3bbc173` for the drawing. The `lines-on`
QA state writes, reloads and draws the setting on both walks, and the source,
`keys-source`, `csv-pinned` and `csv-find` states photograph the always-on
column.

*Earlier status, as recorded then: the "Status in this commit" section below is
kept unchanged, and the "done, in three commits" line sits with its own
section.*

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
- Wired: the CSV table. `csvdoc::BuildDocument` sets `TableRow::sourceLine`
  from the row's first field's recorded range, the walk reserves the
  column and starts the grid after it, and the numbers are emitted from
  the row records, never recomputed by a painter.

## Pixels and layout entries that moved, and why

The source view's text column narrows by the gutter width, so every QA
state that shows a source view moves on both ports. These are the
recorded changes, not tolerance changes:

- QA captures: the `source` state on both ports, and the mac
  `keys-source` state. The text of the whole frame shifts right by the
  column width and the wrap width shrinks by the same amount. The crop
  rectangle each state logs is unchanged; the content inside it moved.
- QA captures: the `csv-pinned` and `csv-find` states on both ports. The
  data grid, its washes, its hairlines and its cells move right by the
  column width, and the row numbers appear left of the grid.
- Layout dump (`tests/layout-golden/layout-golden.json`): unchanged. The
  dump walks markdown documents in the rendered view; the source view and
  a CSV document are not among its cases. The table walk's geometry for a
  numbered data table moves deliberately: `colXs[0]` is the column width
  instead of zero, and the grid's right edge is that much further right.
- No tolerance in the capture comparison was touched. The body-pitch
  estimator of a wrapping state (`WRAP_STATES`, today only the source
  view) now measures the median of the gaps that span a line, not of
  every band gap: a line number on a blank source line is its own band a
  few pixels from its neighbour, and counting that gap as line spacing
  made the median unstable. The threshold stays 5 px and a real line
  height difference still shows in full.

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

## Fourth owner requirement (2026-11-29): a setting for the rendered document

The owner settled how the column is exposed, after the wiring above:

- One setting, named for what it controls (line numbers in the normal
  document view), default OFF, so the rendered document looks as it does
  today unless the user asks for numbers.
- The source view keeps its numbers ALWAYS, with no setting and no way
  to turn them off.
- When the setting is on, the same shared gutter draws in the normal
  document view too, with identical rules: source lines, display only,
  fixed width, never in the copy path, the caret offsets or Find's
  matches.
- Stored like the existing ones: on Windows a REG value beside
  FileAssoc and AnalyticsEnabled, with the same read/write discipline
  (RegQueryValueExW with a type and size check, absence means the
  default); on macOS a JSON bool beside fileAssoc and analyticsEnabled;
  a checkbox in the Windows View tab group and in the macOS settings
  window, following exactly what the usage statistics toggle did.
- One shared settings field, read by both shells; no per-platform
  behaviour difference.
- If the toggle would change captured pixels while it is off, that is a
  bug in the wiring, not an expected move: with the default off the
  document must render exactly as it does today, proven by the capture
  states.

*Earlier status, as recorded then:*
Status: done, in three commits. The first stores the shared field on
both ports, the second adds the checkbox and the command rows on both
surfaces, and the third draws the column in the normal document view
when the value is on. Tests cover the default-off read, the absent-value
read, the stored-on read, and the column itself. Nothing in this plan
depends on it: the source view and a CSV table show their numbers either
way.

## Work left

1. Done (commit 751b7fe, repaired in 438797e and 22c576e). The source
   view draws its column in `src/document_renderer.cpp`, the one frame
   both ports paint through, so there was no per-shell copy to change.
   `linegutter::MarksForSourceLines` numbers a source line once, found by
   its text in the buffer, which works whether the engine keeps or drops
   the breaks. The existing caret and hit test rules read the inset
   because the block's own x moved; no rule was duplicated.
2. Done (commit 28e9d2e). `csvdoc::BuildDocument` sets
   `TableRow::sourceLine` from the row's first field start;
   `LayoutTableBlock` reserves the gutter, starts `colXs[0]` at the
   column width and numbers the rows from the row records.
3. Done: the existing `source` state (both ports) and the mac
   `keys-source` state photograph a numbered source view; `csv-pinned`
   and `csv-find` photograph a numbered CSV table on both ports. The
   walk logs the source view's line count and the CSV table's row count
   with its first and last source line, and both smoke scripts assert
   them the way they assert the csv-find and json-find match counts.
4. Done. The setting for the rendered document (above) is a shared
   field, `AppSettings::documentLineNumbers`, stored as
   `DocumentLineNumbers` in the registry and `documentLineNumbers` in the
   JSON file, off by default. When it is on, `DocumentRenderer::Measure`
   narrows the text column by the shared gutter's width and
   `BuildDocumentLineMarks` numbers every source line the display list
   draws, from each line's own source span. With it off the frame is the
   frame it was, and capture parity holds without a tolerance change.
5. Done. The `lines-on` QA state photographs the rendered page with the
   column on, on both ports, on the walk's showcase fixture at its
   default zoom. The state writes the stored value, reads it back through
   the same load the app runs at launch, and only then draws, so the
   capture proves the setting end to end instead of the renderer setter
   alone. It is the only state that turns the setting on: the walk puts
   the stored default back before the next state, so every other frame
   keeps the off value it had. Both smoke scripts require the count of
   marks the column drew to be at least twenty, the way they require the
   source view's line count, and the count is logged as
   `qa lines-on: lines=N`. The state is registered in `kComparedFrames`,
   the state branch of both walks, `capture.ps1`, `launch_smoke.sh` and
   `compare_platform_captures.STATES`.
