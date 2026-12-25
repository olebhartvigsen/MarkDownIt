# Command states: when a command can act

The command table (`src/commands.h`) says what each command is. This
document covers the other half: when each command is available. One
answer decides it, and four surfaces read that answer, the Windows
ribbon, the mac menu bar, the mac toolbar and the mac format bar. A
command that cannot act is greyed out, never hidden, so the surface keeps
its shape and the reader learns where things live.

The answer lives in `src/commandstate.h` and `src/commandstate.cpp`:

- `commands::Context` holds the facts the answer needs, filled from the
  document by `FromDocument` and from the window by the shell.
- `commands::RequirementsOf` names what each command needs: a document,
  edit mode, markdown, a selection, a query, undo history, headings, a
  table with room for the operation, or a zoom step left in the range.
- `commands::Enabled` combines the two.

The tests are `tests/commandstate_test.cpp`. They fail when a command is
added to the table without a requirements row, and when a mutating
command forgets the edit-mode gate.

## The three axes

The surface. The welcome screen holds no document, so every command that
edits, saves, finds or zooms has nothing to act on. New, Open, the two
imports, Recent, the tab bar and the app commands stay live, because they
are ways to get a document or about the app rather than about a page.

The mode. In view mode a command that changes the document stands down,
Save included: nothing can have changed, so a live Save button would be a
button that does nothing. Reading keeps working, which is copy, select
all, find, the marker, the zoom, the outline, the width and the export.

The file. Three kinds of document reach the editor.

| Kind | What the buffer holds | What it can take |
|------|------------------------|------------------|
| Markdown (.md, .markdown, .mdown, .mkd) | the file | everything, except inside a code block, and the block commands inside a table cell |
| Mermaid (.mmd, .mermaid) | the bare source, wrapped in a mermaid fence | text editing, find, the clipboard, save, zoom, no markdown formatting |
| SVG (.svg) | the bare XML, wrapped in an svg fence | the same as Mermaid |
| Table (.csv, .tsv, .tab) | the file, parsed into rows | reading, copy, zoom, source view, the filters. No editing, no markdown, no table edits, no Find |

A table document is the one kind the app does not write. Its text is not
a page, it is a file that another program owns, so every command that
would change it stands down, and so does the switch to the mode that would
let it. Find stands down too: a match is drawn where the text is, and a
table paints its own cells, so the columns' filters are the search a table
has. Source view stays on, because seeing the bytes the file holds is what
a reader checking a table wants.

Inside a markdown document the caret can also sit in a fenced code block,
an indented code block or a diagram. That place has no markdown around it
either, so the same gate applies: a caret inside code takes the markdown
commands away.

## The matrix

| Command group | Welcome | View mode | Edit, markdown | Edit, code or diagram |
|----------------|---------|-----------|----------------|------------------------|
| New, Open, Import Word, Import PDF | yes | yes | yes | yes |
| Home, Show Tab Bar, About, Settings, Help | yes | yes | yes | yes |

| Reload, Save As, Print, Close, Share, Export | no | yes | yes | yes |
| Save | no | no | yes | yes |
| Undo, Redo | no | no | with history | with history |
| Paste | no | no | yes | yes |
| Paste as Markdown | no | no | yes | no |
| Cut | no | no | with a selection | with a selection |
| Select All | no | yes | yes | yes |
| Copy, Copy with Formatting | no | with a selection | with a selection | with a selection |
| Bold, Italic, Strikethrough, Link | no | no | yes | no |
| Code | no | no | yes | yes, as the block's own toggle |
| Body Text, Heading 1 to 6, lists, Quote, Indent, Outdent | no | no | yes, outside a table cell for the block commands | no |
| Clear Formatting | no | no | with a selection | no |
| Insert Table | no | no | outside a table | no |
| Add or remove a row or column, Split Cell, Align, Delete Table | no | no | inside a table, where the operation is valid | no |
| Find | no | yes | yes | yes |
| Find Next, Find Previous | no | with a query | with a query | with a query |
| Replace | no | no | yes | yes |
| Highlight | no | with a selection | with a selection | with a selection |
| Edit Mode switch, Source View | no | yes | yes | yes |
| Outline | no | with headings | with headings | with headings |
| Zoom In, Zoom Out | no | inside the range | inside the range | inside the range |
| Actual Size, Wrap Text, Width | no | yes | yes | yes |

Home stays live in both modes because it is the way back to the page with
no document in it, and that page is where a document gets chosen. It is
also the one live command that leaves the open document, so it asks the
Save/Discard/Cancel question first whenever the text is not on disk yet,
the same question Open and Close ask. Already home, it asks nothing.

Two rows deserve a note. Save As stays live in view mode because writing
a copy does not touch the document that is open. The marker is not a
document edit: it lives in a sidecar file, so it works while reading,
which is the whole point of marking a page you are reading.

Usage statistics is not a command since 2026-11-30. Its View item left
both surfaces, and the choice lives in the settings surface: the checkbox
in the mac settings window reads and writes the stored field, and Windows
has no settings window of its own. Nothing in the command table reaches it
any more, so there is no state for the ribbon or menu to show.

## The JSON document

A `.json` file opens as a pretty-printed tree, and the tree is a view. The
Edit Mode switch is live for the kind and puts the document in the source
view; the source view's byte bodies (`InsertSourceText`,
`DeleteSourceText`, `InsertReturn`) are what the reader edits with. The
rendered tree itself takes no caret and no keystroke:
`DocumentController::RouteForTextInput` answers `kNone` while the tree is on
screen. The view and the mode are one switch in both directions
(`DocumentController::SourceViewForMode`, asked on a mode change and on a
load): entering edit mode enters the source view, leaving edit mode returns
the tree, and leaving the source view leaves edit mode. A `.json` therefore
opens as its tree even when the previous document was read in the source
view.

A `.json` allows Edit Mode, Save (with the D4 refusal of a body that does
not parse), Undo and Redo, plus the read commands (Find, Copy, the zoom,
Source View, Print, Open in JSON Editor Online). The markdown commands, the
markdown table commands and Replace stand down.

The JSON member, element, rename and Fold commands were removed on
2026-11-30 together with the JSON ribbon group and the mac JSON menu: the
owner made the rendered tree a view and moved JSON editing to the source
view. A fold is now only the disclosure mark the tree draws, which is view
state and writes nothing.

## Why a fence and a diagram file are one case

A standalone `.mmd` or `.svg` file is bare source. The document model
wraps it in a fence so the normal pipeline can render it, and the file
type is remembered, so saving writes the source back without the fence.
That means the whole buffer of such a document is code, and the markdown
commands have nothing to act on anywhere in it.

The same is true for a fence inside a markdown document. The rule is
therefore written once, in `OffsetInCodeLikeBlock` (`src/dom.h`), and the
code block answer widens to the two fence lines themselves: a caret on
the opening backticks sits in the block the same way a caret in the
middle of the code does. The soft break, the caret placement and the
command gate all read that one function.

## The mark a toggle shows

Enabled is one question; what a toggle looks like is another. A control
that stands for a mode (Source View, Wrap Text, Outline, Dark Mode, the
stored line-number preference, Edit Mode) draws its checkmark or its pressed
state from `commands::Checked` over the same `Context`, so the ribbon
button and the mac menu item cannot disagree and a stale checkmark is
not possible once the context is rebuilt. A mark is a state, not an
availability: the outline switch can be on while its item is greyed,
because the page has no headings for the pane to list.

`Checked` answers only the window facts. The document marks (bold, the
caret's heading level, a list, the marker) come from the caret's format
state, `GetFormatState()` and `SelectionHasMarker()`, the one answer the
ribbon and the mac format bar already read.

The block the bar names is neither of those: it is `commands::BlockOf`
over the same `Context`. It answers TextStyle, Code, Table or Json, and
the mac popup and the pressed `</>` segment read it, so a caret in a
fence reads Code on both ports and a caret over a CSV grid or a .json
document never reads Body Text. The same answer decides which of those
blocks the code toggle can leave (`Context::inCodeText`).

A new toggle therefore needs three things: the field on `Context`, the
row in `Checked`, and a test in `tests/commandstate_test.cpp` that moves
the field and watches the mark. The shells fill the field from the value
the toggle writes, never from a flag of their own.

## What the format bar shows for the caret's block

Enabled says whether a control can act. A bar also has to show where the
caret is, and until 2026-11-30 the mac format bar and the Windows format
group did not: both read the caret's format state, which reports the
inline spans and the heading level, and a fenced block is neither. The
caret sat inside a fence, the popup said "Body Text" and the `</>`
control looked like the inline code mark, unpressed and greyed. The
owner's rule is the one the rest of the bar already follows: the bar
shows the block the caret sits in.

The controls below are the mac bar's, in its order, with the Windows
ribbon's counterpart named where the shapes differ. "Live" and "greyed"
are `commands::Enabled`; "pressed" is the mark the control draws.
"Today" is the state before this audit's fix, "should" is the state the
rest of this change lands. The block command rows in a table cell are
the one place where the answer changed after the audit: the gate landed
afterwards, so those cells read the rule and not a wish.

| Control | Plain paragraph | Heading | Inside a fenced block | In a markdown table cell |
|---------|-----------------|---------|------------------------|--------------------------|
| Block-style popup (mac only; Windows has the H1 to H3 buttons instead) | Body Text, live. Should stay. | Heading N, live. Should stay. | "Body Text", greyed. Should read Code: the block the caret sits in is code. | Body Text, live. Should stay: a cell holds prose. |
| Bold | unpressed, live. Should stay. | unpressed, live. Should stay. | greyed, unpressed. Should stay: a markdown mark has no meaning in code. | unpressed, live. Should stay. |
| Italic | unpressed, live. Should stay. | unpressed, live. Should stay. | greyed, unpressed. Should stay. | unpressed, live. Should stay. |
| Strikethrough | unpressed, live. Should stay. | unpressed, live. Should stay. | greyed, unpressed. Should stay. | unpressed, live. Should stay. |
| Inline code, the `</>` segment (the ribbon's Code toggle) | unpressed, live; a press at a caret inserts a backtick pair. Should stay. | unpressed, live. Should stay. | unpressed, greyed. Should be pressed and live: the control stands for the block the caret is in, and a press leaves it. | unpressed, live; a press at a caret inserts a backtick pair. Should stay. |
| Link | live. Should stay. | live. Should stay. | greyed. Should stay. | live. Should stay. |
| Insert Table | live outside a table. Should stay. | live. Should stay. | greyed. Should stay. | greyed, because a table may not hold a table. Should stay. |
| Bulleted list, numbered list | unpressed, live. Should stay. | unpressed, live. Should stay. | greyed, unpressed. Should stay. | unpressed, greyed. A cell is a field in the row's line, not a paragraph, so there is no line for the list marker to rewrite. |
| Quote | unpressed, live. Should stay. | unpressed, live. Should stay. | greyed, unpressed. Should stay. | unpressed, greyed. The same rule: a quote marker belongs to a line, and a cell is not one. |
| Code block | no control of its own: the Code command fences the paragraph when the selection covers whole lines. Should stay. | the same. Should stay. | no control of its own; with a whole line selection it removed the fences, and with a bare caret it put backticks into the code. Should be the `</>` control above, pressed, and a press must leave the block. | the same command is the inline mark there and stays live: a cell cannot give the whole-line selection the fence branch needs. |

Two rows carry a verdict beyond the code block fix:

- The inline mark buttons are right today, in a cell too. They have
  markdown meaning there and they keep it: bold, italic, strikethrough,
  code and link all wrap the cell's word and leave the row's pipes where
  they were.
- The block commands used to be live in a markdown table cell, and
  pressing one rewrote the row's line and broke the table. The gate now
  refuses them there: `Requirements::outsideTableCell` on the heading,
  list and quote rows, read against `Context::inTable`. The code block
  needed no new gate, because a cell cannot give it a whole line.

The one control the audit found backwards is the `</>` button, and it
was backwards in both directions at once: it showed no state while the
caret was in a code block, and it was refused there even though it is
the only control that can take the block away. The Windows keyboard map
did not even refuse it: Ctrl+` ran `ToggleCode` with no gate, so a bare
caret inside a fence typed a backtick pair into the code while the
ribbon greyed the button.

## The block commands in a table cell

A markdown table cell is a field inside the row's source line, not a
paragraph of its own. A heading, a list marker and a quote marker all
belong to the start of a line, so a block command has nothing to act on
in a cell, and running one rewrites the whole row line: the heading
command joins the row and its separator into one line, and the quote
command puts `>` in front of the pipes. Both break the table.

The rule is one field on the requirements, `outsideTableCell`, and one
line in `Enabled`:

```
if (req.outsideTableCell && ctx.inTable) return false;
```

The fact is `Context::inTable`, filled by `FromDocument` from
`DocumentController::CaretInTable`, which asks `IsOffsetInTable` over the
parsed table. It is the fact the state already had for a cell, so the
gate needs no new scan of the text. The heading levels, the two lists
and Quote carry the field; Body Text, Indent and Outdent do not, because
Body Text is the popup's way back to prose and a cell holds prose, and
the two indent commands move the line's indentation rather than its
block marker.

Code is not a block command in a cell. The same command is the inline
mark there, and it stays live: a selection inside one cell gets a
backtick pair and the row keeps its pipes. The fenced form is the
whole-line branch of `ToggleCode`, and a cell cannot give a whole-line
selection because the line starts on the row's leading pipe, outside the
cell. The code block is therefore refused already, by the shape of the
selection rather than by a second gate, and `tests/commandstate_test.cpp`
keeps that as a guard.

The tests pin one case per command on both surfaces: the ribbon row and
the mac selector resolve to the same command, and both read the one
`Enabled`. A controller case puts a real table under the caret so the
fact comes from the parse, and checks the paragraph above the table (the
header row's neighbour) and the paragraph below it stay live.

## A table document and a .json document

Both kinds take a caret now: a CSV cell is one field and a .json is
edited in the source view. The bar follows them without claiming a page.
`commands::BlockOf` answers Table for a CSV or TSV document and Json for
a .json document before it asks about the caret, so the popup reads the
structure's own name, and every markdown mark is refused beside it, which
it already was. Before this the popup said Body Text over both.

The toggle answers from the same fact. A .mmd, .svg or .json file keeps
its bytes behind a fence the app built, so `CaretInCodeTextBlock` is
false there and the code toggle stands down; the controller body refuses
the same way, so the Windows Ctrl+` shortcut cannot get past it either.
A .json row is code-like in the parse, and the document kind still wins,
because the bar cannot format any part of the file.

## The vertical keys in each view

The vertical keys are caret moves, not commands: no ribbon button, menu
item or greyed state names them, so they are not rows of the command
table in `src/commands.h` either. Their behaviour is shared code, so both
ports run the same step and only the chord differs. The decision lives in
`src/navigation.cpp` (`MoveVertical` for one line, `PageTarget` for a
page, `DocumentEdgeTarget` for the edges); `src/app.cpp` and
`src/macos/content_view_mac.mm` map their keys to it and hold nothing of
their own.

| Key on Windows / on the mac | Rendered view | Source view |
|-----------------------------|---------------|-------------|
| Up / Up | One drawn line up, at the caret's column. A plain move with a selection collapses to the selection's start instead of stepping. | The same, one drawn source line up. |
| Down / Down | One drawn line down, at the caret's column. A plain move with a selection collapses to the selection's end. | The same, one drawn source line down. |
| Shift+Up, Shift+Down | Extends the selection one drawn line. | The same. |
| Page Up / Page Up | The drawn line nearest the point one page above the caret. A page that would go above the first block lands on the first drawn line, and a caret already there stays put. | The same, over the source view's lines. |
| Page Down / Page Down | The drawn line nearest the point one page below the caret. A page that would run past the last block lands on the last drawn line, and a caret already there stays put. | The same. |
| Ctrl+Up / Command+Up | The first drawn line of the document. A caret already there stays put. | The same. |
| Ctrl+Down / Command+Down | The last drawn line of the document. A caret already there stays put. | The same. |
| Home / Home | The start of the visual line the caret is on. | The same, stopped before the line's break bytes. |
| End / End | The end of the visual line the caret is on. | The same, stopped before the line's break bytes, so End does not step to the next line. |
| Ctrl+Home (Windows only) | The start of the document. | The same. |
| Ctrl+End (Windows only) | The end of the document. | The same. |

The mac reaches those two positions with Command+Up and Command+Down; its
Home and End keys stay on the line. Windows keeps Ctrl+Home and Ctrl+End
for the same two edges, so the two habits exist side by side there.

Two facts behind the page row. The probe is the nearest-line answer, not
the strict in-band hit test: a point below the last block is nearest its
last drawn line and a point above the first block is nearest the first,
which is why the page keys move there instead of doing nothing.
The point one page away is a fixed distance (the window height less a
line on Windows, 0.9 of the view on the mac), and when it lands back on
the caret's own line the probe steps further out, so a block gap cannot
swallow the page.

The horizontal chords are not part of this table and did not change:
Ctrl+Left and Ctrl+Right are word moves on Windows, and Command+Left and
Command+Right go to the line edges on the mac. The two are not the same
pair of keys and this document does not claim they are.

## What stays native

A few things are chrome rather than commands, and the shells keep them:

- The width entries carry their checkmark on the label. That is a label
  pass, not an enable decision, and it stays in `src/ribbon.cpp`.
- The Table Tools dropdown has no command row. Its enabled state follows
  its first item, which is the same answer the menu items inside it give.
- AppKit's own items (full screen, the window menu, services, hide and
  quit) carry no command row and keep their default.

## Adding a command

1. Add the row to `src/commands.h`, with the ribbon command number from
   `src/ribbon.xml` (`ribbonId`) and the mac selector.
2. Add the requirements to `RequirementsOf` in `src/commandstate.cpp`.
   A command with no row answers "unknown" and is greyed everywhere, and
   the test fails on it.
3. Both shells then show the right state without a change: the ribbon
   because it looks the row up by the command number it gets from the
   framework, the mac because the menu bar, the toolbar and the format
   bar all ask the same context. A toggle also needs its row in
   `commands::Checked` and its field on `Context` (see "The mark a
   toggle shows").
4. Run `python3 tools/check_command_coverage.py`. It cross-checks the
   ribbon command numbers against `ribbon.xml`, and it fails when a shell
   grows a list of its own again.
5. Add a case to `tests/commandstate_test.cpp` when the command brings a
   new kind of precondition.

## Verification

The portable suite builds the whole command state on Linux, with the
fake text engine, so the answer can be checked without a window. Both
test targets in `CMakeLists.txt` carry `commandstate_test.cpp`, so the
two real runners check it too.

On the two real ports the same answer shows up as greyed ribbon buttons
and greyed menu items, and the launch smoke on macOS checks the toolbar
and the format bar in the states it can drive.
