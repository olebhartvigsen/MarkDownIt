// Command state tests: which commands can act, and where.
//
// The command table names every command once. commandstate.h answers when
// each of them is available, and three surfaces read that answer: the
// Windows ribbon, the mac menu bar and the mac format bar and toolbar.
// These tests hold the answer to the three axes the design names (the
// surface, the mode and the file), and they fail when a command is added
// to the table without a requirements row, so a new button cannot ship
// live in a place where it cannot act.
//
// Build like the other portable suites:
//   g++ -std=c++17 -Wall -Wextra -I tests -I src -I third_party/md4c
//       tests/test_main.cpp tests/commandstate_test.cpp src/commandstate.cpp
//       src/documentcontroller.cpp src/parser.cpp third_party/md4c/md4c.c ...

#include "gtest_lite.h"

#include "commandstate.h"
#include "commands.h"
#include "documentcontroller.h"
#include "parser.h"

#include <string>

namespace {

// A document with no welcome screen, opened for reading.
commands::Context Reading() {
    commands::Context ctx;
    ctx.welcome = false;
    return ctx;
}

// The same document, in edit mode.
commands::Context Editing() {
    commands::Context ctx = Reading();
    ctx.editing = true;
    return ctx;
}

// A diagram file opened in edit mode: the buffer is one synthetic fence.
commands::Context Diagram() {
    commands::Context ctx = Editing();
    ctx.diagram = true;
    ctx.inCode = true;
    // A diagram document still has a history and a find bar; only the
    // markdown commands stand down.
    ctx.canUndo = true;
    ctx.findHasQuery = true;
    return ctx;
}

// The markdown commands that must stand down inside code and in a
// diagram document: the inline marks, the block commands and Insert
// Table. Undo, the clipboard, Find and the marker do not belong here.
const commands::CommandId kMarkdownCommands[] = {
    commands::CommandId::Bold,
    commands::CommandId::Italic,
    commands::CommandId::Strike,
    commands::CommandId::Code,
    commands::CommandId::Link,
    commands::CommandId::ClearFormat,
    commands::CommandId::BodyText,
    commands::CommandId::Heading1,
    commands::CommandId::Heading2,
    commands::CommandId::Heading3,
    commands::CommandId::Heading4,
    commands::CommandId::Heading5,
    commands::CommandId::Heading6,
    commands::CommandId::Bullets,
    commands::CommandId::Numbering,
    commands::CommandId::Quote,
    commands::CommandId::Indent,
    commands::CommandId::Outdent,
    commands::CommandId::InsertTable,
};

// What still works in a diagram document: the history, the clipboard,
// the files, find, the marker and the view.
const commands::CommandId kDiagramKeeps[] = {
    commands::CommandId::Save,
    commands::CommandId::Undo,
    commands::CommandId::Cut,
    commands::CommandId::Copy,
    commands::CommandId::Paste,
    commands::CommandId::Find,
    commands::CommandId::FindNext,
    commands::CommandId::Mark,
    commands::CommandId::SourceView,
    commands::CommandId::EditToggle,
    commands::CommandId::ZoomReset,
};

// A CSV table's cells are edited one field at a time (plan 2026-11-29,
// slice 1). The mode switch, the save and the two history steps are live;
// every command that writes the whole text still stands down.
TEST(CommandState, ATableDocumentCarriesOnlyTheCellEditCommands) {
    using commands::CommandId;
    commands::Context ctx = Reading();
    ctx.tableDocument = true;

    // The way in, and the way back out: the mode switch acts on the kind now.
    EXPECT_TRUE(Enabled(CommandId::EditToggle, ctx));
    // Save waits for edit mode like everywhere else; the mode is where the
    // history starts, so undo has nothing to do yet.
    EXPECT_FALSE(Enabled(CommandId::Save, ctx));

    commands::Context editing = Editing();
    editing.tableDocument = true;
    EXPECT_TRUE(Enabled(CommandId::EditToggle, editing));
    EXPECT_TRUE(Enabled(CommandId::Save, editing));
    editing.canUndo = true;
    editing.canRedo = true;
    EXPECT_TRUE(Enabled(CommandId::Undo, editing));
    EXPECT_TRUE(Enabled(CommandId::Redo, editing));

    // Everything that writes the text as a whole, or means markdown, or is
    // a markdown table command, keeps the answer it had before the cells.
    EXPECT_FALSE(Enabled(CommandId::Bold, editing));
    EXPECT_FALSE(Enabled(CommandId::Heading1, editing));
    EXPECT_FALSE(Enabled(CommandId::InsertTable, editing));
    EXPECT_FALSE(Enabled(CommandId::AddRowAbove, editing));
    EXPECT_FALSE(Enabled(CommandId::Replace, editing));
    // Cut and paste are cell bounded writes: a paste writes records through
    // the shared planner, and a cut needs a selection inside one field
    // (plan slice 5).
    EXPECT_TRUE(Enabled(CommandId::Paste, editing));
    EXPECT_FALSE(Enabled(CommandId::Cut, editing));
    commands::Context withSelection = editing;
    withSelection.hasSelection = true;
    EXPECT_TRUE(Enabled(CommandId::Cut, withSelection));
    EXPECT_FALSE(Enabled(CommandId::Outline, ctx));

    // The CSV record commands are the one structural write a table has so
    // far: they need the mode and a caret in the grid.
    EXPECT_FALSE(Enabled(CommandId::CsvAddRow, ctx));
    editing.inTable = true;
    EXPECT_TRUE(Enabled(CommandId::CsvAddRow, editing));
    EXPECT_TRUE(Enabled(CommandId::CsvAddRowAbove, editing));
    EXPECT_TRUE(Enabled(CommandId::CsvRemoveRow, editing));
    // The CSV column commands share the same gate: a table, the mode, and a
    // caret in the grid.
    EXPECT_TRUE(Enabled(CommandId::CsvAddColumn, editing));
    EXPECT_TRUE(Enabled(CommandId::CsvAddColumnLeft, editing));
    EXPECT_TRUE(Enabled(CommandId::CsvRemoveColumn, editing));
    // Outside the grid there is no record to act on.
    commands::Context outside = editing;
    outside.inTable = false;
    EXPECT_FALSE(Enabled(CommandId::CsvAddRow, outside));
    EXPECT_FALSE(Enabled(CommandId::CsvRemoveRow, outside));
    EXPECT_FALSE(Enabled(CommandId::CsvAddColumn, outside));
    EXPECT_FALSE(Enabled(CommandId::CsvRemoveColumn, outside));
    // A markdown document has rows, but not records.
    EXPECT_FALSE(Enabled(CommandId::CsvAddRow, Editing()));
    EXPECT_FALSE(Enabled(CommandId::CsvAddColumn, Editing()));
    EXPECT_FALSE(Enabled(CommandId::CsvRemoveColumn, Editing()));
    // The markdown column commands stay down in a table document, so the
    // two sets never answer for each other.
    EXPECT_FALSE(Enabled(CommandId::AddColumn, editing));
    EXPECT_FALSE(Enabled(CommandId::RemoveColumn, editing));

    // Reading a table still works: it is what the document is for.
    EXPECT_TRUE(Enabled(CommandId::ZoomIn, ctx));
    // Find too: a table draws its cells, each cell carries the map from
    // its drawn text back to the file, and the wash is painted in the
    // cell. Only displayed text is searched, so a filtered row is not
    // counted (find_table_test.cpp holds the search to that rule).
    EXPECT_TRUE(Enabled(CommandId::Find, ctx));
    // The source view is a view, not a write: it shows the bytes the file
    // holds, which is exactly what a reader of a table may want to check.
    EXPECT_TRUE(Enabled(CommandId::SourceView, ctx));

    commands::Context selected = ctx;
    selected.hasSelection = true;
    EXPECT_TRUE(Enabled(CommandId::Copy, selected));

    // The same context with editing off and a table in the caret is not
    // enough on its own: the kind is what decides.
    commands::Context markdown = Reading();
    markdown.tableDocument = false;
    markdown.editing = true;
    markdown.inTable = true;
    markdown.tableAddRowAbove = true;
    EXPECT_TRUE(Enabled(CommandId::AddRowAbove, markdown));
}

}  // namespace

TEST(CommandState, EveryCommandCarriesRequirements) {
    // The table grew a command: give it a row in RequirementsOf instead
    // of letting it fall through to the unknown answer (which greys it
    // everywhere, silently).
    int rows = 0;
    for (const commands::CommandSpec& spec : commands::kCommands) {
        const commands::Requirements& req = commands::RequirementsOf(spec.id);
        EXPECT_TRUE(req.known);
        ++rows;
    }
    EXPECT_TRUE(rows > 60);
}

TEST(CommandState, MutatingCommandsNeedEditMode) {
    // The invariant behind the old mac selector list and the old ribbon
    // gates: a command that changes the document never acts in view
    // mode, and never on the welcome screen.
    for (const commands::CommandSpec& spec : commands::kCommands) {
        if (!spec.mutating) continue;
        const commands::Requirements& req = commands::RequirementsOf(spec.id);
        EXPECT_TRUE(req.known);
        EXPECT_TRUE(req.needsEditing);
        EXPECT_TRUE(req.needsDocument);
    }
}

TEST(CommandState, WelcomeScreenHoldsNoDocument) {
    commands::Context welcome;  // welcome = true, nothing else
    EXPECT_FALSE(Enabled(commands::CommandId::Save, welcome));
    EXPECT_FALSE(Enabled(commands::CommandId::Reload, welcome));
    EXPECT_FALSE(Enabled(commands::CommandId::Bold, welcome));
    EXPECT_FALSE(Enabled(commands::CommandId::Find, welcome));
    EXPECT_FALSE(Enabled(commands::CommandId::ZoomIn, welcome));
    EXPECT_FALSE(Enabled(commands::CommandId::EditToggle, welcome));
    EXPECT_FALSE(Enabled(commands::CommandId::Copy, welcome));
    // The screen itself is a place to go, and the app commands stay.
    EXPECT_TRUE(Enabled(commands::CommandId::ViewRecent, welcome));
    EXPECT_TRUE(Enabled(commands::CommandId::New, welcome));
    EXPECT_TRUE(Enabled(commands::CommandId::Open, welcome));
    EXPECT_TRUE(Enabled(commands::CommandId::ImportWord, welcome));
    EXPECT_TRUE(Enabled(commands::CommandId::Settings, welcome));
    EXPECT_TRUE(Enabled(commands::CommandId::Help, welcome));
}

TEST(CommandState, DocumentHitTargetsAreLiveOnlyWhileTheDocumentIsOnScreen) {
    // A target that exists only as pixels drawn from the document (a
    // table's column filter button, a JSON fold mark, a link inside a
    // diagram) is live only while that document is the thing on screen.
    // This is the decision the two click paths ask before they run a
    // document hit test: the mac window keeps the buffer when the reader
    // goes home, so a CSV is still loaded behind the welcome screen and
    // its filter buttons used to answer a press there.
    commands::Context ctx = Reading();
    ctx.tableDocument = true;
    EXPECT_TRUE(commands::DocumentHitTargetsLive(ctx));

    // Home, with the same table still loaded: the document half of the
    // context still reports a table, and the filter buttons stand down
    // because nothing of the table is drawn.
    ctx.welcome = true;
    EXPECT_TRUE(ctx.tableDocument);
    EXPECT_FALSE(commands::DocumentHitTargetsLive(ctx));

    // Home is dismissed with the same document: the buttons come back.
    ctx.welcome = false;
    EXPECT_TRUE(commands::DocumentHitTargetsLive(ctx));

    // The JSON fold marks sit on the same path and obey the same rule.
    ctx.tableDocument = false;
    ctx.jsonDocument = true;
    ctx.welcome = true;
    EXPECT_FALSE(commands::DocumentHitTargetsLive(ctx));
    ctx.welcome = false;
    EXPECT_TRUE(commands::DocumentHitTargetsLive(ctx));

    // The Windows source view replaces the rendered page the same way the
    // welcome screen replaces the document, so a target in it is dead too.
    EXPECT_FALSE(commands::DocumentHitTargetsLive(false, true));
    EXPECT_FALSE(commands::DocumentHitTargetsLive(true, false));
    EXPECT_TRUE(commands::DocumentHitTargetsLive(false, false));
}

TEST(CommandState, ViewModeKeepsReadingAndCopying) {
    commands::Context ctx = Reading();
    ctx.hasSelection = true;
    ctx.canUndo = true;
    // Reading: find, copy, mark, zoom, the view switches, export.
    EXPECT_TRUE(Enabled(commands::CommandId::Copy, ctx));
    EXPECT_TRUE(Enabled(commands::CommandId::Find, ctx));
    EXPECT_TRUE(Enabled(commands::CommandId::Mark, ctx));
    EXPECT_TRUE(Enabled(commands::CommandId::ZoomIn, ctx));
    EXPECT_TRUE(Enabled(commands::CommandId::SourceView, ctx));
    EXPECT_TRUE(Enabled(commands::CommandId::ExportPdf, ctx));
    EXPECT_TRUE(Enabled(commands::CommandId::SaveAs, ctx));
    // Writing: every mutation stands down, save included, because in
    // view mode nothing can have changed.
    EXPECT_FALSE(Enabled(commands::CommandId::Save, ctx));
    EXPECT_FALSE(Enabled(commands::CommandId::Paste, ctx));
    EXPECT_FALSE(Enabled(commands::CommandId::Cut, ctx));
    EXPECT_FALSE(Enabled(commands::CommandId::Bold, ctx));
    EXPECT_FALSE(Enabled(commands::CommandId::Undo, ctx));
    EXPECT_FALSE(Enabled(commands::CommandId::Replace, ctx));
    EXPECT_FALSE(Enabled(commands::CommandId::InsertTable, ctx));
}

TEST(CommandState, EditModeArmsTheFormatCommands) {
    commands::Context ctx = Editing();
    for (commands::CommandId id : kMarkdownCommands) {
        if (id == commands::CommandId::ClearFormat) continue;
        EXPECT_TRUE(Enabled(id, ctx));
    }
    EXPECT_TRUE(Enabled(commands::CommandId::Save, ctx));
    EXPECT_TRUE(Enabled(commands::CommandId::Paste, ctx));
    // A selection is a precondition for these two, not the mode.
    EXPECT_FALSE(Enabled(commands::CommandId::ClearFormat, ctx));
    ctx.hasSelection = true;
    EXPECT_TRUE(Enabled(commands::CommandId::ClearFormat, ctx));
    EXPECT_TRUE(Enabled(commands::CommandId::Cut, ctx));
    EXPECT_TRUE(Enabled(commands::CommandId::Copy, ctx));
    EXPECT_TRUE(Enabled(commands::CommandId::Mark, ctx));
}

TEST(CommandState, CopyAndCutNeedASelection) {
    commands::Context ctx = Editing();
    EXPECT_FALSE(Enabled(commands::CommandId::Copy, ctx));
    EXPECT_FALSE(Enabled(commands::CommandId::Cut, ctx));
    EXPECT_FALSE(Enabled(commands::CommandId::Mark, ctx));
    ctx.hasSelection = true;
    EXPECT_TRUE(Enabled(commands::CommandId::Copy, ctx));
    EXPECT_TRUE(Enabled(commands::CommandId::Cut, ctx));
    EXPECT_TRUE(Enabled(commands::CommandId::Mark, ctx));
}

TEST(CommandState, UndoFollowsTheHistory) {
    commands::Context ctx = Editing();
    EXPECT_FALSE(Enabled(commands::CommandId::Undo, ctx));
    EXPECT_FALSE(Enabled(commands::CommandId::Redo, ctx));
    ctx.canUndo = true;
    EXPECT_TRUE(Enabled(commands::CommandId::Undo, ctx));
    ctx.canRedo = true;
    EXPECT_TRUE(Enabled(commands::CommandId::Redo, ctx));
}

TEST(CommandState, DiagramDocumentTakesTheMarkdownCommands) {
    // A standalone .mmd or .svg file is one synthetic fence around bare
    // diagram source: the buffer is text, but markdown formatting in it
    // would corrupt the picture the fence draws.
    commands::Context ctx = Diagram();
    ctx.hasSelection = true;
    for (commands::CommandId id : kMarkdownCommands) {
        EXPECT_FALSE(Enabled(id, ctx));
    }
    for (commands::CommandId id : kDiagramKeeps) {
        EXPECT_TRUE(Enabled(id, ctx));
    }
    // Editing the source text still works: the clipboard, the history
    // and replace are text operations, not markdown ones.
    EXPECT_TRUE(Enabled(commands::CommandId::Replace, ctx));
}

TEST(CommandState, CodeBlockTakesTheMarkdownCommands) {
    // The same rule inside a markdown document: a caret in a fence has
    // no markdown around it to change.
    commands::Context ctx = Editing();
    ctx.inCode = true;
    EXPECT_FALSE(Enabled(commands::CommandId::Bold, ctx));
    EXPECT_FALSE(Enabled(commands::CommandId::Heading1, ctx));
    EXPECT_FALSE(Enabled(commands::CommandId::Bullets, ctx));
    EXPECT_FALSE(Enabled(commands::CommandId::Quote, ctx));
    EXPECT_FALSE(Enabled(commands::CommandId::Indent, ctx));
    EXPECT_FALSE(Enabled(commands::CommandId::InsertTable, ctx));
    // Where each "not in code" gate must keep the other axes intact.
    ctx.inCode = false;
    EXPECT_TRUE(Enabled(commands::CommandId::Bold, ctx));
}

TEST(CommandState, TableCommandsFollowTheCaret) {
    commands::Context ctx = Editing();
    // Outside a table only Insert Table acts, and inside one it stops.
    EXPECT_TRUE(Enabled(commands::CommandId::InsertTable, ctx));
    EXPECT_FALSE(Enabled(commands::CommandId::AddRow, ctx));
    EXPECT_FALSE(Enabled(commands::CommandId::RemoveTable, ctx));
    ctx.inTable = true;
    EXPECT_FALSE(Enabled(commands::CommandId::InsertTable, ctx));
    EXPECT_FALSE(Enabled(commands::CommandId::AddRow, ctx));
    // A header row can take a row below it but cannot lose one, and the
    // last column cannot be removed.
    ctx.tableAddRowBelow = true;
    EXPECT_TRUE(Enabled(commands::CommandId::AddRow, ctx));
    EXPECT_FALSE(Enabled(commands::CommandId::AddRowAbove, ctx));
    EXPECT_FALSE(Enabled(commands::CommandId::RemoveRow, ctx));
    EXPECT_FALSE(Enabled(commands::CommandId::RemoveColumn, ctx));
    // Alignment and Delete Table act anywhere in the table.
    EXPECT_TRUE(Enabled(commands::CommandId::AlignLeft, ctx));
    EXPECT_TRUE(Enabled(commands::CommandId::AlignCenter, ctx));
    EXPECT_TRUE(Enabled(commands::CommandId::RemoveTable, ctx));
}

TEST(CommandState, FindStepsNeedAQuery) {
    commands::Context ctx = Reading();
    EXPECT_FALSE(Enabled(commands::CommandId::FindNext, ctx));
    EXPECT_FALSE(Enabled(commands::CommandId::FindPrevious, ctx));
    // Replace opens the bar where the query is typed, so it does not
    // wait for one; it waits for edit mode, which is where it can act.
    EXPECT_FALSE(Enabled(commands::CommandId::Replace, ctx));
    ctx.editing = true;
    EXPECT_TRUE(Enabled(commands::CommandId::Replace, ctx));
    EXPECT_FALSE(Enabled(commands::CommandId::FindNext, ctx));
    ctx.findHasQuery = true;
    EXPECT_TRUE(Enabled(commands::CommandId::FindNext, ctx));
    EXPECT_TRUE(Enabled(commands::CommandId::FindPrevious, ctx));
}

TEST(CommandState, ZoomStopsAtTheRange) {
    commands::Context ctx = Reading();
    ctx.canZoomIn = false;
    ctx.canZoomOut = true;
    EXPECT_FALSE(Enabled(commands::CommandId::ZoomIn, ctx));
    EXPECT_TRUE(Enabled(commands::CommandId::ZoomOut, ctx));
    ctx.canZoomIn = true;
    ctx.canZoomOut = false;
    EXPECT_TRUE(Enabled(commands::CommandId::ZoomIn, ctx));
    EXPECT_FALSE(Enabled(commands::CommandId::ZoomOut, ctx));
    // Actual Size is always on offer with a document.
    EXPECT_TRUE(Enabled(commands::CommandId::ZoomReset, ctx));
}

TEST(CommandState, OutlineNeedsHeadings) {
    commands::Context ctx = Reading();
    EXPECT_FALSE(Enabled(commands::CommandId::Outline, ctx));
    ctx.hasHeadings = true;
    EXPECT_TRUE(Enabled(commands::CommandId::Outline, ctx));
}

TEST(CommandState, FromDocumentReadsTheController) {
    // A markdown document with a fence: outside it the markdown commands
    // stand, inside it they stand down.
    DocumentController controller;
    controller.LoadFile("text\n\n```\ncode here\n```\n\nmore text\n", "a.md");
    ParseMarkdown(controller.buffer().Text(), controller.document());
    controller.SetEditing(true);

    commands::Context ctx = commands::FromDocument(controller);
    EXPECT_FALSE(ctx.welcome);
    EXPECT_TRUE(ctx.editing);
    EXPECT_FALSE(ctx.diagram);
    EXPECT_FALSE(ctx.hasSelection);
    EXPECT_FALSE(ctx.inTable);
    EXPECT_FALSE(ctx.hasHeadings);
    EXPECT_FALSE(ctx.inCode);
    EXPECT_TRUE(Enabled(commands::CommandId::Bold, ctx));

    // The caret moves into the fence.
    controller.selection().active.offset = 8;
    ctx = commands::FromDocument(controller);
    EXPECT_TRUE(ctx.inCode);
    EXPECT_FALSE(Enabled(commands::CommandId::Bold, ctx));

    // A heading gives the outline something to list.
    DocumentController headed;
    headed.LoadFile("# Title\n\ntext\n", "b.md");
    ParseMarkdown(headed.buffer().Text(), headed.document());
    headed.SetEditing(true);
    const commands::Context hctx = commands::FromDocument(headed);
    EXPECT_TRUE(hctx.hasHeadings);
    EXPECT_TRUE(Enabled(commands::CommandId::Outline, hctx));

    // A standalone .mmd file arrives wrapped in its own fence, so the
    // whole buffer is a diagram whatever the caret does.
    DocumentController diagram;
    diagram.LoadFile("flowchart TD\n    A --> B\n", "c.mmd");
    ParseMarkdown(diagram.buffer().Text(), diagram.document());
    diagram.SetEditing(true);
    const commands::Context dctx = commands::FromDocument(diagram);
    EXPECT_TRUE(dctx.diagram);
    EXPECT_FALSE(Enabled(commands::CommandId::Bold, dctx));
    EXPECT_FALSE(Enabled(commands::CommandId::Heading1, dctx));

    // A standalone .svg file is the same shape.
    DocumentController svg;
    svg.LoadFile("<svg xmlns=\"http://www.w3.org/2000/svg\"></svg>\n", "d.svg");
    ParseMarkdown(svg.buffer().Text(), svg.document());
    svg.SetEditing(true);
    const commands::Context sctx = commands::FromDocument(svg);
    EXPECT_TRUE(sctx.diagram);
    EXPECT_FALSE(Enabled(commands::CommandId::Bullets, sctx));
}

// A .json file is read-only like a table document, and
// OpenInJsonEditor is the one command that needs it.
TEST(CommandState, AJsonDocumentCarriesOnlyTheScalarEditCommands) {
    using commands::CommandId;
    commands::Context ctx = Reading();
    ctx.jsonDocument = true;

    // The mode switch now acts on the kind, and save waits for edit mode
    // like everywhere else.
    EXPECT_TRUE(Enabled(CommandId::EditToggle, ctx));
    EXPECT_FALSE(Enabled(CommandId::Save, ctx));

    commands::Context editing = Editing();
    editing.jsonDocument = true;
    EXPECT_TRUE(Enabled(CommandId::EditToggle, editing));
    EXPECT_TRUE(Enabled(CommandId::Save, editing));
    editing.canUndo = true;
    editing.canRedo = true;
    EXPECT_TRUE(Enabled(CommandId::Undo, editing));
    EXPECT_TRUE(Enabled(CommandId::Redo, editing));

    // Nothing that writes the text as a whole, means markdown, or is a table
    // command comes back with the scalars.
    EXPECT_FALSE(Enabled(CommandId::Bold, editing));
    EXPECT_FALSE(Enabled(CommandId::Heading1, editing));
    EXPECT_FALSE(Enabled(CommandId::InsertTable, editing));
    EXPECT_FALSE(Enabled(CommandId::AddRowAbove, editing));
    EXPECT_FALSE(Enabled(CommandId::Replace, editing));
    EXPECT_FALSE(Enabled(CommandId::Paste, editing));
    EXPECT_FALSE(Enabled(CommandId::Cut, editing));
    EXPECT_FALSE(Enabled(CommandId::Outline, ctx));

    // The view and the hand-off are unchanged.
    EXPECT_TRUE(Enabled(CommandId::SourceView, ctx));
    EXPECT_TRUE(Enabled(CommandId::OpenInJsonEditor, ctx));
    // Find is a read: the view draws text, so it can be searched.
    EXPECT_TRUE(Enabled(CommandId::Find, ctx));

    commands::Context notJson = Reading();
    EXPECT_FALSE(Enabled(CommandId::OpenInJsonEditor, notJson));

    commands::Context welcome;
    EXPECT_FALSE(Enabled(CommandId::OpenInJsonEditor, welcome));
}

// The JSON structure commands (plan 2026-11-29, slice 6) follow the caret's
// container: a member needs an object, an element needs an array, and a
// rename needs key text. Each of the three is a fact in the context, so a
// shell never decides by file kind.
TEST(CommandState, JsonStructureCommandsFollowTheCaretContainer) {
    using commands::CommandId;
    commands::Context editing = Editing();
    editing.jsonDocument = true;

    // In edit mode but with no container fact, all five stand down.
    EXPECT_FALSE(Enabled(CommandId::JsonAddMember, editing));
    EXPECT_FALSE(Enabled(CommandId::JsonRemoveMember, editing));
    EXPECT_FALSE(Enabled(CommandId::JsonAddElement, editing));
    EXPECT_FALSE(Enabled(CommandId::JsonRemoveElement, editing));
    EXPECT_FALSE(Enabled(CommandId::JsonRenameKey, editing));

    // In an object: the two member commands only.
    editing.jsonInObject = true;
    EXPECT_TRUE(Enabled(CommandId::JsonAddMember, editing));
    EXPECT_TRUE(Enabled(CommandId::JsonRemoveMember, editing));
    EXPECT_FALSE(Enabled(CommandId::JsonAddElement, editing));
    EXPECT_FALSE(Enabled(CommandId::JsonRemoveElement, editing));
    EXPECT_FALSE(Enabled(CommandId::JsonRenameKey, editing));

    // In an array: the two element commands only.
    editing.jsonInObject = false;
    editing.jsonInArray = true;
    EXPECT_FALSE(Enabled(CommandId::JsonAddMember, editing));
    EXPECT_TRUE(Enabled(CommandId::JsonAddElement, editing));
    EXPECT_TRUE(Enabled(CommandId::JsonRemoveElement, editing));
    EXPECT_FALSE(Enabled(CommandId::JsonRenameKey, editing));

    // At a member a rename resolves: the rename only. The flag is the
    // answer `DocumentController::JsonRenameTarget` gives, so its own
    // test below pins the caret positions behind it.
    editing.jsonInArray = false;
    editing.jsonRenameTarget = true;
    EXPECT_TRUE(Enabled(CommandId::JsonRenameKey, editing));
    EXPECT_FALSE(Enabled(CommandId::JsonAddMember, editing));
    EXPECT_FALSE(Enabled(CommandId::JsonAddElement, editing));

    // Read mode stands the five down even with a container fact.
    commands::Context reading = Reading();
    reading.jsonDocument = true;
    reading.jsonInObject = true;
    reading.jsonInArray = true;
    reading.jsonRenameTarget = true;
    EXPECT_FALSE(Enabled(CommandId::JsonAddMember, reading));
    EXPECT_FALSE(Enabled(CommandId::JsonRemoveMember, reading));
    EXPECT_FALSE(Enabled(CommandId::JsonAddElement, reading));
    EXPECT_FALSE(Enabled(CommandId::JsonRemoveElement, reading));
    EXPECT_FALSE(Enabled(CommandId::JsonRenameKey, reading));

    // A CSV table cannot borrow any of them, and a .json document cannot
    // borrow the CSV record commands.
    commands::Context table = Editing();
    table.tableDocument = true;
    table.inTable = true;
    table.jsonInObject = true;
    table.jsonInArray = true;
    table.jsonRenameTarget = true;
    EXPECT_FALSE(Enabled(CommandId::JsonAddMember, table));
    EXPECT_FALSE(Enabled(CommandId::JsonAddElement, table));
    EXPECT_FALSE(Enabled(CommandId::JsonRenameKey, table));
    EXPECT_TRUE(Enabled(CommandId::CsvAddRow, table));
    EXPECT_FALSE(Enabled(CommandId::CsvAddRow, editing));
    // The markdown table commands stay down in both kinds.
    EXPECT_FALSE(Enabled(CommandId::AddRowAbove, editing));
}

// The Rename JSON Key gate (menu review L3): the item must be live
// wherever `BeginJsonRename` resolves a member, because that is what the
// command acts on. The carets below are the ones the handler walks:
// inside the key, at the value, and beside them a caret the handler
// refuses, plus a caret outside the document.
TEST(CommandState, RenameJsonKeyIsLiveWhereTheRenameResolves) {
    using commands::CommandId;

    // The flag alone is the answer: a member, the .json kind and edit
    // mode. Without the member fact the item is down, and outside the
    // document it is down whatever else says otherwise.
    commands::Context ctx = Editing();
    ctx.jsonDocument = true;
    EXPECT_FALSE(Enabled(CommandId::JsonRenameKey, ctx));
    ctx.jsonRenameTarget = true;
    EXPECT_TRUE(Enabled(CommandId::JsonRenameKey, ctx));
    ctx.editing = false;
    EXPECT_FALSE(Enabled(CommandId::JsonRenameKey, ctx));
    ctx.editing = true;
    ctx.jsonDocument = false;
    EXPECT_FALSE(Enabled(CommandId::JsonRenameKey, ctx));

    DocumentController json;
    json.LoadFile("{\"a\": 1}", "e.json");
    json.SetEditing(true);
    const std::string text = json.buffer().Text();
    const std::uint32_t keyAt =
        static_cast<std::uint32_t>(text.find("\"a\""));
    const std::uint32_t valueAt = static_cast<std::uint32_t>(
        text.find('1', keyAt));

    // Inside the key's text: live.
    json.selection().Collapse(CaretPos{keyAt + 1});
    commands::Context inKey = commands::FromDocument(json);
    EXPECT_TRUE(inKey.jsonRenameTarget);
    EXPECT_TRUE(Enabled(CommandId::JsonRenameKey, inKey));

    // In the member's value: also live. The handler resolves the member
    // from a caret anywhere in it, so the old key-only gate greyed the
    // item where the command would have acted.
    json.selection().Collapse(CaretPos{valueAt});
    commands::Context inValue = commands::FromDocument(json);
    EXPECT_TRUE(inValue.jsonRenameTarget);
    EXPECT_TRUE(Enabled(CommandId::JsonRenameKey, inValue));

    // In an array's value there is no key to rename, so the item is
    // down: the same answer `MemberKey` gives.
    DocumentController array;
    array.LoadFile("[1, 2]", "e.json");
    array.SetEditing(true);
    array.selection().Collapse(
        CaretPos{static_cast<std::uint32_t>(array.buffer().Text().find('1'))});
    commands::Context inArray = commands::FromDocument(array);
    EXPECT_FALSE(inArray.jsonRenameTarget);
    EXPECT_FALSE(Enabled(CommandId::JsonRenameKey, inArray));

    // Outside the document, before the synthetic fence: down.
    json.selection().Collapse(CaretPos{0});
    commands::Context outside = commands::FromDocument(json);
    EXPECT_FALSE(outside.jsonRenameTarget);
    EXPECT_FALSE(Enabled(CommandId::JsonRenameKey, outside));
}

// Fold (menu review L4) closes the container whose row the caret is on,
// so its gate wants a foldable row there and nothing else will do.
TEST(CommandState, JsonFoldNeedsAFoldableRowAtTheCaret) {
    using commands::CommandId;
    commands::Context ctx = Editing();
    ctx.jsonDocument = true;
    EXPECT_FALSE(Enabled(CommandId::JsonFold, ctx));
    ctx.jsonFoldTarget = true;
    EXPECT_TRUE(Enabled(CommandId::JsonFold, ctx));
    ctx.jsonDocument = false;
    EXPECT_FALSE(Enabled(CommandId::JsonFold, ctx));

    DocumentController json;
    json.LoadFile("{\"a\": {\"b\": 1}}", "e.json");
    json.SetEditing(true);
    const std::string text = json.buffer().Text();
    const std::uint32_t innerBrace = static_cast<std::uint32_t>(
        text.find('{', text.find('{') + 1));
    json.selection().Collapse(CaretPos{innerBrace});
    const commands::Context onContainer = commands::FromDocument(json);
    EXPECT_TRUE(onContainer.jsonFoldTarget);
    EXPECT_TRUE(Enabled(CommandId::JsonFold, onContainer));

    // The row the caret resolves is the inner member, not the root.
    std::string path;
    EXPECT_TRUE(json.JsonFoldAtCaret(&path));
    EXPECT_EQ(path, std::string("/a"));

    // A leaf row has nothing to fold, and neither has prose outside a
    // container.
    const std::uint32_t leaf = static_cast<std::uint32_t>(
        text.find('1', text.find('b')));
    json.selection().Collapse(CaretPos{leaf});
    EXPECT_FALSE(commands::FromDocument(json).jsonFoldTarget);
    EXPECT_FALSE(Enabled(CommandId::JsonFold, commands::FromDocument(json)));

    json.selection().Collapse(CaretPos{0});
    EXPECT_FALSE(Enabled(CommandId::JsonFold, commands::FromDocument(json)));
}

// The eight Windows keys that used to be spelled out in
// AppWindow::OnKeyDown (menu review F19) now come from the command
// table, so the key and the command are one fact.
TEST(CommandState, WindowsShortcutsAreCommandTableRows) {
    struct Key {
        std::uint32_t vk;
        bool ctrl;
        bool shift;
        commands::CommandId id;
    };
    const Key keys[] = {
        {0xBB, true, false, commands::CommandId::ZoomIn},
        {0x6B, true, false, commands::CommandId::ZoomIn},
        {0xBD, true, false, commands::CommandId::ZoomOut},
        {0x6D, true, false, commands::CommandId::ZoomOut},
        {0x30, true, false, commands::CommandId::ZoomReset},
        {0x60, true, false, commands::CommandId::ZoomReset},
        {0x4E, true, false, commands::CommandId::New},
        {0x46, true, false, commands::CommandId::Find},
        {0x48, true, false, commands::CommandId::Replace},
        {0x45, true, false, commands::CommandId::EditToggle},
        {0x4F, true, true, commands::CommandId::Outline},
    };
    for (const Key& key : keys) {
        const commands::CommandSpec* spec = commands::MatchWinAccelerator(
            key.vk, key.ctrl, key.shift);
        ASSERT_TRUE(spec != nullptr);
        EXPECT_EQ(static_cast<int>(spec->id), static_cast<int>(key.id));
    }
    // The modifiers are part of the row: Ctrl+Shift+E is not the mode
    // switch, and Ctrl+O stays Open rather than the outline toggle.
    const commands::CommandSpec* shifted =
        commands::MatchWinAccelerator(0x45, true, true);
    EXPECT_TRUE(shifted == nullptr ||
                shifted->id != commands::CommandId::EditToggle);
    const commands::CommandSpec* plainO =
        commands::MatchWinAccelerator(0x4F, true, false);
    EXPECT_TRUE(plainO == nullptr ||
                plainO->id != commands::CommandId::Outline);
}

TEST(CommandState, FromDocumentReadsJsonFileKind) {
    DocumentController json;
    json.LoadFile("{\"a\":1}", "e.json");
    ParseMarkdown(json.buffer().Text(), json.document());
    const commands::Context jctx = commands::FromDocument(json);
    EXPECT_TRUE(jctx.jsonDocument);
    EXPECT_TRUE(Enabled(commands::CommandId::OpenInJsonEditor, jctx));
    EXPECT_FALSE(Enabled(commands::CommandId::Bold, jctx));

    // The caret facts come from the controller's own walk of the body, so a
    // shell never guesses them: read mode reports none, a caret in the
    // object reports the object, and a caret in key text reports the key.
    EXPECT_FALSE(jctx.jsonInObject);
    json.SetEditing(true);
    json.selection().Collapse(
        CaretPos{static_cast<std::uint32_t>(json.buffer().Text().find("\"a\""))});
    const commands::Context inObject = commands::FromDocument(json);
    EXPECT_TRUE(inObject.jsonInObject);
    EXPECT_TRUE(Enabled(commands::CommandId::JsonAddMember, inObject));
    json.selection().Collapse(CaretPos{
        static_cast<std::uint32_t>(json.buffer().Text().find("\"a\"")) + 1});
    const commands::Context inKey = commands::FromDocument(json);
    EXPECT_TRUE(inKey.jsonRenameTarget);
    EXPECT_TRUE(Enabled(commands::CommandId::JsonRenameKey, inKey));

    DocumentController array;
    array.LoadFile("[1, 2]", "e.json");
    array.SetEditing(true);
    array.selection().Collapse(
        CaretPos{static_cast<std::uint32_t>(array.buffer().Text().find("1"))});
    const commands::Context inArray = commands::FromDocument(array);
    EXPECT_TRUE(inArray.jsonInArray);
    EXPECT_FALSE(inArray.jsonInObject);
    EXPECT_TRUE(Enabled(commands::CommandId::JsonAddElement, inArray));
    EXPECT_FALSE(Enabled(commands::CommandId::JsonAddMember, inArray));
}

// The line-number switch is a preference, like the statistics switch: it
// can act on every surface, including the welcome screen, because the
// setting is not a property of a document. The source view keeps its own
// numbers either way.
TEST(CommandState, TheLineNumberSwitchIsAlwaysAvailable) {
    commands::Context welcome;
    EXPECT_TRUE(welcome.welcome);
    EXPECT_TRUE(Enabled(commands::CommandId::LineNumbers, welcome));

    commands::Context reading = Reading();
    EXPECT_TRUE(Enabled(commands::CommandId::LineNumbers, reading));

    commands::Context editing = Editing();
    EXPECT_TRUE(Enabled(commands::CommandId::LineNumbers, editing));
}

// The marks a toggle-shaped command shows. Before this test the mac menu
// set checkmarks for a handful of items and the Windows ribbon had no
// branch for Dark Mode at all, so three switches could be on with no
// pressed button anywhere. The answer is commands::Checked over the one
// Context both shells fill; this pins the mapping and the fact that a
// mark is a state, not an availability.
TEST(CommandState, EveryToggleShowsTheStateItIsIn) {
    using commands::CommandId;
    using commands::Mark;

    commands::Context ctx = Reading();
    // The defaults: wrapped, light, statistics and line numbers off, no
    // pane, no source view.
    EXPECT_TRUE(ctx.wrap);
    EXPECT_TRUE(Checked(CommandId::Wrap, ctx) == Mark::On);
    EXPECT_TRUE(Checked(CommandId::EditToggle, ctx) == Mark::Off);
    EXPECT_TRUE(Checked(CommandId::SourceView, ctx) == Mark::Off);
    EXPECT_TRUE(Checked(CommandId::Outline, ctx) == Mark::Off);
    EXPECT_TRUE(Checked(CommandId::Theme, ctx) == Mark::Off);
    EXPECT_TRUE(Checked(CommandId::UsageStatistics, ctx) == Mark::Off);
    EXPECT_TRUE(Checked(CommandId::LineNumbers, ctx) == Mark::Off);

    // Each field moves its own mark and no other.
    ctx.editing = true;
    EXPECT_TRUE(Checked(CommandId::EditToggle, ctx) == Mark::On);
    EXPECT_TRUE(Checked(CommandId::SourceView, ctx) == Mark::Off);
    ctx.sourceView = true;
    EXPECT_TRUE(Checked(CommandId::SourceView, ctx) == Mark::On);
    ctx.wrap = false;
    EXPECT_TRUE(Checked(CommandId::Wrap, ctx) == Mark::Off);
    ctx.outlineVisible = true;
    EXPECT_TRUE(Checked(CommandId::Outline, ctx) == Mark::On);
    ctx.darkMode = true;
    EXPECT_TRUE(Checked(CommandId::Theme, ctx) == Mark::On);
    ctx.analyticsEnabled = true;
    EXPECT_TRUE(Checked(CommandId::UsageStatistics, ctx) == Mark::On);
    ctx.lineNumbers = true;
    EXPECT_TRUE(Checked(CommandId::LineNumbers, ctx) == Mark::On);

    // The document marks are the caret's format state, not a window fact,
    // so this table answers None for them and the shell asks the
    // controller instead.
    EXPECT_TRUE(Checked(CommandId::Bold, ctx) == Mark::None);
    EXPECT_TRUE(Checked(CommandId::Heading1, ctx) == Mark::None);
    EXPECT_TRUE(Checked(CommandId::Mark, ctx) == Mark::None);
    // Actions that act and forget carry no mark.
    EXPECT_TRUE(Checked(CommandId::Find, ctx) == Mark::None);
    EXPECT_TRUE(Checked(CommandId::Save, ctx) == Mark::None);
    EXPECT_TRUE(Checked(CommandId::WidthStandard, ctx) == Mark::None);
}

// A mark is what the window is, not what the command can do: the reader
// can leave the outline preferred on a page with no headings, where the
// pane stands down and the item is greyed while its switch is still on.
TEST(CommandState, AMarkDoesNotDependOnAvailability) {
    using commands::CommandId;
    using commands::Mark;

    commands::Context ctx = Reading();
    ctx.outlineVisible = true;
    ctx.hasHeadings = false;
    EXPECT_FALSE(Enabled(CommandId::Outline, ctx));
    EXPECT_TRUE(Checked(CommandId::Outline, ctx) == Mark::On);

    ctx.sourceView = true;
    EXPECT_TRUE(Enabled(CommandId::SourceView, ctx));
    EXPECT_TRUE(Checked(CommandId::SourceView, ctx) == Mark::On);
}
