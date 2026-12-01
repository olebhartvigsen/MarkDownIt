// The document controller bodies (plan 4.1, extraction batch 4).
//
// The command bodies below are the movers from the two ports, kept
// byte for byte in what they do: the splice and the undo entries
// come from the shared formatting functions exactly as before, and
// only the shell around them moved. The undo stamping is the one
// deliberate change: every entry the controller builds goes through
// the platform clock (GetMonotonicMs, defined at the top of this
// file), so both ports and every test target stamp alike.
//
// The inline family (formatting.cpp) unified on the shared per-run
// marker semantics here, the resolution the map directed for its
// divergence 1: the old Windows toggle stripped every run of the
// type, the shared body extends, unwraps and merges runs instead,
// and the strip-all engine lives on as the ClearFormat body. The
// test corpus in tests/transcripts/inline_formatting pins what that
// means, and runs on both platform jobs.

#include "documentcontroller.h"

#include <algorithm>
#include <chrono>
#include <set>

#include "csv.h"
#include "csvdocument.h"
#include "formatting.h"
#include "navigation.h"
#include "tableedit.h"
#include "platformservices.h"
#include "textenc.h"

// The undo clock of the shared code. It lives in the controller
// itself, not in the app halves, because the controller compiles into
// the test targets on both runners, and the app translation units do
// not: the link of the skeleton wave needed the symbol from exactly
// here. The steady clock is monotonic on every platform, so the 800 ms
// coalescing rule of the undo stack reads the same clock everywhere
// (undo stack guide, platform services).
namespace platform {

uint64_t GetMonotonicMs() {
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch())
            .count());
}

}  // namespace platform

DocumentController::DocumentController()
    : editor_(&buffer_, &sel_) {
    // The edit controller and the undo stack work as one unit: every
    // typed or spliced change lands in the stack through the editor.
    editor_.SetUndoStack(&undo_);
}

// Family 2: headings and lists. One body now, where the Windows
// wrappers (app.cpp) and the mac twins (main_mac.mm) each carried a
// copy. The gate first: a mutating command is a no-op in read mode,
// never a mode switch. The undo entry comes from the formatting
// function itself, the coalescing break keeps the command its own
// undo step, and the port re-parses and redraws through the handler.
void DocumentController::SetHeading(int level) {
    if (!editing_) return;
    SetHeadingLevel(&buffer_, &sel_, level, &undo_);
    editor_.BreakUndoCoalesce();
    NotifyDocumentChanged();
}

void DocumentController::ToggleBullets() {
    if (!editing_) return;
    ToggleUnorderedList(&buffer_, &sel_, &undo_);
    editor_.BreakUndoCoalesce();
    NotifyDocumentChanged();
}

void DocumentController::ToggleNumbering() {
    if (!editing_) return;
    ToggleOrderedList(&buffer_, &sel_, &undo_);
    editor_.BreakUndoCoalesce();
    NotifyDocumentChanged();
}

void DocumentController::ToggleQuote() {
    if (!editing_) return;
    ToggleBlockquote(&buffer_, &sel_, &undo_);
    editor_.BreakUndoCoalesce();
    NotifyDocumentChanged();
}

void DocumentController::Indent() {
    if (!editing_) return;
    IndentLine(&buffer_, &sel_, &undo_);
    editor_.BreakUndoCoalesce();
    NotifyDocumentChanged();
}

void DocumentController::Outdent() {
    if (!editing_) return;
    OutdentLine(&buffer_, &sel_, &undo_);
    editor_.BreakUndoCoalesce();
    NotifyDocumentChanged();
}

// ---------------------------------------------------------------------------
// Family 3: inline formatting and the undo plumbing around it.
// ---------------------------------------------------------------------------

// The format state query, moved in from the Windows body whole: the
// caret path accepts a span that merely touches the caret position
// (closed interval, plus the spans that end right before or start
// right after it), the selection path trims whitespace and takes
// every overlapping span, table cells answer through their own u16
// mapping, and the pending typing format overrides the empty-caret
// answer when it is set. The mac strip and the Windows ribbon read
// this one answer now.
FormatState DocumentController::GetFormatState() const {
    FormatState fs;
    const auto& text = buffer_.Text();
    if (text.empty()) return fs;

    uint32_t caret = sel_.active.offset;
    if (caret > text.size()) caret = static_cast<uint32_t>(text.size());

    // Helper lambda: check table cell inline formatting.
    // For a table node, iterate all rows/cells and check if the caret
    // or selection overlaps any CellInlineSpan (converting u16 indices
    // to source byte offsets via u16ToSrc). Also scan the raw source
    // text for markdown markers as a fallback.
    auto checkTableCells = [&](const Node& node, uint32_t chkStart, uint32_t chkEnd) {
        // Path 1: CellInlineSpan via u16ToSrc mapping.
        for (const auto& row : node.rows) {
            for (const auto& cell : row.cells) {
                if (cell.u16ToSrc.empty() || cell.inlineSpans.empty()) continue;
                uint32_t cellSrcStart = cell.srcOffset;
                uint32_t cellSrcEnd = cell.u16ToSrc.back() + 1;
                if (chkEnd <= cellSrcStart || chkStart >= cellSrcEnd) continue;

                for (const auto& span : cell.inlineSpans) {
                    if (span.u16Start >= cell.u16ToSrc.size()) continue;
                    uint32_t spanSrcStart = cell.u16ToSrc[span.u16Start];
                    uint32_t spanSrcEnd;
                    if (span.u16End < cell.u16ToSrc.size())
                        spanSrcEnd = cell.u16ToSrc[span.u16End];
                    else
                        spanSrcEnd = cellSrcEnd;

                    // Check overlap with [chkStart, chkEnd).
                    if (spanSrcEnd <= chkStart || spanSrcStart >= chkEnd) continue;
                    if (span.bold)   fs.bold = true;
                    if (span.italic) fs.italic = true;
                    if (span.code)   fs.code = true;
                    if (span.strike) fs.strike = true;
                }
            }
        }

        // Path 2: raw source text marker scan (fallback).
        // Scan the source text around chkStart for markdown markers.
        // This catches formatting that u16ToSrc mapping might miss.
        // Find cell boundaries (pipe chars or newlines).
        uint32_t pos = (chkStart + chkEnd) / 2; // use midpoint
        if (pos >= text.size()) return;
        uint32_t left = pos;
        while (left > 0 && text[left - 1] != '|' && text[left - 1] != '\n')
            left--;
        uint32_t right = pos;
        while (right < text.size() && text[right] != '|' && text[right] != '\n')
            right++;
        // For each marker type, scan left for opening, right for closing.
        auto findFmt = [&](char ch, uint32_t mlen) -> bool {
            // Scan left from `pos` for `mlen` consecutive `ch` chars.
            for (uint32_t i = pos; i >= left + mlen; i--) {
                bool match = true;
                for (uint32_t k = 0; k < mlen; k++)
                    if (text[i - 1 - k] != ch) { match = false; break; }
                if (match) {
                    // Check that these aren't part of a longer run (e.g.
                    // *** is both bold+italic, not just bold).
                    // Also check the char before the run to distinguish
                    // ** (bold) from * (italic).
                    if (mlen == 1 && i >= left + 2 && text[i - 2] == ch)
                        continue; // part of a longer ** run, skip for single-*
                    // Found opening. Scan right for closing of same length.
                    for (uint32_t j = pos; j + mlen <= right; j++) {
                        bool match2 = true;
                        for (uint32_t k = 0; k < mlen; k++)
                            if (text[j + k] != ch) { match2 = false; break; }
                        if (match2) return true;
                    }
                    return false;
                }
                if (i == 0) break;
            }
            return false;
        };
        if (findFmt('*', 2)) fs.bold = true;
        if (findFmt('~', 2)) fs.strike = true;
        if (findFmt('`', 1)) fs.code = true;
        if (!fs.bold && findFmt('*', 1)) fs.italic = true;
    };

    // Collapsed caret: check any inline span whose [cs, ce) range
    // contains the caret position, using CLOSED intervals (cs <= P
    // AND P <= ce). This detects formatting at both the start and end
    // of a span, matching how Word and VS Code behave. Also detect
    // spans that end right before or start right after the caret
    // (adjacent), so the button stays active at boundaries.
    if (sel_.Empty()) {
        uint32_t lo = (caret > 0) ? caret - 1 : 0;
        uint32_t hi = (caret < text.size()) ? caret + 1 : caret;

        for (const auto& node : document_.nodes) {
            uint32_t bs = node.srcOffset;
            uint32_t be = bs + node.srcLength;
            if (caret < bs || caret > be) continue;

            if (node.block == BlockKind::Heading) {
                fs.headingLevel = node.level;
            } else if (node.block == BlockKind::List) {
                if (node.ordered) fs.inNumbering = true;
                else fs.inBullets = true;
            } else if (node.block == BlockKind::BlockQuote) {
                fs.inQuote = true;
            }

            // Regular inline spans.
            for (const auto& child : node.children) {
                uint32_t cs = child.srcOffset;
                uint32_t ce = cs + child.srcLength;
                bool hit = (cs <= caret && caret <= ce);
                if (!hit) {
                    if (ce == lo) hit = true;      // span ends right before caret
                    if (cs == hi) hit = true;      // span starts right after caret
                }
                if (hit) {
                    if (child.strong) fs.bold = true;
                    if (child.em)     fs.italic = true;
                    if (child.code)   fs.code = true;
                    if (child.strike) fs.strike = true;
                }
            }

            // Table cell spans.
            if (node.block == BlockKind::Table) {
                checkTableCells(node, caret, caret + 1);
            }
        }
        if (pending_.boldSet) fs.bold = pending_.bold;
        if (pending_.italicSet) fs.italic = pending_.italic;
        return fs;
    }

    // Non-empty selection: trim whitespace, then check ALL blocks and
    // ALL inline blocks that overlap the trimmed range. Do NOT stop
    // after the first block, since the selection may span paragraphs.
    uint32_t start = sel_.Start();
    uint32_t end = start + sel_.Length();
    if (end > text.size()) end = static_cast<uint32_t>(text.size());

    while (start < end &&
           (text[start] == ' ' || text[start] == '\t' ||
            text[start] == '\n' || text[start] == '\r'))
        start++;
    while (end > start &&
           (text[end - 1] == ' ' || text[end - 1] == '\t' ||
            text[end - 1] == '\n' || text[end - 1] == '\r'))
        end--;

    if (start >= end) {
        start = sel_.Start();
        end = start + 1;
        if (end > text.size()) end = static_cast<uint32_t>(text.size());
    }

    for (const auto& node : document_.nodes) {
        uint32_t bs = node.srcOffset;
        uint32_t be = bs + node.srcLength;
        if (end <= bs || start >= be) continue;

        if (node.block == BlockKind::Heading) {
            fs.headingLevel = node.level;
        } else if (node.block == BlockKind::List) {
            if (node.ordered) fs.inNumbering = true;
            else fs.inBullets = true;
        } else if (node.block == BlockKind::BlockQuote) {
            fs.inQuote = true;
        }

        for (const auto& child : node.children) {
            uint32_t cs = child.srcOffset;
            uint32_t ce = cs + child.srcLength;
            if (cs >= end || ce <= start) continue;
            if (child.strong) fs.bold = true;
            if (child.em)     fs.italic = true;
            if (child.code)   fs.code = true;
            if (child.strike) fs.strike = true;
        }

        // Table cell spans.
        if (node.block == BlockKind::Table) {
            checkTableCells(node, start, end);
        }
    }
    return fs;
}

// The shared body of the bold and italic toggles (moved in from
// App::ToggleInlineWithPending on the mac side; the Windows twins
// had the same shape around their own state). With a selection the
// SHARED marker toggle applies the guide's per-run rules. An empty
// caret toggles what the NEXT characters get and changes nothing in
// the document (text guide, fed og kursiv ved et tomt caret rules 1
// and 2): the pending toggle is its own undo step, and undo brings
// the old pending state back before it touches any text (rule 5).
void DocumentController::ToggleInlineWithPending(const std::string& marker,
                                                 bool bold) {
    if (!editing_) return;
    if (!sel_.Empty()) {
        ClearPendingFormat();
        ToggleInlineMarker(&buffer_, &sel_, marker, &undo_);
        editor_.BreakUndoCoalesce();
        NotifyDocumentChanged();
        return;
    }

    const bool beforeBold = pending_.bold;
    const bool beforeItalic = pending_.italic;
    const bool beforeBoldSet = pending_.boldSet;
    const bool beforeItalicSet = pending_.italicSet;

    bool& value = bold ? pending_.bold : pending_.italic;
    bool& set = bold ? pending_.boldSet : pending_.italicSet;
    // The pending state starts from the format the caret sits in
    // when nothing is pending yet, read through the moved query (so
    // a caret next to or inside a span counts, the same answer the
    // ribbon buttons show).
    const FormatState fs = GetFormatState();
    const bool current =
        set ? value : (bold ? fs.bold : fs.italic);
    value = !current;
    set = true;
    pending_.runActive = false;
    pending_.runSuffixBytes = 0;
    RecordPendingFormatUndo(sel_, beforeBold, beforeItalic, beforeBoldSet,
                            beforeItalicSet, pending_.bold, pending_.italic,
                            pending_.boldSet, pending_.italicSet);
    editor_.BreakUndoCoalesce();
    NotifySelectionChanged();
}

void DocumentController::ToggleBold() {
    if (!editing_) return;
    ToggleInlineWithPending("**", true);
}

void DocumentController::ToggleItalic() {
    if (!editing_) return;
    ToggleInlineWithPending("*", false);
}

// Strikethrough carries no pending format on either port, so it
// answers the shared marker toggle directly: the exactly wrapped
// selection unwraps, the empty caret inserts the bare pair with the
// caret between them, and a partial overlap extends the run (the
// resolution of the map's divergence 1 applied to this marker).
void DocumentController::ToggleStrike() {
    if (!editing_) return;
    ToggleInlineMarker(&buffer_, &sel_, "~~", &undo_);
    editor_.BreakUndoCoalesce();
    NotifyDocumentChanged();
}

// Code keeps the whole line branch the Windows twin carried: a
// selection that spans one or more entire lines toggles a fenced
// code block through the shared ToggleCodeBlock, and any other
// selection answers the inline backtick toggle. Both branches are
// shared formatting functions, so the mac menu item gains the
// fenced shape under it rather than a new body.
void DocumentController::ToggleCode() {
    if (!editing_) return;
    // A caret anywhere in a fenced or indented code block leaves it: the
    // block the caret sits in is what the control stands for there, so the
    // same toggle that opened a block closes the one the caret is in. This
    // runs before the inline branch, which used to put a backtick pair
    // inside the code and made the block impossible to leave from a bare
    // caret.
    if (CaretInCodeTextBlock() && LeaveCodeBlock()) {
        editor_.BreakUndoCoalesce();
        NotifyDocumentChanged();
        return;
    }
    // Code the toggle cannot leave, a diagram or a .json row, is still
    // code: the markdown branch below would put a backtick pair into
    // source nobody wrote as prose, so the toggle stands down with the
    // rest of the markdown marks.
    if (CaretInCodeBlock()) return;
    if (!sel_.Empty()) {
        const std::string& text = buffer_.Text();
        uint32_t start = sel_.Start();
        uint32_t end = start + sel_.Length();
        // Check if the selection starts at the beginning of a line and
        // ends at the end of a line (or at a newline character).
        bool startsAtLineStart = (start == 0 || text[start - 1] == '\n');
        bool endsAtLineEnd = (end >= text.size() || text[end] == '\n');
        // Also handle selections that end right before the newline
        // (e.g. the last visible character, not including the newline).
        if (end > 0 && end <= text.size() && end < text.size() && text[end] != '\n') {
            // Check if the rest of the line is only whitespace
            uint32_t check = end;
            while (check < text.size() && text[check] != '\n') {
                if (text[check] != ' ' && text[check] != '\t') break;
                check++;
            }
            if (check >= text.size() || text[check] == '\n')
                endsAtLineEnd = true;
        }
        if (startsAtLineStart && endsAtLineEnd) {
            ToggleCodeBlock(&buffer_, &sel_, &undo_);
            editor_.BreakUndoCoalesce();
            NotifyDocumentChanged();
            return;
        }
    }
    // Default: inline code (single backticks).
    ToggleInlineMarker(&buffer_, &sel_, "`", &undo_);
    editor_.BreakUndoCoalesce();
    NotifyDocumentChanged();
}

// The link command body. The dialog itself stays with the port
// (the Win32 builder and the mac alert); this takes the resolved
// destination. The base editor specification requires a non-empty
// visible selection for link formatting, so an empty caret or an
// empty destination changes nothing.
void DocumentController::ToggleInlineLink(const std::string& url) {
    if (!editing_) return;
    if (sel_.Empty()) return;
    if (url.empty()) return;
    InsertLink(&buffer_, &sel_, url, &undo_);
    editor_.BreakUndoCoalesce();
    NotifyDocumentChanged();
}

// The inline markers go away first, through the shared strip-all
// engine, then the block formatting of the first line follows per
// the block state the query reads (this is the Windows twin's body,
// which already ran the shared module and kept every undo entry:
// the mac twin cleared the block prefix with a blind splice that
// recorded nothing, and read the inline engine through stale bit
// offsets; one body now, one order, one undo trail).
void DocumentController::ClearFormat() {
    if (!editing_) return;
    if (sel_.Empty()) return;  // a selection is needed to clear anything

    ClearInlineFormatting(document_, &buffer_, &sel_, &undo_);

    // Remove BLOCK-level formatting: headings, lists, blockquotes.
    // The query re-reads the parse the command runs under, the same
    // re-read the twin performed after the inline change.
    FormatState fs = GetFormatState();
    if (fs.headingLevel > 0) {
        SetHeadingLevel(&buffer_, &sel_, 0, &undo_);
    }
    if (fs.inBullets)  ToggleUnorderedList(&buffer_, &sel_, &undo_);
    if (fs.inNumbering) ToggleOrderedList(&buffer_, &sel_, &undo_);
    if (fs.inQuote)    ToggleBlockquote(&buffer_, &sel_, &undo_);

    editor_.BreakUndoCoalesce();
    NotifyDocumentChanged();
}

// The pending format reaches the document only when text does. The
// first typed character opens the markers around itself; the next
// ones replace the run's closing markers with themselves plus the
// markers, so the run extends instead of nesting (text guide, fed
// og kursiv ved et tomt caret rules 1 and 2). The two port bodies
// were this same code twice; the empty input guard keeps a no-op
// input from recording a no-op splice.
void DocumentController::ApplyPendingTypingFormat(const std::string& value) {
    std::string prefix;
    std::string suffix;
    if (pending_.boldSet && pending_.bold) {
        prefix += "**";
        suffix = "**" + suffix;
    }
    if (pending_.italicSet && pending_.italic) {
        prefix += "*";
        suffix = "*" + suffix;
    }

    if (value.empty()) {
        pending_.runActive = false;
        pending_.runSuffixBytes = 0;
        return;
    }
    if (suffix.empty()) {
        editor_.InsertText(value);
        pending_.runActive = false;
        pending_.runSuffixBytes = 0;
        return;
    }

    const std::string& source = buffer_.Text();
    const uint32_t caret = sel_.active.offset;
    const uint32_t suffixBytes = static_cast<uint32_t>(suffix.size());
    const bool canExtend = pending_.runActive && sel_.Empty() &&
        pending_.runSuffixBytes == suffixBytes &&
        caret >= suffixBytes &&
        source.compare(caret - suffixBytes, suffixBytes, suffix) == 0;

    if (canExtend) {
        editor_.ReplaceTextRange(caret - suffixBytes, suffixBytes,
                                 value + suffix, EditType::Insert);
    } else {
        editor_.InsertText(prefix + value + suffix);
    }
    pending_.runActive = true;
    pending_.runSuffixBytes = suffixBytes;
}

// Ends the pending format and the typing run: the next characters
// start fresh wherever the caret lands (text guide, fed og kursiv
// ved et tomt caret rule 3). Every click and caret move of the ports
// arrives through their selection paths, which call this.
void DocumentController::ClearPendingFormat() {
    pending_.boldSet = false;
    pending_.italicSet = false;
    pending_.runActive = false;
    pending_.runSuffixBytes = 0;
}

// Restores the pending state an undo or redo entry carries. The port
// undo paths call this right after the editor applied the entry, so
// the pending toggles travel with the undo history (the empty caret
// rules, rule 5).
void DocumentController::RestorePendingFormat(const UndoEntry& entry,
                                              bool redo) {
    if (!entry.hasPendingFormat) return;
    if (redo) {
        pending_.bold = entry.afterPendingBold;
        pending_.italic = entry.afterPendingItalic;
        pending_.boldSet = entry.afterPendingBoldSet;
        pending_.italicSet = entry.afterPendingItalicSet;
    } else {
        pending_.bold = entry.pendingBold;
        pending_.italic = entry.pendingItalic;
        pending_.boldSet = entry.pendingBoldSet;
        pending_.italicSet = entry.pendingItalicSet;
    }
    pending_.runActive = false;
    pending_.runSuffixBytes = 0;
}

void DocumentController::ReplaceMatch(uint32_t offset, uint32_t length,
                                      const std::string& replacement) {
    if (!editing_ || length == 0) return;
    std::string text = replacement;
    if (IsOffsetInTable(document_, offset)) {
        text = SanitizePasteForTableCell(text);
    }
    // The match is the selection the undo entry returns to.
    sel_.anchor = CaretPos{offset};
    sel_.active = CaretPos{offset + length};
    editor_.ReplaceTextRange(offset, length, text, EditType::Other);
    // The replacement is one undo step of its own; the next keystroke
    // must not merge into it.
    editor_.BreakUndoCoalesce();
    // The editor leaves a caret after the text; keep the text selected.
    sel_.anchor = CaretPos{offset};
    ClearPendingFormat();
    NotifyDocumentChanged();
}

void DocumentController::ReplaceAllText(const std::string& replaced) {
    if (!editing_) return;
    const std::string original = buffer_.Text();
    const Selection before = sel_;
    buffer_.Splice(0, static_cast<uint32_t>(original.size()), replaced);
    sel_.Collapse(CaretPos{0});
    UndoEntry entry{};
    entry.offset = 0;
    entry.removed = original;
    entry.inserted = replaced;
    entry.selBefore = before;
    entry.selAfter = sel_;
    entry.timestamp = platform::GetMonotonicMs();
    entry.type = EditType::Other;
    undo_.Push(entry);
    editor_.BreakUndoCoalesce();
    ClearPendingFormat();
    NotifyDocumentChanged();
}

// Whether the caret sits in a code-like block: a fence, an indented block
// or a diagram. The paragraph side of the question is the same helper the
// soft break and the caret use, so every reader agrees where the code is.
bool DocumentController::CaretInCodeBlock() const {
    const std::string& text = buffer_.Text();
    uint32_t caret = sel_.active.offset;
    if (caret > text.size()) caret = static_cast<uint32_t>(text.size());
    return OffsetInCodeLikeBlock(document_, text, caret);
}

// A fenced or indented code block is code the reader wrote as code, and
// the code toggle can take it away. A diagram and a .json row are code
// too, but their fence is the file kind's wrapper, so they are not here:
// a .mmd, .svg or .json document keeps its bytes behind a fence the app
// built, and taking that off would turn the file into a code block.
bool DocumentController::CaretInCodeTextBlock() const {
    if (InDiagramDocument() || InJsonDocument()) return false;
    const std::string& text = buffer_.Text();
    uint32_t caret = sel_.active.offset;
    if (caret > text.size()) caret = static_cast<uint32_t>(text.size());
    const Node* node = CodeLikeBlockAt(document_, text, caret);
    return node != nullptr && node->block == BlockKind::CodeBlock;
}

// Leave the code block the caret sits in. A fenced block loses its two
// fence lines through the shared toggle; an indented block loses its
// indentation, which is what made it code. Both are one undo entry, and
// the reader keeps the text, which is what leaving a block means.
bool DocumentController::LeaveCodeBlock() {
    const std::string& text = buffer_.Text();
    uint32_t caret = sel_.active.offset;
    if (caret > text.size()) caret = static_cast<uint32_t>(text.size());
    const Node* node = CodeLikeBlockAt(document_, text, caret);
    if (!node || node->block != BlockKind::CodeBlock) return false;
    const uint32_t firstLine = SourceLineStart(text, node->srcOffset);
    const bool fenced =
        firstLine > 0 && SourceLineIsFence(text, SourceLineStart(text, firstLine - 1));
    if (fenced) {
        ToggleCodeBlock(&buffer_, &sel_, &undo_);
        return true;
    }
    UnindentCodeBlock(&buffer_, &sel_, firstLine,
                      SourceLineEnd(text, node->srcOffset + node->srcLength),
                      &undo_);
    return true;
}

// ---------------------------------------------------------------------
// Family 5: tables.
// ---------------------------------------------------------------------

bool DocumentController::CaretInTable() const {
    if (IsOffsetInTable(document_, sel_.active.offset)) return true;
    return !sel_.Empty() && IsOffsetInTable(document_, sel_.Start());
}

TableCapabilities DocumentController::CaretTableCapabilities() const {
    // Resolve the caret the same way the commands do, so an enabled
    // button always matches a command that runs.
    const Node* table =
        tableedit::ContainingTable(document_, sel_.active.offset);
    if (!table) return TableCapabilities();
    tableedit::TableLocation loc;
    if (!tableedit::Locate(buffer_.Text(), table, sel_.active.offset, &loc)) {
        return TableCapabilities();
    }
    return TableCapabilitiesFor(loc.rowIndex, loc.numCols);
}

void DocumentController::RewriteTableSpan(uint32_t start, uint32_t length,
                                          const std::string& text,
                                          uint32_t caret) {
    SpliceWithUndo(start, length, text);
    editor_.BreakUndoCoalesce();
    sel_.Collapse(CaretPos{caret});
    NotifyDocumentChanged();
}

bool DocumentController::AddTableRow(bool below) {
    if (!editing_) return false;
    const Node* table =
        tableedit::ContainingTable(document_, sel_.active.offset);
    if (!table) return false;
    tableedit::TableLocation loc;
    if (!tableedit::Locate(buffer_.Text(), table, sel_.active.offset, &loc)) {
        return false;
    }
    const tableedit::TableEdit edit =
        tableedit::AddRow(buffer_.Text(), loc, below);
    if (!edit.ok) return false;
    RewriteTableSpan(edit.start, edit.length, edit.text, edit.caret);
    return true;
}

bool DocumentController::RemoveTableRow() {
    if (!editing_) return false;
    const Node* table =
        tableedit::ContainingTable(document_, sel_.active.offset);
    if (!table) return false;
    tableedit::TableLocation loc;
    if (!tableedit::Locate(buffer_.Text(), table, sel_.active.offset, &loc)) {
        return false;
    }
    const tableedit::TableEdit edit =
        tableedit::RemoveRow(buffer_.Text(), loc);
    if (!edit.ok) return false;
    RewriteTableSpan(edit.start, edit.length, edit.text, edit.caret);
    return true;
}

bool DocumentController::AddTableColumn(bool right) {
    if (!editing_) return false;
    const Node* table =
        tableedit::ContainingTable(document_, sel_.active.offset);
    if (!table) return false;
    const std::string& text = buffer_.Text();
    tableedit::TableLocation loc;
    if (!tableedit::Locate(text, table, sel_.active.offset, &loc)) return false;
    const uint32_t start = table->srcOffset;
    const uint32_t end = start + table->srcLength;
    std::string rebuilt;
    uint32_t caret = 0;
    if (!TableInsertColumn(text, start, end, loc.columnIndex, right,
                           sel_.active.offset, &rebuilt, &caret)) {
        return false;
    }
    // The whole span goes in as one splice: one Ctrl+Z removes the column.
    RewriteTableSpan(start, end - start, rebuilt, caret);
    return true;
}

bool DocumentController::RemoveTableColumn() {
    if (!editing_) return false;
    const Node* table =
        tableedit::ContainingTable(document_, sel_.active.offset);
    if (!table) return false;
    const std::string& text = buffer_.Text();
    tableedit::TableLocation loc;
    if (!tableedit::Locate(text, table, sel_.active.offset, &loc)) return false;
    // The last column stays.
    if (!TableCapabilitiesFor(loc.rowIndex, loc.numCols).removeColumn) {
        return false;
    }
    const uint32_t start = table->srcOffset;
    const uint32_t end = start + table->srcLength;
    std::string rebuilt;
    uint32_t caret = 0;
    if (!TableRemoveColumn(text, start, end, loc.columnIndex,
                           sel_.active.offset, &rebuilt, &caret)) {
        return false;
    }
    RewriteTableSpan(start, end - start, rebuilt, caret);
    return true;
}

bool DocumentController::SetTableColumnAlign(TableAlignMark mark) {
    if (!editing_) return false;
    const Node* table =
        tableedit::ContainingTable(document_, sel_.active.offset);
    if (!table) return false;
    const std::string& text = buffer_.Text();
    tableedit::TableLocation loc;
    if (!tableedit::Locate(text, table, sel_.active.offset, &loc)) return false;
    const uint32_t start = table->srcOffset;
    const uint32_t end = start + table->srcLength;
    std::string rebuilt;
    uint32_t caret = 0;
    if (!TableSetColumnAlign(text, start, end, loc.columnIndex, mark,
                             sel_.active.offset, &rebuilt, &caret)) {
        return false;
    }
    RewriteTableSpan(start, end - start, rebuilt, caret);
    return true;
}

bool DocumentController::SplitTableCell() {
    if (!editing_) return false;
    const Node* table =
        tableedit::ContainingTable(document_, sel_.active.offset);
    if (!table) return false;
    const std::string& text = buffer_.Text();
    tableedit::TableLocation loc;
    if (!tableedit::Locate(text, table, sel_.active.offset, &loc)) return false;
    // The header and delimiter rows carry the table's shape.
    if (!TableCapabilitiesFor(loc.rowIndex, loc.numCols).splitCell) {
        return false;
    }
    const uint32_t start = table->srcOffset;
    const uint32_t end = start + table->srcLength;
    std::string rebuilt;
    uint32_t caret = 0;
    if (!TableSplitCell(text, start, end, loc.columnIndex, loc.rowIndex, 2,
                        sel_.active.offset, &rebuilt, &caret)) {
        return false;
    }
    RewriteTableSpan(start, end - start, rebuilt, caret);
    return true;
}

bool DocumentController::RemoveTable() {
    if (!editing_) return false;
    const Node* table =
        tableedit::ContainingTable(document_, sel_.active.offset);
    if (!table) return false;
    const std::string& text = buffer_.Text();
    const uint32_t start = table->srcOffset;
    const uint32_t end = start + table->srcLength;
    const uint32_t removed = end - start;

    // The block after the table starts at the first non-newline byte
    // past the table, when a block begins there. Its offset shifts left
    // by the removed length. With no such block the caret stays where
    // the table stood; both ports once subtracted the length from that
    // offset as well, which put the caret in the wrong place whenever
    // the table was not at the very start of the text.
    const uint32_t size = static_cast<uint32_t>(text.size());
    uint32_t look = end;
    while (look < size && text[look] == '\n') ++look;
    uint32_t caret = start;
    if (look < size) {
        for (const Node& node : document_.nodes) {
            if (node.block != BlockKind::Table && node.srcOffset == look) {
                caret = look - removed;
                break;
            }
        }
    }
    const uint32_t newSize = size - removed;
    if (caret > newSize) caret = newSize;
    RewriteTableSpan(start, removed, "", caret);
    return true;
}

bool DocumentController::InsertTableBlock(const std::string& table,
                                          uint32_t firstCellCaret) {
    uint32_t insertPos = sel_.active.offset;
    uint32_t replaceLen = 0;
    if (!sel_.Empty()) {
        insertPos = sel_.Start();
        replaceLen = sel_.Length();
        sel_.Collapse(CaretPos{insertPos});
    }
    // One splice, one undo step: the separator lines, the table and the
    // trailing break are one structural insert.
    const std::string& text = buffer_.Text();
    std::string insertText;
    // A table is a block: without a blank line before it, the block
    // before (the last item of a list, say) absorbs its rows.
    insertText.append(TableSeparatorNewlinesBefore(text, insertPos), '\n');
    const uint32_t prefixLen = static_cast<uint32_t>(insertText.size());
    insertText += table;
    if (insertPos + replaceLen < text.size() &&
        text[insertPos + replaceLen] != '\n') {
        insertText += "\n";
    }
    RewriteTableSpan(insertPos, replaceLen, insertText,
                     insertPos + prefixLen + firstCellCaret);
    return true;
}

bool DocumentController::InsertTable(int cols, int rows) {
    if (!editing_) return false;
    // A table never nests: not from the menu, the picker or a paste.
    if (CaretInTable()) return false;
    // The caret goes to the first header cell, past its leading pipe.
    return InsertTableBlock(tableedit::BuildGrid(cols, rows), 1);
}

bool DocumentController::InsertPastedTable(const std::string& table,
                                           uint32_t firstCellCaret) {
    if (!editing_) return false;
    if (CaretInTable()) return false;
    // A structural paste is not part of a pending typing run.
    ClearPendingFormat();
    return InsertTableBlock(table, firstCellCaret);
}

bool DocumentController::AppendRowToTable() {
    if (!editing_) return false;
    std::string row;
    uint32_t insertPos = 0;
    uint32_t caretAfter = 0;
    if (!TableAppendRow(document_, buffer_.Text(), sel_.active.offset, &row,
                        &insertPos, &caretAfter)) {
        return false;
    }
    RewriteTableSpan(insertPos, 0, row, caretAfter);
    return true;
}

void DocumentController::SpliceWithUndo(uint32_t offset, uint32_t length,
                                        const std::string& replacement) {
    std::string removed = buffer_.Text().substr(
        std::min(offset, static_cast<uint32_t>(buffer_.Text().size())),
        std::min(length, static_cast<uint32_t>(
            buffer_.Text().size() - std::min(offset,
                static_cast<uint32_t>(buffer_.Text().size())))));
    Selection selBefore = sel_;
    buffer_.Splice(offset, length, replacement);
    Selection selAfter = sel_;
    UndoEntry entry{};
    entry.offset = offset;
    entry.removed = removed;
    entry.inserted = replacement;
    entry.selBefore = selBefore;
    entry.selAfter = selAfter;
    entry.timestamp = platform::GetMonotonicMs();
    entry.type = EditType::Insert;
    undo_.Push(entry);
}

void DocumentController::ApplyTextSplice(std::uint32_t offset,
                                         std::uint32_t length,
                                         const std::string& text,
                                         std::uint32_t caret, bool deleting) {
    const std::string& source = buffer_.Text();
    std::string removed;
    if (offset < source.size()) {
        const std::uint32_t available =
            static_cast<std::uint32_t>(source.size() - offset);
        removed = source.substr(offset, (std::min)(length, available));
    }
    const Selection before = sel_;
    buffer_.Splice(offset, length, text);
    sel_.Collapse({caret});
    UndoEntry entry{};
    entry.offset = offset;
    entry.removed = removed;
    entry.inserted = text;
    entry.selBefore = before;
    entry.selAfter = sel_;
    entry.timestamp = platform::GetMonotonicMs();
    // Typing coalesces with the run before it (contiguous splices), and a
    // backspace run coalesces the way a delete run does. A whole field or
    // token rewrite is not contiguous, so it stands as its own step.
    entry.type = deleting ? EditType::Delete : EditType::Insert;
    undo_.Push(entry);
    NotifyDocumentChanged();
}

void DocumentController::SetEditing(bool on) {
    const bool wasEditing = editing_;
    editing_ = on;
    if (on && !wasEditing && fileFormat_.isTable && tableFilters_.Any()) {
        // The document is a filtered view of the file, so the table has to
        // be rebuilt for the rows to come back. The handler is the port's
        // reparse and redraw, the same one every command body ends with.
        tableFilters_.ClearAll();
        NotifyDocumentChanged();
    }
}

bool DocumentController::InsertTableCellText(const std::string& typed) {
    if (!editing_ || !fileFormat_.isTable) return false;
    // Slice 1 edits one cell: a selection would have to be deleted and
    // re-quoted across cells, and that is its own slice.
    if (!sel_.Empty()) return false;
    // A short record's padding has no bytes in the file; an edit there would
    // land in the neighbouring field instead.
    if (csvdoc::CaretInPaddedCell(document_, sel_.active.offset)) return false;
    const char delimiter = fileFormat_.tableDelimiter != 0
                               ? fileFormat_.tableDelimiter
                               : ',';
    csvedit::Splice splice;
    if (!csvedit::Insert(buffer_.Text(), delimiter, sel_.active.offset, typed,
                         &splice)) {
        return false;
    }
    ApplyTextSplice(splice.offset, splice.length, splice.text, splice.caret,
                    false);
    return true;
}

bool DocumentController::DeleteTableCellText(bool forward) {
    if (!editing_ || !fileFormat_.isTable) return false;
    const char delimiter = fileFormat_.tableDelimiter != 0
                               ? fileFormat_.tableDelimiter
                               : ',';
    // A selection inside one field goes as one splice, quotes preserved; a
    // selection that crosses a delimiter is refused (plan slice 5).
    if (!sel_.Empty()) return DeleteCsvSelection();
    if (csvdoc::CaretInPaddedCell(document_, sel_.active.offset)) return false;
    csvedit::Splice splice;
    const bool planned =
        forward ? csvedit::DeleteAfter(buffer_.Text(), delimiter,
                                      sel_.active.offset, &splice)
                : csvedit::DeleteBefore(buffer_.Text(), delimiter,
                                        sel_.active.offset, &splice);
    if (!planned) return false;
    ApplyTextSplice(splice.offset, splice.length, splice.text, splice.caret,
                    true);
    return true;
}

// The Return key's one body (decision D7): a table record and a JSON body
// refuse it outside the source view, and the source view inserts the byte.
bool DocumentController::InsertReturn(bool sourceView, bool softBreak) {
    if (!editing_) return false;
    if (RouteForTextInput(sourceView) != TextRoute::kMarkdown) {
        if (!sourceView) return false;
        editor_.InsertText("\n");
        NotifyDocumentChanged();
        return true;
    }
    const bool changed = softBreak ? editor_.InsertSoftBreak(document_)
                                  : editor_.InsertParagraphBreak(document_);
    if (!changed) return false;
    NotifyDocumentChanged();
    return true;
}

// The one route table both shells read (decision D6). It is a property of the
// document kind and the view, not of the key, so typing, deleting and Return
// cannot disagree about which body runs.
DocumentController::TextRoute DocumentController::RouteForTextInput(
    bool sourceView) const {
    // A .json document has one editable surface, the source view (owner
    // decision, 2026-11-30). The rendered tree is a view, so while it is on
    // screen the answer is no body at all: a keystroke cannot reach a node,
    // whatever a stale view flag says.
    if (fileFormat_.isJson) return sourceView ? TextRoute::kSource
                                              : TextRoute::kNone;
    if (sourceView) return TextRoute::kSource;
    if (fileFormat_.isTable) return TextRoute::kCell;
    return TextRoute::kMarkdown;
}

// The source view's insert: the reader's bytes go into the buffer as typed,
// because the file is what is on screen. No markdown escaping and no field or
// token planner, which is what makes a repair possible.
bool DocumentController::InsertSourceText(const std::string& typed) {
    if (!editing_ || typed.empty()) return false;
    editor_.InsertText(typed);
    NotifyDocumentChanged();
    return true;
}

// The source view's delete: one character, or the selection, taken as bytes.
// The same body serves both keys, so Backspace and Delete cannot disagree.
bool DocumentController::DeleteSourceText(bool forward) {
    if (!editing_) return false;
    const std::size_t before = buffer_.Length();
    if (forward) {
        editor_.DeleteForward(nullptr);
    } else {
        editor_.DeleteBackward(nullptr);
    }
    if (buffer_.Length() == before) return false;
    NotifyDocumentChanged();
    return true;
}

// A selection inside one field, deleted as one splice. The quote rule is the
// field's own, so a deletion never changes how the field is written.
bool DocumentController::DeleteCsvSelection() {
    if (!editing_ || !fileFormat_.isTable) return false;
    if (sel_.Empty()) return false;
    const char delimiter = fileFormat_.tableDelimiter != 0
                               ? fileFormat_.tableDelimiter
                               : ',';
    csvedit::Splice splice;
    if (!csvedit::DeleteRange(buffer_.Text(), delimiter, sel_.Start(),
                              sel_.End(), &splice)) {
        return false;
    }
    // A delete is its own undo step, like a cut.
    editor_.BreakUndoCoalesce();
    ApplyTextSplice(splice.offset, splice.length, splice.text, splice.caret,
                    true);
    editor_.BreakUndoCoalesce();
    return true;
}

// Pasted text into the caret's field: one record per line, each field quoted
// per the file's own rule (plan slice 5). A selection is refused rather than
// replaced, because two splices would be two undo steps.
bool DocumentController::PasteCsvText(const std::string& text) {
    if (!editing_ || !fileFormat_.isTable) return false;
    if (!sel_.Empty()) return false;
    const char delimiter = fileFormat_.tableDelimiter != 0
                               ? fileFormat_.tableDelimiter
                               : ',';
    csvedit::Splice splice;
    if (!csvedit::PasteLines(buffer_.Text(), delimiter, sel_.active.offset,
                             text, &splice)) {
        return false;
    }
    editor_.BreakUndoCoalesce();
    ApplyTextSplice(splice.offset, splice.length, splice.text, splice.caret,
                    false);
    editor_.BreakUndoCoalesce();
    return true;
}

bool DocumentController::InsertCsvRecord(bool above) {
    if (!editing_ || !fileFormat_.isTable) return false;
    const char delimiter = fileFormat_.tableDelimiter != 0
                               ? fileFormat_.tableDelimiter
                               : ',';
    // The grid's width: csv::Parse pads every row to the widest, so the first
    // row answers it. A new record is a record of that width, all empty.
    const csv::Table table = csv::Parse(buffer_.Text(), delimiter);
    if (table.unsupportedEncoding || table.rows.empty()) return false;
    const std::size_t columns = table.rows[0].size();
    csvedit::Splice splice;
    if (!csvedit::InsertRecord(buffer_.Text(), delimiter, sel_.active.offset,
                               columns, above, &splice)) {
        return false;
    }
    ApplyTextSplice(splice.offset, splice.length, splice.text, splice.caret,
                    false);
    return true;
}

bool DocumentController::RemoveCsvRecord() {
    if (!editing_ || !fileFormat_.isTable) return false;
    const char delimiter = fileFormat_.tableDelimiter != 0
                               ? fileFormat_.tableDelimiter
                               : ',';
    csvedit::Splice splice;
    if (!csvedit::RemoveRecord(buffer_.Text(), delimiter, sel_.active.offset,
                               &splice)) {
        return false;
    }
    ApplyTextSplice(splice.offset, splice.length, splice.text, splice.caret,
                    true);
    return true;
}

// A column is one rewrite of the table's whole span: every record gains or
// loses a field, and one undo entry takes the table back to what it was.
bool DocumentController::AddCsvColumn(bool right) {
    if (!editing_ || !fileFormat_.isTable) return false;
    const char delimiter = fileFormat_.tableDelimiter != 0
                               ? fileFormat_.tableDelimiter
                               : ',';
    csvedit::Splice splice;
    if (!csvedit::AddColumn(buffer_.Text(), delimiter, sel_.active.offset,
                            !right, &splice)) {
        return false;
    }
    RewriteTableSpan(splice.offset, splice.length, splice.text, splice.caret);
    return true;
}

bool DocumentController::RemoveCsvColumn() {
    if (!editing_ || !fileFormat_.isTable) return false;
    const char delimiter = fileFormat_.tableDelimiter != 0
                               ? fileFormat_.tableDelimiter
                               : ',';
    csvedit::Splice splice;
    if (!csvedit::RemoveColumn(buffer_.Text(), delimiter, sel_.active.offset,
                               &splice)) {
        return false;
    }
    RewriteTableSpan(splice.offset, splice.length, splice.text, splice.caret);
    return true;
}

bool DocumentController::InsertJsonValueText(const std::string& typed) {
    if (!editing_ || !fileFormat_.isJson) return false;
    // Slice 2 edits one scalar token: a selection would have to be deleted
    // and re-escaped across tokens, and that is its own slice.
    if (!sel_.Empty()) return false;
    // A rename is the one token edit that changes a row's path, so the fold
    // set may hold a path that no longer exists. Asked before the splice and
    // only while the reader has folds to lose (plan 2026-11-29, §2.2).
    bool renamingKey = false;
    if (!jsonView_.Empty()) {
        json::Token token;
        renamingKey = jsonedit::ValueTokenAt(buffer_.Text(),
                                            sel_.active.offset, &token) &&
                      token.kind == json::TokenKind::Key;
    }
    jsonedit::Splice splice;
    if (!jsonedit::Insert(buffer_.Text(), sel_.active.offset, typed, &splice)) {
        return false;
    }
    ApplyTextSplice(splice.offset, splice.length, splice.text, splice.caret,
                    false);
    if (renamingKey) PruneJsonFolds();
    return true;
}

bool DocumentController::DeleteJsonValueText(bool forward) {
    if (!editing_ || !fileFormat_.isJson) return false;
    if (!sel_.Empty()) return false;
    jsonedit::Splice splice;
    const bool planned =
        forward ? jsonedit::DeleteAfter(buffer_.Text(), sel_.active.offset,
                                        &splice)
                : jsonedit::DeleteBefore(buffer_.Text(), sel_.active.offset,
                                         &splice);
    if (!planned) return false;
    ApplyTextSplice(splice.offset, splice.length, splice.text, splice.caret,
                    true);
    return true;
}

// A rename starts by clearing the key's text in one splice, leaving `""`
// with the caret between the quotes. The reader then types the new name in
// one run, and every intermediate body parses, which is the same rule the
// add path follows. One undo entry takes the old name back.
bool DocumentController::BeginJsonRename() {
    if (!editing_ || !fileFormat_.isJson) return false;
    if (!sel_.Empty()) return false;
    json::Token key;
    if (!jsonedit::MemberKey(buffer_.Text(), sel_.active.offset, &key)) {
        return false;
    }
    const std::uint32_t open = static_cast<std::uint32_t>(key.offset);
    const std::uint32_t inner = static_cast<std::uint32_t>(key.length) - 2;
    if (inner > 0) {
        ApplyTextSplice(open + 1, inner, std::string(), open + 1, true);
        PruneJsonFolds();
    } else {
        sel_.Collapse({open + 1});
        NotifySelectionChanged();
    }
    return true;
}

// A member added to the object that holds the caret. The planner puts the
// caret in the new key's text, so the reader names it and then types its
// value through the scalar path, and the start value is always null: a
// valid value in one splice is what keeps the body parsing at every step.
bool DocumentController::AddJsonMember() {
    if (!editing_ || !fileFormat_.isJson) return false;
    if (!sel_.Empty()) return false;
    jsonedit::Splice splice;
    if (!jsonedit::AddMember(buffer_.Text(), sel_.active.offset, &splice)) {
        return false;
    }
    ApplyTextSplice(splice.offset, splice.length, splice.text, splice.caret,
                    false);
    return true;
}

// A member removed with the comma that keeps the remaining list valid. The
// fold paths the member carried die with it (plan 2026-11-29, §2.2).
bool DocumentController::RemoveJsonMember() {
    if (!editing_ || !fileFormat_.isJson) return false;
    if (!sel_.Empty()) return false;
    jsonedit::Splice splice;
    if (!jsonedit::RemoveMember(buffer_.Text(), sel_.active.offset, &splice)) {
        return false;
    }
    ApplyTextSplice(splice.offset, splice.length, splice.text, splice.caret,
                    true);
    PruneJsonFolds();
    return true;
}

// The array twins of the two bodies above. An added element starts as null
// with the caret on it, which is the first keystroke of its value.
bool DocumentController::AddJsonElement() {
    if (!editing_ || !fileFormat_.isJson) return false;
    if (!sel_.Empty()) return false;
    jsonedit::Splice splice;
    if (!jsonedit::AddElement(buffer_.Text(), sel_.active.offset, &splice)) {
        return false;
    }
    ApplyTextSplice(splice.offset, splice.length, splice.text, splice.caret,
                    false);
    return true;
}

bool DocumentController::RemoveJsonElement() {
    if (!editing_ || !fileFormat_.isJson) return false;
    if (!sel_.Empty()) return false;
    jsonedit::Splice splice;
    if (!jsonedit::RemoveElement(buffer_.Text(), sel_.active.offset, &splice)) {
        return false;
    }
    ApplyTextSplice(splice.offset, splice.length, splice.text, splice.caret,
                    true);
    PruneJsonFolds();
    return true;
}

void DocumentController::JsonCaretFacts(bool* inObject, bool* inArray,
                                        bool* inKey) const {
    if (inObject) *inObject = false;
    if (inArray) *inArray = false;
    if (inKey) *inKey = false;
    if (!fileFormat_.isJson || !editing_) return;
    jsonedit::Container container;
    if (jsonedit::ContainerAt(buffer_.Text(), sel_.active.offset, &container)) {
        if (inObject) *inObject = container.isObject;
        if (inArray) *inArray = !container.isObject;
    }
    json::Token token;
    if (inKey &&
        jsonedit::ValueTokenAt(buffer_.Text(), sel_.active.offset, &token)) {
        *inKey = token.kind == json::TokenKind::Key;
    }
}

// A rename starts at the member that holds the caret, not only in the
// key's own text: `MemberKey` walks the member's key through its value,
// so this is the same question `BeginJsonRename` asks before it acts.
bool DocumentController::JsonRenameTarget() const {
    if (!fileFormat_.isJson || !editing_) return false;
    if (!sel_.Empty()) return false;
    json::Token key;
    return jsonedit::MemberKey(buffer_.Text(), sel_.active.offset, &key);
}

bool DocumentController::JsonFoldAtCaret(std::string* path) const {
    if (path) path->clear();
    if (!fileFormat_.isJson || !editing_ || !sel_.Empty()) return false;
    const jsontree::Tree tree = jsontree::Scan(buffer_.Text());
    if (!tree.ok) return false;
    const std::uint32_t at = sel_.active.offset;
    const jsontree::Row* found = nullptr;
    for (const jsontree::Row& row : tree.rows) {
        if (!row.canCollapse) continue;
        if (at < row.start || at > row.end + 1) continue;
        if (!found || row.depth > found->depth) found = &row;
    }
    if (!found) return false;
    if (path) *path = found->path;
    return true;
}

void DocumentController::PruneJsonFolds() {
    if (jsonView_.Empty()) return;
    const jsontree::Tree tree = jsontree::Scan(buffer_.Text());
    // A body that no longer scans is drawn as the raw fence, so there is no
    // tree to prune against and the reader's set is left as it was.
    if (!tree.ok) return;
    std::set<std::string> live;
    for (const jsontree::Row& row : tree.rows) live.insert(row.path);
    jsonView_.PruneTo(live);
}

bool DocumentController::CanSave(std::string* reason) const {
    if (reason) reason->clear();
    if (!fileFormat_.isJson) {
        // A table whose bytes are not UTF-8 cannot be written back honestly:
        // an edit would splice UTF-8 into a single byte encoding and change
        // the meaning of every byte around it (plan 2026-11-29, section 3.2).
        // Reading such a file still works, so the refusal is at the save.
        if (fileFormat_.isTable && !textenc::IsUtf8(buffer_.Text())) {
            if (reason) {
                *reason =
                    "the file is not valid UTF-8, so a save would corrupt "
                    "its other bytes";
            }
            return false;
        }
        return true;
    }
    return jsonedit::Validate(buffer_.Text(), reason);
}

void DocumentController::RecordPendingFormatUndo(
    const Selection& sel, bool beforeBold, bool beforeItalic,
    bool beforeBoldSet, bool beforeItalicSet, bool afterBold,
    bool afterItalic, bool afterBoldSet, bool afterItalicSet) {
    UndoEntry entry{};
    entry.offset = sel.active.offset;
    entry.selBefore = sel;
    entry.selAfter = sel;
    entry.timestamp = platform::GetMonotonicMs();
    entry.type = EditType::PendingFormat;
    entry.hasPendingFormat = true;
    entry.pendingBold = beforeBold;
    entry.pendingItalic = beforeItalic;
    entry.pendingBoldSet = beforeBoldSet;
    entry.pendingItalicSet = beforeItalicSet;
    entry.afterPendingBold = afterBold;
    entry.afterPendingItalic = afterItalic;
    entry.afterPendingBoldSet = afterBoldSet;
    entry.afterPendingItalicSet = afterItalicSet;
    undo_.Push(entry);
    // The after state rides in the same entry because the public
    // stack API cannot append a redo side: the current state is
    // deterministic from the before state and this toggle, so
    // ApplyUndo/ApplyRedo recomputes the opposite state for this
    // entry.
}

void DocumentController::LoadFile(const std::string& raw,
                                  const std::string& pathUtf8) {
    const std::string text = DecodeFileText(raw, pathUtf8, &fileFormat_);
    buffer_.SetText(text);
    loadedText_ = text;
    undo_.Clear();
    sel_.Collapse(CaretPos{0});
    pending_ = PendingFormatState{};
    // The delimiter the file is read with, kept for the session: every later
    // parse is handed it as a hint, and so is the edit path. A re-sniff of an
    // edited file could answer differently and re-split the table under the
    // reader.
    if (fileFormat_.isTable) {
        fileFormat_.tableDelimiter = csvdoc::DelimiterOf(text, pathUtf8);
    }
    // Another file has other columns: no filter carries over. A reload of the
    // same file keeps the reader's filters, because a reload is still the
    // same table.
    if (!fileFormat_.isTable) tableFilters_.ClearAll();
    if (!fileFormat_.isJson) jsonView_.Clear();
}

bool DocumentController::CsvHeaderEnabled() const {
    if (!fileFormat_.isTable) return false;
    if (tableFilters_.headerOverride) return tableFilters_.hasHeader;
    for (const Node& node : document_.nodes) {
        if (node.block == BlockKind::Table && !node.rows.empty()) {
            return !node.rows[0].cells.empty() && node.rows[0].cells[0].isHeader;
        }
    }
    return false;
}

void DocumentController::SetCsvHeader(bool on) {
    if (!fileFormat_.isTable) return;
    tableFilters_.SetHeader(on);
    NotifyDocumentChanged();
}

void DocumentController::ToggleCsvHeader() {
    SetCsvHeader(!CsvHeaderEnabled());
}

std::string DocumentController::BytesForSaving() const {
    // A .json buffer that still equals what the file delivered keeps the
    // file's own compact bytes; once an edit changed it, the pretty body is
    // the document and is written as it is (decision D3).
    return EncodeFileText(buffer_.Text(), fileFormat_,
                          buffer_.Text() != loadedText_);
}
