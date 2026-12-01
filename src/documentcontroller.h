// The document controller: the shared owner of the edit surface
// (plan 4.1, extraction batch 4).
//
// Both apps used to carry the same editing state twice, once inside
// AppWindow on Windows and once inside App on macOS, with command
// bodies written twice, one per port. The controller owns that state
// once: the text buffer, the selection, the edit controller and the
// undo stack live here, the ports hold aliases of them, and the
// command bodies move in one at a time, family by family
// (references/batch4-controller-extraction.md).
//
// This wave carries the skeleton, family 4 (find and replace, the
// text changing half only), family 2 (headings and lists:
// SetHeading, ToggleBullets, ToggleNumbering, ToggleQuote, Indent and
// Outdent) and family 3, the inline formatting and undo plumbing:
// the bold, italic, strikethrough, code and link toggles, Clear
// Formatting, the pending typing format of an empty caret, and the
// format state query the chrome of both ports reads.
//
// The controller is deliberately thin about everything that is not
// text: it does not know a window, a renderer or a dialog. A command
// body ends by notifying the port through the document changed
// handler, and the port does its own re-parse, redraw and menu
// sync, exactly what the command twins used to do by hand. A command
// that only moved the notion of which format is active (a pending
// toggle with no selection) ends with the selection changed handler
// instead, because nothing about the text changed and the port only
// needs to refresh its buttons.
//
// Family 3 resolved the map's divergence 1 on the way in: the inline
// toggles answer the SHARED formatting semantics of formatting.cpp
// (per marker run, what the mac build did), not the Windows shortcut
// that stripped every run of the type through
// RemoveAllFormattingInSelection. The strip-all engine survives as
// exactly what ClearFormat is: ClearInlineFormatting, one body on
// both ports now. The transcript corpus in
// tests/transcripts/inline_formatting pins the resolution.

#pragma once

#include "navigation.h"
#include <cstdint>
#include <functional>
#include <string>

#include "caret.h"
#include "csvedit.h"
#include "csvfilter.h"
#include "jsontree.h"
#include "jsonedit.h"
#include "documentfile.h"
#include "dom.h"
#include "editcontroller.h"
#include "textbuffer.h"
#include "undostack.h"

// Active formatting state at the caret position or over the
// selection. This moved in from the Windows app.h: the ribbon reads
// it through the shell that forwards to the controller query, and
// the mac strip reads the same answer, so the pressed state of the
// toggle buttons can no longer drift between the ports.
struct FormatState {
    bool bold = false;
    bool italic = false;
    bool code = false;
    bool strike = false;
    int  headingLevel = 0;
    bool inBullets = false;
    bool inNumbering = false;
    bool inQuote = false;
};

// The pending typing format: bold or italic toggled with an empty
// caret, waiting for the next typed characters (text guide, fed og
// kursiv ved et tomt caret, rules 1 to 5). Both ports carried this
// state once each with different spellings; the aliases in the
// ports now bind to these fields.
struct PendingFormatState {
    bool bold = false;
    bool italic = false;
    bool boldSet = false;
    bool italicSet = false;
    // Whether the caret still sits on the suffix markers of the run
    // being typed, which lets the next characters extend that run.
    bool runActive = false;
    uint32_t runSuffixBytes = 0;
};

class DocumentController {
public:
    DocumentController();

    // The owned state. The ports alias these so every address in
    // their code keeps pointing at the same objects.
    TextBuffer& buffer() { return buffer_; }
    Selection& selection() { return sel_; }
    EditController& editor() { return editor_; }
    UndoStack& undo() { return undo_; }
    // The parsed document. Both ports parse the buffer text into it
    // through their reparse paths (the alias they hold), and the
    // controller reads it back for the format state query and the
    // clear format engine.
    Document& document() { return document_; }
    // The pending typing format (see PendingFormatState above).
    PendingFormatState& pending() { return pending_; }

    // The edit-mode gate. The ports own the mode flag (their views
    // and bars read it too); they keep the controller in step, and
    // every command body checks it here before it touches text. A
    // mutating command in read mode is a no-op, never a mode
    // switch, the rule both ports already enforced (word processor
    // guide, read-only documents).
    // Entering edit mode on a table clears its column filters (decision
    // D5): a filter chooses which rows exist, an edit chooses bytes, and an
    // edited cell that no longer matched its own filter would vanish under
    // the caret mid keystroke. A fold is view state only and stays.
    void SetEditing(bool on);
    bool IsEditing() const { return editing_; }

    // Family 6: the file side. LoadFile takes the bytes of a file (or
    // imported text with an empty path), decodes them (BOM, line ends,
    // the .mmd and .svg fence), swaps the buffer, clears undo and puts
    // the caret at the top. The port re-parses, lays out and watches
    // the file. BytesForSaving answers what goes to disk. The dialogs,
    // the recent list and the file watcher stay native.
    void LoadFile(const std::string& raw, const std::string& pathUtf8);
    std::string BytesForSaving() const;
    // The text has no file behind it any more (an import, a new
    // document): no BOM, no fence, LF line ends.
    void ForgetFile() {
        fileFormat_ = FileFormat{};
        loadedText_.clear();
    }
    const FileFormat& fileFormat() const { return fileFormat_; }

    // Family 2: headings and lists. SetHeading takes the resolved
    // level: 0 means paragraph. The Windows ribbon answers a toggle
    // (pressing the heading's own button reverts to a paragraph), so
    // the Windows shell resolves the level before the call; the mac
    // menu items apply a level outright. The bodies are the movers
    // from the old per-port twins: the splice and the undo entry
    // come from the shared formatting functions, and the undo
    // coalescing break keeps one command from merging into a typing
    // run (undo stack, one entry per command).
    void SetHeading(int level);
    void ToggleBullets();
    void ToggleNumbering();
    void ToggleQuote();
    void Indent();
    void Outdent();

    // -------------------------------------------------------------------
    // Family 3: inline formatting and the undo plumbing around it.
    // -------------------------------------------------------------------

    // What the toggle buttons and the menu validation read: the
    // bold, italic, code, strike (and block) state at the caret or
    // over the selection, with the pending typing format on top
    // when it is set. One query for both ports, moved in from the
    // Windows body.
    FormatState GetFormatState() const;

    // The inline toggles. With a non-empty selection they apply the
    // shared per-run marker semantics of ToggleInlineMarker
    // (formatting.cpp), the resolution of divergence 1: a selection
    // that only partially overlaps a run extends it, an exactly
    // wrapped selection unwraps, and a multi run selection merges
    // into one wrap around what the runs covered. With an empty
    // caret, bold and italic toggle the PENDING typing format
    // instead and write nothing to the document (the empty caret
    // rules of the text guide); strikethrough and code insert the
    // bare marker pair with the caret between, the empty selection
    // branch of ToggleInlineMarker.
    void ToggleBold();
    void ToggleItalic();
    void ToggleStrike();
    // Code keeps the Windows whole line branch: a selection that
    // spans one or more entire lines toggles a fenced code block
    // (the shared ToggleCodeBlock) rather than inline backticks.
    void ToggleCode();
    // The link command. The url prompt stays with the port (the
    // Win32 dialog builder, the mac alert); the shell passes the
    // resolved destination here. The link needs a non-empty
    // selection, and the insert itself is the shared InsertLink.
    void ToggleInlineLink(const std::string& url);
    // Takes EVERY inline formatting marker away from the selection,
    // through the shared strip-all engine (ClearInlineFormatting),
    // plus the block formatting of the first line. This is the
    // home of the strip-all behavior the family's toggles gave up
    // when they unified on the per-run semantics.
    void ClearFormat();

    // Puts typed text through the pending format: the first typed
    // character opens the markers around itself, the next ones
    // extend the run by replacing its closing markers, so a
    // continuous input stays one span instead of nesting markers
    // (text guide, rules 1 and 2). Moved in from both ports, whose
    // bodies were the same modulo spelled state.
    void ApplyPendingTypingFormat(const std::string& value);
    // Ends the pending format and the typing run. The port calls it
    // from every caret move and every path that replaces the
    // selection (word processor guide A-H, the canonical caret).
    void ClearPendingFormat();
    // Restores the pending state an undo or redo entry carries, so
    // Cmd+Z brings the old pending toggles back before it touches
    // any text (the empty caret rules, rule 5).
    void RestorePendingFormat(const UndoEntry& entry, bool redo);

    // -------------------------------------------------------------------
    // Family 4: find and replace. The bar, the match list and the
    // scope query stay with the ports; what changes the text is here.
    // -------------------------------------------------------------------

    // Replaces one match. Inside a table cell the replacement goes
    // through the same sanitizing a paste does, so a pipe or a row
    // break cannot turn the cell into table syntax (table spec rule
    // 10). This resolved the map's divergence 2: the Windows path
    // spliced raw text. The edit is one undo step of its own, and
    // the inserted text is left selected, so the port either moves
    // on to the next match or leaves the text selected when none is
    // left (find spec AC-12). Read mode is a no-op.
    void ReplaceMatch(uint32_t offset, uint32_t length,
                      const std::string& replacement);

    // Swaps the whole document for the text the find state built
    // for Replace All. One undo entry for the sweep, and the caret
    // goes to the top of the document, the Windows answer. The port
    // has already ruled out the zero match case. Read mode is a
    // no-op.
    void ReplaceAllText(const std::string& replaced);

    // -------------------------------------------------------------------
    // Family 5: tables. The pickers (the Win32 grid, the mac popover)
    // and the ribbon or menu wiring stay with the ports; every command
    // that changes the table text is here. The algorithms were shared
    // already (tableedit.cpp, navigation.cpp); what moves is the glue
    // both ports wrote twice. Each command is one undo step and does
    // nothing in read mode. They return whether text changed.
    // -------------------------------------------------------------------

    // True when the caret, or the anchor side of a selection, sits in
    // a table. This is the one rule for "in a table": Tab, paste,
    // insert and the ribbon all ask it.
    // Whether the caret sits in a fenced or indented code block, or in a
    // diagram: the place where markdown formatting has no meaning. The
    // command gates read this, so a format command inside a fence stands
    // down instead of injecting markers into source nobody rendered.
    bool CaretInCodeBlock() const;

    // Whether the caret sits in the form of code the code toggle can take
    // away: a fenced or indented code block. A diagram and a .json row are
    // code-like too, but their fence is the file kind's wrapper, so the
    // toggle stands down there.
    bool CaretInCodeTextBlock() const;

    // Whether this document came from a standalone .mmd or .svg file. Its
    // buffer is one synthetic fence around bare diagram source, so the
    // markdown commands never apply, however the caret is placed.
    bool InDiagramDocument() const {
        return fileFormat_.isMmd || fileFormat_.isSvg;
    }

    // The document is a CSV or TSV table: read, filtered and copied, and
    // edited one field at a time since plan 2026-11-29 (slice 1). Every
    // editing command that acts on the whole text still stands down; the
    // cell bodies below are the only writes.
    bool InTableDocument() const { return fileFormat_.isTable; }

    // One CSV cell is a field of the file. These two plan the splice with
    // csvedit, record one undo entry and move the caret. They refuse in read
    // mode, outside a field, and in a padded grid position. The delimiter is
    // the one the file was read with, so an edit can never re-split the table
    // it is editing.
    bool InsertTableCellText(const std::string& typed);
    bool DeleteTableCellText(bool forward);

    // A whole CSV record added above or below the one the caret is in, with
    // the grid's width and the file's own line ending, or the record removed
    // from its first byte through its line ending (plan slice 3). Both are
    // one splice and one undo entry, and both refuse in read mode and outside
    // a record.
    bool InsertCsvRecord(bool above);
    bool RemoveCsvRecord();
    // A column added after (right) or before the caret's column, or removed,
    // as one splice over the table's span (plan slice 4).
    bool AddCsvColumn(bool right);
    bool RemoveCsvColumn();
    // A selection inside one field, deleted as one splice, and pasted text as
    // one record per line (plan slice 5).
    bool DeleteCsvSelection();
    bool PasteCsvText(const std::string& text);

    // The document came from a standalone .json file: a pretty-printed
    // fence shown as a tree (see references/json-view.md).
    bool InJsonDocument() const { return fileFormat_.isJson; }

    // A .json document is edited in the source view, never in the rendered
    // tree (owner decision, 2026-11-30). The tree stays a view: no caret in
    // a row, no typing into a node, and the fold marks remain its own
    // affordance. The mode switch on both shells asks this before it sets
    // the view, and RouteForTextInput answers kNone while the tree is the
    // thing on screen, so a stale view flag cannot route a keystroke into a
    // node either.
    bool EditsInSourceView() const { return fileFormat_.isJson; }

    // The source view a mode implies, the mirror of EditsInSourceView. A
    // .json is edited in its source view and read as its tree, so its flag
    // is the mode in both directions. A kind that is read and edited in the
    // rendered page keeps whatever the reader chose. Both shells ask this
    // where they move their own view flag, on a mode change and on a load.
    bool SourceViewForMode(bool sourceView) const {
        return EditsInSourceView() ? editing_ : sourceView;
    }

    // One JSON scalar was one token of the buffer with jsonedit planning
    // the splice. Since 2026-11-30 no surface reaches these: a .json is
    // edited in the source view as bytes, and the rendered tree takes no
    // caret. They stay for the tests and as the record of the token editor,
    // and the plan lists them for the owner to approve deleting.
    bool InsertJsonValueText(const std::string& typed);
    bool DeleteJsonValueText(bool forward);

    // The Return key, once, for both ports (decision D7, plan 2026-11-29).
    // A CSV record ends at a line break, so Return is not a paragraph break
    // in a table document, and a JSON value cannot be split across lines:
    // both refuse the key outside the source view. In the source view the
    // reader edits the file's own bytes, so the byte goes in plainly. In a
    // markdown document the markdown paragraph rules run, except in the
    // source view, which inserts the byte there too. Returns false when the
    // key does nothing, so a refused keystroke is never a change.
    bool InsertReturn(bool sourceView, bool softBreak);

    // What one typed character (and one delete) does in this document and
    // this view, decided once for both ports (decision D6, plan 2026-11-29).
    // The source view is a byte editor on both shells: the reader sees the
    // file's bytes and edits them, so no markdown escaping, no CSV field
    // planner and no JSON token planner runs. The rendered view keeps each
    // kind's own body, which is what makes an edit a field edit rather than
    // a byte splice. A .json has no rendered text body at all: the owner
    // made the tree a view on 2026-11-30, and editing happens in the source
    // view.
    enum class TextRoute {
        kCell,       // a CSV field, through InsertTableCellText
        kSource,     // the source view's plain byte edit
        kMarkdown,   // the shell's own markdown body
        kNone,       // the rendered .json tree: no text body at all
    };
    TextRoute RouteForTextInput(bool sourceView) const;

    // The source view's plain byte insert and delete: one splice, one undo
    // entry, no escaping and no document structure. A delete takes one
    // character before or after the caret, or the selection. Both refuse in
    // read mode, and a delete that removes nothing answers false.
    bool InsertSourceText(const std::string& typed);
    bool DeleteSourceText(bool forward);

    // A member or an element added to the object or array the caret is in,
    // as one splice and one undo entry (plan 2026-11-29, slice 6). Adding
    // leaves the caret in the new key's text, or on the new element's
    // value, so the reader names it with the same planned token edit every
    // scalar gets. Removing takes the comma that keeps the list valid, and
    // the only child leaves an empty container on one line. Both refuse in
    // read mode, and each refuses the container kind it does not own.
    bool AddJsonMember();
    bool RemoveJsonMember();
    bool AddJsonElement();
    bool RemoveJsonElement();

    // Starts a rename: one splice clears the key's text and leaves the caret
    // between the quotes of the now empty key, so the reader types the new
    // name in one run. One undo entry, and the body parses at every step.
    bool BeginJsonRename();

    // What the caret is inside in the .json body, for the command gates:
    // an object, an array, and key text of one member. All three come from
    // one walk, and all three are false for anything but a .json document.
    void JsonCaretFacts(bool* inObject, bool* inArray, bool* inKey) const;

    // Whether a rename resolves at the caret. The answer is the one the
    // command itself acts on: the caret anywhere in an object member,
    // from the key's first quote through the value, with nothing
    // selected, is a member whose key `BeginJsonRename` clears. Asking
    // the same question the handler asks keeps the gate from greying
    // the item where the command would work (menu review, L3).
    bool JsonRenameTarget() const;

    // The foldable row the caret sits on, as its tree path, so Fold can
    // close or open the node the reader is looking at. False when the
    // row holds no children, the body does not scan, or the document is
    // not a .json one. A view fact: nothing is written to disk.
    bool JsonFoldAtCaret(std::string* path) const;

    // Whether the document may be written, and the reason when it may not:
    // a .json whose fence body no longer parses is refused with the parser's
    // own error, line and column included (decision D4). Every other kind
    // answers yes.
    bool CanSave(std::string* reason) const;

    // The text the "Open in JSON Editor Online" command copies to the
    // clipboard: the pretty-printed body, with the synthetic fence
    // taken off, not the raw bytes on disk (those may be minified).
    std::string JsonEditorPayload() const {
        if (!fileFormat_.isJson) return std::string();
        return UnwrapLangFence("json", buffer_.Text());
    }

    // The header row is a view choice, not a text edit. It may interrupt
    // the parser's guess and reparse the same buffer with the first record
    // kept or removed from the body.
    bool CsvHeaderEnabled() const;
    void SetCsvHeader(bool on);
    void ToggleCsvHeader();

    // shell does with them. One set per file: loading another document starts
    // from no filters, because the columns are not the same columns.
    const csvfilter::State& tableFilters() const { return tableFilters_; }
    void SetTableFilter(std::size_t column, const std::string& query,
                        bool exact = false) {
        tableFilters_.Set(column, query, exact);
    }
    void ClearTableFilters() { tableFilters_.ClearAll(); }

    // The fold state of the open .json document's tree. A view fact, not a
    // document fact: nothing is written to disk, and the paths survive a
    // reparse because they name values, not block indices.
    const jsontree::ViewState& jsonView() const { return jsonView_; }
    void ToggleJsonNode(const std::string& path) { jsonView_.Toggle(path); }
    void SetJsonNodeCollapsed(const std::string& path, bool collapsed) {
        jsonView_.SetCollapsed(path, collapsed);
    }

    bool CaretInTable() const;

    // What the table commands can do at the caret. The ribbon greys
    // out a command from it, and the commands call it too, so a live
    // button never does nothing (table spec, capability rules).
    TableCapabilities CaretTableCapabilities() const;

    bool AddTableRow(bool below);
    bool RemoveTableRow();
    bool AddTableColumn(bool right);
    bool RemoveTableColumn();
    bool SetTableColumnAlign(TableAlignMark mark);
    // Refused on the header and delimiter rows (table spec 22).
    bool SplitTableCell();

    // Removes the whole table in one splice. The caret goes to the
    // block that followed it, or to where the table stood.
    bool RemoveTable();

    // A new table of the given size at the caret, replacing a
    // selection. A table never nests, and it always gets a blank
    // separator line in front, or the block before would absorb it.
    // The caret lands in the first header cell.
    bool InsertTable(int cols, int rows);

    // A converted spreadsheet block as a table at the caret, with the
    // same line handling. firstCellCaret is the offset of the first
    // cell to land in, counted from the start of the table text.
    bool InsertPastedTable(const std::string& table, uint32_t firstCellCaret);

    // Tab from the last cell: a blank row with the table's column
    // count, and the caret in its first cell.
    bool AppendRowToTable();

    // Splices the buffer and records the undo entry in one step, so
    // the table, find and link paths of both ports share one entry
    // shape. The stamp comes from the platform clock, so both ports
    // stamp the same monotonic ms.
    void SpliceWithUndo(uint32_t offset, uint32_t length,
                        const std::string& replacement);

    // What a command body calls when it has changed the document:
    // the port re-parses, re-renders and re-syncs its chrome. The
    // handler runs inside the command, so the call order stays the
    // one the old command twins kept.
    using DocumentChangedHandler = std::function<void()>;
    void SetDocumentChangedHandler(DocumentChangedHandler handler) {
        documentChanged_ = std::move(handler);
    }

    // What a command body calls when only the caret notion changed:
    // a pending toggle at an empty caret, or a query that depends
    // on the selection. The port refreshes its buttons and menus;
    // nothing about the document text changed.
    using SelectionChangedHandler = std::function<void()>;
    void SetSelectionChangedHandler(SelectionChangedHandler handler) {
        selectionChanged_ = std::move(handler);
    }

private:
    // Takes the block away from the caret: a fenced block by its two fence
    // lines, an indented block by its indentation. Answers false when the
    // caret is not in a block the toggle can leave.
    bool LeaveCodeBlock();

    // Declaration order matters: the edit controller binds to the
    // buffer and the selection by address in its constructor.
    TextBuffer buffer_;
    Selection sel_;
    EditController editor_;
    UndoStack undo_;
    // The parsed document, refreshed by the ports' reparse paths
    // (their alias of document()). It is declared here because it
    // depends on nothing; no binding order applies to it.
    Document document_;
    // The pending typing format state.
    PendingFormatState pending_;
    bool editing_ = false;
    FileFormat fileFormat_;
    // The buffer text as the file delivered it. A .json save writes the
    // pretty body once an edit has changed the buffer (decision D3), and
    // compacts only while the buffer still equals what was loaded, so an
    // open-and-save of an untouched file keeps its own bytes. Compared
    // rather than read from the dirty flag, because the flag clears on
    // every save and would compact the reader's document on the second one.
    std::string loadedText_;
    // The filters on the open table's columns. Empty for every other kind of
    // document, and cleared when another file is loaded.
    csvfilter::State tableFilters_;
    // The .json tree's fold state. Empty for every other kind of document,
    // and cleared when another file is loaded; a reload of the same file
    // keeps it, the way a reload keeps the table filters.
    jsontree::ViewState jsonView_;
    DocumentChangedHandler documentChanged_;
    SelectionChangedHandler selectionChanged_;

    // The shared body of the bold and italic toggles: a pending
    // toggle at an empty caret, the shared marker toggle over a
    // selection (moved in from App::ToggleInlineWithPending).
    void ToggleInlineWithPending(const std::string& marker, bool bold);

    // One table operation: the span goes in as one splice, the undo
    // coalescing breaks so a following keystroke starts a new step, and
    // the caret moves to where the operation says.
    void RewriteTableSpan(uint32_t start, uint32_t length,
                          const std::string& text, uint32_t caret);
    // The one body behind InsertTableCellText, DeleteTableCellText and the
    // JSON scalar pair: the splice, one undo entry, the caret where the
    // planner says.
    void ApplyTextSplice(std::uint32_t offset, std::uint32_t length,
                         const std::string& text, std::uint32_t caret,
                         bool deleting);
    // The shared insert of a table block at the caret (grid insert and
    // paste): separator lines, trailing break, one splice.
    bool InsertTableBlock(const std::string& table, uint32_t firstCellCaret);

    // Drops the fold paths a removed member or a renamed key left behind.
    // A body that no longer scans keeps the reader's folds, because the
    // page is the raw fence and there is nothing to fold yet.
    void PruneJsonFolds();

    // One undo step for a pending toggle, recorded by the toggle
    // body above (text guide, bold and italic at an empty caret,
    // rule 5). It carried the port-side callers of the pre
    // controller waves; those shells are gone now.
    void RecordPendingFormatUndo(const Selection& sel, bool beforeBold,
                                 bool beforeItalic, bool beforeBoldSet,
                                 bool beforeItalicSet, bool afterBold,
                                 bool afterItalic, bool afterBoldSet,
                                 bool afterItalicSet);

    void NotifyDocumentChanged() {
        if (documentChanged_) documentChanged_();
    }
    void NotifySelectionChanged() {
        if (selectionChanged_) selectionChanged_();
    }
};
