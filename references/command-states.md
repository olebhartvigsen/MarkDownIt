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
| Markdown (.md, .markdown, .mdown, .mkd) | the file | everything, except inside a code block |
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
| Cut | no | no | with a selection | with a selection |
| Select All | no | yes | yes | yes |
| Copy | no | with a selection | with a selection | with a selection |
| Bold, Italic, Strikethrough, Code, Link | no | no | yes | no |
| Body Text, Heading 1 to 6, lists, Quote, Indent, Outdent | no | no | yes | no |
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
screen. Leaving the source view in edit mode leaves edit mode.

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

A new toggle therefore needs three things: the field on `Context`, the
row in `Checked`, and a test in `tests/commandstate_test.cpp` that moves
the field and watches the mark. The shells fill the field from the value
the toggle writes, never from a flag of their own.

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
