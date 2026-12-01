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
    bool csvHeader = false;
    // The document came from a standalone .json file: a pretty-printed
    // tree view, read only. Editing a .json happens in the source view
    // (owner decision, 2026-11-30), and it is the only document kind the
    // "Open in JSON Editor Online" command acts on.
    bool jsonDocument = false;
    // The source view has replaced the rendered page: the same document,
    // shown as its bytes. Both shells have one now, and a .json is edited
    // there.
    bool sourceView = false;
    // The caret sits in a code-like block: a fence, an indented block or
    // a diagram inside a markdown document.
    bool inCode = false;
    // The caret sits in the form of code the code toggle can take away: a
    // fenced or indented code block. A diagram and a .json row are code
    // too, but their source is wrapped in a fence the file kind owns, so
    // toggling there would unwrap something the reader never wrote as a
    // fence.
    bool inCodeText = false;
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

// The block the caret sits in, as the format bar names it.
//
// Enabled answers whether a control can act; the bar also has to show
// where the caret is. The block-style popup and the `</>` control (the
// Code command) answer from this one place, so the Windows format group
// and the mac format bar cannot disagree about the caret's block:
//
//   TextStyle  a paragraph or a heading: the popup names Body Text or the
//              heading level, and the `</>` control is the inline mark.
//   Code       a fence, an indented block or a diagram: the popup names
//              Code, and the `</>` control stands for that block, so it
//              draws pressed while the caret is in it.
//   Table      a CSV table: a structure the bar cannot format at all.
//   Json       a .json document: the same.
//
// Table and Json never claim Body Text, because the text under the caret
// is not a page with markdown around it.
enum class BarBlock : uint8_t { TextStyle, Code, Table, Json };

// The block the caret sits in, as the format bar names it.
BarBlock BlockOf(const Context& ctx);

// What a command needs. Every field is a gate the context must satisfy.
struct Requirements {
    // False when the table grew a command this header has not classified
    // yet; the test fails on it rather than shipping a live button.
    bool known = true;
    bool needsDocument = false;
    bool needsEditing = false;
    // Markdown formatting: refused in a diagram document and inside code.
    bool needsMarkdown = false;
    // The one markdown command that still acts inside a code block: the
    // code toggle, because it is the block's own toggle and a press has
    // to be able to take the block away. Every other markdown command
    // stays refused there.
    bool codeToggle = false;
    // The command changes the text, so a read-only document has no place
    // for it. needsEditing covers the mode; this one covers the kind.
    bool needsWritable = false;
    // Acts on one CSV record: the document is a table, the mode is editing,
    // and the caret is in the grid. The row commands of a markdown table are
    // a different thing and are gated by their TableNeed.
    bool needsCellRecord = false;
    bool needsSelection = false;
    bool needsQuery = false;
    bool needsUndo = false;
    bool needsRedo = false;
    bool needsHeadings = false;
    // Insert Table acts OUTSIDE a table: a table may not hold a table.
    bool outsideTable = false;
    // The command rewrites the line's block marker: a heading level, a
    // list bullet, a quote marker. A markdown table cell is a field
    // inside the row's line, not a paragraph, so the command has no line
    // to rewrite there and a rewrite breaks the table. Code is not here:
    // in a cell it is the inline mark.
    bool outsideTableCell = false;
    TableNeed table = TableNeed::None;
    // The zoom commands answer from the zoom range, so the button at the
    // end of the range stands down (zoom guide).
    bool zoomIn = false;
    bool zoomOut = false;
    // The command only acts on an open CSV/TSV table.
    bool needsTable = false;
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
