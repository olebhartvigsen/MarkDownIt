// Whether a command can act right now (command state, one answer for both
// ports).
//
// The command table (commands.h) says what every command IS: its name, its
// ribbon button, its mac selector, whether it changes the document. This
// header says when every command is AVAILABLE. The two surfaces that show
// commands, the Windows ribbon and the mac menu bar, format bar and
// toolbar, ask this one function, so a button and its menu item cannot
// disagree, and a command that cannot act is greyed instead of silently
// doing nothing (ribbon-menu guide: disable, never hide).
//
// Three axes decide the answer:
//
//   1. The surface. The welcome screen holds no document, so nothing that
//      edits, saves, finds or zooms has anything to act on.
//   2. The mode. In view mode every command that changes the document
//      stands down; reading, selecting, copying, finding, marking and
//      zooming keep working (text spec: state and commands).
//   3. The file. A standalone .mmd or .svg file opens as one synthetic
//      fence around bare diagram source, and a markdown document may hold
//      a fence or a diagram of its own. Markdown formatting has no
//      meaning inside code, so those commands stand down there too, and
//      the caret decides which of the two cases applies.
//
// The requirements are data, not prose: RequirementsOf names every command
// of the table, and tests/commandstate_test.cpp fails when a row is
// missing or when a mutating command forgets the edit-mode gate.

#pragma once

#include <cstdint>

#include "commands.h"

class DocumentController;

namespace commands {

// What a table action needs before it can act on the document.
enum class TableNeed : uint8_t {
    None,             // not a table command
    Any,              // any table the caret is in
    AddRowBelow,
    AddRowAbove,
    RemoveRow,
    AddColumnRight,
    AddColumnLeft,
    RemoveColumn,
    SplitCell,
};

// The window facts a command answers from. The document half comes from
// the shared controller (FromDocument below); the window half (welcome,
// find, zoom) belongs to the shell that owns it.
struct Context {
    // The welcome screen is on screen: there is no document.
    bool welcome = true;
    bool editing = false;
    // The document came from a standalone .mmd or .svg file.
    bool diagram = false;
    // The document is a CSV or TSV table. It is read and filtered, not
    // edited: the writing commands, the markdown formatting, the table
    // edits and the mode switch all stand down.
    bool tableDocument = false;
    // The document came from a standalone .json file: a pretty-printed,
    // read-only view the same way a table document is, plus it is the
    // only document kind the "Open in JSON Editor Online" command acts
    // on.
    bool jsonDocument = false;
    // The source view has replaced the rendered page: the same document,
    // shown as its bytes. Only the Windows shell has one today; the mac
    // shell leaves it false.
    bool sourceView = false;
    // The caret sits in a code-like block: a fence, an indented block or
    // a diagram inside a markdown document.
    bool inCode = false;
    // The caret's JSON context (plan 2026-11-29, slice 6): the innermost
    // container it is in, and whether a key rename resolves there. A member
    // command needs an object, an element command needs an array, and a
    // rename needs an object member, which is the member the handler
    // clears: the caret anywhere from the key's quotes through the value.
    bool jsonInObject = false;
    bool jsonInArray = false;
    bool jsonRenameTarget = false;
    // A container the reader can fold sits on the caret's row, so Fold
    // has a node to act on. A view fact like the fold marks themselves.
    bool jsonFoldTarget = false;
    bool hasSelection = false;
    bool canUndo = false;
    bool canRedo = false;
    // The caret's table context and what the table can take there.
    bool inTable = false;
    bool tableAddRowBelow = false;
    bool tableAddRowAbove = false;
    bool tableRemoveRow = false;
    bool tableAddColumnRight = false;
    bool tableAddColumnLeft = false;
    bool tableRemoveColumn = false;
    bool tableSplitCell = false;
    bool hasHeadings = false;
    // The find bar holds a query, so the two steps through the matches
    // have somewhere to go.
    bool findHasQuery = false;
    // Both default to true: a shell that has not filled them in shows a
    // working button rather than a lens that can never move.
    bool canZoomIn = true;
    bool canZoomOut = true;
    // The window facts behind the marks a toggle-shaped command shows:
    // the state the app is actually in, not what the command would do.
    // Both shells fill them from the source each toggle writes, so a
    // pressed button and its menu checkmark cannot disagree.
    bool wrap = true;
    bool outlineVisible = false;
    bool darkMode = false;
    bool analyticsEnabled = false;
    bool lineNumbers = false;
};

// What a toggle-shaped command should show beside its name.
//
// None means the command is not a mark: it acts and forgets (Find,
// Save). On and Off are the two states a checkmark or a pressed ribbon
// button can draw. The answer comes from the one Context both shells
// fill, so the ribbon and the menu bar read the same truth.
enum class Mark : uint8_t { None, Off, On };

// The mark for a command, from the shared window facts. The document
// marks (bold, a heading level, a list) are not here: they come from the
// caret's format state, which is the controller's answer, not a window
// fact.
Mark Checked(CommandId id, const Context& ctx);

// What a command needs. Every field is a gate the context must satisfy.
struct Requirements {
    // False when the table grew a command this header has not classified
    // yet; the test fails on it rather than shipping a live button.
    bool known = true;
    bool needsDocument = false;
    bool needsEditing = false;
    // Markdown formatting: refused in a diagram document and inside code.
    bool needsMarkdown = false;
    // The command changes the text, so a read-only document has no place
    // for it. needsEditing covers the mode; this one covers the kind.
    bool needsWritable = false;
    // Acts on one CSV record: the document is a table, the mode is editing,
    // and the caret is in the grid. The row commands of a markdown table are
    // a different thing and are gated by their TableNeed.
    bool needsCellRecord = false;
    // Acts inside a .json container of one kind: a member needs an object,
    // an element needs an array, and a rename needs the caret in key text.
    // All three also need the .json kind and the mode.
    bool needsJsonMember = false;
    bool needsJsonElement = false;
    bool needsJsonRename = false;
    bool needsJsonFold = false;
    bool needsSelection = false;
    bool needsQuery = false;
    bool needsUndo = false;
    bool needsRedo = false;
    bool needsHeadings = false;
    // Insert Table acts OUTSIDE a table: a table may not hold a table.
    bool outsideTable = false;
    TableNeed table = TableNeed::None;
    // The zoom commands answer from the zoom range, so the button at the
    // end of the range stands down (zoom guide).
    bool zoomIn = false;
    bool zoomOut = false;
    // The command only acts on an open .json document (the "Open in
    // JSON Editor Online" hand-off).
    bool needsJson = false;
};

// The requirements of one command. Total over the command table, with
// known = false for anything it has not seen.
const Requirements& RequirementsOf(CommandId id);

// Whether the command can act in this context.
bool Enabled(CommandId id, const Context& ctx);

// The one rule for a hit target that exists only as pixels drawn from the
// document: a table's column filter button, a JSON fold mark, a link
// inside a diagram. Such a target is live only while the document is the
// thing on screen. The welcome screen holds no document even when the
// shell still has one loaded behind it (the mac window keeps its buffer
// when the reader goes home), and the source view replaces the rendered
// page with the bytes, so in either case the target is not drawn and must
// not answer a press. Both shells ask this before they run a document hit
// test, so a target added to that path later has one rule to obey instead
// of an example to copy.
bool DocumentHitTargetsLive(const Context& ctx);

// The same rule where a shell has only the two window facts in hand and
// building a full Context would cost a walk of the document.
bool DocumentHitTargetsLive(bool welcome, bool sourceView);

// Fills the document half of the context from the shared controller:
// the mode, the file kind, the caret's code and table context, the
// selection, the history, the headings. The shell fills the rest.
Context FromDocument(DocumentController& controller);

}  // namespace commands
