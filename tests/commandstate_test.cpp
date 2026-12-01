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

#include <algorithm>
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

TEST(CommandState, OpeningAMarkdownDocumentEnablesEditMode) {
    commands::Context ctx = Reading();
    ctx.welcome = false;
    ctx.tableDocument = false;
    ctx.jsonDocument = false;

    EXPECT_TRUE(Enabled(commands::CommandId::EditToggle, ctx));
    EXPECT_FALSE(Checked(commands::CommandId::EditToggle, ctx) ==
                 commands::Mark::On);

    ctx.editing = true;
    EXPECT_TRUE(Enabled(commands::CommandId::EditToggle, ctx));
    EXPECT_TRUE(Checked(commands::CommandId::EditToggle, ctx) ==
                commands::Mark::On);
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

TEST(CommandState, CodeToggleIsLiveOnlyInsideCodeItCanLeave) {
    // Both halves of the rule the bar shows: the code toggle is the one
    // mark that still acts in a code block, because it takes the block
    // away, and every other markdown mark stays down there.
    commands::Context ctx = Editing();
    ctx.inCode = true;
    ctx.inCodeText = true;
    EXPECT_TRUE(Enabled(commands::CommandId::Code, ctx));
    for (commands::CommandId id : kMarkdownCommands) {
        if (id == commands::CommandId::Code) continue;
        EXPECT_FALSE(Enabled(id, ctx));
    }
    // The block name follows the same fact.
    EXPECT_TRUE(commands::BlockOf(ctx) == commands::BarBlock::Code);

    // Code-like is not enough: a diagram inside a markdown page is code
    // the toggle cannot take away without turning the picture into text,
    // so the toggle stands down while the bar still names the block.
    ctx.inCodeText = false;
    EXPECT_FALSE(Enabled(commands::CommandId::Code, ctx));
    EXPECT_TRUE(commands::BlockOf(ctx) == commands::BarBlock::Code);

    // A standalone .mmd file keeps it down too: its fence is the file's
    // own wrapper.
    commands::Context diagram = Diagram();
    EXPECT_FALSE(Enabled(commands::CommandId::Code, diagram));

    // Outside code the toggle is the inline mark it always was.
    ctx = Editing();
    EXPECT_TRUE(Enabled(commands::CommandId::Code, ctx));
    EXPECT_TRUE(commands::BlockOf(ctx) == commands::BarBlock::TextStyle);
}

TEST(CommandState, BarNamesTheStructureItCannotFormat) {
    // A CSV grid and a .json document are structures the bar cannot
    // format: the popup must never claim Body Text over them.
    commands::Context csv = Editing();
    csv.tableDocument = true;
    csv.inTable = true;
    EXPECT_TRUE(commands::BlockOf(csv) == commands::BarBlock::Table);
    EXPECT_FALSE(Enabled(commands::CommandId::Code, csv));

    commands::Context json = Editing();
    json.jsonDocument = true;
    EXPECT_TRUE(commands::BlockOf(json) == commands::BarBlock::Json);
    EXPECT_FALSE(Enabled(commands::CommandId::Code, json));
    // A .json row is code-like as well; the kind still wins, because the
    // bar cannot format any of it.
    json.inCode = true;
    EXPECT_TRUE(commands::BlockOf(json) == commands::BarBlock::Json);
}

TEST(CommandState, ATableOrJsonDocumentIsNamedAsWhatItIs) {
    // The two kinds that edit as text since the slice that gave them a
    // caret. Neither is a page with markdown around it, so the bar must
    // not name either one Body Text, and no markdown mark may be live.
    DocumentController csv;
    csv.LoadFile("a,b\n1,2\n", "t.csv");
    ParseMarkdown(csv.buffer().Text(), csv.document());
    csv.SetEditing(true);
    csv.selection().anchor.offset = 2;
    csv.selection().active.offset = 2;
    commands::Context ctx = commands::FromDocument(csv);
    EXPECT_TRUE(ctx.tableDocument);
    EXPECT_TRUE(commands::BlockOf(ctx) == commands::BarBlock::Table);
    EXPECT_FALSE(Enabled(commands::CommandId::Code, ctx));
    EXPECT_FALSE(Enabled(commands::CommandId::Bold, ctx));

    DocumentController json;
    json.LoadFile("{\"a\": 1}\n", "x.json");
    ParseMarkdown(json.buffer().Text(), json.document());
    json.SetEditing(true);
    json.selection().anchor.offset = 3;
    json.selection().active.offset = 3;
    ctx = commands::FromDocument(json);
    EXPECT_TRUE(ctx.jsonDocument);
    // The tree's rows are code-like in the parse, and the kind still
    // wins: the bar names the document, not a block inside it.
    EXPECT_TRUE(ctx.inCode);
    EXPECT_TRUE(commands::BlockOf(ctx) == commands::BarBlock::Json);
    EXPECT_FALSE(Enabled(commands::CommandId::Code, ctx));
    EXPECT_FALSE(ctx.inCodeText);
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

// The block commands rewrite the line's block marker. A markdown table
// cell is a field inside the row's line, not a paragraph, so there is no
// line for them to rewrite there, and a press used to collapse the row and
// break the table. The gate reads Context::inTable, the fact the command
// state already carries from DocumentController::CaretInTable
// (IsOffsetInTable), so it needs no new scan of the text.
//
// Each command is checked against both surfaces that read the answer: the
// ribbon button by its command name and the mac item by its selector. Both
// resolve to the one command row, and both ask the one Enabled.
void ExpectBlockCommandAroundATable(commands::CommandId id, const char* ribbon,
                                    const char* selector) {
    const commands::CommandSpec* byRibbon = commands::FindByRibbon(ribbon);
    const commands::CommandSpec* bySelector = commands::FindBySelector(selector);
    ASSERT_TRUE(byRibbon != nullptr);
    ASSERT_TRUE(bySelector != nullptr);
    EXPECT_EQ(static_cast<int>(byRibbon->id), static_cast<int>(id));
    EXPECT_EQ(static_cast<int>(bySelector->id), static_cast<int>(id));

    // The paragraph on the line above the table, which is the header row's
    // neighbour, and the paragraph on the line below it.
    const commands::Context above = Editing();
    const commands::Context below = Editing();
    commands::Context cell = Editing();
    cell.inTable = true;

    EXPECT_TRUE(Enabled(id, above));
    EXPECT_TRUE(Enabled(id, below));
    EXPECT_FALSE(Enabled(id, cell));
}

TEST(CommandState, AHeadingStandsDownInATableCell) {
    ExpectBlockCommandAroundATable(commands::CommandId::Heading1, "cmdHeading1",
                                   "setHeading1:");
}

TEST(CommandState, ABulletedListStandsDownInATableCell) {
    ExpectBlockCommandAroundATable(commands::CommandId::Bullets, "cmdBullets",
                                   "toggleBullets:");
}

TEST(CommandState, ANumberedListStandsDownInATableCell) {
    ExpectBlockCommandAroundATable(commands::CommandId::Numbering,
                                   "cmdNumbering", "toggleNumbering:");
}

TEST(CommandState, AQuoteStandsDownInATableCell) {
    ExpectBlockCommandAroundATable(commands::CommandId::Quote, "cmdQuote",
                                   "toggleQuote:");
}

// The same rule where the fact comes from the parse: a real markdown table,
// a caret in its header cell and in a body cell, and the paragraphs on
// either side. This is the state the owner saw, so the offsets are the
// document's own and not a hand-set field.
TEST(CommandState, ATableCellRefusesTheBlockCommandsFromTheParse) {
    using commands::CommandId;
    DocumentController controller;
    const std::string doc =
        "above\n"
        "\n"
        "| H1 | H2 |\n"
        "| --- | --- |\n"
        "| a | b |\n"
        "\n"
        "below\n";
    controller.LoadFile(doc, "t.md");
    ParseMarkdown(controller.buffer().Text(), controller.document());
    controller.SetEditing(true);

    const std::string& text = controller.buffer().Text();
    auto at = [&text](const char* needle) {
        return static_cast<uint32_t>(text.find(needle));
    };
    auto place = [&controller](uint32_t offset) {
        controller.selection().anchor.offset = offset;
        controller.selection().active.offset = offset;
    };

    const CommandId blocks[] = {CommandId::Heading1, CommandId::Bullets,
                                CommandId::Numbering, CommandId::Quote};

    // The header cell.
    place(at("H1"));
    commands::Context ctx = commands::FromDocument(controller);
    EXPECT_TRUE(ctx.inTable);
    for (CommandId id : blocks) EXPECT_FALSE(Enabled(id, ctx));

    // A body cell.
    place(at("| a |") + 2);
    ctx = commands::FromDocument(controller);
    EXPECT_TRUE(ctx.inTable);
    for (CommandId id : blocks) EXPECT_FALSE(Enabled(id, ctx));

    // The paragraph above the table, the header row's neighbour, and the
    // paragraph below it: both are paragraphs, so the commands stand.
    place(at("above"));
    ctx = commands::FromDocument(controller);
    EXPECT_FALSE(ctx.inTable);
    for (CommandId id : blocks) EXPECT_TRUE(Enabled(id, ctx));

    place(at("below"));
    ctx = commands::FromDocument(controller);
    EXPECT_FALSE(ctx.inTable);
    for (CommandId id : blocks) EXPECT_TRUE(Enabled(id, ctx));
}

// The fifth block command the owner named, the code block, is already
// refused in a cell by another rule, so it keeps a guard instead of a new
// gate. The code block is the whole-line branch of Code: it fences the
// lines a selection covers, and a cell cannot give a whole-line selection
// because the line starts on the row's leading pipe, outside the cell. The
// command itself must stay live in a cell, where it is the inline mark, so
// this pins the branch: a selection inside one cell gets backticks, the
// row keeps its pipes, and the table survives.
TEST(CommandState, ACodeBlockIsAlreadyRefusedInATableCell) {
    using commands::CommandId;
    DocumentController controller;
    const std::string doc =
        "above\n"
        "\n"
        "| H1 | H2 |\n"
        "| --- | --- |\n"
        "| a | b |\n"
        "\n"
        "below\n";
    controller.LoadFile(doc, "t.md");
    ParseMarkdown(controller.buffer().Text(), controller.document());
    controller.SetEditing(true);
    controller.SetDocumentChangedHandler([&controller] {
        ParseMarkdown(controller.buffer().Text(), controller.document());
    });

    const std::string& text = controller.buffer().Text();
    const uint32_t cell = static_cast<uint32_t>(text.find("| a |") + 2);
    controller.selection().anchor.offset = cell;
    controller.selection().active.offset = cell + 1;
    const commands::Context ctx = commands::FromDocument(controller);
    EXPECT_TRUE(ctx.inTable);
    // Inline code is a markdown mark with meaning in a cell, so it stays.
    EXPECT_TRUE(Enabled(CommandId::Code, ctx));

    const std::string before = controller.buffer().Text();
    const size_t pipesBefore = std::count(before.begin(), before.end(), '|');
    controller.ToggleCode();
    const std::string after = controller.buffer().Text();
    // The inline branch ran: the cell's word is wrapped in backticks.
    EXPECT_TRUE(after.find("| `a` | b |") != std::string::npos);
    // The block branch did not: the row's pipe count is unchanged, so the
    // table still has its two cells.
    EXPECT_EQ(static_cast<int>(std::count(after.begin(), after.end(), '|')),
              static_cast<int>(pipesBefore));
    // The caret's cell is still a cell.
    EXPECT_TRUE(commands::FromDocument(controller).inTable);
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

TEST(CommandState, CodeToggleLeavesTheBlockTheCaretSitsIn) {
    // The bar says the caret is in code, so the toggle has to take the
    // block away from a bare caret. Before this it inserted a backtick
    // pair into the code and the block could not be left at all.
    DocumentController controller;
    controller.LoadFile("text\n\n```\ncode here\n```\n\nmore\n", "a.md");
    ParseMarkdown(controller.buffer().Text(), controller.document());
    controller.SetEditing(true);
    controller.SetDocumentChangedHandler([&controller] {
        ParseMarkdown(controller.buffer().Text(), controller.document());
    });

    // The caret stands on the block's middle line, not on a marker.
    auto place = [&controller](uint32_t at) {
        controller.selection().anchor.offset = at;
        controller.selection().active.offset = at;
    };
    place(12);
    commands::Context ctx = commands::FromDocument(controller);
    EXPECT_TRUE(ctx.inCode);
    EXPECT_TRUE(ctx.inCodeText);
    EXPECT_TRUE(Enabled(commands::CommandId::Code, ctx));

    controller.ToggleCode();
    EXPECT_EQ(std::string("text\n\ncode here\n\nmore\n"),
              controller.buffer().Text());
    // The caret's block after the toggle is prose, so the bar names the
    // text style again.
    ctx = commands::FromDocument(controller);
    EXPECT_FALSE(ctx.inCode);
    EXPECT_TRUE(commands::BlockOf(ctx) == commands::BarBlock::TextStyle);

    // An indented block leaves by losing its indentation: that is what
    // made it code.
    controller.LoadFile("intro\n\n    indented\n\nend\n", "b.md");
    ParseMarkdown(controller.buffer().Text(), controller.document());
    place(13);
    ctx = commands::FromDocument(controller);
    EXPECT_TRUE(ctx.inCodeText);
    controller.ToggleCode();
    EXPECT_EQ(std::string("intro\n\nindented\n\nend\n"),
              controller.buffer().Text());
    ctx = commands::FromDocument(controller);
    EXPECT_FALSE(ctx.inCode);

    // A .json document keeps its bytes behind a fence the app built, so
    // the toggle must not take it off, whatever the parse called it.
    controller.LoadFile("{\"a\": 1}\n", "e.json");
    ParseMarkdown(controller.buffer().Text(), controller.document());
    place(3);
    ctx = commands::FromDocument(controller);
    EXPECT_TRUE(ctx.jsonDocument);
    EXPECT_FALSE(ctx.inCodeText);
    EXPECT_FALSE(Enabled(commands::CommandId::Code, ctx));
    const std::string jsonBefore = controller.buffer().Text();
    controller.ToggleCode();
    EXPECT_EQ(jsonBefore, controller.buffer().Text());

    // A diagram inside a markdown page is code the toggle must leave
    // alone: the fence is what draws the picture.
    controller.LoadFile("text\n\n```mermaid\nflowchart TD\nA --> B\n```\n", "c.md");
    ParseMarkdown(controller.buffer().Text(), controller.document());
    place(16);
    ctx = commands::FromDocument(controller);
    EXPECT_TRUE(ctx.inCode);
    EXPECT_FALSE(ctx.inCodeText);
    EXPECT_FALSE(Enabled(commands::CommandId::Code, ctx));
    const std::string before = controller.buffer().Text();
    controller.ToggleCode();
    EXPECT_EQ(before, controller.buffer().Text());
}

// A .json document allows the byte edit commands: the mode switch, save,
// undo and redo. OpenInJsonEditor is the one command that needs the kind.
TEST(CommandState, AJsonDocumentCarriesOnlyTheByteEditCommands) {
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

// The owner's decision of 2026-11-30: a .json document is edited in the
// source view, and the rendered tree is a view. This is the shared decision
// point both shells ask: the controller says the kind edits in the source
// view, and the route refuses a text body while the tree is on screen. The
// mode switch is pinned here, not by a screenshot.
TEST(CommandState, JsonEditModeIsTheSourceViewAndTheTreeTakesNoText) {
    DocumentController json;
    json.LoadFile("{\"a\": 1}", "e.json");
    EXPECT_TRUE(json.EditsInSourceView());
    // The tree is the page: no caret, no keystroke, no delete.
    EXPECT_TRUE(json.RouteForTextInput(false) ==
                DocumentController::TextRoute::kNone);
    // The source view is the byte editor.
    EXPECT_TRUE(json.RouteForTextInput(true) ==
                DocumentController::TextRoute::kSource);
    // Entering edit mode is entering the source view. A stale view flag
    // still cannot route a keystroke into a node.
    json.SetEditing(true);
    EXPECT_TRUE(json.EditsInSourceView());
    EXPECT_TRUE(json.RouteForTextInput(false) ==
                DocumentController::TextRoute::kNone);
    EXPECT_TRUE(json.RouteForTextInput(true) ==
                DocumentController::TextRoute::kSource);
    // A markdown document is not affected by the rule.
    DocumentController markdown;
    markdown.LoadFile("# Title\n", "a.md");
    EXPECT_FALSE(markdown.EditsInSourceView());
    EXPECT_TRUE(markdown.RouteForTextInput(false) ==
                DocumentController::TextRoute::kMarkdown);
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
    // The mode switch is live on the kind, and save waits for the mode.
    EXPECT_TRUE(Enabled(commands::CommandId::EditToggle, jctx));
    EXPECT_FALSE(Enabled(commands::CommandId::Save, jctx));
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
    // The defaults: wrapped, light, line numbers off, no pane, no source
    // view.
    EXPECT_TRUE(ctx.wrap);
    EXPECT_TRUE(Checked(CommandId::Wrap, ctx) == Mark::On);
    EXPECT_TRUE(Checked(CommandId::EditToggle, ctx) == Mark::Off);
    EXPECT_TRUE(Checked(CommandId::SourceView, ctx) == Mark::Off);
    EXPECT_TRUE(Checked(CommandId::Outline, ctx) == Mark::Off);
    EXPECT_TRUE(Checked(CommandId::Theme, ctx) == Mark::Off);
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
