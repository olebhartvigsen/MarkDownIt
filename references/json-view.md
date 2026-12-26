# JSON file viewing

A standalone `.json` file opens as a pretty-printed, syntax coloured tree.
The tree is a view. If the reader chooses to edit the file, the editing
happens in the source view, where the shared byte editor handles typing,
deletion and Return (owner decision, 2026-11-30). The tree itself takes no
caret and no keystroke; its fold marks remain its own affordance.

The owner's rule, in one line: a `.json` is read as its tree and edited as
its source view, so the tree is absent only while the document is being
edited.

## Reading

`src/json.h` / `src/json.cpp` holds a small RFC 8259 parser (`json::Parse`),
a two-space `json::PrettyPrint`, a `json::Compact` re-serializer with no
limits beyond `kMaxDepth = 64` and `kMaxBytes = 8 MiB`, and `json::Tokenize`,
a second pass over already-printed text that splits it into coloured spans
(key, string, number, true/false/null literal, or punctuation). No
comments, no trailing commas.

### Bare keys

One tolerance is deliberate (plan 2026-11-29, decision D10): an object key
may be unquoted when it is an identifier of letters, digits, underscore and
dollar, at least one character, terminated by a colon or by whitespace. A
real file the owner opened writes `color: "red"`, and refusing the whole
document over the missing quotes would hide the data behind a code block.
The tolerance is only that: a bare name with a space in it, a missing colon
and any other stray token are still syntax errors, and a quoted key works
as it always did.

The pretty text the viewer draws quotes every key, so the buffer holds one
canonical spelling and a save writes valid JSON with quoted keys rather
than reproducing the bare form. Everything downstream (the tree scanner,
the token colours, the JSON Editor Online hand-off) reads that spelling.

`src/documentfile.cpp` detects a `.json` extension, pretty-prints the
parsed tree and wraps it in a synthetic fence, the same pattern `.mmd` and
`.svg` already use:

```` text
```json
{
  "a": 1
}
```
````

The buffer keeps that fence, because the clipboard, the JSON Editor Online
hand-off and the round-trip to disk all read the buffer. What the page
draws is a second reading of the same bytes: `src/jsontree.*` finds the
fence body and walks it into one row per value, and `src/jsondocument.*`
turns the rows the reader can see into `BlockKind::JsonRow` nodes, each
carrying the exact file bytes it draws. `src/layout/json_tree_layout.cpp`
places them: an indent per depth, a disclosure mark in the gutter, the
four fence colours, and no card and no fence on screen. A malformed file
falls back to its raw bytes inside the fence, so the viewer never hides
what is actually on disk. A file the user already wraps in a `json` fence
by hand keeps that fence untouched (`jsonWrapped`).

On save, an untouched buffer round-trips to its original compact form
(`json::Compact`), not the pretty-printed view: the file on disk is not
rewritten just because the viewer opened it.

## Syntax colour

A ```` ```json ```` fence (the synthetic one a `.json` file opens into, or
one a user wrote by hand) is tokenized by `json::Tokenize` and drawn as
several coloured runs instead of the one plain-ink run every other fence
gets (`src/layout/code_layout.cpp`). Four palette tokens carry the
colours (`Palette::jsonKey`, `jsonString`, `jsonNumber`, `jsonLiteral`
in `src/theme.h`), each a vivid, clearly separated hue: blue object
keys, green string values, orange numbers, red `true`/`false`/`null`
literals, so a key and its value (and a string from a number) read
apart at a glance; punctuation and whitespace keep `textPrimary`, the
same ink the block's border and every other fence already use. The
split only changes which colour rides each run: wrapping, line breaking
and the font stay exactly what `LayoutCodeBlock` already did, and every
byte of the fence's text is still covered by exactly one run, in order,
so a non-json fence (including a `.csv` table's own code paths) is
untouched.

## Editing

A `.json` document is edited in the source view. The view follows the mode
in both directions: entering edit mode puts the document there, and leaving
edit mode puts the tree back. The rule is shared,
`DocumentController::SourceViewForMode`, the mirror of
`EditsInSourceView`; both shells ask it wherever they move their own view
flag, on a mode change and on a load. A `.json` therefore opens as its tree
even when the reader was reading another file in the source view, and no
source view outlives an edit. The source view shows the buffer's bytes,
fence included, and the shared byte editor takes typing, Backspace, Delete
and Return through `DocumentController::InsertSourceText`,
`DeleteSourceText` and `InsertReturn`. Nothing in that path escapes, quotes
or validates a token: the reader repairs the file as text, which is what a
JSON repair needs.

The rendered tree is read only:

- **No caret in a row, no typing into a node.** `RouteForTextInput`
  answers `kNone` while the tree is the page on screen, so a keystroke or a
  delete there reaches no body at all. The rule is the controller's, not a
  shell's, so a stale view flag cannot open a second path.
- **Leaving the source view leaves edit mode, and leaving edit mode leaves
  the source view.** The rendered tree and edit mode are mutually exclusive
  for a `.json`, in both directions: the Source View toggle in edit mode goes
  back to the read-only tree, and the Edit toggle in the source view does the
  same. There is no state where the source view is still on after edit mode
  has left, which is the shape the 2026-11-30 regression left behind.
- **Folds stay the tree's own.** A press on a disclosure mark is a view
  act, `DocumentController::ToggleJsonNode`, and it keeps working while
  reading. The marks are drawn only while the tree is the page, so a press
  in edit mode lands on the source view and changes nothing. There is no
  Fold command since 2026-11-30: the gutter mark is the only fold
  affordance, which is what the tree draws anyway.

The markdown writing commands, the markdown table edits and Replace all
stand down in a `.json`. The mode switch, Save, Undo and Redo are what a
byte edit needs, and they are the commands a `.json` allows.

The one thing that stays validated is the save: `DocumentController::CanSave`
runs `jsonedit::Validate` and refuses a body that does not parse (decision
D4). Every other `jsonedit` planner lost its last caller when the tree
became read only; they are kept, tested and unreachable, and the plan
records them by name for the owner to approve deleting.

Two saves are refused, and both answer with the reason the shared controller
produces:

- **A body that does not parse.** `DocumentController::CanSave` runs
  `jsonedit::Validate` and returns the parser's own sentence, line and column
  included (decision D4). The page has already fallen back to the raw fence,
  so the reader can see and repair the bytes; the window stays open.
- **A body that parses but is not the pretty shape.** This one is not a
  refusal: the view shows the fence and the bytes are still the reader's
  (decision D3).

## Open in JSON Editor Online

"Open in JSON Editor Online" (`CommandId::OpenInJsonEditor`, ribbon id
10803, mac selector `openInJsonEditor:`) is the one command that needs a
`.json` document (`commandstate.cpp`'s `kJsonEditor` requirements). It
copies the pretty-printed buffer (`DocumentController::JsonEditorPayload`,
fence stripped) to the clipboard and opens
`https://jsoneditoronline.org/` in the default browser. Past
`json::kClipboardWarnBytes` (2 MiB), it asks before doing either: no
API exists to prefill the site from a URL, so the hand-off is
copy-then-navigate, and a large paste in a browser tab is worth a second
thought.

## What is shared, what is native

| Area | Shared | Native |
|------|--------|--------|
| Parsing, pretty-print, compact | `src/json.*` | none |
| Fence wrap/unwrap, round-trip on save | `src/documentfile.*` | none |
| Reading gate | `commandstate.h`/`.cpp` (`jsonDocument`, `needsJson`) | none |
| Editing | `DocumentController::EditsInSourceView` and `SourceViewForMode`, `RouteForTextInput`, `InsertSourceText`/`DeleteSourceText`/`InsertReturn` | the view switch itself (`AppWindow::SetSourceView` in `src/app.cpp`, `-setSourceView:` in `src/macos/main_mac.mm`) |
| Command table row | `src/commands.h` | ribbon entry (`ribbon.xml`, `ribbon.cpp`), mac menu item (`menu_mac.mm`, `main_mac.mm`) |
| Clipboard write, browser open | `json::ShouldWarnBeforeJsonEditorCopy` | `ClipboardCopy`/`ShellExecuteW` (Windows), `platform::Clipboard`/`platform::OpenExternalUrl` (macOS) |

The Settings > General page can make MarkDownIt the default application for
`.json` independently of `.csv` and the other supported file kinds. The action
only changes the system association after the user presses the button; JSON and
CSV files are still opened through File > Open, command-line arguments, or drag
and drop when the user does not choose that option.

## Collapsing a node

Every object and array that holds something draws a disclosure mark in
the gutter left of its line, while the tree is the page: a down triangle
when it is open, a right triangle when it is folded. Edit mode draws the
source view, which has no marks, so the tree and its marks are one view. A press on the mark is the platform's, a
click in the shell that names the path; the fold itself is shared. The
folded row keeps its own line (the line that opens the value) and every
row below it leaves the document.

The fold state is a **view** fact, `jsontree::ViewState` in
`DocumentController` beside the table filters: a set of value paths
(`/hosts[1]/city` style, with `~0` and `~1` for a key that holds `~` or
`/`). It survives a reparse, because a path names a value rather than a
block index, and a reload of the same file keeps it. Opening another file
clears it. It is never written to disk, so folding a node cannot change
the `.json` file.

## Find in the tree

Find searches only what is displayed, the owner's rule for a filtered
CSV row applied to a folded subtree (`references/csv-view.md`, plan
2026-11-29). The document is built from `jsontree::VisibleRows`, so a
folded node's rows are not in the node list, not in the caret records
and not in the match count, and Find Next cannot land on them.
`tests/find_table_test.cpp` pins it with a query that only lives inside
a folded node. The fence markers and the indentation are not drawn text,
so they are unsearchable too, which the same suite checks.
