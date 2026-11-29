# JSON file viewing

A standalone `.json` file opens as a read-only tree, pretty-printed and
syntax coloured, the same stance `.csv` takes (`references/csv-view.md`):
"visning" means a viewer, not an editor.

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

## Read-only

A `.json` document follows the same gate `InTableDocument()` already
follows for CSV (`commandstate.h`'s `jsonDocument` context flag): the
writing commands, the markdown formatting and the table edits all stand
down. There is no second mode to switch to.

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
