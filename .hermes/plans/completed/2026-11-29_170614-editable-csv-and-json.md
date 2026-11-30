# Editable CSV and JSON documents, implementation plan

**Goal:** a .csv and a .json file can be edited where they are read. Today both
are generated views of bytes nobody may touch: `src/csvdocument.h` says the
table is "read and filtered, not edited", and `src/json.h` says a .json file
"is read, not edited, so a strict parser is the honest choice". This plan turns
both into documents whose edits are real file edits, without inventing a second
storage model, a second undo path or a second save path.

**Stance:** the buffer stays the single source of truth for both kinds, before
and after the first edit. Every edit is a byte splice into
`TextBuffer::Splice`, recorded by `UndoStack` and written by
`documentfile::EncodeFileText`. The `Document` stays a generated view:
`csvdoc::BuildDocument` and `jsondoc::BuildDocument` regenerate it from the
buffer, and `documentparse::ReparseDocument` already runs the full parse for
both kinds on every change. What has to be built is the small layer that turns
"the reader typed a character in this cell" or "in this value" into the right
splice, plus the gates that currently refuse the mode.

**Status (2026-11-29): complete.**

**Superseded in part (2026-11-30).** The owner reversed the JSON half of the
editing decision: "the JSON rendered view stays a view; if the reader chooses
to edit a JSON file, the editing takes place in the JSON SOURCE VIEW, not in
the rendered tree. And therefore the JSON menu is removed." Sections 1.3,
3.1, 4.2, 4.3 and 4.4 below describe the token editor and its commands as
they were built. They are history now; the section "Reversal, 2026-11-30" at
the end of this plan records what replaced them, the commands that were
removed and the `jsonedit` planners that lost their last caller. The CSV half
is unaffected.

All seven slices are in `main`. The modules are `src/csvedit.*` (`f53a5b2`)
and `src/jsonedit.*` (`d0f7f1d`), the controller bodies are
`InsertTableCellText`, `DeleteTableCellText`, `InsertJsonValueText`,
`DeleteJsonValueText`, `AddJsonMember`, `RemoveJsonMember`, `AddJsonElement`,
`RemoveJsonElement`, `BeginJsonRename` and `CanSave`
(`src/documentcontroller.*`), and the one input route is
`DocumentController::RouteForTextInput` (`src/documentcontroller.cpp:957`),
which returns `kSource`, `kCell`, `kJsonValue` or `kMarkdown` from the document
kind and the view alone. Structure landed in `4d7ef3b`, `95e4989` and
`d8bf166` (records, columns, cell selections), members and elements in
`1175a49`, bare keys in `05e3202`. The source view is a byte editor on the same
model on both ports (`f674532`, `src/app.cpp`, `src/macos/app_mac.cpp`). Tests:
`tests/csvedit_test.cpp`, `tests/jsonedit_test.cpp` and
`tests/source_view_typing_test.cpp` on both targets, with the UTF-8 refusal in
`tests/csvedit_test.cpp:588` and the command matrix in
`tests/commandstate_test.cpp:134`. Slice 7's QA states are `csv-edit` and
`json-edit`, photographed and counted in both smoke walks (`8835c5d`,
`67179c9`), and `references/csv-view.md` and `references/json-view.md` now
describe the editable stance.

*Earlier status, as recorded then: the status table and the slice notes below
are kept unchanged.*

**Status in this plan**

| Area | Status |
|------|--------|
| 1. What editable means, CSV and JSON | decided here |
| 2. Ranges, truth and undo | decided here |
| 3. Truth and safety | decided here, D3 and D4 taken as recommended |
| 4. Interaction and command state | decided here |
| 5. Slices 1 to 7 | slices 1 to 6, the safety half of 7 and the two QA states landed |
| 6. Risks and standing decisions | D1 to D5 decided and built, D6, D7, D9 decided by the owner on 2026-11-29, D8 shipped as recommended, D10 decided by the owner |
| 7. Test plan | filled in per landed slice |

Slice 1 landed in `f53a5b2`: a .csv cell takes a typed character and a
backspace, end to end. The module is `src/csvedit.*`, the controller bodies are
`InsertTableCellText` and `DeleteTableCellText`, and the wire names are
`csvedit::Insert`, `DeleteBefore`, `DeleteAfter` and `QuoteField`.

Slice 2 landed in `d0f7f1d`: a .json scalar takes a typed character and a
backspace in the value token the caret is in, a string, a number, a literal and
a null alike, and the save writes the pretty body after an edit while an
invalid document is refused with the parser's error. The module is
`src/jsonedit.*`, the controller bodies are `InsertJsonValueText`,
`DeleteJsonValueText` and `CanSave`.

Slice 3 landed in `4d7ef3b`: a table document in edit mode adds an empty record
above or below the caret's record and removes the caret's record, each as one
splice and one undo entry against the file's own bytes. The record spans are
`csv::Table::records`, the bodies are `csvedit::InsertRecord` and
`csvedit::RemoveRecord`, and the commands are `CsvAddRow`, `CsvAddRowAbove` and
`CsvRemoveRow`.

Slice 6 landed in `1175a49`: a JSON member or element is added to or removed
from the container the caret is in, and a key is renamed, each as one splice,
one undo entry, and the fold paths an edit orphans are pruned. The module is
`src/jsonedit.*`, the controller bodies are `AddJsonMember`,
`RemoveJsonMember`, `AddJsonElement`, `RemoveJsonElement` and
`BeginJsonRename`, and the commands are `JsonAddMember`, `JsonRemoveMember`,
`JsonAddElement`, `JsonRemoveElement` and `JsonRenameKey`.

Slice 6b landed in `05e3202`, on the owner's instruction after seeing slice 6:
a bare, unquoted object key is accepted (decision D10), and a key edit is
pinned as a first class edit under the scalar rules, duplicate-name renames
included.

The safety half of slice 7 landed with it: entering edit mode on a table
clears its column filters (D5), a table whose bytes are not valid UTF-8 is
refused at the save with its reason, and `references/csv-view.md` and
`references/json-view.md` describe the editable documents. The two QA capture
states (`csv-edit`, `json-edit`) landed after it, with the counts their smoke
scripts assert; see section 7.2.

**The owner did not answer D1 to D5, so each is decided as the plan's own
recommendation.** The recommendations this plan makes are the standing answer
to each of those five questions; §6.3 records that, question by question. **The
owner answered D6, D7 and D9 on 2026-11-29, and those three are decisions, not
options:** the source view is editable on both platforms (D6), Return in a CSV
cell is refused (D7), and a new JSON member goes after the last one (D9). §6.3
carries the owner's wording beside each answer. D8's recommended answer (no
record from a stray Tab) shipped in slice 3.

---

## 0. What exists today, and what it costs us

The parts this plan must reuse rather than replace:

- **CSV reading.** `csv::Parse` (`src/csv.cpp`) is a quote-aware RFC 4180
  reader with delimiter sniffing (`csv::SniffDelimiter`), a BOM skip, and caps
  (`kMaxRows` 20000, `kMaxColumns` 64, `kMaxCellBytes` 1 MiB). It records, per
  cell, `csv::CellSource{start, end, mapFirst, mapCount}` and a per byte end map
  in `Table::gapEnds` for the rare cell whose drawn text is not one contiguous
  run. Rows are padded to the widest row.
- **CSV to document.** `csvdoc::BuildDocument` parses, applies
  `csvfilter::VisibleRows`, and emits one `BlockKind::Table` node whose cells
  carry `srcOffset`, `srcEnd` and, when the text has gaps, a `u16ToSrc` /
  `u16ToSrcEnd` map. The notice paragraphs carry `srcLength == 0` on purpose, so
  a caret can never land in them.
- **JSON reading.** `json::Parse` is strict RFC 8259 with `kMaxDepth` 64 and
  `kMaxBytes` 8 MiB, and keeps a number's literal digits. `json::PrettyPrint`
  is the viewer's own shape: two spaces, one value per line. `json::Compact` is
  the minimal form the save path uses today.
- **JSON to document.** `documentfile::DecodeFileText` pretty prints a .json
  file and wraps it in a synthetic ` ```json ` fence (`FileFormat::jsonWrapped`).
  `jsontree::Scan` walks that pretty body and records one `Row` per value with
  its path (JSON Pointer, `"/key"` and `"[n]"`), its byte range and its parent.
  `jsondoc::BuildDocument` turns the visible rows (fold state applied) into
  `BlockKind::JsonRow` nodes with one `JsonSpan` per token. `Scan` requires the
  pretty shape: one value per line, no line with two openers.
- **Editing machinery.** `DocumentController` owns the buffer, the selection,
  `EditController`, `UndoStack` and the parsed document; `SpliceWithUndo`
  records one undo entry for a byte splice; `EditController::RecordAndApply`
  collapses the selection to the end of the inserted bytes. The table cell
  addressing already exists and is kind agnostic: `TableCellAtOffset`,
  `MoveTableCell` and `TableCellRef` walk `TableCell::srcOffset` / `srcEnd`, so
  they work on a CSV node.
- **The gates.** `commands::Enabled` (`src/commandstate.cpp`, the
  `if (ctx.tableDocument || ctx.jsonDocument)` block) refuses every requirement
  carrying `needsEditing`, `needsMarkdown` or `needsWritable`, so `EditToggle`
  (kWritable), `Save` (kEditing), `Undo`, `Redo` and `Paste` are all greyed in
  a CSV or a .json. `AppWindow::LoadDocumentText` (`src/app.cpp:2769`) also
  forces the mode off when a table document is loaded.
- **The typing path.** `AppWindow::OnChar` and `App::InsertText` splice
  `EscapeForInsert(...)` into the buffer. That filter escapes Markdown
  metacharacters, and inside a table cell it escapes `|`, which on a CSV is
  wrong twice: a backslash is data, and the escape is not a CSV rule.
- **The save path.** `DocumentController::BytesForSaving` is
  `EncodeFileText(buffer, fileFormat)`: it strips the synthetic fence, compacts
  a wrapped .json when it still parses, re-adds a BOM if the file had one, and
  converts lone LF to CRLF when the loaded text held CRLF. For a CSV it
  currently returns the buffer bytes with BOM and line ends restored, which is
  already the whole save.

The consequence: for CSV, half the chain already works and only the edit
primitive and the gates are missing. For JSON, the buffer is already the pretty
text the tree is scanned from, so an in place scalar edit is a text edit with a
validation step; the expensive case is structural, where the plan has to decide
between a tree that serialises back and text that is planned.

---

## 1. What "editable" means, format by format

### 1.1 CSV: the buffer is the file, a cell is a field

**Decision:** a CSV edit rewrites the bytes of the field it lands in, inside the
file's own text, and nothing else. The table view is not a spreadsheet model; it
is a table drawn from the file's bytes, and an edit is a change to those bytes.

That has to be said precisely, because "editable CSV" can mean three different
products:

1. A spreadsheet (cells are values, the file is an export).
2. A text editor with a grid (cells are byte ranges, the file is the truth).
3. A read-only viewer with an "open in a spreadsheet" hand-off.

This plan builds (2). It is the only one that keeps the two properties the
codebase already paid for: copy and find work on the file's bytes, and a save
writes the file back without a conversion step. (3) already exists in another
form (§3.4, the JSON Editor Online hand-off) and adding a second one for CSV
would be a feature with no shared code.

**The operations, and what each one is in bytes**

| Operation | Bytes it rewrites |
|-----------|-------------------|
| Edit a cell value | That field's span: its quotes included. Ordinary typing inside a quoted field is a plain insertion at the caret; anything that needs quoting rewrites the whole field (§1.2). |
| Rename a header | Nothing special: row 0 is a row of cells. The filter menu reads the header text through `csvdoc::ColumnValues`, so the menu follows the edit on the next parse. |
| Add a row | Insert one record's text at the byte offset just past the last row's line end, with the file's delimiter and line ending. |
| Remove a row | Delete the record's bytes from its first byte through its line ending, including any newline inside a quoted field, so the record leaves no empty line. |
| Add a column | Rewrite every record: insert one delimiter plus an empty field at the end of the record's last field, before the line ending, on every line. |
| Remove a column | Rewrite every record: delete the field and one adjacent delimiter. The header row's field goes with it, which is what the reader means. |
| Multi cell selection, cut and paste | One splice per contiguous run of bytes, in one undo entry. Pasted text is quoted per field and split on line breaks into records. |

Every one of those is a text operation on records, which is why the plan never
needs a grid model: the record boundaries are recoverable from the file with the
reader that is already there.

**The save policy, stated as rules**

- **The delimiter is the file's own.** It is sniffed once, at load, by
  `csv::SniffDelimiter` (or forced to tab for .tsv and .tab by
  `csvdoc::DelimiterHintForPath`). It is then stored, not re-sniffed on every
  parse. Re-sniffing an edited file can flip the answer: adding one comma to a
  semicolon file can make the comma the more consistent delimiter, and the whole
  table would re-split under the reader's hands. The stored value is
  `FileFormat::tableDelimiter`, set in `DocumentController::LoadFile` from a
  parse of the text, and handed to `csv::Parse` as the hint on every later
  parse.
- **The line ending is the file's own.** Nothing in the edit path writes a line
  end except a row insertion, and that one copies the ending of the record it
  follows. The save then runs `EncodeFileText`, which re-applies CRLF when the
  loaded text held CRLF and leaves LF alone.
- **The quoting rule is the field's own.** A field the file quoted stays
  quoted, even when its new text no longer needs quotes. A field the file left
  bare stays bare until its text needs quotes. That is the rule every text
  based CSV tool follows, and it keeps untouched fields byte identical.
- **A save rewrites the whole file from the buffer, and the buffer differs only
  where an edit spliced.** There is no "patch the file on disk" path and there
  should not be one: `DoSave` already writes a temp file and renames it, which
  gives atomicity. The honest statement is therefore: the saved bytes equal the
  loaded bytes plus the edited spans, except for one pre-existing behaviour,
  `EncodeFileText`'s line ending pass, which normalises a file with mixed
  endings to CRLF on the first save. That is a change to bytes the user did not
  edit, so it is listed as a standing decision (§6, D2).

**What a cell is not.** A padded cell, one where the record is shorter than the
widest row, has no bytes in the file: `csv::Parse` pads `rows` and `sources`
with default `CellSource{0,0,0,0}` rows, so the cell's range is a zero width
position at offset zero, not a field. Editing it would have to invent a
delimiter and a field. Slice 1 refuses an edit whose caret is not in a field the
reader can point at; "add column" (slice 4) is the operation that makes a
record one field wider at its own end, so a padded cell stays padded until the
record itself is given the field.

### 1.2 CSV: quoting on the way in

**Decision:** typing is a byte insertion at the caret when that keeps the file
valid, and a whole field rewrite when it does not.

The rule, per case:

- **Inside a quoted field:** every typed byte is legal except `"`, because a
  quoted field may hold the delimiter and line breaks. A typed `"` becomes two
  bytes, `""`, at the caret, which is a positional insertion and keeps undo
  coalescing. The field stays quoted.
- **Inside a bare field:** a byte that is neither the delimiter, `"`, CR nor LF
  is a positional insertion. A byte that is one of those forces the whole field
  to be rewritten: the field's text, with the typed byte in it, is re-quoted
  (`"` doubled, wrapped in quotes), and the splice replaces the field's span.
- **A field whose text starts or ends with a space** is left as the file wrote
  it. The reader keeps spaces (`csv::Reader` appends every byte between
  delimiters), so quoting is not needed for round trip fidelity, and adding
  quotes would rewrite bytes nobody edited.

The consequence the owner must accept: a whole field rewrite is not contiguous
with the previous keystroke, so `UndoStack::ShouldCoalesce` does not merge it
(a whole field rewrite of a different length is not `prev.offset +
prev.inserted.size() == next.offset`). Typing a comma into a bare field
therefore costs one extra undo step, and the next ordinary character starts a
new run. That is acceptable and recorded, rather than patched by special casing
the undo stack for a rare keystroke.

The quote function is one shared function, `csvedit::QuoteField(text,
delimiter)`, used by typing, by paste, by column insertion and by the "add
column" rewrite, so there is one answer to what a field's bytes should be.

### 1.3 JSON: a textual buffer with a structural planner

**Decision:** the JSON model stays textual. The buffer holds the pretty body the
viewer already keeps inside the synthetic ` ```json ` fence. A scalar edit
replaces the bytes of one token. A structural edit is planned as text splices
into the pretty body, then applied, then the tree is rebuilt from the buffer.
There is no in-memory tree that serialises back on save.

The argument, because this is the choice that decides the whole JSON half:

1. **The buffer is already the document.** `jsontree::FenceBody` finds the body,
   `jsontree::Scan` walks the pretty text, `DocumentController::JsonEditorPayload`
   copies the pretty body, and `EncodeFileText` unwraps the fence on save. A
   tree model would add a fourth representation and the three existing readers
   would each have to be told which one is current.
2. **A tree that serialises back loses the file.** `json::Value` keeps a
   number's literal digits and a string's decoded text, which is deliberate, but
   it does not keep whitespace, the spelling of escapes (`\/`, `\u00e9`), or
   duplicate keys. `json::PrettyPrint` would rewrite every line of a file the
   user edited one value in, and `json::Compact` (what the save path does today)
   would rewrite the file into one line. Both are changes to bytes nobody
   edited, in a format where the reader may well care about the shape.
3. **The tree is a view of the text, not a peer of it.** `jsontree::Scan`
   already rebuilds every `Row` after every parse, and `jsontree::ViewState`
   stores fold state by JSON Pointer path, not by row index, precisely so a
   rebuild keeps the folds. A structural edit that emits text is therefore no
   new invalidation problem: the same rebuild handles it.
4. **Validation is already the honest gate.** `json::Parse` is strict, and the
   viewer already falls back to drawing the raw fence when a body does not
   parse (`documentparse.cpp`). An edit that breaks the JSON is visible as the
   tree disappearing, and the save gate (§3.1) refuses it. A structural model
   would have to grow its own validity notion, and the file could still be
   invalid on disk because the user asked for the bytes.

The price, stated plainly: a structural edit needs a planner that knows the
pretty shape (where the comma goes, what the indent is, whether the container is
empty, so `{}` or `[]` on one line). That planner is a function from (tree,
path, operation) to a list of splices, and it is testable without a window. It
is smaller than a second writer of JSON.

**The operations**

| Operation | Splice |
|-----------|--------|
| Edit a scalar in place | Replace the value token's byte span with the new token text, escaped per kind: a string keeps its quotes and its escapes (a typed `"` becomes `\"`), a number and a literal are validated as typed and the edit is refused if the token is not a complete number or literal. |
| Rename a key | Replace the Key token's span (quotes included) with the new key text, escaped. The row path changes, so the fold state entry under the old path is dropped and the new one starts open. |
| Add a member | Insert `,\n<indent>"key": <value>` after the last member's line end inside the object, or `\n<indent>"key": <value>\n<outer indent>` when the object was empty on one line. |
| Remove a member or element | Delete from the token before it (the comma) through the value's line end, or from the value through the following comma, chosen so the remaining commas stay correct, including the last-member and only-member cases. |
| Add an element | The array twin of add a member, with a value of the kind the user picks (string, number, object, array, true, false, null). |

A scalar edit is the whole chain in miniature: buffer splice, reparse, tree
rebuild, save validation. That is why slice 2 is the JSON vertical.

---

## 2. The model question: ranges, truth, undo

### 2.1 What the ranges are

Today `csv::CellSource` and `jsontree::Row` offsets point into the buffer's
bytes. They are **generated per parse** and never carried across a parse: there
is no code that shifts a `srcOffset` when text changes, and there should not be.
The buffer is the only state that survives a change, and it is the only state
that may.

### 2.2 How an edit invalidates them

**CSV.** Any edit changes at least one field's length, and every later field's
bytes move. `Table::gapEnds` and `TableCell::u16ToSrc` are indexed by drawn byte,
so a single byte inserted in a cell makes every entry after it wrong, in that
cell and in the map's global array. An incremental update would have to shift
every `CellSource` after the edit offset, every `gapEnds` entry, and every
`u16ToSrc` entry of the edited cell, and then re-decide the caps, the padding
and the header guess. That is the parser again, written worse.

So: **an edit discards the Document and the next parse rebuilds it.** That is
not new work. `ReparseDocument` already refuses its incremental path for a CSV
or a .json and calls `ParseDocument` from an empty `Document`
(`src/documentparse.cpp`), because the table and the tree are generated as a
whole. What the plan adds is the rule that stays true after an edit: the
`Document` is never patched, only replaced.

The visible cost is a full parse per keystroke. It is bounded by the caps
(20000 rows, 64 columns), it is what a filter change already does, and it is the
same order as the layout the port runs afterwards. A 20k row file is the worst
case, not the common one. If it ever hurts, the fix is a bounded re-parse of the
records around the edit, and that is a later change with its own proof, not a
reason to keep stale offsets now.

**JSON.** `jsontree::Scan` rebuilds every row and every token from the body on
each parse. A scalar edit inside one line keeps the pretty shape, so `Scan`
keeps succeeding and the rows are rebuilt with the new ranges. A structural
edit that inserts a line keeps the shape too, by construction of the planner
(§1.3). An edit that breaks the shape (the reader adds a line break inside a
value, or breaks the JSON) makes `Scan` fail, `jsondoc::BuildDocument` return
false, and `ParseDocument` fall back to the Markdown parse, which draws the raw
fence. That fallback is the honest visible state and is kept (§3.1).

Fold state: `jsontree::ViewState` keys are paths, so a scalar edit keeps every
fold. A structural edit can make a path disappear (deleting a member). The rule:
`jsondoc::BuildDocument` prunes `collapsed` entries whose path is no longer in
the tree (one walk, already there), and a rename seeds the new path as open. The
alternative, leaving dead paths in the set, would reopen a container the reader
had closed if a later edit recreated the same path, which is a surprise with no
upside.

### 2.3 What the single source of truth becomes

It does not change, and that is the point. Before the first edit the truth is
the buffer decoded from the file (`DecodeFileText`, which strips a BOM, keeps
line ends, and wraps .mmd/.svg/.json). After the first edit the truth is the
same buffer. The disk is updated only by `BytesForSaving`. The `Document`, the
layout, the display list and every pixel are derived.

`FileFormat` is the one piece of load time state that must survive, because it
is what makes the buffer recognisable as a file again: `hasBom`, `crlf`,
`isTable`, `isJson`, `jsonWrapped`, and the new `tableDelimiter`. All of it is
set in `LoadFile` and never mutated by an edit.

### 2.4 Undo across a structural edit

`UndoStack` entries are byte splices plus the selection before and after
(`UndoEntry{offset, removed, inserted, selBefore, selAfter, type}`). A structural
edit is planned as splices, applied as splices, and recorded as splices. Undo
therefore restores bytes and the caret, and the next parse rebuilds the rows.
Undo never needs to know a row index, a column index or a member name, which is
the second reason the textual model is the cheap one.

For a structural edit that touches n records (add a column rewrites every row),
the plan requires one undo entry, not n: the edit is applied as one splice over
the whole table span when the rewrite is contiguous, and as a sequence of
splices coalesced into one entry when it is not. The mechanism exists:
`DocumentController::RewriteTableSpan` (`src/documentcontroller.h`) already
splices a rewritten table span with a caret and one undo entry, and
`SpliceWithUndo` is the one entry shape the shells and the controller share.

The caret after an undo is `selBefore`, which is where the reader was, and that
is what makes undoing a removed row land the caret back in the row that
reappeared.

---

## 3. Truth and safety

### 3.1 JSON: when a save is refused

**Decision:** a .json save is refused while the fence body does not parse, and
the refusal names the parser's own error.

The check is one call,
`json::Parse(UnwrapLangFence("json", buffer_.Text()))`, run by a new
`DocumentController::CanSave(std::string* reason)`. When `ParseResult::ok` is
false, `reason` is `ParseResult::error`, which already reads
"unexpected token at line 4, column 12". `AppWindow::Save` and `App::SaveFile`
ask it before writing; a refusal returns false, so the existing
`PromptSaveDiscardCancel` path ("Save failed or cancelled, don't close") keeps
the window open and the edit intact.

What the user sees, in the order it happens:

1. The moment the buffer stops parsing, the page changes: `Scan` fails,
   `jsondoc::BuildDocument` returns false, `ParseDocument` falls back to
   `ParseMarkdown`, and the reader sees the raw fence instead of the tree. That
   already happens today for a malformed file and is kept: it is the only
   honest drawing of bytes that are not JSON.
2. On save, a dialog carries the parse error. That dialog is native (a
   `MessageBoxW` on Windows, an `NSAlert` on macOS), because the reason is text
   the shared code produces and the presentation is chrome.

Owner decision D4 covers the case where the owner would rather save anyway (a
deliberately half written file). This plan recommends refusing, because the
product's promise is that MarkDownIt does not corrupt a .json, and the editor
can be left in a state where the only way to keep the work is to fix the JSON
or copy the text out.

The same refusal covers the second malformed case, a body that parses but is
not the pretty shape (one line with two values). `Scan` fails there too, the
page shows the fence, and `CanSave` should refuse as well, because a save would
rewrite the file's shape through `Compact`. The check is therefore
`json::Parse` for validity plus `jsontree::Scan` for the shape the view can draw.

**As built (slice 2):** only the parse is a refusal. Decision D3 stopped the
compact rewrite after an edit, which was the whole reason the shape mattered, so
a body that parses is saved as the reader's bytes whether or not the tree can
lay it out; see the slice 2 note.

### 3.2 CSV: the awkward files

- **A ragged file.** `csv::Parse` pads every row to the widest and counts
  `sourceRows` separately. Reading is unchanged. Editing a padded cell is
  refused with a reason ("this row has fewer fields than the table; add a column
  first"), and editing a real cell in a ragged row is allowed, because its bytes
  exist. No edit may pad the file: a save must not add delimiters to short
  records.
- **A BOM.** `DecodeFileText` strips it from the buffer and `FileFormat::hasBom`
  remembers it; `EncodeFileText` writes it back. An edit never sees the BOM, so
  no edit can drop it. (The reader's own BOM skip in `csv::Parse` stays as a
  second line of defence for a buffer that arrives with one.)
- **A non UTF-8 file.** UTF-16 and UTF-32 are already refused for reading
  (`Table::unsupportedEncoding` and a notice). A single byte encoding such as
  Latin-1 is not detected; it loads as mojibake, because `ToUtf32` substitutes
  U+FFFD per bad byte. Editing that file would splice UTF-8 bytes into a Latin-1
  file, which is silent corruption of every other byte's meaning. **Decision:**
  editing a CSV whose buffer is not valid UTF-8 is refused, with the notice
  naming the reason. The check is a new `textenc::IsUtf8`, run once at load (and
  again when a load time cache is invalidated), not per keystroke. Reading the
  file as it is today still works.
- **A delimiter that changes meaning.** The delimiter is fixed at load (§1.1),
  so no edit can re-split the table. A typed delimiter inside a bare field
  quotes that field; inside a quoted field it is data and nothing happens.
  The one case that cannot be fixed by quoting is a typed delimiter in a
  field the reader is editing while the table's own delimiter is not what the
  file used, which cannot happen once the delimiter is stored.
- **The last line has no newline.** A record can end at EOF with no line end.
  A row insertion after it must insert its own leading line end and not assume
  a trailing one; a save must not append a newline the file did not have.

### 3.3 Both: dirty state, recent files, save as, close

- **Dirty.** `TextBuffer::Splice` sets the buffer dirty flag, the shell's
  `OnBufferChanged` calls `MarkDirty`, and `ClearDirty` runs after a successful
  save. A CSV edit sets it on the first keystroke, which is new only because the
  mode was unreachable before. `Save` is currently greyed for a table document,
  so no CSV could ever be dirty; after slice 1 it can be, and the title bar
  marker and the close prompt become truthful.
- **Recent files.** Unchanged. A saved CSV stays in the list; a table document
  saved under a new name is added by the existing path.
- **Save As.** The file format is the load time format, by design: a .csv saved
  as `notes.txt` is still written as CSV bytes, and on reload `notes.txt` is not
  a table because `csvdoc::IsCsvPath` says so. That is the existing behaviour for
  every kind and it is not changed here. It is worth naming because a reader who
  hits it will report it as a bug.
- **Close with unsaved edits.** `OnClose` already asks
  `PromptSaveDiscardCancel` when `dirty_` is set and calls `Save`. Once Save
  works for a table document this becomes correct for CSV; for JSON it gains
  the refusal of §3.1, which means "no" leaves the window open.
- **The file watcher.** A change on disk while a CSV or JSON has unsaved edits
  goes through `filewatch_model.h`'s policy unchanged. The plan adds one row to
  that policy's tests: an unsaved cell edit and a disk change must produce the
  same choice as an unsaved markdown edit (ask, do not silently reload).
- **Filters and folds while editing.** See D5. The recommended rule: entering
  edit mode in a table document clears the column filters, with the same
  sentence the filter notice already uses ("Showing all rows"). A filter chooses
  which rows exist in the document; an edit chooses bytes in the file; an
  edited cell that no longer matches its own filter would vanish under the
  caret mid keystroke. Folds are view state only and may stay: a folded JSON
  subtree is not edited because it is not drawn.

---

## 4. Interaction

### 4.1 CSV: entering and leaving

- **Enter.** The Edit toggle (ribbon, `Ctrl+E`, mac toolbar and menu) now acts
  on a table document. `SetEdit(true)` gives the reader a caret, as it does in
  markdown. Clicking a cell in edit mode places the caret in that cell's text,
  through the existing table hit test (`LayoutCache::PointToOffsetAtOrAfterBlock`
  lands on the cell's `srcOffset` range).
- **Leave.** The same toggle. The caret disappears, the selection stays, the
  table is unchanged. There is no per cell edit session, no commit on blur and no
  modal field: every keystroke is already in the buffer.
- **Caret behaviour in a cell.** Left and right step by grapheme inside the
  cell's text and stop at its edges: a step that would leave the cell snaps to
  the cell's first or last position instead of walking into the delimiter or the
  quotes. Up and down follow display lines as they do in prose, so a wrapped
  cell steps within itself. A selection is confined to one cell in slice 1;
  dragging across cells is allowed to select, but a delete or a cut over it is
  refused until slice 5.
- **Tab and Shift+Tab.** `MoveTableCell` is generic over cell source ranges, so
  Tab already lands on the next cell's content start and Shift+Tab on the
  previous cell's content end, wrapping to the next row's first cell because the
  cells are one flat sequence. Two changes: the "Tab from the last cell appends
  a blank row" branch (`AppWindow::HandleKeyDown`, `case VK_TAB`) must not run
  for a table document (it writes a Markdown row), and the caret after a tab
  move must break undo coalescing, which the same branch already does.
- **Enter.** Refused in a table document, and that is decision D7, taken by the
  owner on 2026-11-29: "Return in a CSV cell is REFUSED. Keep today's behaviour
  and make sure a test says so, including the multi line quoted cell, which
  stays readable but not typable." So a quoted field holding a line break is
  read as one cell and reads correctly, and there is no key that adds one:
  `DocumentController::InsertReturn` (`src/documentcontroller.cpp`) answers
  false for a table record outside the source view, and
  `CsvEdit.ReturnIsRefusedInACellAndAQuotedBreakStaysReadable` pins it on both
  runners. `InsertParagraphBreak` would apply Markdown paragraph rules to a CSV
  record and is never reached for one. D12 closes the rest of the question on
  2026-11-29: there is no Ctrl+Enter and no cell editor either, so paste and
  the source view are the only two ways a line break reaches a cell.
- **Typing.** A typed character goes through a new shared body, not through
  `EscapeForInsert`: the shell asks the controller
  (`InsertTableCellText`), which plans the splice with `csvedit` and records it.
  A caret that is not inside a field's text (between the quotes and a delimiter,
  in a padded cell, in the notice) refuses the keystroke rather than writing
  something the reader cannot see.
- **Backspace and Delete.** Route through `DeleteTableCellText(forward)`, which
  is cell bounded, removes a doubled quote as the two bytes it is, and refuses at
  the cell's content edges. The existing `DeleteBackwardInCell` /
  `DeleteForwardInCell` are Markdown cell rules (they reason about pipes and
  padding); they stay for Markdown tables and are not reused here.

### 4.2 JSON: entering and leaving

> **Superseded 2026-11-30.** The token caret described below was removed from
> the product: a .json is edited in the source view, and the rendered tree is
> read only. The text is kept as the record of what was built and tested, not
> as today's behavior. See "Reversal, 2026-11-30".

- **Enter (as built).** The same toggle, enabled for a .json document. A click
  placed the caret in the row under the pointer; the row was a
  `BlockKind::JsonRow` and carried a source map (`AppendJsonRowMapping` in
  `src/layout/selection_rects.h`), so a caret inside a value token was a
  buffer offset.
- **Leave (as built).** The same toggle. Folding worked in either mode and is
  not an edit.
- **Caret behaviour in a row (as built).** Left and right stepped inside the
  row's drawn text and stopped at its edges; up and down moved between rows.
- **Typing (as built).** `InsertJsonValueText` planned the token edit.
- **Tab and Shift+Tab (as built).** Moved to the next or previous row's start
  in a .json document.

### 4.3 The command state: the fields and the rows

> **Superseded in part, 2026-11-30.** The `jsonEditing`/`jsonValueCaret` fields
> and the three JSON requirement flags left with the JSON commands. The CSV
> half below is current.

`commands::Context` gains four fields. They are facts, filled by
`commands::FromDocument`, not by the shells:

| Field | Meaning |
|-------|---------|
| `bool tableEditing` | The document is a table and the controller is in edit mode. |
| `bool cellCaret` | The caret sits inside one field's text of that table (not the padding, not a delimiter, not a notice). |
| `bool jsonEditing` | The document is a .json and the controller is in edit mode. |
| `bool jsonValueCaret` | The caret sits inside one scalar token of one JSON row. |

`commands::Requirements` gains three flags, so a command says what it needs
instead of a shell deciding by file kind:

| Flag | Meaning |
|------|---------|
| `needsCellText` | Acts on one CSV field: needs `tableEditing && cellCaret`. |
| `needsJsonValue` | Acts on one JSON scalar: needs `jsonEditing && jsonValueCaret`. |
| `needsStructure` | Changes records, columns, members or elements: needs `tableEditing` or `jsonEditing` and the kind's own structural command. |

`commands::Enabled` then reads: a table document refuses `needsMarkdown` and
the Markdown table commands (`TableNeed`), allows `needsEditing` and
`needsWritable` only for the commands in the kind's allowlist, and defers the
rest to the three new flags. The allowlist is a named function, not an inline
`switch`, so `tests/commandstate_test.cpp` can assert it row by row:

```cpp
bool CellDocumentCommand(CommandId id);   // EditToggle, Save, Undo, Redo
```

Slice 1 turns on exactly four commands in a CSV: `EditToggle`, `Save`, `Undo`,
`Redo`. Everything else keeps its current answer, which is what makes the slice
provable: one new positive per command and no other change to the table.

**Commands, now and later**

| Command | CSV today | CSV after slice 1 | JSON after slice 2 |
|---------|-----------|-------------------|--------------------|
| Edit toggle | off | **on** | **on** |
| Save, Save As | Save off | **on** | **on** (with the refusal of 3.1) |
| Undo, Redo | off | **on** (history exists) | **on** |
| Copy | on (needs a selection) | on | on |
| Cut, Paste | off | off, until slice 5 | off, until slice 5 |
| Bold, Italic, headings, lists, quote | off (needsMarkdown) | off | off |
| Insert Table, Add Row, Add Column, Remove Row/Column | off | off, until slices 3 and 4 (new ids) | n/a |
| Find, Find Next, Mark, Zoom, Print, Source View | on | on | on |
| Replace | off | off (a sweep across records is slice 5) | off (a sweep across tokens is slice 5) |
| Outline | off (no headings) | off | off |
| JSON Editor Online | off (not a CSV) | off | on (unchanged) |

The CSV structural commands are **new ids** (`CsvAddRow`, `CsvRemoveRow`,
`CsvAddColumn`, `CsvRemoveColumn`, `CsvAddRowAbove`) rather than a reuse of
`AddRow` and its siblings, because the Markdown bodies rewrite pipes and rules
and a CSV row is a record: two operations with one name would be the drift this
codebase exists to avoid. Each new command carries the full checklist from
AGENTS.md (a `commands.h` row, a ribbon command number, a mac selector, a
`references/platform-parity.md` row and a `requirements` row) and its own test.

The JSON structural commands (`JsonAddMember`, `JsonRemoveMember`,
`JsonAddElement`, `JsonRemoveElement`, `JsonRenameKey`) are new for the same
reason.

### 4.4 The source mode escape hatch

**Decision:** both views keep an editable source mode, and it is where the
reader goes when the grid or the tree cannot express what they need.

- Windows already has one (`Context::sourceView`, `source_view_` in the shell),
  and it draws the buffer's own bytes. In edit mode it accepts plain text
  keystrokes without quoting, which is exactly right for a file repair: the
  reader sees the delimiters and the braces and edits bytes.
- The CSV typing path therefore checks `!source_view_` before it routes a
  keystroke to `InsertTableCellText`; in the source view the caret is a raw
  buffer offset and the plain path applies. A repaired file is re-parsed when
  the view is left.
- **D6, decided by the owner on 2026-11-29: the source view must be editable on
  both platforms, and it is.** "The mac has no editable source view today, so
  this is a real new feature on mac, not a parity tweak: the same shared editing
  model, one implementation, both shells." Built as one route and two bodies in
  the controller: `DocumentController::RouteForTextInput` answers what a
  keystroke does (a CSV field, a JSON scalar, the source view's bytes, or the
  shell's markdown body), and `InsertSourceText` / `DeleteSourceText` /
  `InsertReturn` are the byte bodies the source view runs. Both shells ask the
  route, so the mac source view types, deletes and takes Return as bytes,
  exactly as the Windows one does, and there is no standing difference for the
  source view. Paste was already one shared body on both ports (a table's paste
  is records through `PasteCsvText`), so it is unchanged.

---

## 5. Slices

Each slice is one commit, one green CI run on both runners, and one proof named
below. The order is deliberate: slices 1 and 2 prove the whole chain (gate,
caret, splice, undo, reparse, save) on the cheapest operation each format has,
before any structural work leans on it.

### Slice 1. A CSV cell takes a typed character and a backspace, end to end

**Landed in `f53a5b2`.** The vertical. It proves: the mode gate, the caret in a
cell, the splice with quoting, the undo entry, the reparse, the dirty flag and
the save bytes.

Work:

- `csv::FieldAt(text, delimiter, at, FieldRange*)` in `src/csv.{h,cpp}`: the
  field that holds a buffer offset, with its whole span (quotes included), its
  text span and its quoted flag. Reuses the one `Reader`; `Field` gains
  `fieldStart`, `fieldEnd` and `quoted`, and `Parse` fills them (no existing
  offset changes).
- `src/csvedit.{h,cpp}`: `QuoteField`, `NeedsQuotes`, `Insert`, `DeleteBefore`
  and `DeleteAfter`, each answering one `csvedit::Splice{offset, length, text,
  caret}`. Pure text in, pure splice out, no Document.
- `csv::CellSource::present` and `TableCell::padded`, so a grid position a short
  record has no field for is refused instead of resolving to the neighbouring
  field; `csvdoc::CaretInPaddedCell` is the guard.
- `DocumentController::InsertTableCellText(typed)` and
  `DeleteTableCellText(forward)`: plan, splice, record one undo entry, set the
  selection, notify. Both refuse in read mode and outside a cell.
- `FileFormat::tableDelimiter`, set in `LoadFile`, passed through
  `ParseDocument` to `csv::Parse` as the hint.
- `commands::Enabled`: the CSV allowlist of §4.3, `EditToggle`, `Save`, `Undo`,
  `Redo`.
- `src/app.cpp`: the `OnChar` branch, the two delete branches, the `VK_TAB`
  append-row guard, the `VK_RETURN` refusal, and the removal of the
  "table opens read only" line at `LoadDocumentText`.
- `src/macos/app_mac.cpp`: the same four branches in `InsertText`,
  `DeleteBackward`, `DeleteForward` and the Return path.

Proof:

- `tests/csvedit_test.cpp` (new): quote decisions (bare, quoted, delimiter
  typed, quote typed, empty field, CRLF file, tab file), insert and delete
  cases, and a save round trip through `EncodeFileText` that compares bytes.
- `tests/csv_test.cpp`: `FieldAt` cases, including a field whose text has a
  doubled quote and a record with a padded trailing cell.
- `tests/documentcontroller_transcript_test.cpp`-style controller test (new
  file or a case in `csvedit_test.cpp`): `LoadFile("a,b\n1,2\n")`, `SetEditing`,
  caret after `1`, `InsertTableCellText("23")`, assert the buffer is
  `a,b\n123,2\n`, one undo entry, dirty, `BytesForSaving` equal to the buffer,
  then `Undo` restores `1`.
- `tests/commandstate_test.cpp`: the table document block flips `EditToggle`
  from false to true and gains `Save`, `Undo`, `Redo` positives and a `Bold`,
  `Replace`, `Paste` negative.
- CI: both runners green; the portable suites run on both by construction.

### Slice 2. A JSON scalar takes a typed character and a backspace, end to end

**Landed in `d0f7f1d`.** The JSON vertical, and the save refusal that makes it
honest. It proves: the mode gate, the caret in a value token, the planned
splice per kind, the undo entry and its caret, the reparse, and the save bytes.

What the build settled, in code:

- `jsonedit::Insert` and `DeleteBefore` / `DeleteAfter` plan one splice, and
  every planned splice is checked by parsing the edited body before it is
  handed back, so a keystroke can never write bytes the document cannot read.
  That is why `json_test.cpp` did not gain `ValueTokenAt` and
  `jsonedit_test.cpp` did: the token lookup needs the fence body, which is
  `jsontree`'s, not the tokenizer's.
- A string inserts the escaped form of the typed bytes and keeps the escapes
  the file already wrote. A delete takes one character, an escape sequence
  counts as one, and the quotes, commas and keys are never touched.
- A number and a literal have no valid intermediate spelling, so a typed value
  at the number's first byte retypes the number in one splice, and a literal is
  chosen by its first letter (t, f, n) or by typing the whole word. A number
  cannot be assembled from an empty token: a decimal is retyped as a whole, and
  the plan records that as the price of never writing an unparsable body.
- The save gate is the parser's validity alone. The extra "one value per line"
  refusal the plan sketched in §3.1 was dropped once D3 removed the compact
  rewrite it existed to prevent: a body that parses but is not the pretty shape
  falls back to the raw fence and its bytes are still the reader's.
- Discovered on the way: slice 1 stopped forcing a table document into read
  mode on load, and the `csv-pinned` QA state had relied on that. Its frame was
  photographed in edit mode (the state's own log line said `editing=1`) and the
  capture parity job failed on main. `1061bce` made the state set its own mode,
  as its mac twin already did.

Work as landed:

- `src/jsonedit.{h,cpp}`: `ValueTokenAt(text, bufferOffset, Token*)` (the token
  under the caret, from the tree's own token list), `EditScalar(token, typed,
  caret)` returning a splice and validating the token per kind, and
  `EscapeJsonStringFragment`.
- `DocumentController::CanSave(std::string* reason)` (§3.1), `InsertJsonValueText`,
  `DeleteJsonValueText`.
- The JSON allowlist in `commands::Enabled` (`EditToggle`, `Save`, `Undo`,
  `Redo`), and the `CanSave` call in `AppWindow::Save` and `App::SaveFile`.
- `EncodeFileText`: stop compacting once the buffer has been edited. The compact
  pass exists so an unedited save is byte identical; after an edit the pretty
  body is the user's document, and compacting it would rewrite every line. The
  rule is "compact only when the buffer equals what was loaded", which the
  buffer can answer (`TextBuffer::Dirty` since load, or a load time copy).

Proof:

- `tests/jsonedit_test.cpp` (new): scalar token replacement for a string, a
  number and a literal; refusal of `12a`; escaped `"` inside a string; a caret
  in punctuation refused; a save of a body that parses stays pretty and a body
  that does not is refused with the parser's error text.
- `tests/json_test.cpp`: `ValueTokenAt` over the pretty printer's own output.
- A controller test: load `{"a":1}`, edit the `1` to `2`, assert the buffer,
  the reparsed tree row text, one undo entry, and the saved bytes.
- `tests/commandstate_test.cpp`: the .json block gains the same four positives.
- `tests/documentfile_test.cpp`: the compact-only-when-clean rule.

### Slice 3. CSV rows: add and remove

**Landed in `4d7ef3b`.** It proves: a record added above or below the caret's
record, and a record removed, each as one splice and one undo entry against the
file's own bytes, with the caret where the new or surviving record is.

What the build settled, in code:

- The record spans are data, not a second parser: `csv::Table::records` carries
  each record's first byte, its line ending and the byte past it, which is what
  makes a removal take a quoted field's inner line break with it.
- `csvedit::InsertRecord` and `csvedit::RemoveRecord` are the bodies; an append
  is an insert after the last record, so there is no third function.
- The three commands are new ids with their own selectors, and
  `commands::Requirements::needsCellRecord` is the gate: a table document, in
  edit mode, with the caret in the grid.
- D8 is shipped as recommended: Tab at the last cell stops, and row creation is
  the Add CSV Row command.

Work as landed: `csv::Table::records` (the record spans), `csvedit::InsertRecord`
and `RemoveRecord`; the new `CsvAddRow`, `CsvAddRowAbove`, `CsvRemoveRow`
commands with the full AGENTS.md checklist (a `commands.h` row, a ribbon command
number, a mac selector, a ledger row and a requirements row); the caret after
each operation. The Tab guard was not taught to append: D8 is shipped as its
recommended answer, so a stray Tab still cannot grow a file.

Proof: `tests/csvedit_test.cpp` cases (a file whose last record has no newline,
a file with a quoted field holding a newline, a CRLF file); `csvdocument_test`
that the new record is a row with a real `CellSource`; a table geometry check in
`tests/csvdocument_test.cpp` for the column count; a QA state is not needed
(the pixels are the existing grid, one row longer).

### Slice 4. CSV columns: add and remove

**Landed in `95e4989`.** It proves: one field added to every
record, after or before the caret's column, and one field removed from every
record that has it, each as one splice over the whole table span and one undo
entry, with the caret in the new field or where the removed field stood.

What the build settled, in code:

- `csv::ReadRecords` answers every record with its fields, quotes included.
  The table carries one padded cell per grid position and a padded cell has no
  bytes, so a column rewrite cannot read its field boundaries from it; the new
  reader walks the one existing `Reader` and skips the same leading blank lines
  `Parse` skips, so both agree on row zero.
- `csvedit::AddColumn` and `RemoveColumn` take the caret's column from the
  field the caret is in and rebuild the table's bytes in one pass. A record
  shorter than the grid grows by one field at its own end and loses a field
  only when it has the column, so a ragged file stays ragged and no edit pads a
  short record with a delimiter.
- Removing the only column is refused, and so is removing column 0 when the
  first record has one field: that line would go blank, and a blank first line
  is not a record, so the file would lose a row rather than a field.
- The three commands are new ids with their own selectors; `needsCellRecord`
  is the gate and `CsvStructureCommand` names the six writing commands a table
  document allows.

Work as landed: `csv::Record` and `csv::ReadRecords`; `csvedit::AddColumn` and
`RemoveColumn`; `DocumentController::AddCsvColumn` and `RemoveCsvColumn` over
`RewriteTableSpan`; the `CsvAddColumn`, `CsvAddColumnLeft` and
`CsvRemoveColumn` commands with the full AGENTS.md checklist (a `commands.h`
row, a ribbon command number 10233 to 10235, a mac selector, a ledger row and
a requirements row).

Proof: `tests/csvedit_test.cpp` cases for the caret's column, both sides, a
ragged file both ways, and the refusals, plus a controller case that undoes a
column in one step; `tests/csvdocument_test.cpp` that the column count and the
aligns array follow the edit; `tests/commandstate_test.cpp` that the three
commands are live only in a table document in edit mode with a caret in the
grid, and that the markdown column commands stay down there.

### Slice 5. CSV selection, cut, paste, Tab wrap and a multi line cell

**Landed in part in the commit that adds it,** and the rest is held by an open
question. What landed: a selection inside one field is deleted and cut as one
splice, and a pasted block becomes one record per line.

What the build settled, in code:

- `csvedit::DeleteRange` deletes bytes inside one field only. A selection that
  crosses a delimiter is refused, and so is one that splits a doubled quote,
  because a cut through the two source bytes of a drawn quote would leave a
  quote nobody typed.
- `csvedit::PasteLines` reads the clipboard's line ends and writes the file's
  own. The first line replaces the field the caret is in, each later line is a
  record below the caret's record with the text in the same column and the rest
  of the grid empty, and every field goes through `QuoteField`. It is one
  splice over the caret's field through its line ending, so one undo step takes
  the paste back.
- A pasted line is one field, not a row split on the delimiter: pasting `a,b`
  into a cell gives the cell the text `a,b`, quoted, and the table's width never
  changes under a paste. Splitting a pasted block into columns is a separate
  decision with its own rules for a ragged target, and no slice names it.
- `DocumentController::DeleteCsvSelection` and `PasteCsvText` are the bodies;
  `DeleteTableCellText` hands a selection to the first and keeps its cell
  bounded delete for a caret. Both break undo coalescing so a cut or a paste is
  its own step.
- `Copy` already answered from the buffer, so a cell copy is the cell's text.
  `Cut` and `Paste` join the table document's allowlist through
  `CsvEditCommand`, and both shells route them to the controller before the
  markdown escaping and the table sanitizing, which stay for markdown.

Held by an open question, not built:

- **Enter as a quoted newline in a cell waits on D7.** Until it is answered the
  Return key keeps slice 1's refusal, so a multi line cell cannot be typed; the
  paste path still writes a quoted field holding the delimiter.
- **Tab wrapping to a new record is answered no by D8**, already shipped in
  slice 3, so there is nothing to build here.
- **Replace across records** stays off for a table document in this slice. It
  needs the replace bar's own gate and a match rule per record, and nothing in
  slices 6 or 7 depends on it; it is named in §7.3 as a test that must pass
  once it exists.

Proof: `tests/csvedit_test.cpp` (a selection inside a field, the refusal across
a delimiter and through a doubled quote, a two line paste into a middle column,
a quoted delimiter, a CRLF file), a controller case that deletes and pastes in
one step each and undoes both, and `tests/commandstate_test.cpp` that Cut needs
a selection and Paste is live in a table document and neither is live in a
.json.

### Slice 6. JSON members, elements and keys

Work: `jsonedit::AddMember`, `RemoveMember`, `AddElement`, `RemoveElement`,
`RenameKey`, the planner's pretty shape rules, fold-state pruning and rename
seeding; the five new commands with the checklist. A value kind picker for the
add operations was planned here and is **decided against (D13, 2026-11-29)**:
the add commands write `null` and the caret names the value, or a container is
started from the source view.

Proof: `tests/jsonedit_test.cpp` for each shape (an empty object, an object with
one member, the last member, an array with one element, a nested container), a
`jsontree::Scan` of the edited body that succeeds and yields the expected rows,
a fold state that survives a scalar edit and drops a deleted path, and a save
that parses.

### Slice 7. Truth and safety completion, QA states, ledger

Work: the invalid UTF-8 refusal (§3.2), the filter-on-edit rule (D5), the
`CanSave` messages in both shells, the file watch row, the two QA states
(`csv-edit`, `json-edit`), the parity rows for the new commands, and the
`references/csv-view.md` and `references/json-view.md` updates (both currently
state "read only").

Proof: `tests/csvedit_test.cpp` (a Latin-1 byte in a cell refuses the edit),
`tests/filewatch_model_test.cpp` (the new row), `tests/commandstate_test.cpp`
(the full matrix of §4.3), the capture walk on both ports with the two new
states, `tools/check_command_coverage.py` and `check_parity_ledger.py` green.

---

## 6. Risks and standing decisions

### 6.1 What could move pixels

- **The caret inside a table cell of a CSV.** A caret in a cell exists for a
  Markdown table today, so the drawing path is the same. The risk is the
  snapping rule of §4.1: a step that stops at the cell edge changes where the
  caret can be, not where anything is drawn. No capture should move; the
  `csv-find` and `csv-pinned` frames are the guard.
- **`renderer_.SetEditing`.** It changes the blank line height next to a list.
  A CSV has no lists, so nothing moves. A .json tree has no lists either.
- **The edit mode layout of a table.** `layout::LayoutTable` is not
  mode dependent; the risk is zero by construction, and the capture states prove
  it.
- **The JSON tree's row set.** A structural edit changes the number of rows,
  which moves everything below it. That is the edit, not a regression, and the
  QA states are expected to differ from the read-only states.
- **Line numbers.** `doc.sourceMaxLine` is counted from the buffer, so an edit
  that adds a line changes the gutter width at a power of ten. That is correct
  and must be expected in a capture that edits a 9 line file.

### 6.2 What could change saved bytes

- **Every untouched CSV field must stay byte identical.** The one deviation
  is `EncodeFileText`'s line ending normalisation for a mixed-ending file
  (existing behaviour, D2).
- **A quoted field must not be unquoted by an edit** (§1.1).
- **A trailing newline at EOF must not be added** by a row operation or a save.
- **A .json save must not compact after an edit** (§ slice 2), and must not
  rewrite the file's own pretty shape.
- **A BOM must survive** (already true).
- **A JSON number literal must keep its spelling** when untouched: the buffer is
  text, so this is free, but a structural rewrite of a neighbouring member must
  splice around it, not re-print it.

### 6.3 Decisions

**D1 to D5 are decided.** The owner did not answer, so each of the five is taken
as the option this plan recommended, and recorded here as the standing answer:

| Decision | Answer | Where it is enforced |
|----------|--------|----------------------|
| D1 CSV edit granularity | Minimal quoting, the field's own quoted flag kept | `csvedit::Insert`, slice 1 (`f53a5b2`) |
| D2 Byte identity on save | A mixed-ending CSV may be normalised to CRLF on the first save | `EncodeFileText`'s line ending pass, as before |
| D3 JSON save shape | The pretty body is saved after an edit | `DocumentController::BytesForSaving` passes `edited` to `EncodeFileText`, which compacts only while the buffer still equals what was loaded |
| D4 Invalid JSON at save | Refused with the parser's own error, line and column | `DocumentController::CanSave` calls `jsonedit::Validate`; `AppWindow::DoSave` and the mac save methods ask it before writing |
| D5 Filters while editing a CSV | The column filters are cleared when edit mode is entered | `DocumentController::SetEditing`, with a controller test in `tests/csvedit_test.cpp` |
| D6 The editable source view | Required on both platforms: the same shared editing model, one implementation, both shells | `DocumentController::InsertReturn` and the source view route, both shells; recorded 2026-11-29 |
| D7 Return in a CSV cell | Refused; a multi line quoted cell stays readable but cannot be typed | `DocumentController::InsertReturn`; `CsvEdit.ReturnIsRefusedInACellAndAQuotedBreakStaysReadable` |
| D9 JSON member placement | After the last member, which is what the code does | `jsonedit::AddMember`'s `AddToList`, slice 6 (`1175a49`) |
| D10 Bare JSON keys | An identifier key may be unquoted and is quoted on the way in | `json::Parse`'s `ParseBareKey`, slice 6b (`05e3202`) |
| D11 The saved spelling of a bare key | Accepted on the way in, canonicalised on the way out: the file is written as valid JSON with quoted keys | `json::Parse` plus the pretty body; recorded 2026-11-29 |
| D12 A line break in a CSV cell | No Ctrl+Enter and no cell editor: paste and the source view are the only ways in | `DocumentController::InsertReturn` refuses the key; recorded 2026-11-29 |
| D13 A JSON value kind picker | Not wanted: typing already covers the kinds, and a picker would add a surface to maintain | No picker built; the add commands write `null` and the caret names the value; recorded 2026-11-29 |

D8's recommended answer (Tab at the last cell stops, so a stray Tab cannot grow
a file) shipped in slice 3; it is a recommendation, not an owner answer. The
questions the owner answered on 2026-11-29 (D6, D7, D9 and then D11 to D13) are
decisions and are written below with the owner's own wording, or with theirs
paraphrased where they gave the ruling in a sentence this plan then states.

- **D1. CSV edit granularity. Decided: minimal quoting, and a field the file
  quoted stays quoted.** The rejected option, rewriting every field re-quoted,
  is simpler to reason about but rewrites bytes nobody edited. Slice 1 built
  this; §1.2 describes it.
- **D2. Byte identity on save. Decided: a mixed-ending CSV may be normalised to
  CRLF on the first save.** That is the existing line ending pass of
  `EncodeFileText`, kept rather than giving the CSV path one of its own.
- **D3. JSON save shape. Decided: the pretty body is saved after an edit.**
  Compacting would fold a file the reader changed one value in into one line.
  Slice 2 built this; see the table above for where it lives.
- **D4. Invalid JSON at save. Decided: refused with the parser's error, line and
  column included.** The file is never overwritten with bytes that are not
  JSON, and the window stays open so the edit can be repaired. Slice 2 built
  this.
- **D5. Filters while editing a CSV. Decided: the column filters are cleared
  when edit mode is entered.** Keeping them would let an edited row vanish
  mid keystroke. Built in `SetEditing`; the table is rebuilt on the same
  handler every command body ends with, so the rows come back before a caret
  can land in one.
- **D6. The source view escape hatch. Decided by the owner on 2026-11-29: it is
  part of the promise on both ports, and the mac one is built rather than
  ledgered away.** The owner's wording: "the SOURCE VIEW MUST BE EDITABLE ON
  BOTH PLATFORMS. The mac has no editable source view today, so this is a real
  new feature on mac, not a parity tweak: the same shared editing model, one
  implementation, both shells." That rules out a mac copy of the Windows
  branches: the answer to "what does this keystroke do in this view" moves into
  shared code and both shells call it. §8 records which step of that build
  stands.
- **D7. Enter in a CSV cell. Decided by the owner on 2026-11-29: refused.** The
  owner's wording: "Return in a CSV cell is REFUSED. Keep today's behaviour and
  make sure a test says so, including the multi line quoted cell, which stays
  readable but not typable." So the keystroke stays a no-op outside the source
  view, and the test above is the proof; the source view is where a reader who
  really wants a break in a quoted field writes one.
- **D8. Tab at the last cell.** Append a new record (spreadsheet habit) or stop
  and leave row creation to the Add Row command (recommended, because a stray
  Tab then cannot grow a file). The recommendation shipped in slice 3.
- **D9. JSON member placement. Decided by the owner on 2026-11-29: after the
  last member.** The owner's wording: "a new JSON member is placed AFTER THE
  LAST member, which is what the code does today; record it as decided rather
  than assumed." `jsonedit::AddToList` already appends after the last child, so
  nothing changes in code; the decision is recorded so a later reader does not
  treat the placement as an accident and "fix" it into sorted order.
- **D11. The saved spelling of a bare key. Decided by the owner on 2026-11-29:
  accepted on the way in, canonicalised on the way out.** The owner's wording:
  "keep what the code does, the file is written as valid JSON with quoted
  keys." A bare key opens as a tree (D10), and the buffer the reader edits is
  the pretty body, which quotes every key, so a save writes valid JSON. The
  canonical spelling is the price of every downstream reader (the tree
  scanner, the colours, the hand-off) speaking JSON; reproducing the bare form
  would put an accepted courtesy into the file's saved bytes.
- **D12. A line break in a CSV cell. Decided by the owner on 2026-11-29: paste
  and the source view are the only ways in.** The owner's ruling: do not add
  Ctrl+Enter and do not add a cell editor. Return is refused (D7); a pasted
  block still becomes one record per line, and the source view is where a
  reader who needs a break inside a quoted field writes it by hand. Two ways
  in, both already built, and no third editing surface for a cell.
- **D13. A JSON value kind picker. Decided against by the owner on
  2026-11-29.** The owner's ruling: keep typing, where a number or a keyword
  retypes the literal and a container is started from the source view; a
  native picker "would add a surface to maintain" and typing already covers
  the seven kinds. The add commands therefore keep writing `null` and putting
  the caret where the next keystroke names the value; no picker is built, and
  a later proposal to add one reopens this decision.

**D10, decided by the owner after slice 6: a bare, unquoted object key is
accepted.** The owner opened a real file, `sample3.json`, whose objects write
`color: "red"` without quotes, and decided that it must open as a tree rather
than fall back to a code block: refusing the whole document over the quotes
hides the data it holds. `json::Parse` therefore takes an object key that is
an identifier of letters, digits, underscore and dollar, at least one
character, ended by a colon or by whitespace. A bare name with a space in it,
a missing colon, a dash and every other stray token are still refused, so the
tolerance cannot swallow a real syntax error. The pretty text quotes every
key, which makes the buffer's one spelling valid JSON, and a save therefore
writes quoted keys rather than reproducing the bare form: everything
downstream (the tree scanner, the colours, the hand-off) assumes valid JSON.
That saved spelling is decision D11, taken by the owner on 2026-11-29.
The same commit makes a key edit first class under the scalar rules: a caret
in a key, a typed character, a backspace, one undo entry per edit, the
planned body re-parsed before it is returned, and a rename that would give two
members of one object the same name refused.

D3 and D4 are what make the JSON half a real editor rather than a text field
with colours, and both are now answered and built; slice 2 did not start before
they were.

---

## 7. Test plan

### 7.1 Portable suites that gain cases

| Suite | What it proves |
|-------|----------------|
| `tests/csv_test.cpp` | `FieldAt` and the new `Field` span fields; the reader's offsets are unchanged for every existing case. |
| `tests/csvedit_test.cpp` (new) | Quote decisions, insert and delete splices, ragged and padded records, CRLF and tab files, no trailing newline, a save round trip, the invalid UTF-8 refusal, the filter-on-edit rule. |
| `tests/csvdocument_test.cpp` | The document still builds after a splice; a new record's `CellSource`; the column count and the aligns array after a column operation. |
| `tests/csvfilter_test.cpp` | A filter set is cleared on entering edit mode (D5), and filtering still works after an edit. |
| `tests/json_test.cpp` | `ValueTokenAt` over `PrettyPrint` output; number and literal validation. |
| `tests/jsonedit_test.cpp` (new) | Scalar replacement per kind, escaping, refusal cases, every structural shape of slice 6. |
| `tests/documentfile_test.cpp` | Compact only when clean; the pretty body survives an edited save. |
| `tests/commandstate_test.cpp` | The allowlists and the four new context facts, row by row for every command. |
| `tests/editcontroller_test.cpp` | The CSV delete bodies are cell bounded and remove a doubled quote as one unit. |
| `tests/inputfilter_test.cpp` | A CSV keystroke is never Markdown escaped. |
| `tests/find_table_test.cpp` | Find still counts an edited cell's text, and a replacement that would cross a delimiter is refused. |
| `tests/filewatch_model_test.cpp` | An unsaved CSV or JSON edit plus a disk change asks, as a markdown edit does (`FileWatch.AnUnsavedCsvOrJsonEditAsksLikeAMarkdownEdit`), and a saved one reloads. |
| `tests/documentcontroller_transcript_test.cpp` (or a controller case in `csvedit_test.cpp`) | The whole chain: load, edit, dirty, undo, save bytes. |

### 7.2 QA captures that photograph an edit in progress (built)

Two states, on both walks and in `tools/compare_platform_captures.py`:

- **`csv-edit`:** `table-long.csv` loaded, edit mode on, the caret at the end of
  the named cell in row 2, column 1 (`Office 02`'s city), two characters typed
  into it. The trace line is `qa csv-edit: chars=2 rows=<n> cell=<before>-><after>`,
  so the smoke scripts assert the two characters were typed *and* that the cell
  grew by two: a state whose edit silently stopped happening fails on the
  numbers, not only on the pixels.
- **`json-edit`:** `json-tree.json` loaded, edit mode on, the `/service` node
  folded, one member added at the root and its key typed, so the frame proves
  the tree kept its fold across the edit. The trace line is
  `qa json-edit: members=1 rows=<n> bytes=<before>-><after>`, and both smoke
  scripts require one member and a longer buffer.

Each state is registered in four places, so a walk that forgets one fails
loudly: the Windows state dispatch in `src/app.cpp`, the mac state dispatch and
`kComparedFrames` in `src/macos/main_mac.mm`, the Windows walk's state list in
`tools/windows-smoke/capture.ps1` with its count assertions, the mac walk's two
state lists in `tools/macos-smoke/launch_smoke.sh` with the same assertions, and
`STATES` in `tools/compare_platform_captures.py`. No local screenshot:
`check_capture_policy.py` holds that line.

### 7.3 What must not regress

- **Find in tables and JSON.** `tests/find_table_test.cpp` and the `csv-find`
  and `json-find` states: match counts, the wash in a cell, the folded subtree
  excluded. An edit must not leave a stale match list; the existing
  `OnFindDocumentChanged` path runs on every buffer change and is not bypassed.
- **The line number gutter.** `tests/linegutter_test.cpp` and the first and last
  source line the `csv-find` state logs: an edit changes the buffer's line
  count, and the gutter must follow the buffer, not a cached row number.
- **The collapsible tree.** `tests/json_test.cpp` and the `json-tree` state: a
  scalar edit keeps every fold, a fold mark is still hit tested, and a folded
  subtree is still not searched.
- **Filters.** `tests/csvfilter_test.cpp` and the filter menu's values: an edit
  to a header cell changes the menu's next build, and a filter set that is left
  in place still hides the rows it hid.
- **Copy.** `tests/clipboard_test.cpp`: copying a cell copies the cell's text
  (as today), copying the document copies the buffer (as today).
- **Printing.** A CSV prints its table and a .json its tree; an edit must not
  change the page model. `references/printing.md` and the print QA states are
  the guard.

---

## 8. Final state

Landed, each with its own green run on both runners: slices 1 to 5
(`f53a5b2`, `1061bce`, `d0f7f1d`, `4d7ef3b`, `95e4989`, `d8bf166`), slice 6
(`1175a49`), the owner's key and bare-key requirements (`05e3202`), and the
safety half of slice 7 (filters cleared on edit, the invalid UTF-8 save
refusal, the two view references).

Then, after the owner answered the remaining questions on 2026-11-29: the
decisions recorded with the tests they need (`be6956a`, D6, D7, D9 and the
shared Return body), the three further rulings (`994bd1d`, D11 to D13), the
mac source view as a byte editor on the shared route (`f674532`), the two QA
capture states with their measured counts (`8835c5d`, repaired in `67179c9`
where the caret sat inside the fence instead of the root object), and the file
watch row below. Slice 7 is complete.

Decisions taken as the plan recommended: D1 minimal quoting, D2 the line
ending pass, D3 the pretty body saved after an edit, D4 the parse refusal,
D5 the filters cleared on edit. D8's recommended answer (a stray Tab cannot
grow a file) shipped in slice 3. D10 was decided by the owner and is built.

**Decided by the owner on 2026-11-29 (their wording in §6.3):** D7, Return in a
CSV cell is refused, kept and pinned by
`CsvEdit.ReturnIsRefusedInACellAndAQuotedBreakStaysReadable`; D9, a new JSON
member goes after the last member, which is what slice 6 already does; D6, the
source view must be editable on both platforms on one shared editing model;
D11, a bare key is accepted on the way in and canonicalised on the way out, so
a save writes valid JSON with quoted keys; D12, paste and the source view are
the only ways to get a line break into a CSV cell, with no Ctrl+Enter and no
cell editor; D13, no JSON value kind picker, because typing already covers the
kinds and a picker would add a surface to maintain.

Deliberately left standing:

- **The two QA capture states are built.** `csv-edit` and `json-edit` are in
  both walks, in `kComparedFrames`, in both smoke scripts with their count
  assertions, and in `STATES` in `tools/compare_platform_captures.py`; §7.2
  names the counts each one logs. Screenshots exist only in CI, so their pixels
  are proven by the capture job rather than by a portable test.
- **The file watch row is written.** `filewatch_model.h`'s policy answers a CSV
  or JSON edit the way it answers a markdown edit, because the decision reads
  the buffer's dirty flag and not the file kind, and
  `FileWatch.AnUnsavedCsvOrJsonEditAsksLikeAMarkdownEdit` proves it through a
  real cell edit and a real value edit: the change asks while the buffer is
  dirty and reloads once it is saved. The row runs on both runners.
- **A value kind picker is not wanted (D13).** The add commands write `null` and
  put the caret where the next keystroke names the value: a typed number or
  keyword retypes the literal in one splice, and a container is started from
  the source view. The owner decided against a native picker on 2026-11-29,
  because typing already covers the seven kinds and a picker would add a
  surface to maintain.
- **Enter in a CSV cell** (D7) refuses by decision, pinned by
  `CsvEdit.ReturnIsRefusedInACellAndAQuotedBreakStaysReadable`; a quoted
  newline arrives only by paste or through the source view.
- **The source view escape hatch on the mac** (D6) is built: typing, both
  deletes and Return run the shared route and the shared byte bodies in
  `DocumentController`, and both shells ask it. `tests/source_view_typing_test.cpp`
  proves the route and the bodies on both runners.
- **Sorted member placement** (D9) is decided against: a new member goes after
  the last one.

---

## Reversal, 2026-11-30: JSON edits in the source view, no JSON menu

**The decision, verbatim:** "the JSON rendered view stays a view; if the
reader chooses to edit a JSON file, the editing takes place in the JSON
SOURCE VIEW, not in the rendered tree. And therefore the JSON menu is
removed."

### What the rule is now

- **The rendered tree is a view.** No caret in a row, no typing into a node,
  no token planner on the rendered path. The fold marks stay: a press on a
  disclosure mark is the tree's own affordance
  (`DocumentController::ToggleJsonNode`), not a command.
- **Edit Mode on a .json enters the source view.** The decision is shared:
  `DocumentController::EditsInSourceView()` answers true for the `.json`
  kind, and both mode switches ask it before they set the view:
  `AppWindow::SetEdit` (`src/app.cpp`) and `mdAppDelegate
  -OnToggleEditMode` (`src/macos/main_mac.mm`). Leaving the source view in a
  `.json` leaves edit mode.
- **The byte editor is the one that already existed.** Typing, Backspace,
  Delete and Return go through `RouteForTextInput` -> `kSource` and
  `InsertSourceText` / `DeleteSourceText` / `InsertReturn`. `kJsonValue` was
  removed from the route enum, so there is no second JSON body.
- **The rendered tree refuses text at the shared decision point.**
  `RouteForTextInput(false)` answers `TextRoute::kNone` for a `.json`, and
  `TextRoute::kNone` is handled as "no body" in both shells. Pinned by
  `CommandState.JsonEditModeIsTheSourceViewAndTheTreeTakesNoText` in
  `tests/commandstate_test.cpp` (23 command-state tests, 476 checks, all
  green on the portable build).
- **Save still refuses a body that does not parse** (D4), through
  `DocumentController::CanSave` and `jsonedit::Validate`.

### Surfaces removed

| Surface | What went |
|---|---|
| Windows ribbon | the `cmdGroupJson` group on the Format tab (group id 10061) and its six buttons, the six `<Command>` definitions, and the six `Execute` cases in `src/ribbon.cpp` |
| mac menu | the top-level `JSON` menu in `src/macos/menu_mac.mm`, the `jsonAddMember:`/`jsonAddElement:`/`jsonRemoveMember:`/`jsonRemoveElement:`/`jsonRenameKey:`/`jsonFold:` selector wrappers and the `OnJson*` methods, and the `App::Json*` helpers in `src/macos/app_mac.cpp` |
| command table | `JsonAddMember`, `JsonRemoveMember`, `JsonAddElement`, `JsonRemoveElement`, `JsonRenameKey`, `JsonFold`, with ribbon ids 10236 to 10241 freed |
| command state | the five `RequirementsOf` rows, the four JSON requirement flags, the four `Context` fields, the `Enabled` JSON blocks and `JsonStructureCommand` |
| tests | `JsonStructureCommandsFollowTheCaretContainer`, `RenameJsonKeyIsLiveWhereTheRenameResolves` (the L3 pin) and `JsonFoldNeedsAFoldableRowAtTheCaret`, replaced by the mode-switch test |

Fold all and expand all never existed as commands; the only Fold was "fold
the container on the caret's row", which has no caret in a tree that takes
none, so it went with the rest. The gutter mark remains the fold.

### The jsonedit planners that lost their last caller

Deleting tested code is the owner's decision, so nothing below was deleted.
`jsonedit::Validate` stays because `CanSave` uses it for D4. Everything else
lost its last production caller: the only remaining callers are the
`DocumentController` methods listed, and those methods now have no caller
outside the tests.

Grep evidence, run from the repo root at this commit
(`grep -rn "jsonedit::<name>" src --include=*.cpp --include=*.h --include=*.mm`):

| Function | Remaining production caller | That caller's callers |
|---|---|---|
| `jsonedit::Insert` | `DocumentController::InsertJsonValueText` | none (declaration only) |
| `jsonedit::DeleteBefore` | `DocumentController::DeleteJsonValueText` | none |
| `jsonedit::DeleteAfter` | `DocumentController::DeleteJsonValueText` | none |
| `jsonedit::ValueTokenAt` | `InsertJsonValueText`, `JsonRenameTarget` | none |
| `jsonedit::AddMember` | `DocumentController::AddJsonMember` | none |
| `jsonedit::RemoveMember` | `DocumentController::RemoveJsonMember` | none |
| `jsonedit::AddElement` | `DocumentController::AddJsonElement` | none |
| `jsonedit::RemoveElement` | `DocumentController::RemoveJsonElement` | none |
| `jsonedit::MemberKey` | `BeginJsonRename`, `JsonRenameTarget` | none |
| `jsonedit::ContainerAt` | `AddJsonMember`, `RemoveJsonMember`, `AddJsonElement`, `RemoveJsonElement`, `JsonCaretFacts` | none |
| `jsonedit::Validate` | `DocumentController::CanSave` | **live, keep** |

The same grep for the controller bodies (`grep -rn "<name>" src`) returns
only their declarations and comments for `InsertJsonValueText`,
`DeleteJsonValueText`, `AddJsonMember`, `RemoveJsonMember`, `AddJsonElement`,
`RemoveJsonElement`, `BeginJsonRename`, `JsonCaretFacts`, `JsonRenameTarget`
and `JsonFoldAtCaret`. `tests/jsonedit_test.cpp` still exercises the
planners (34 tests, 244 checks green on the portable build), which is why
they are worth keeping until the owner decides.

### Capture consequence

`json-edit` is the one capture that photographed the JSON tree with an edit
in it. It now photographs the same edit in the source view: the state opens
`json-tree.json`, enters edit mode (which enters the source view), places the
caret inside `"Odense"` and types `zz` through `InsertSourceText`. The trace
line changed from `members=...` to `chars=... rows=... bytes=...`, and both
smoke scripts (Windows `capture.ps1`, mac `launch_smoke.sh`) now assert two
typed characters and a two-byte buffer growth. `json-tree` and `json-find`
are unchanged. No other capture opens a .json.

### Docs updated in the same change

`references/json-view.md` (Editing rewritten), `references/command-states.md`
(the JSON section rewritten), `references/platform-parity.md` (the six
command mapping rows and the L4 difference row removed, the reversal recorded
as a decision), `references/menu-review.md` (the six item rows, the kept
wording bullet, L3 and L4 rewritten as reversed/removed, the counts adjusted).

### Regression found after the reversal (2026-11-30)

A `.json` stopped opening as its tree. `7cf5583` made edit mode enter the
source view: `AppWindow::SetEdit` gained
`if (on && controller_.EditsInSourceView() && !source_view_) ToggleSourceView();`
(`src/app.cpp:5063` at `b89471f`), and `mdAppDelegate -OnToggleEditMode`
gained the same one way branch. Neither switch turns the source view off when
edit mode leaves. `ToggleSourceView` asks `SetEdit(false)` on its way back to
the document, and `SetEdit(false)` does not touch the flag, so only one
direction of the pair is wired. One edit session on a `.json` leaves the
source view on for every later frame of that document, reading mode included.
`LoadDocumentText` and `App::OpenFile` never reset the flag either, so a
`.json` opened after a markdown file was read in the source view draws its
source as well. The tree and its fold marks are still built and painted
(`src/jsondocument.cpp`, `src/document_renderer.cpp`); the shell stops
choosing them. The `json-edit` walk state that `a4db8cf` fixed covers the
entry only: it flips edit mode off and on before its own frame, so the sticky
exit was never in its picture.


## The planners after the tree became a view (2026-11-30, owner's decision)

The six structural commands (add member, add element, remove member, remove
element, rename key, fold) left both surfaces when a `.json` began to edit in
the source view, so `jsonedit`'s structural planners lost their product
caller: `ContainerAt`, `AddMember`, `AddElement`, `RemoveMember`,
`RemoveElement` and `MemberKey`, reached now only by
`tests/jsonedit_test.cpp` through their `DocumentController` entry points.

The owner chose to keep them as an unused seam rather than delete tested
code. The reason is written in `src/jsonedit.h` so the next reader meets it
where the rules are: the day the tree offers a structural edit again, these
are the rules it must obey. `Validate` stays live, because
`DocumentController::CanSave` repeats it on every save.
