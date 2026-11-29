# JSON file viewing

A standalone `.json` file opens as a pretty-printed, syntax coloured tree,
and since plan 2026-11-29 it is editable where it is read: one token or one
container at a time, each as a byte splice into the same buffer
(`references/csv-view.md` takes the same stance for CSV).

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

A `.json` document is gated by `commandstate.h`'s `jsonDocument` context
flag, the same way a CSV is gated by `tableDocument`. It allows the edit
switch, Save, Undo, Redo, and the commands its kind owns: the scalar token
edit, the two member commands, the two element commands and the rename. The
markdown writing commands, the markdown table edits and Replace all stand
down. There is no second mode, and every write is a splice into the pretty
body inside the fence.

- **A scalar.** `jsonedit::Insert` / `DeleteBefore` / `DeleteAfter` replace
  bytes of one string, number or literal. A string keeps its quotes and its
  escapes; a number and a literal are validated as typed, so `12a` is
  refused, and a typed value at the token's first byte retypes it in one
  splice.
- **A key.** A key is a token like a value: a caret inside its quotes takes a
  typed character and a backspace, one undo entry each, and the saved file
  carries the new name. The two rules that make the scalar safe apply here
  too: the planned body is re-parsed before it is returned, and a rename that
  would give two members of one object the same name is refused, because the
  tree would draw two rows with one path. `JsonRenameKey` starts a rename by
  emptying the key in one splice, so the new name is typed in one run.
- **A member or an element.** Added after the last one of the container the
  caret is in, or the only child of an empty container, which opens onto two
  lines. The new value starts as `null`; a new member puts the caret in its
  empty key, so one keystroke names it, and a new element puts the caret on
  the value, where a typed number or keyword names it. Removal takes the line
  and the comma that keeps the remaining list valid, and the only child
  leaves an empty container on one line. `jsonedit::ContainerAt` is the
  addressing: it walks the tokens and answers the innermost object or array,
  children before their parent.
- **Folds.** A fold is a path in `jsontree::ViewState`, so a scalar edit
  keeps every one of them. A removed member's path is pruned, and a renamed
  key's path dies with the old name, which leaves the new one open.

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
| Read-only gate | `commandstate.h`/`.cpp` (`jsonDocument`, `needsJson`) | none |
| Command table row | `src/commands.h` | ribbon entry (`ribbon.xml`, `ribbon.cpp`), mac menu item (`menu_mac.mm`, `main_mac.mm`) |
| Clipboard write, browser open | `json::ShouldWarnBeforeJsonEditorCopy` | `ClipboardCopy`/`ShellExecuteW` (Windows), `platform::Clipboard`/`platform::OpenExternalUrl` (macOS) |

No file-type association is added for `.json` (the same choice already
made for `.csv`): too many other applications own that extension system
wide. The file opens through File > Open, a command line argument, or
drag and drop.

## Collapsing a node

Every object and array that holds something draws a disclosure mark in
the gutter left of its line: a down triangle when it is open, a right
triangle when it is folded. A press on the mark is the platform's, a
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
