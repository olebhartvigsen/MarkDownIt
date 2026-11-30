// The command state: one answer for the ribbon, the menu bar, the format
// bar and the toolbar (see commandstate.h for the three axes).

#include "commandstate.h"

#include "documentcontroller.h"
#include "navigation.h"

namespace commands {

namespace {

// The commands a one-field or one-scalar edit needs: the mode switch, the
// save, and the two history steps. Everything else that writes the whole
// text keeps standing down until its own slice. Named here so the command
// state test asserts this list and not a copy of it. A CSV table (slice 1)
// and a .json document (slice 2) share it: both are edited one token at a
// time and both save through BytesForSaving.
bool CellDocumentCommand(CommandId id) {
    switch (id) {
    case CommandId::EditToggle:
    case CommandId::Save:
    case CommandId::Undo:
    case CommandId::Redo:
        return true;
    default:
        return false;
    }
}

// The commands that add or remove a CSV record or a CSV column. They are
// live in a table document in edit mode, and the markdown row and column
// commands they sit beside are not: a record is a line of the file and a
// column is one field per record, not pipe syntax.
bool CsvStructureCommand(CommandId id) {
    switch (id) {
    case CommandId::CsvAddRow:
    case CommandId::CsvAddRowAbove:
    case CommandId::CsvRemoveRow:
    case CommandId::CsvAddColumn:
    case CommandId::CsvAddColumnLeft:
    case CommandId::CsvRemoveColumn:
        return true;
    default:
        return false;
    }
}

// The commands a table document allows on top of the one-field edit: a cut
// deletes the selection and a paste writes records, both cell bounded (plan
// slice 5). Copy needs no flag of its own: it never writes.
bool CsvEditCommand(CommandId id) {
    switch (id) {
    case CommandId::Cut:
    case CommandId::Paste:
        return true;
    default:
        return false;
    }
}

// The commands that act on a .json document in edit mode (plan
// 2026-11-29, slice 6): add, remove and rename a member, element or key,
// plus the fold of the row under the caret. They are narrowed by the
// caret's own container, and the markdown and CSV structure commands
// stay down there.
bool JsonStructureCommand(CommandId id) {
    switch (id) {
    case CommandId::JsonAddMember:
    case CommandId::JsonRemoveMember:
    case CommandId::JsonAddElement:
    case CommandId::JsonRemoveElement:
    case CommandId::JsonRenameKey:
    case CommandId::JsonFold:
        return true;
    default:
        return false;
    }
}

// A row helper keeps the table below one line per command.
constexpr Requirements Doc(bool editing = false) {
    Requirements r;
    r.needsDocument = true;
    r.needsEditing = editing;
    return r;
}

constexpr Requirements Markdown(bool selection = false) {
    Requirements r = Doc(true);
    r.needsMarkdown = true;
    r.needsSelection = selection;
    return r;
}

constexpr Requirements Table(TableNeed need) {
    Requirements r = Doc(true);
    r.table = need;
    return r;
}

constexpr Requirements Always() { return Requirements{}; }

constexpr Requirements Zoom(bool in) {
    Requirements r = Doc();
    r.zoomIn = in;
    r.zoomOut = !in;
    return r;
}

}  // namespace

const Requirements& RequirementsOf(CommandId id) {
    static const Requirements kUnknown = [] {
        Requirements r;
        r.known = false;
        return r;
    }();
    static const Requirements kAlways = Always();
    static const Requirements kDoc = Doc();
    // A command that needs a document the app can write to. A CSV table is
    // read only, and the mode switch for it has no second mode.
    static const Requirements kWritable = [] {
        Requirements r;
        r.needsDocument = true;
        r.needsWritable = true;
        return r;
    }();
    static const Requirements kEditing = Doc(true);
    static const Requirements kCopy = [] {
        Requirements r = Doc();
        r.needsSelection = true;
        return r;
    }();
    static const Requirements kCut = [] {
        Requirements r = Doc(true);
        r.needsSelection = true;
        return r;
    }();
    static const Requirements kUndo = [] {
        Requirements r = Doc(true);
        r.needsUndo = true;
        return r;
    }();
    static const Requirements kRedo = [] {
        Requirements r = Doc(true);
        r.needsRedo = true;
        return r;
    }();
    static const Requirements kInsertTable = [] {
        Requirements r = Doc(true);
        r.needsMarkdown = true;
        r.outsideTable = true;
        return r;
    }();
    // Find draws its match where the text is, and every document kind
    // draws text: a table draws its cells and the JSON view draws its
    // tree, and both carry the map from what is drawn back to the file's
    // bytes. Only displayed text is searched, so a filtered row and a
    // collapsed subtree stay out of the count (owner decision).
    static const Requirements kFind = Doc();
    static const Requirements kFindStep = [] {
        Requirements r = Doc();
        r.needsQuery = true;
        return r;
    }();
    // Replace still writes, so a read-only kind refuses it through
    // needsEditing and needsWritable.
    static const Requirements kReplace = Doc(true);
    static const Requirements kMark = [] {
        Requirements r = Doc();
        r.needsSelection = true;
        return r;
    }();
    static const Requirements kOutline = [] {
        Requirements r = Doc();
        r.needsHeadings = true;
        return r;
    }();
    static const Requirements kZoomIn = Zoom(true);
    static const Requirements kZoomOut = Zoom(false);
    static const Requirements kBold = Markdown();
    static const Requirements kClearFormat = Markdown(true);
    static const Requirements kJsonEditor = [] {
        Requirements r = Doc();
        r.needsJson = true;
        return r;
    }();
    // One CSV record: the kind, the mode and a caret in the grid. The gate
    // itself is the needsCellRecord row below, so the document kind is
    // checked there and not by the file extension alone.
    static const Requirements kCsvRecord = [] {
        Requirements r = Doc(true);
        r.needsCellRecord = true;
        return r;
    }();
    // One JSON member, element or key. The kind, the mode and the caret's
    // container are checked by the three flags in Enabled, so a CSV or a
    // markdown document can never borrow one of them.
    static const Requirements kJsonMember = [] {
        Requirements r = Doc(true);
        r.needsJsonMember = true;
        return r;
    }();
    static const Requirements kJsonElement = [] {
        Requirements r = Doc(true);
        r.needsJsonElement = true;
        return r;
    }();
    static const Requirements kJsonRename = [] {
        Requirements r = Doc(true);
        r.needsJsonRename = true;
        return r;
    }();
    static const Requirements kJsonFold = [] {
        Requirements r = Doc(true);
        r.needsJsonFold = true;
        return r;
    }();
    // One entry per TableNeed, in declaration order, so the table rows
    // below can name the need and return the requirements behind it.
    static const Requirements kTables[] = {
        Table(TableNeed::None),
        Table(TableNeed::Any),
        Table(TableNeed::AddRowBelow),
        Table(TableNeed::AddRowAbove),
        Table(TableNeed::RemoveRow),
        Table(TableNeed::AddColumnRight),
        Table(TableNeed::AddColumnLeft),
        Table(TableNeed::RemoveColumn),
        Table(TableNeed::SplitCell),
    };

    switch (id) {
    // File. New, Open and the two imports bring a document into being,
    // so they answer on the welcome screen; the rest need one.
    case CommandId::New:
    case CommandId::Open:
    case CommandId::ImportWord:
    case CommandId::ImportPdf:
        return kAlways;
    case CommandId::Reload:
    case CommandId::SaveAs:
    // Printing needs a document and nothing else: a CSV table and a .json
    // file print as the pages they are, and reading mode prints as happily
    // as edit mode does.
    case CommandId::Print:
    case CommandId::Close:
    case CommandId::Share:
    case CommandId::ExportWord:
    case CommandId::ExportPdf:
        return kDoc;
    case CommandId::Save:
        return kEditing;

    case CommandId::OpenInJsonEditor:
        return kJsonEditor;

    // History and clipboard. Undo and redo need history on top of the
    // mode; copy needs a selection in either mode, cut needs both.
    case CommandId::Undo:
        return kUndo;
    case CommandId::Redo:
        return kRedo;
    case CommandId::Cut:
        return kCut;
    case CommandId::Copy:
        return kCopy;
    case CommandId::Paste:
        return kEditing;
    case CommandId::SelectAll:
        return kDoc;

    // Inline format: markdown, edit mode, and a selection for the two
    // commands that have nothing to act on without one.
    case CommandId::Bold:
    case CommandId::Italic:
    case CommandId::Strike:
    case CommandId::Code:
    case CommandId::Link:
        return kBold;
    case CommandId::ClearFormat:
        return kClearFormat;

    // Blocks: headings, lists, quote, indent.
    case CommandId::BodyText:
    case CommandId::Heading1:
    case CommandId::Heading2:
    case CommandId::Heading3:
    case CommandId::Heading4:
    case CommandId::Heading5:
    case CommandId::Heading6:
    case CommandId::Bullets:
    case CommandId::Numbering:
    case CommandId::Quote:
    case CommandId::Indent:
    case CommandId::Outdent:
        return kBold;

    // View. The edit switch and the source view need a document; the
    // outline needs headings in it; the zoom answers from its range.
    case CommandId::EditToggle:
        return kWritable;
    case CommandId::SourceView:
    case CommandId::Wrap:
    case CommandId::WidthMenu:
    case CommandId::WidthStandard:
    case CommandId::Width960:
    case CommandId::Width1600:
    case CommandId::WidthFull:
    case CommandId::ZoomReset:
        return kDoc;
    case CommandId::Outline:
        return kOutline;
    case CommandId::ZoomIn:
        return kZoomIn;
    case CommandId::ZoomOut:
        return kZoomOut;
    case CommandId::ViewRecent:
    case CommandId::TabBar:
        // These are available on every surface: an empty page on the
        // welcome screen is exactly where a glare hurts most, and the
        // statistics and line-number switches are preferences that never
        // need a document.
    case CommandId::UsageStatistics:
    case CommandId::LineNumbers:
    case CommandId::Theme:
        return kAlways;

    // Find. The two steps need a query; replace also needs edit mode
    // and the other two need a document. The marker works in both
    // modes, a selection is enough (highlighting guide 4).
    case CommandId::Find:
        return kFind;
    case CommandId::FindNext:
    case CommandId::FindPrevious:
        return kFindStep;
    case CommandId::Replace:
        // The bar is where a query is typed, so Replace opens it in
        // edit mode whatever the query says. The two buttons inside the
        // bar follow the matches, and the bar greys its replace half
        // while the page is read (find guide 4).
        return kReplace;
    case CommandId::Mark:
        return kMark;

    // Tables. Insert Table acts outside one; the rest act inside the
    // table the caret is in, narrowed by what that table can take.
    case CommandId::InsertTable:
        return kInsertTable;
    case CommandId::AddRow:
        return kTables[static_cast<size_t>(TableNeed::AddRowBelow)];
    case CommandId::AddRowAbove:
        return kTables[static_cast<size_t>(TableNeed::AddRowAbove)];
    case CommandId::RemoveRow:
        return kTables[static_cast<size_t>(TableNeed::RemoveRow)];
    case CommandId::AddColumn:
        return kTables[static_cast<size_t>(TableNeed::AddColumnRight)];
    case CommandId::AddColumnLeft:
        return kTables[static_cast<size_t>(TableNeed::AddColumnLeft)];
    case CommandId::RemoveColumn:
        return kTables[static_cast<size_t>(TableNeed::RemoveColumn)];
    case CommandId::SplitCell:
        return kTables[static_cast<size_t>(TableNeed::SplitCell)];
    // CSV records and columns. They are not markdown table commands, so they
    // carry no TableNeed; the needsCellRecord gate answers for them.
    case CommandId::CsvAddRow:
    case CommandId::CsvAddRowAbove:
    case CommandId::CsvRemoveRow:
    case CommandId::CsvAddColumn:
    case CommandId::CsvAddColumnLeft:
    case CommandId::CsvRemoveColumn:
        return kCsvRecord;
    // JSON members, elements and keys, gated by the caret's container.
    case CommandId::JsonAddMember:
    case CommandId::JsonRemoveMember:
        return kJsonMember;
    case CommandId::JsonAddElement:
    case CommandId::JsonRemoveElement:
        return kJsonElement;
    case CommandId::JsonRenameKey:
        return kJsonRename;
    case CommandId::JsonFold:
        return kJsonFold;
    case CommandId::AlignLeft:
    case CommandId::AlignCenter:
    case CommandId::AlignRight:
    case CommandId::RemoveTable:
        return kTables[static_cast<size_t>(TableNeed::Any)];

    // App menu: always, they are about the app and not the document.
    case CommandId::About:
    case CommandId::AssocMd:
    case CommandId::Settings:
    case CommandId::Help:
        return kAlways;
    }
    return kUnknown;
}

Mark Checked(CommandId id, const Context& ctx) {
    switch (id) {
    case CommandId::EditToggle:
        return ctx.editing ? Mark::On : Mark::Off;
    case CommandId::SourceView:
        return ctx.sourceView ? Mark::On : Mark::Off;
    case CommandId::Wrap:
        return ctx.wrap ? Mark::On : Mark::Off;
    case CommandId::Outline:
        return ctx.outlineVisible ? Mark::On : Mark::Off;
    case CommandId::Theme:
        return ctx.darkMode ? Mark::On : Mark::Off;
    case CommandId::UsageStatistics:
        return ctx.analyticsEnabled ? Mark::On : Mark::Off;
    case CommandId::LineNumbers:
        return ctx.lineNumbers ? Mark::On : Mark::Off;
    default:
        return Mark::None;
    }
}

bool Enabled(CommandId id, const Context& ctx) {
    const Requirements& req = RequirementsOf(id);
    if (!req.known) return false;
    if (req.needsDocument && ctx.welcome) return false;
    if (req.needsEditing && (ctx.welcome || !ctx.editing)) return false;
    if (req.needsMarkdown && (ctx.diagram || ctx.inCode)) return false;
    if (req.needsJson && !ctx.jsonDocument) return false;
    // One CSV record needs the kind, the mode and a caret in the grid. The
    // gate runs before the kind blocks below, so a .json document can never
    // borrow a CSV record command.
    if (req.needsCellRecord &&
        !(ctx.tableDocument && ctx.editing && ctx.inTable)) {
        return false;
    }
    // The JSON structure flags read like the CSV record one: the kind, the
    // mode and the caret's own place. They run before the kind blocks, so a
    // CSV table can never borrow a JSON member command or the other way.
    if (req.needsJsonMember &&
        !(ctx.jsonDocument && ctx.editing && ctx.jsonInObject)) {
        return false;
    }
    if (req.needsJsonElement &&
        !(ctx.jsonDocument && ctx.editing && ctx.jsonInArray)) {
        return false;
    }
    // The rename gate is the handler's own question: `MemberKey` resolves
    // the member from a caret anywhere in it, so the item is live there
    // and down in an array value or outside any container. The old gate
    // asked for the key's text alone and greyed the item where the
    // command would have acted (menu review, L3).
    if (req.needsJsonRename &&
        !(ctx.jsonDocument && ctx.editing && ctx.jsonRenameTarget)) {
        return false;
    }
    // Fold closes the row the caret is on, so the gate wants a foldable
    // row there: a leaf, an array's scalar or the prose around a .json
    // document has nothing to fold.
    if (req.needsJsonFold &&
        !(ctx.jsonDocument && ctx.editing && ctx.jsonFoldTarget)) {
        return false;
    }
    if (ctx.jsonDocument) {
        // A .json file is edited one scalar at a time (plan 2026-11-29,
        // slice 2). Markdown and the table commands stay down, and of the
        // commands that write the text as a whole only the ones a scalar
        // edit needs are live.
        if (req.needsMarkdown) return false;
        if (req.table != TableNeed::None) return false;
        if ((req.needsEditing || req.needsWritable) &&
            !CellDocumentCommand(id) && !JsonStructureCommand(id)) {
            return false;
        }
    }
    if (ctx.tableDocument) {
        // A CSV table's cells are edited one field at a time (plan
        // 2026-11-29, slice 1). The markdown and the markdown table commands
        // stay down, and so does every write that acts on the whole text:
        // only the commands a cell edit needs are live.
        if (req.needsMarkdown) return false;
        if (req.table != TableNeed::None) return false;
        if ((req.needsEditing || req.needsWritable) &&
            !CellDocumentCommand(id) && !CsvStructureCommand(id) &&
            !CsvEditCommand(id)) {
            return false;
        }
    }
    if (req.needsSelection && !ctx.hasSelection) return false;
    if (req.needsQuery && !ctx.findHasQuery) return false;
    if (req.needsUndo && !ctx.canUndo) return false;
    if (req.needsRedo && !ctx.canRedo) return false;
    if (req.needsHeadings && !ctx.hasHeadings) return false;
    if (req.outsideTable && ctx.inTable) return false;
    if (req.zoomIn && !ctx.canZoomIn) return false;
    if (req.zoomOut && !ctx.canZoomOut) return false;
    switch (req.table) {
    case TableNeed::None:
        break;
    case TableNeed::Any:
        if (!ctx.inTable) return false;
        break;
    case TableNeed::AddRowBelow:
        if (!ctx.inTable || !ctx.tableAddRowBelow) return false;
        break;
    case TableNeed::AddRowAbove:
        if (!ctx.inTable || !ctx.tableAddRowAbove) return false;
        break;
    case TableNeed::RemoveRow:
        if (!ctx.inTable || !ctx.tableRemoveRow) return false;
        break;
    case TableNeed::AddColumnRight:
        if (!ctx.inTable || !ctx.tableAddColumnRight) return false;
        break;
    case TableNeed::AddColumnLeft:
        if (!ctx.inTable || !ctx.tableAddColumnLeft) return false;
        break;
    case TableNeed::RemoveColumn:
        if (!ctx.inTable || !ctx.tableRemoveColumn) return false;
        break;
    case TableNeed::SplitCell:
        if (!ctx.inTable || !ctx.tableSplitCell) return false;
        break;
    }
    return true;
}

bool DocumentHitTargetsLive(bool welcome, bool source_view) {
    // Two ways the document can stop being the thing on screen, and both
    // mean the same thing for a target drawn from it: not drawn, not
    // live. Nothing else belongs in this rule.
    return !welcome && !source_view;
}

bool DocumentHitTargetsLive(const Context& ctx) {
    return DocumentHitTargetsLive(ctx.welcome, ctx.sourceView);
}

Context FromDocument(DocumentController& controller) {
    Context ctx;
    ctx.welcome = false;
    ctx.editing = controller.IsEditing();
    ctx.diagram = controller.InDiagramDocument();
    ctx.tableDocument = controller.InTableDocument();
    ctx.jsonDocument = controller.InJsonDocument();
    ctx.inCode = controller.CaretInCodeBlock();
    ctx.hasSelection = !controller.selection().Empty();
    ctx.canUndo = controller.undo().CanUndo();
    ctx.canRedo = controller.undo().CanRedo();
    // The outline needs one heading, not the list: a scan that stops at
    // the first one costs a walk of the node list and no allocation, and
    // the ribbon asks this for every button it redraws.
    ctx.hasHeadings = false;
    for (const Node& node : controller.document().nodes) {
        if (node.block == BlockKind::Heading) {
            ctx.hasHeadings = true;
            break;
        }
    }
    ctx.inTable = controller.CaretInTable();
    if (ctx.jsonDocument) {
        bool inObject = false;
        bool inArray = false;
        controller.JsonCaretFacts(&inObject, &inArray, nullptr);
        ctx.jsonInObject = inObject;
        ctx.jsonInArray = inArray;
        ctx.jsonRenameTarget = controller.JsonRenameTarget();
        ctx.jsonFoldTarget = controller.JsonFoldAtCaret(nullptr);
    }
    if (ctx.inTable) {
        const TableCapabilities caps = controller.CaretTableCapabilities();
        ctx.tableAddRowBelow = caps.addRowBelow;
        ctx.tableAddRowAbove = caps.addRowAbove;
        ctx.tableRemoveRow = caps.removeRow;
        ctx.tableAddColumnRight = caps.addColumnRight;
        ctx.tableAddColumnLeft = caps.addColumnLeft;
        ctx.tableRemoveColumn = caps.removeColumn;
        ctx.tableSplitCell = caps.splitCell;
    }
    return ctx;
}

}  // namespace commands
