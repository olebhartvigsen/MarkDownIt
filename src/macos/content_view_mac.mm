// The macOS content view.
//
// Two things live here: the ContentView, which holds the layout and the
// hit testing, and MdContentView, the NSView subclass that draws it and
// turns the events into edits.
//
// The drawing goes through the RenderTarget seam, so this file is the
// only place in the mac layer that talks to Core Graphics directly.

#include "content_view_mac.h"
#include "imagepath.h"
#include "mousegesture.h"
#include "system_theme_mac.h"

#import <AppKit/AppKit.h>
#import <CoreGraphics/CoreGraphics.h>
#import <Foundation/Foundation.h>

#include <algorithm>
#include <cmath>

#include "csvdocument.h"
#include "content_nsview_mac.h"
#include "layout/paragraph_layout.h"
#include "navigation.h"
#include "cg_target_mac.h"
#include "text_engine_mac.h"
#include "image_draw_mac.h"
#include "zoommodel.h"
#include "commandstate.h"

namespace platform {

namespace {

// The default width of the window's content area.
constexpr float kDefaultWidth = 900.0f;
constexpr float kDefaultHeight = 700.0f;

}  // namespace


// ---------------------------------------------------------------------------
// ContentView
// ---------------------------------------------------------------------------

ContentView::ContentView(App* app)
    : app_(app), engine_(nullptr), target_(nullptr) {
    engine_ = std::make_unique<CoreTextEngine>();
    // The diagrams are measured with an engine of their own, so the
    // measurement of the document text stays where the hit tester
    // expects it.
    renderer_.SetDiagramTextEngine(std::make_unique<CoreTextEngine>());
    renderer_.SetTextEngine(engine_.get());
    renderer_.SetImageSource(&images_);
    renderer_.SetSvgRaster(&svgRaster_);
    palette_ = platform::SystemPalette();
    renderer_.SetTheme(BaseMetrics(), palette_);
    welcome_.SetPalette(platform::WelcomePaletteFor(
        palette_.dark ? theme::Appearance::Dark : theme::Appearance::Light));
    welcome_.SetDark(palette_.dark);
    renderer_.SetStandaloneSvg(app_ && app_->IsStandaloneSvg());
    // The renderer reads the source when it normalizes a caret past a
    // marker, the same pointer the Windows cache holds.
    if (app_) renderer_.SetSourceText(&app_->sourceText());
    width_ = kDefaultWidth;
    height_ = kDefaultHeight;
    Relayout();
}

// The model keeps table cell text as UTF-32; an accessibility label
// wants UTF-8.
static std::string AxCellTextUtf8(const std::u32string& text) {
    std::string out;
    for (char32_t cp : text) {
        if (cp < 0x80) {
            out.push_back(static_cast<char>(cp));
        } else if (cp < 0x800) {
            out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        } else if (cp < 0x10000) {
            out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        } else {
            out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        }
    }
    return out;
}

std::vector<ContentView::AxTable> ContentView::AccessibilityTables() const {
    std::vector<AxTable> tables;
    const Document& doc = app_->GetDocument();
    if (doc.nodes.empty()) return tables;
    // The caret records of the pass: one entry per drawn block and per
    // table cell, in the shared cache's shape. A cell owns the bytes
    // between its pipes, so a cell entry is the one whose source range
    // sits inside the table's.
    const std::vector<BlockLayout>& blocks = renderer_.CaretBlocks();
    const Selection& selection = app_->selection();
    const uint32_t caret =
        selection.Empty() ? selection.active.offset : selection.Start();

    for (const Node& node : doc.nodes) {
        if (node.block != BlockKind::Table) continue;
        const uint32_t tableStart = node.contentOffset;
        const uint32_t tableEnd = node.contentOffset + node.contentLength;
        // The cell entries of this table, in document order, which is
        // the order of the model's rows and cells.
        std::vector<const BlockLayout*> cellBlocks;
        for (const BlockLayout& block : blocks) {
            if (block.isTableCell && block.srcOffset >= tableStart &&
                block.srcOffset <= tableEnd) {
                cellBlocks.push_back(&block);
            }
        }
        if (cellBlocks.empty()) continue;

        AxTable table;
        size_t index = 0;
        int rowIndex = 0;
        for (const TableRow& row : node.rows) {
            int columnIndex = 0;
            for (const TableCell& cell : row.cells) {
                if (index >= cellBlocks.size()) break;
                const BlockLayout& block = *cellBlocks[index++];
                AxCell ax;
                const uint32_t cellStart = block.srcOffset;
                const uint32_t cellEnd = block.srcCellEnd > block.srcOffset
                    ? block.srcCellEnd : block.srcOffset;
                const std::vector<Rect> rects =
                    renderer_.RectsForRange(cellStart, cellEnd);
                if (rects.empty()) {
                    // An empty cell keeps its box addressable.
                    ax.x = block.x;
                    ax.y = block.y - scrollOffset_;
                    ax.width = block.width;
                    ax.height = block.height;
                } else {
                    float minX = rects[0].x, minY = rects[0].y;
                    float maxX = rects[0].x + rects[0].width;
                    float maxY = rects[0].y + rects[0].height;
                    for (const Rect& rect : rects) {
                        if (rect.x < minX) minX = rect.x;
                        if (rect.y < minY) minY = rect.y;
                        if (rect.x + rect.width > maxX) maxX = rect.x + rect.width;
                        if (rect.y + rect.height > maxY) maxY = rect.y + rect.height;
                    }
                    ax.x = minX;
                    ax.y = minY - scrollOffset_;
                    ax.width = maxX - minX;
                    ax.height = maxY - minY;
                }
                ax.text = AxCellTextUtf8(cell.text);
                ax.row = rowIndex;
                ax.column = columnIndex;
                ax.header = rowIndex == 0;
                ax.caretCell = caret >= cellStart && caret <= cellEnd;
                table.cells.push_back(ax);
                ++columnIndex;
            }
            ++rowIndex;
        }
        if (table.cells.empty()) continue;
        float minX = table.cells[0].x, minY = table.cells[0].y;
        float maxX = table.cells[0].x + table.cells[0].width;
        float maxY = table.cells[0].y + table.cells[0].height;
        for (const AxCell& cell : table.cells) {
            if (cell.x < minX) minX = cell.x;
            if (cell.y < minY) minY = cell.y;
            if (cell.x + cell.width > maxX) maxX = cell.x + cell.width;
            if (cell.y + cell.height > maxY) maxY = cell.y + cell.height;
        }
        table.x = minX;
        table.y = minY;
        table.width = maxX - minX;
        table.height = maxY - minY;
        tables.push_back(table);
    }
    return tables;
}

ContentView::~ContentView() = default;

void ContentView::OnDocumentChanged() {
    // The document may have changed from a markdown file to a
    // standalone SVG file, or the other way round.
    renderer_.SetStandaloneSvg(app_ && app_->IsStandaloneSvg());
    // A relative image or SVG path in this document resolves against
    // the directory that holds it, not the process's working
    // directory. Shared with the Windows port via imagepath.h.
    renderer_.SetImageBaseDir(
        app_ ? imagepath::DirectoryOf(app_->filePath()) : std::string());

    Relayout();
    Invalidate();
}

void ContentView::Invalidate() {
    // The window asks the view to redraw. The view itself does not know
    // about the window, so the platform layer polls this through the
    // AppShell seam. On the mac side the NSView invalidates itself.
}

float ContentView::PinnedHeaderHeightForQA() const {
    return renderer_.PinnedHeaderHeightForQA();
}

std::string ContentView::PinnedProbeForQA() const {
    return renderer_.PinnedProbeForQA();
}

void ContentView::SetEditing(bool on) {
    // The layout follows the mode: reading draws the blank line next
    // to a list as a thin strip, editing keeps its full line, so the
    // document is laid out again.
    renderer_.SetEditing(on);
    Relayout();
    if (editingChanged_) editingChanged_(on);
    Invalidate();
}

void ContentView::RefreshTheme() {
    palette_ = platform::SystemPalette();
    renderer_.SetTheme(BaseMetrics(), palette_);
    // The home screen carries its own branded palette; it follows the
    // document's appearance so a dark window never shows a mint page.
    welcome_.SetPalette(platform::WelcomePaletteFor(
        palette_.dark ? theme::Appearance::Dark : theme::Appearance::Light));
    welcome_.SetDark(palette_.dark);
    // The laid-out runs carry the palette's colours inside them, so the
    // document is laid out again. Without that a palette switch kept
    // the previous appearance baked into the text: dark mode drew the
    // light appearance's dark ink on the dark page, which the launch
    // smoke photographed.
    Relayout();
    Invalidate();
}

void ContentView::SetSize(float width, float height) {
    if (width_ == width && height_ == height) return;
    width_ = width;
    height_ = height;
    Relayout();
}

void ContentView::SetScrollOffset(float offset) {
    if (offset < 0.0f) offset = 0.0f;
    scrollOffset_ = offset;
}

// Line numbers in the normal document view, the shared setting. The
// column narrows the text, so the document is laid out again and the
// view redrawn; off is the default and leaves the frame as it was.
void ContentView::SetDocumentLineNumbers(bool on) {
    renderer_.SetDocumentLineNumbers(on);
    Relayout();
    Invalidate();
}

void ContentView::Relayout() {
    if (!app_) return;

    // The renderer lays the document out at the full view width. The
    // theme padding is the only horizontal inset; this platform has no
    // reading-width cap, so the column follows every resize.
    documentHeight_ = renderer_.Measure(app_->GetDocument(), width_);
    contentWidth_ = renderer_.contentWidth();

    // The platform layer follows: its document view takes the
    // content's size, so the scrollers span the whole document. The
    // clamp inside that callback is ours, not a reader's scroll, so
    // the outline keeps the caret's section while the layout settles.
    programmaticScroll_ = true;
    if (layoutChanged_) layoutChanged_();
    programmaticScroll_ = false;
}

void ContentView::SetWelcomeFiles(const std::vector<RecentFile>& files) {
    welcome_.SetRecentFiles(files);
}

int ContentView::WelcomeCardAt(float x, float y) const {
    // The two actions come first: they sit above the cards, and a click on
    // one must run it rather than open the card underneath.
    if (welcome_.HitsOpenButton(x, y)) return -1;
    if (welcome_.HitsNewButton(x, y)) return -1;
    return welcome_.HitTest(x, y);
}

bool ContentView::WelcomeOpenAt(float x, float y) const {
    return welcome_.HitsOpenButton(x, y);
}

bool ContentView::WelcomeNewAt(float x, float y) const {
    return welcome_.HitsNewButton(x, y);
}

Rect ContentView::WelcomeNewRect() {
    welcome_.Layout(width_, height_);
    return welcome_.NewButtonRect();
}

Rect ContentView::WelcomeOpenRect() {
    welcome_.Layout(width_, height_);
    return welcome_.OpenButtonRect();
}

std::string ContentView::WelcomePathForCard(int index) const {
    return welcome_.GetPath(index);
}

Rect ContentView::WelcomeCardRect(int index) {
    // The draw path lays the screen out; a probe that asks before the
    // next frame has to do it itself.
    welcome_.Layout(width_, height_);
    return welcome_.CardRect(index);
}

void ContentView::Draw(RenderTarget* target) {
    // Without a document the welcome screen takes its place.
    if (app_ && app_->WelcomeMode()) {
        welcome_.Layout(width_, height_);
        welcome_.Render(target, engine_.get(), width_, height_, hoverCard_,
                        openHover_, newHover_);
        target_ = nullptr;
        return;
    }
    if (!target || !app_) return;

    target_ = target;
    renderer_.SetRenderTarget(target);

    // The selection goes under the text, so it is drawn first. The
    // rectangles are in document coordinates, the space this view
    // draws in now that the scroll view scrolls it.
    const Selection& selection = app_->selection();
    // The renderer needs the same range and colour: a code block paints
    // its own background inside the frame and would cover a wash drawn
    // here, so it draws the wash itself, above the card and under the
    // glyphs. The source view's selection belongs to the renderer too
    // (owner decision, 2026-11-28), so the view leaves that one to it.
    renderer_.SetSelection(selection.Start(), selection.End(),
                           SelectionColor());
    if (!selection.Empty() && !renderer_.inSourceMode()) {
        const uint32_t from = selection.Start();
        const uint32_t to = selection.End();
        for (const Rect& rect : renderer_.SelectionRects(from, to)) {
            target->FillRect(rect, SelectionColor());
        }
    }

    renderer_.Render(app_->GetDocument(), 0.0f);

    // The band a table keeps at the edge while its body scrolls under it.
    // The page is drawn whole in document coordinates, so the one number the
    // pass needs is where the viewport's top sits, which is the scroll offset
    // this layer already holds: DrawPinnedHeaders replays the header's own
    // copy there, above the page.
    renderer_.DrawPinnedHeaders(target, scrollOffset_);

    // The caret goes on top of the text, but not over a selection:
    // the selection is the marker of where the next edit lands, and
    // read mode shows no caret at all.
    if (caretVisible_ && app_->Editing() && selection.Empty()) {
        float x = 0.0f;
        float y = 0.0f;
        float width = 0.0f;
        float height = 0.0f;
        const uint32_t caret = selection.active.offset;
        renderer_.SetWrappedCaretOnLowerLine(caret == verticalCaretTarget_);
        const bool caretPlaced =
            renderer_.OffsetToRect(caret, &x, &y, &width, &height);
        renderer_.SetWrappedCaretOnLowerLine(false);
        if (caretPlaced) {
            Rect drawn;
            drawn.x = x;
            drawn.y = y;
            drawn.width = 1.0f;
            // A bare line (the blank one next to a list) is a few points
            // tall; the caret in it is a normal one, so the reader can see
            // where typing goes.
            drawn.height = height > layout::kReadBlankLineStripDip + 0.5f
                               ? height
                               : CaretHeight();
            target->FillRect(drawn, CaretColor());
        }
    }

    // A text drag paints its drop caret on top, so the user sees
    // where the moved text lands (drag and drop 3).
    if (textDragActive_ && textDragTarget_ != UINT32_MAX) {
        float dropX = 0.0f;
        float dropY = 0.0f;
        float dropW = 0.0f;
        float dropH = 0.0f;
        const uint32_t dropOffset =
            renderer_.NormalizeToRenderedCaret(textDragTarget_);
        if (dropOffset != UINT32_MAX &&
            renderer_.OffsetToRect(dropOffset, &dropX, &dropY,
                                   &dropW, &dropH)) {
            Rect drawn;
            drawn.x = dropX;
            drawn.y = dropY;
            drawn.width = 1.0f;
            drawn.height = dropH > 0.0f ? dropH : CaretHeight();
            target->FillRect(drawn, CaretColor());
        }
    }

    target_ = nullptr;
}

void ContentView::ScrollToOffset(uint32_t offset) {
    // A third of the way down the view, so the reader sees the text
    // around it.
    ScrollToOffsetPlaced(offset, height_ * 0.35f);
}

void ContentView::ScrollToOffsetPlaced(uint32_t offset, float drop) {
    float y = 0.0f;
    if (!renderer_.YForOffset(offset, y)) return;

    // The scrolling itself belongs to the platform layer, so the
    // scrollers follow along. Mark it as ours: the outline keeps the
    // caret's section when a heading is jumped to, instead of
    // treating the jump as a reader scroll.
    const float target = y - drop;
    programmaticScroll_ = true;
    if (scrollTo_) scrollTo_(target < 0.0f ? 0.0f : target);
    programmaticScroll_ = false;
}

float ContentView::zoom() const {
    return renderer_.zoom();
}

void ContentView::NotifyScrollChanged(bool programmatic) {
    if (scrollChanged_) scrollChanged_(programmatic);
}

bool ContentView::CaretIsOnScreen() const {
    float y = 0.0f;
    if (!renderer_.YForOffset(app_->selection().Start(), y)) return false;
    return y >= scrollOffset_ - 1.0f &&
           y <= scrollOffset_ + viewHeight() + 1.0f;
}

uint32_t ContentView::ViewportProbeOffset() const {
    // The reading line, a quarter down the viewport, at the middle
    // of the text column (outline spec 19 and 21). A table, an image
    // or a gap can own that exact point, so a few positions across
    // the viewport are tried before the probe gives up; otherwise a
    // scroll over a wide table left the outline behind.
    if (documentHeight_ <= 0.0f) return UINT32_MAX;

    // A document shorter than the window has no scroll range to
    // sample, so the reading line is a quarter down the document
    // instead. Without this a short page put the highlight on its
    // last heading while the reader was still at the top.
    const bool shortDocument = documentHeight_ < viewHeight();
    const float base = shortDocument ? 0.0f : scrollOffset_;
    const float span = shortDocument ? documentHeight_ : viewHeight();
    const float yFractions[] = {0.25f, 0.5f, 0.75f};
    const float xFractions[] = {0.5f, 0.35f, 0.65f};
    for (float yf : yFractions) {
        const float y = base + span * yf;
        if (y >= documentHeight_) break;
        for (float xf : xFractions) {
            const uint32_t offset = HitTestPoint(width_ * xf, y);
            if (offset != UINT32_MAX) return offset;
        }
    }

    // At the bottom the viewport can sit past the last block; the
    // last drawn point still names the section the reader is in.
    const float y = documentHeight_ - 1.0f;
    for (float xf : xFractions) {
        const uint32_t offset = HitTestPoint(width_ * xf, y);
        if (offset != UINT32_MAX) return offset;
    }
    return UINT32_MAX;
}

bool ContentView::VerticalNeighbour(uint32_t offset, float desiredX, int delta,
                                   uint32_t* outOffset) {
    // A caret that a vertical step put at a soft wrap is drawn at the
    // start of the lower line, and the next step has to start there.
    renderer_.SetWrappedCaretOnLowerLine(offset == verticalCaretTarget_);
    const bool moved =
        renderer_.VerticalNeighbour(offset, desiredX, delta, outOffset);
    renderer_.SetWrappedCaretOnLowerLine(false);
    if (moved && outOffset) verticalCaretTarget_ = *outOffset;
    return moved;
}

uint32_t ContentView::PageTarget(uint32_t offset, float* desiredX,
                                 float distance, bool up) const {
    return renderer_.PageKeyTarget(offset, desiredX, distance, up);
}

uint32_t ContentView::DocumentEdge(uint32_t offset, bool start) const {
    return renderer_.DocumentEdge(offset, start);
}

bool ContentView::TableFilterAt(float x, float y, size_t* column) const {
    return renderer_.TableFilterAt(x, y, column);
}

bool ContentView::JsonToggleAt(float x, float y, std::string* path) const {
    return renderer_.JsonToggleAt(x, y, path);
}

uint32_t ContentView::HitTestPoint(float x, float y) const {
    // The point arrives in document coordinates, because the scroll
    // view scrolls the whole view.
    uint32_t offset = 0;
    if (!renderer_.PointToOffset(x, y, &offset)) {
        return UINT32_MAX;
    }
    return offset;
}

uint32_t ContentView::NormalizeToRenderedCaret(uint32_t offset) const {
    return renderer_.NormalizeToRenderedCaret(offset);
}

bool ContentView::OffsetToRect(uint32_t offset, float* outX, float* outY,
                               float* outWidth, float* outHeight) const {
    return renderer_.OffsetToRect(offset, outX, outY, outWidth, outHeight);
}

void ContentView::PlaceCaretAt(float x, float y) {
    if (!app_) return;
    verticalCaretTarget_ = UINT32_MAX;

    // A point on drawn text is a caret: the renderer decides the
    // character, and the caret never lands inside a marker.
    uint32_t offset = 0;
    if (renderer_.PointToOffset(x, y, &offset)) {
        app_->SetCaret(offset);
        return;
    }

    // Below the last of the text the caret goes to the end of the
    // document.
    if (y >= renderer_.TextBottom() && app_->buffer().Length() > 0) {
        app_->SetCaret(app_->buffer().Length());
        return;
    }

    // A click that misses the text entirely, a pointer in the margin,
    // selects the line it is level with, the way Word does it.
    uint32_t lineStart = 0;
    uint32_t lineEnd = 0;
    if (renderer_.LineRangeAtPoint(x, y, &lineStart, &lineEnd)) {
        app_->SetSelection(lineStart, lineEnd);
        return;
    }

    app_->SetCaret(0);
}

void ContentView::SelectWordOrParagraphAt(float x, float y, bool paragraph) {
    if (!app_) return;

    uint32_t offset = 0;
    if (!renderer_.PointToOffset(x, y, &offset)) {
        // A click in the margin has no word or paragraph either, so it
        // keeps the Word-like line selection.
        uint32_t lineStart = 0;
        uint32_t lineEnd = 0;
        if (renderer_.LineRangeAtPoint(x, y, &lineStart, &lineEnd)) {
            app_->SetSelection(lineStart, lineEnd);
        }
        return;
    }

    if (paragraph) {
        app_->SelectParagraphAt(offset);
    } else {
        app_->SelectWordAt(offset);
    }
}

void ContentView::ExtendSelectionTo(float x, float y, int mode) {
    if (!app_) return;

    uint32_t offset = 0;
    if (!renderer_.PointToOffset(x, y, &offset)) {
        // A pointer below the document extends to its end; a pointer
        // that left the text keeps the selection's edge.
        if (y >= renderer_.TextBottom()) {
            offset = app_->buffer().Length();
        } else {
            return;
        }
    }

    const uint32_t anchor = app_->selection().anchor.offset;
    if (mode == 1) {
        // A drag that started with a double click moves the edge by
        // whole words.
        uint32_t spanStart = 0;
        uint32_t spanEnd = 0;
        if (app_->WordSpanForOffset(offset, &spanStart, &spanEnd)) {
            offset = offset <= anchor ? spanStart : spanEnd;
        }
    } else if (mode == 2) {
        // A drag that started with a triple click moves the edge by
        // whole paragraphs.
        uint32_t paraStart = 0;
        uint32_t paraEnd = 0;
        if (app_->ParagraphRangeForOffset(offset, &paraStart, &paraEnd)) {
            offset = offset <= anchor ? paraStart : paraEnd;
        }
    }

    // A drag that began inside a table cell never leaves that cell:
    // the fixed end decides and the dragged end is clamped to the
    // cell's walls, so a text selection cannot escape the way a click
    // cannot (table spec: mouse drag over cells).
    TableCellRef dragCell;
    if (TableCellAtOffset(app_->GetDocument(), app_->buffer().Text(),
                          anchor, &dragCell) && !dragCell.separatorRow) {
        const uint32_t textLen =
            static_cast<uint32_t>(app_->buffer().Text().size());
        if (offset < dragCell.srcOffset) {
            offset = std::min(dragCell.srcOffset, textLen);
        } else if (offset > dragCell.srcEnd) {
            offset = std::min(dragCell.srcEnd, textLen);
        }
    }

    app_->SetSelection(anchor, offset);
}

uint32_t ContentView::StepGrapheme(uint32_t offset, bool left) const {
    return renderer_.StepGrapheme(offset, left);
}

uint32_t ContentView::StepWord(uint32_t offset, bool left) const {
    return renderer_.StepWord(offset, left);
}

uint32_t ContentView::LineBoundary(uint32_t offset, bool end) const {
    return renderer_.LineBoundary(offset, end);
}

Color ContentView::SelectionColor() const {
    // The selection wash follows the user's accent colour and the
    // appearance: the system's selected-content colour at the weight
    // the fixed blue carried, its alpha light so the text under it
    // stays readable.
    const ThemeColor c = palette_.selectionBg;
    Color color;
    color.r = c.r;
    color.g = c.g;
    color.b = c.b;
    color.a = 0.35f;
    return color;
}

Color ContentView::CaretColor() const {
    // The caret follows the label colour, so it stays visible in
    // both appearances: a fixed near-black bar disappeared over the
    // dark paper.
    const ThemeColor c = palette_.caretInk;
    Color color;
    color.r = c.r;
    color.g = c.g;
    color.b = c.b;
    color.a = 1.0f;
    return color;
}

void ContentView::SetMarkers(const std::vector<TextMatch>* markers) {
    renderer_.SetMarkers(markers);
    Invalidate();
}

void ContentView::SetSearchMatches(const std::vector<TextMatch>* matches,
                                   int currentIndex) {
    renderer_.SetSearchMatches(matches, currentIndex);
    Invalidate();
}

void ContentView::SetCaretVisible(bool visible) {
    if (caretVisible_ == visible) {
        return;
    }
    caretVisible_ = visible;
    Invalidate();
}

void ContentView::SetWrap(bool wrap) {
    renderer_.SetWrap(wrap);
    Relayout();
}

void ContentView::SetSourceMode(bool on) {
    renderer_.SetSourceMode(on);
    Relayout();
}

bool ContentView::ArmTextDrag(float x, float y) {
    if (!app_ || app_->selection().Empty()) return false;
    const uint32_t offset = HitTestPoint(x, y);
    if (offset == UINT32_MAX) return false;
    const uint32_t start = app_->selection().Start();
    const uint32_t end = app_->selection().End();
    if (offset < start || offset >= end) return false;
    textDragArmed_ = true;
    textDragActive_ = false;
    textDragDownX_ = x;
    textDragDownY_ = y;
    textDragTarget_ = UINT32_MAX;
    return true;
}

void ContentView::DragTextTo(float x, float y) {
    if (!textDragArmed_) return;
    if (!textDragActive_) {
        // The system drag threshold, the same four points the
        // Windows build reads from SM_CXDRAG: below it the press
        // is still a plain click (drag and drop 1).
        if (std::abs(x - textDragDownX_) < 4.0f &&
            std::abs(y - textDragDownY_) < 4.0f) {
            return;
        }
        textDragActive_ = true;
    }
    const uint32_t offset = HitTestPoint(x, y);
    if (offset != UINT32_MAX) textDragTarget_ = offset;
}

void ContentView::CancelTextDrag() {
    textDragArmed_ = false;
    textDragActive_ = false;
    textDragTarget_ = UINT32_MAX;
}

void ContentView::SetContentWidthMode(int mode) {
    renderer_.SetContentWidthMode(mode);
    Relayout();
}

void ContentView::SetZoom(float zoom) {
    renderer_.SetZoom(zoom);
    Relayout();
}

float ContentView::CaretHeight() const {
    if (!app_) return 16.0f;
    const uint32_t offset = app_->selection().active.offset;
    float x = 0.0f;
    float y = 0.0f;
    float width = 0.0f;
    float height = 0.0f;
    if (OffsetToRect(offset, &x, &y, &width, &height) && height > 0.0f) {
        return height;
    }
    return engine_->LineHeight(FontSpec{}) * 1.2f;
}

}  // namespace platform

// ---------------------------------------------------------------------------
// The NSView
// ---------------------------------------------------------------------------

// One wheel step for the command zoom: a mouse notch counts for this
// much, and a trackpad's finer deltas add up to it.
static const CGFloat kZoomWheelUnitsPerStep = 120.0;

// How much a pinch has to add up to before the zoom moves a step.
static const CGFloat kPinchStepMagnification = 0.1;

// The insertion point's blink period, in seconds.
//
// AppKit keeps the reader's blink setting in the application
// defaults, the two keys its own text views read when they restart
// the blink timer: an on period and an off period, in
// milliseconds. A caret here blinks on for one and off for the
// other, so a full cycle is their mean; a single key counts as the
// pair with zero. No setting, a zero pair or a negative value
// means AppKit's default of half a second each way.
//
// The value is read every time the blink starts, so a reader who
// changes the setting gets it at the next focus change or caret
// move (spec: the caret uses the system's blink setting).
static NSTimeInterval InsertionPointBlinkPeriod() {
    NSUserDefaults* defaults = [NSUserDefaults standardUserDefaults];
    const NSInteger onMillis =
        [defaults integerForKey:@"NSTextInsertionPointBlinkPeriodOn"];
    const NSInteger offMillis =
        [defaults integerForKey:@"NSTextInsertionPointBlinkPeriodOff"];
    if (onMillis < 0 || offMillis < 0) return 0.5;
    if (onMillis == 0 && offMillis == 0) return 0.5;
    return static_cast<NSTimeInterval>(onMillis + offMillis) / 2000.0;
}

// The content view of the window.
//
// The view draws the document, shows the caret and the selection, and
// turns the mouse and the keyboard into edits through the shared edit
// controller.
// A press the window answered itself, a card on the welcome screen or a
// modified click on a link, owns the rest of its mouse sequence: AppKit
// keeps sending the drag and the release of that press to this view, and
// the document it just opened must not read them as a selection.
@interface MdContentView () {
    MouseGesture gesture_;
    // The column whose filter menu is open, so the menu's action knows which
    // column the picked row belongs to.
    size_t filterMenuColumn_;
}
@end

@implementation MdContentView {
    platform::ContentView* content_;
    platform::App* app_;
    // The timer that blinks the caret.
    NSTimer* blinkTimer_;
    // The timer that advances standalone SVG animation in view mode.
    NSTimer* svgAnimationTimer_;
    NSTimeInterval svgAnimationStarted_;
    // The two rects the welcome screen's actions had when their tooltips
    // were last registered, so a redraw only re-registers them on a change.
    NSRect welcomeNewTipRect_;
    NSRect welcomeOpenTipRect_;
    BOOL welcomeTipsSet_;
    // The area that tells the view the mouse moved over it.
    NSTrackingArea* trackingArea_;
    // The x the vertical moves aim for, in document coordinates. A
    // fresh click or a horizontal move drops it, the way the Windows
    // window keeps its own desired x.
    float desiredX_;
    // The unit a drag moves by: 0 is a character, 1 a word, 2 a
    // paragraph. The second and third click of a multiple click set it.
    int dragMode_;
    // The timer that keeps scrolling while a drag pulls past an edge.
    NSTimer* autoscrollTimer_;
    // The last point a drag reached, which the autoscroll extends to.
    NSPoint lastDragPoint_;
    // The wheel deltas the command zoom has not stepped on yet.
    CGFloat wheelZoomAcc_;
    // The local event monitor that takes the command zoom off the wheel.
    id wheelMonitor_;
    // The pinch magnification the zoom has not stepped on yet.
    CGFloat pinchAcc_;
    // Told every time the zoom changes, so the window can save it.
    void (^zoomChangedHandler_)(float);
    // Told when the palette was resolved again, so the window can
    // refresh the colours of the views beside the document.
    void (^themeChangedHandler_)(void);
}

- (instancetype)initWithContent:(platform::ContentView*)content app:(platform::App*)app {
    self = [super initWithFrame:NSMakeRect(0, 0, 900, 700)];
    if (self) {
        content_ = content;
        app_ = app;
        desiredX_ = -1.0f;

        // The wheel belongs to AppKit, with one exception: the command
        // wheel zooms. Taking it in a monitor leaves every other wheel
        // event on the scroll view's own path.
        __weak MdContentView* weakWheelView = self;
        wheelMonitor_ = [NSEvent
            addLocalMonitorForEventsMatchingMask:NSEventMaskScrollWheel
                                        handler:^NSEvent*(NSEvent* event) {
            MdContentView* strongSelf = weakWheelView;
            if (!strongSelf) return event;
            return [strongSelf monitoredZoomWheel:event];
        }];
        dragMode_ = 0;
        lastDragPoint_ = NSMakePoint(0.0, 0.0);

        // The view asks the platform layer to scroll and to follow the
        // content size, because the scroll view owns the place and its
        // scrollers.
        __weak MdContentView* weakSelf = self;
        content_->SetScrollToHandler([weakSelf](float y) {
            [weakSelf scrollToDocumentY:y];
        });
        content_->SetLayoutChangedHandler([weakSelf] {
            [weakSelf syncFrameToContent];
        });
        content_->SetEditingChangedHandler([weakSelf](bool editing) {
            [weakSelf editingModeChanged:editing];
        });
    }
    return self;
}

// The view has a window now, so it can watch the window's key state.
// This is a separate callback from `viewDidMoveToSuperview`, because
// the document view joins the clip view before the scroll view joins
// the window.
- (void)viewDidMoveToWindow {
    [super viewDidMoveToWindow];
    NSWindow* window = [self window];
    if (!window) return;
    if (app_ && app_->IsStandaloneSvg() && !app_->Editing()) {
        [self startSvgAnimation];
    }

    // The view can stay first responder while the window loses key
    // status (the app is deactivated). Hide the caret then, and bring it
    // back only when this view still owns the keyboard focus.
    NSNotificationCenter* center = [NSNotificationCenter defaultCenter];
    [center addObserver:self
               selector:@selector(windowDidResignKey:)
                   name:NSWindowDidResignKeyNotification
                 object:window];
    [center addObserver:self
               selector:@selector(windowDidBecomeKey:)
                   name:NSWindowDidBecomeKeyNotification
                 object:window];
}

// The view joined the scroll view: the clip view reports every scroll
// and every size change from here on.
- (void)viewDidMoveToSuperview {
    [super viewDidMoveToSuperview];
    NSClipView* clip = [self enclosingScrollView].contentView;
    if (!clip) return;

    [clip setPostsFrameChangedNotifications:YES];
    [clip setPostsBoundsChangedNotifications:YES];
    NSNotificationCenter* center = [NSNotificationCenter defaultCenter];
    [center addObserver:self
               selector:@selector(clipChanged:)
                   name:NSViewFrameDidChangeNotification
                 object:clip];
    [center addObserver:self
               selector:@selector(clipChanged:)
                   name:NSViewBoundsDidChangeNotification
                 object:clip];
    // A reader scroll arrives from the clip view, whatever produced it:
    // a scrollbar drag, a trackpad gesture, or a wheel that AppKit
    // handled itself. The scroll view's live-scroll notification is the
    // common path; mark it as a reader scroll so the outline's reading
    // row follows every kind of scroll.
    NSScrollView* scroll = [self enclosingScrollView];
    if (scroll) {
        [center addObserver:self
                   selector:@selector(scrollDidLiveScroll:)
                       name:NSScrollViewDidLiveScrollNotification
                     object:scroll];
    }
    [self clipChanged:nil];

    // The startup palette resolution lands under the view's own
    // appearance: the first one ran without it.
    [self resolvePalette];
}

// The palette belongs to the appearance: resolve it again whenever the
// system or the display changes it, and at startup. The window around
// the document is told, so it can refresh its own colours.
- (void)resolvePalette {
    [self.effectiveAppearance performAsCurrentDrawingAppearance:^{
        content_->RefreshTheme();
    }];
    if (themeChangedHandler_) {
        themeChangedHandler_();
    }
    [self setNeedsDisplay:YES];
}

- (void)viewDidChangeEffectiveAppearance {
    [super viewDidChangeEffectiveAppearance];
    [self resolvePalette];
}

- (void)dealloc {
    // NSTimer retains its target, so live blink, SVG animation or
    // autoscroll timers would keep the view alive after its window closed.
    [blinkTimer_ invalidate];
    [svgAnimationTimer_ invalidate];
    [autoscrollTimer_ invalidate];
    [[NSNotificationCenter defaultCenter] removeObserver:self];
    if (wheelMonitor_) {
        [NSEvent removeMonitor:wheelMonitor_];
        wheelMonitor_ = nil;
    }
}

- (void)scrollDidLiveScroll:(NSNotification*)notification {
    (void)notification;
    if (!content_ || !app_) return;
    // Programmatic jumps are reported by the clip notification with
    // their own flag; live scrolling is always the reader.
    if (content_->programmaticScroll()) return;
    NSClipView* clip = [self enclosingScrollView].contentView;
    if (!clip) return;
    content_->SetScrollOffset(static_cast<float>([clip bounds].origin.y));
    content_->NotifyScrollChanged(false);
    [self setNeedsDisplay:YES];
}

// The clip view scrolled or changed size. The content lays itself out
// for the viewport, and the document view takes the content's size, so
// the scrollers describe the whole document at the current zoom
// (zoom guideline 4).
- (void)clipChanged:(NSNotification*)notification {
    (void)notification;
    NSClipView* clip = [self enclosingScrollView].contentView;
    if (!clip || !content_) return;

    const NSRect clipBounds = [clip bounds];
    content_->SetSize(static_cast<float>(clipBounds.size.width),
                      static_cast<float>(clipBounds.size.height));
    content_->SetScrollOffset(static_cast<float>(clipBounds.origin.y));
    content_->NotifyScrollChanged(content_->programmaticScroll());
    [self setNeedsDisplay:YES];
}

// The document view takes the content's size. A smaller frame can
// leave the place past the new edge (a resize or a zoom out), so the
// place is clamped and the position survives (zoom guideline 6.15).
- (void)syncFrameToContent {
    if (!content_) return;
    NSClipView* clip = [self enclosingScrollView].contentView;
    if (!clip) return;

    const NSSize clipSize = [clip bounds].size;
    NSSize size = clipSize;
    if (app_ && !app_->WelcomeMode()) {
        const float width = content_->ContentWidth();
        const float height = content_->DocumentHeight();
        if (width > size.width) size.width = width;
        if (height > size.height) size.height = height;
    }
    if (!NSEqualSizes(size, [self frame].size)) {
        [self setFrameSize:size];
    }

    [clip scrollToPoint:[clip constrainBoundsRect:[clip bounds]].origin];
}

// Scrolls the clip view to the given place, clamped to the content.
- (void)scrollToDocumentPoint:(NSPoint)point {
    NSClipView* clip = [self enclosingScrollView].contentView;
    if (!clip) return;

    NSRect bounds = [clip bounds];
    bounds.origin = point;
    [clip scrollToPoint:[clip constrainBoundsRect:bounds].origin];
}

- (void)scrollToDocumentY:(float)y {
    NSClipView* clip = [self enclosingScrollView].contentView;
    if (!clip) return;

    NSRect bounds = [clip bounds];
    bounds.origin.y = y;
    [clip scrollToPoint:[clip constrainBoundsRect:bounds].origin];
}

// The zoom the document is at.
- (float)zoomFactor {
    return content_ ? content_->zoom() : 1.0f;
}

- (void)setThemeChangedHandler:(void (^)(void))handler {
    themeChangedHandler_ = handler;
}

- (void)setZoomChangedHandler:(void (^)(float))handler {
    zoomChangedHandler_ = handler;
}

// One press of + or -, anchored where the gesture happened.
- (void)zoomStepAt:(NSPoint)anchorDoc increase:(BOOL)increase {
    const float next = zoom::Step([self zoomFactor], increase ? true : false);
    if (next == [self zoomFactor]) return;
    [self applyZoom:next anchorDoc:anchorDoc];
}

// The menu and the buttons: the middle of the viewport is the anchor.
- (void)zoomTo:(float)factor {
    if (!content_) return;
    factor = zoom::Clamp(factor);
    if (factor == [self zoomFactor]) return;

    const NSRect visible = [self visibleRect];
    [self applyZoom:factor
          anchorDoc:NSMakePoint(NSMidX(visible), NSMidY(visible))];
}

// Applies the zoom and puts the anchor point back where it was, the
// arithmetic the Windows window uses: the content point under the
// anchor stays under it (zoom guideline 1.3).
- (void)applyZoom:(float)factor anchorDoc:(NSPoint)anchor {
    NSClipView* clip = [self enclosingScrollView].contentView;
    if (!clip) return;

    const NSPoint origin = [clip bounds].origin;
    const float oldZoom = [self zoomFactor];
    const float scale = oldZoom > 0.0f ? factor / oldZoom : 1.0f;
    // Where the anchor sat inside the viewport, in points.
    const CGFloat insetX = anchor.x - origin.x;
    const CGFloat insetY = anchor.y - origin.y;

    content_->SetZoom(factor);

    // The frame follows the new content size through the layout hook,
    // so the scroll below lands on settled geometry.
    NSRect bounds = [clip bounds];
    bounds.origin = NSMakePoint(anchor.x * scale - insetX,
                                anchor.y * scale - insetY);
    [clip scrollToPoint:[clip constrainBoundsRect:bounds].origin];
    [self setNeedsDisplay:YES];

    if (zoomChangedHandler_) {
        zoomChangedHandler_(factor);
    }
}

- (BOOL)acceptsFirstResponder {
    // The document view takes the keyboard: typing and the key
    // commands arrive as the text input messages below.
    return YES;
}

- (BOOL)canBecomeKeyView {
    return YES;
}

- (BOOL)isFlipped {
    // The renderer lays the document out with y growing downwards, so
    // the view is flipped. The whole drawing code then works in the
    // same direction as the rest of the app.
    return YES;
}

- (void)drawRect:(NSRect)dirtyRect {
    if (!content_) return;

    CGContextRef context = [[NSGraphicsContext currentContext] CGContext];
    if (!context) return;

    // The page is painted from the palette, for every style. It used to
    // be white for the fixed-colour styles, which is what stopped dark
    // mode at the chrome under the default Apple style: dark ink on a
    // white page inside a dark window. Now the paper and the ink travel
    // together, and the paper is the palette's own value.
    const ThemeColor paper = content_->ThemePalette().pageBg;
    CGContextSetRGBFillColor(context, paper.r, paper.g, paper.b, 1.0);
    CGContextFillRect(context, NSRectToCGRect(dirtyRect));

    // The view is flipped, so the origin is already at the top left and
    // the y axis already points down, which is the space the renderer
    // lays the document out in. Flipping the context again here turned
    // the whole document over.
    platform::CoreGraphicsTarget target(context);
    content_->Draw(&target);
    [self syncWelcomeToolTips];
}

// The band's two actions carry a glyph and no words, so each one names
// itself in a tooltip. The rects follow the window, and the tooltips are
// registered again only when one of them moved.
- (void)syncWelcomeToolTips {
    if (!content_) return;
    NSRect fresh = NSZeroRect;
    NSRect open = NSZeroRect;
    if (app_ && app_->WelcomeMode()) {
        const platform::Rect f = content_->WelcomeNewRect();
        const platform::Rect o = content_->WelcomeOpenRect();
        fresh = NSMakeRect(f.x, f.y, f.width, f.height);
        open = NSMakeRect(o.x, o.y, o.width, o.height);
    }
    const BOOL wanted = fresh.size.width > 0.0f && fresh.size.height > 0.0f;
    if (welcomeTipsSet_ == wanted && NSEqualRects(fresh, welcomeNewTipRect_) &&
        NSEqualRects(open, welcomeOpenTipRect_)) {
        return;
    }
    [self removeAllToolTips];
    welcomeTipsSet_ = wanted;
    welcomeNewTipRect_ = fresh;
    welcomeOpenTipRect_ = open;
    if (!wanted) return;
    [self addToolTipRect:fresh owner:self userData:(void*)1];
    [self addToolTipRect:open owner:self userData:(void*)2];
}

- (NSString*)view:(NSView*)view
    stringForToolTip:(id)tag
               point:(NSPoint)point
            userData:(void*)data {
    (void)view;
    (void)tag;
    (void)point;
    if (data == (void*)1) return @"New document";
    if (data == (void*)2) return @"Open document";
    return nil;
}

// The column's filter menu, at the point the reader pressed. The list of
// rows is shared code, the menu is the platform's own.
- (void)showTableFilterMenuForColumn:(size_t)column atPoint:(NSPoint)point {
    if (!app_) return;
    const std::vector<csvdoc::FilterMenuItem> items =
        app_->FilterMenuFor(column, 40);
    if (items.empty()) return;
    filterMenuColumn_ = column;
    NSMenu* menu = [[NSMenu alloc] initWithTitle:@""];
    [menu setAutoenablesItems:NO];
    for (size_t i = 0; i < items.size(); ++i) {
        // A separator sits above the first value. It used to replace it,
        // which dropped the most frequent value of every column from its own
        // menu, so the row read as blank and the values started one late.
        if (items[i].separator) {
            [menu addItem:[NSMenuItem separatorItem]];
        }
        NSString* label = [NSString stringWithUTF8String:items[i].label.c_str()];
        SEL action = items[i].prompt ? @selector(promptTableFilter:)
                                     : @selector(pickTableFilter:);
        NSMenuItem* item =
            [[NSMenuItem alloc] initWithTitle:(label ? label : @"")
                                      action:action
                               keyEquivalent:@""];
        [item setTarget:self];
        [item setTag:static_cast<NSInteger>(i)];
        [item setState:items[i].checked ? NSControlStateValueOn
                                        : NSControlStateValueOff];
        [menu addItem:item];
    }
    [menu popUpMenuPositioningItem:nil atLocation:point inView:self];
}

// The typed filter: a value has to equal the cell, this only has to be
// found in it, which is the search box a spreadsheet's filter offers. It is
// also the way past the menu's value limit.
- (void)promptTableFilter:(NSMenuItem*)sender {
    if (!app_) return;
    const size_t column = filterMenuColumn_;
    const size_t index = static_cast<size_t>([sender tag]);
    std::string current;
    const std::vector<csvdoc::FilterMenuItem> items =
        app_->FilterMenuFor(column, 40);
    if (index < items.size() && items[index].prompt) current = items[index].query;

    NSAlert* alert = [[NSAlert alloc] init];
    [alert setMessageText:@"Filter this column"];
    [alert setInformativeText:@"Keep the rows whose cell contains this text."];
    [alert addButtonWithTitle:@"Filter"];
    [alert addButtonWithTitle:@"Cancel"];
    NSTextField* field =
        [[NSTextField alloc] initWithFrame:NSMakeRect(0, 0, 260, 24)];
    NSString* existing = [NSString stringWithUTF8String:current.c_str()];
    [field setStringValue:(existing ? existing : @"")];
    [alert setAccessoryView:field];
    [alert.window setInitialFirstResponder:field];
    if ([alert runModal] != NSAlertFirstButtonReturn) return;
    NSString* typed = [field stringValue];
    app_->ApplyTableFilterText(column,
                               typed ? std::string([typed UTF8String])
                                     : std::string());
}

- (void)pickTableFilter:(NSMenuItem*)sender {
    if (!app_) return;
    app_->ApplyTableFilter(filterMenuColumn_,
                           static_cast<size_t>([sender tag]));
}

- (void)mouseDown:(NSEvent*)event {
    if (!content_) return;
    const NSPoint point = [self convertPoint:[event locationInWindow]
                                    fromView:nil];
    // A new press starts a new sequence, whatever the last one did.
    gesture_.OnPress();

    // The welcome screen is the page on screen, and it owns every press on
    // it: the two actions start or open a document, a card opens its file,
    // and a press anywhere else belongs to no control at all. A document
    // can still be loaded behind the screen, so the block below must end
    // the press here instead of falling through to the document's own hit
    // targets (content_view_mac.mm used to fall through to the table
    // filter and the JSON fold marks here).
    const bool welcome = app_ && app_->WelcomeMode();
    if (welcome) {
        if (content_->WelcomeOpenAt(static_cast<float>(point.x),
                                    static_cast<float>(point.y))) {
            app_->RequestOpenPanel();
            gesture_.Consume();
            return;
        }
        if (content_->WelcomeNewAt(static_cast<float>(point.x),
                                   static_cast<float>(point.y))) {
            app_->RequestNewDocument();
            gesture_.Consume();
            return;
        }
        const int card = content_->WelcomeCardAt(static_cast<float>(point.x),
                                                 static_cast<float>(point.y));
        if (card >= 0) {
            app_->RequestOpenFile(content_->WelcomePathForCard(card));
        }
        gesture_.Consume();
        return;
    }

    // Everything below answers a press on the document, so it is live only
    // while the document is the page on screen (commandstate.h, the one
    // rule). The same rule guards each target it owns, so a press that
    // somehow reaches one still finds a dead control when the document is
    // not drawn.

    // A link inside a diagram opens in the browser, like a link in the
    // text. The URL is checked first: a diagram is untrusted input.
    if (commands::DocumentHitTargetsLive(welcome, false)) {
        svg::SvgHit hit;
        if (content_->SvgHitAt(static_cast<float>(point.x),
                               static_cast<float>(point.y), &hit)) {
            content_->SvgSetActive(hit.id);
            content_->ActivateSvgElement(hit.id);
        } else {
            content_->SvgSetActive(std::string());
        }
        std::string href;
        if (app_ && content_->LinkAt(static_cast<float>(point.x),
                                     static_cast<float>(point.y), &href)) {
            const svg::SvgLinkAction action = svg::ResolveLinkAction(href, "");
            if (action.kind == "ShowFragment") {
                content_->ActivateSvgFragment("#" + action.fragment);
                [self setNeedsDisplay:YES];
                gesture_.Consume();
                return;
            }
            if (action.kind == "OpenExternal") {
                app_->OpenExternalUrl(action.url);
                gesture_.Consume();
                return;
            }
        }
    }

    // A .json tree gives every node that holds children a fold mark, and a
    // press on one folds or opens that node where the reader pressed; the
    // caret stays put, and the page is reparsed with the new fold state.
    if (commands::DocumentHitTargetsLive(welcome, false) &&
        app_ && app_->InJsonDocument()) {
        std::string jsonPath;
        if (content_->JsonToggleAt(static_cast<float>(point.x),
                                   static_cast<float>(point.y), &jsonPath)) {
            app_->ToggleJsonNode(jsonPath);
            gesture_.Consume();
            return;
        }
    }

    // A table document's header carries a filter button per column, and a
    // press on one belongs to the button: it opens the column's menu where
    // the reader pressed and never moves the caret.
    if (commands::DocumentHitTargetsLive(welcome, false) &&
        app_ && app_->InTableDocument()) {
        size_t column = 0;
        if (content_->TableFilterAt(static_cast<float>(point.x),
                                    static_cast<float>(point.y), &column)) {
            [self showTableFilterMenuForColumn:column atPoint:point];
            gesture_.Consume();
            return;
        }
    }

    // The click takes the keyboard, so typing goes to the document
    // without a detour through the menu bar. The blink restarts here,
    // but the page is left alone: revealing the old caret first scrolled
    // the reader back to where the caret used to be, before the click
    // had even been read, and the caret then landed at the old position.
    [self.window makeFirstResponder:self];
    desiredX_ = -1.0f;
    [self resetCaretBlink];
    [self setNeedsDisplay:YES];

    const NSInteger clicks = [event clickCount];
    const NSEventModifierFlags flags =
        [event modifierFlags] & NSEventModifierFlagDeviceIndependentFlagsMask;

    // A modified click on a link activates it (link activation
    // 1-6): an internal anchor moves the viewport, an allowlisted
    // external URL opens in the browser, and anything else is
    // consumed without an external action. The plain click keeps
    // placing the caret, so a link never blocks editing.
    if (clicks == 1 &&
        (flags & (NSEventModifierFlagCommand |
                  NSEventModifierFlagControl)) != 0 &&
        (flags & NSEventModifierFlagShift) == 0) {
        const uint32_t offset = content_->HitTestPoint(
            static_cast<float>(point.x), static_cast<float>(point.y));
        if (offset != UINT32_MAX) {
            const std::string url = app_->LinkAtOffset(offset);
            if (!url.empty()) {
                uint32_t heading = 0;
                if (app_->HeadingOffsetForAnchor(url, &heading)) {
                    content_->ScrollToOffset(heading);
                } else {
                    app_->OpenExternalUrl(url);
                }
                gesture_.Consume();
                return;
            }
        }
    }

    // A shift click extends the selection from the anchor instead of
    // placing a caret, the way the Windows window works.
    if (clicks == 1 && (flags & NSEventModifierFlagShift) != 0) {
        dragMode_ = 0;
        content_->ExtendSelectionTo(static_cast<float>(point.x),
                                     static_cast<float>(point.y), dragMode_);
        [self setNeedsDisplay:YES];
        return;
    }

    // A double click takes the word and a triple click takes the
    // paragraph, the way the Windows app does it. A drag that follows
    // keeps moving the edge by the same unit.
    if (clicks >= 2) {
        dragMode_ = clicks >= 3 ? 2 : 1;
        content_->SelectWordOrParagraphAt(static_cast<float>(point.x),
                                           static_cast<float>(point.y),
                                           clicks >= 3);
        [self setNeedsDisplay:YES];
        return;
    }

    dragMode_ = 0;

    // A press inside the current selection arms a text drag
    // instead of placing a new selection (drag and drop 1); the
    // release without a drag collapses the selection then.
    if (content_->ArmTextDrag(static_cast<float>(point.x),
                              static_cast<float>(point.y))) {
        [self setNeedsDisplay:YES];
        return;
    }

    content_->PlaceCaretAt(static_cast<float>(point.x),
                           static_cast<float>(point.y));
    // Now that the caret is where the click landed, it is revealed: the
    // page only moves when the new position is outside the viewport.
    [self caretMoved];
}

// The caret blinks while the document has the keyboard focus, the
// editor is in edit mode and the selection is collapsed. The timer flips
// the caret, and the view redraws itself.
- (void)startBlinking {
    if (blinkTimer_) return;
    if (!app_ || !app_->Editing() || ![self.window isKeyWindow] ||
        [self.window firstResponder] != self ||
        !app_->selection().Empty()) {
        return;
    }
    blinkTimer_ = [NSTimer scheduledTimerWithTimeInterval:InsertionPointBlinkPeriod()
                                                  target:self
                                                selector:@selector(blink:)
                                                userInfo:nil
                                                 repeats:YES];
}

- (void)startSvgAnimation {
    if (svgAnimationTimer_) return;
    if (!app_ || !app_->IsStandaloneSvg() || app_->Editing() || [NSApp isHidden]) return;
    svgAnimationStarted_ = [NSDate timeIntervalSinceReferenceDate];
    svgAnimationTimer_ = [NSTimer scheduledTimerWithTimeInterval:1.0 / 60.0
                                                         target:self
                                                       selector:@selector(svgAnimationTick:)
                                                       userInfo:nil
                                                        repeats:YES];
}

- (void)stopSvgAnimation {
    [svgAnimationTimer_ invalidate];
    svgAnimationTimer_ = nil;
    svgAnimationStarted_ = 0.0;
}

- (void)svgAnimationTick:(NSTimer*)timer {
    (void)timer;
    const NSTimeInterval now = [NSDate timeIntervalSinceReferenceDate];
    const double elapsed = svgAnimationStarted_ == 0.0
        ? 0.0
        : static_cast<double>(now - svgAnimationStarted_);
    content_->TickSvgAnimation(elapsed);
    [self setNeedsDisplay:YES];
}

- (void)stopBlinking {
    [blinkTimer_ invalidate];
    blinkTimer_ = nil;
}


// The header band the last paint pinned, for the QA walk's trace line.
- (float)qaPinnedHeaderHeight {
    return content_ ? content_->PinnedHeaderHeightForQA() : 0.0f;
}

- (NSString*)qaBlockList {
    const std::string line = content_ ? content_->BlocksForQA()
                                      : std::string("no content");
    return [NSString stringWithUTF8String:line.c_str()];
}

- (NSString*)qaPinnedProbe {
    const std::string line =
        content_ ? content_->PinnedProbeForQA() : std::string("no content");
    return [NSString stringWithUTF8String:line.c_str()];
}

// The QA walk parks the caret off and stops its blink: a still
// capture must not depend on the blink phase, and the two platforms'
// pictures are compared.
- (void)qaParkCaret {
    [self stopBlinking];
    if (content_) content_->SetCaretVisible(false);
    [self setNeedsDisplay:YES];
}

- (void)blink:(NSTimer*)timer {
    (void)timer;
    if (!content_ || !app_) return;
    // A selection is represented by its active end, not by a separate
    // blinking caret. Stop the timer as soon as the state no longer
    // permits a caret; a later collapse restarts it through a move.
    if (!app_->Editing() || !app_->selection().Empty() ||
        ![self.window isKeyWindow]) {
        [self stopBlinking];
        content_->SetCaretVisible(false);
        [self setNeedsDisplay:YES];
        return;
    }
    content_->SetCaretVisible(!content_->caretVisible());
    // The flip only lands on screen through a redraw: the model's
    // Invalidate is a no-op on this platform, because the view owns
    // the drawing.
    [self setNeedsDisplay:YES];
}

// A fresh edit or a move shows the caret again and restarts the blink,
// so the caret never stays hidden right after typing.
- (void)resetCaretBlink {
    if (content_ && app_ && app_->Editing() && app_->selection().Empty()) {
        content_->SetCaretVisible(true);
    }
    [self stopBlinking];
    if ([self.window firstResponder] == self) {
        [self startBlinking];
    }
}

// The window lost key status: the document is no longer focused even
// though this view can still be its first responder. The blink stops and
// the caret hides until the window is key again.
- (void)windowDidResignKey:(NSNotification*)notification {
    (void)notification;
    [self stopBlinking];
    [self stopSvgAnimation];
    if (content_) content_->SetCaretVisible(false);
    [self setNeedsDisplay:YES];
}

// The window is key again. Restore the caret only when this view still
// owns the keyboard; the find field and the outline keep their own
// focus otherwise.
- (void)windowDidBecomeKey:(NSNotification*)notification {
    (void)notification;
    [self editingModeChanged:app_ && app_->Editing()];
    if (app_ && app_->IsStandaloneSvg() && !app_->Editing()) {
        [self startSvgAnimation];
    }
}

- (void)editingModeChanged:(BOOL)editing {
    if (!content_) return;
    if (editing) {
        [self stopSvgAnimation];
        [self stopBlinking];
        content_->SetCaretVisible(false);
        [self setNeedsDisplay:YES];
        return;
    }
    [self startSvgAnimation];
    if (!app_ || ![self.window isKeyWindow] ||
        [self.window firstResponder] != self ||
        !app_->selection().Empty()) {
        content_->SetCaretVisible(false);
        [self setNeedsDisplay:YES];
        return;
    }
    content_->SetCaretVisible(true);
    [self startBlinking];
    [self setNeedsDisplay:YES];
}


// The caret moved or the document changed: the blink restarts, the
// caret is brought back into view and the view redraws.
- (void)caretMoved {
    [self resetCaretBlink];
    [self scrollCaretIntoView];
    [self setNeedsDisplay:YES];
}

// An edit replaced the context the remembered column stood for, so
// the vertical moves start over from the new caret (navigation rule
// 8), and the view double-blinks like after a move.
- (void)documentEdited {
    desiredX_ = -1.0f;
    [self resetCaretBlink];
    [self scrollCaretIntoView];
    [self setNeedsDisplay:YES];
}

// Keeps the caret inside the viewport, with a small margin, the way
// the Windows window scrolls it into view after every edit.
- (void)scrollCaretIntoView {
    if (!content_ || !app_) return;

    float x = 0.0f;
    float y = 0.0f;
    float width = 0.0f;
    float height = 0.0f;
    if (!content_->OffsetToRect(app_->selection().active.offset, &x, &y,
                                &width, &height)) {
        return;
    }
    if (height <= 0.0f) height = 16.0f;

    const NSRect visible = [self visibleRect];
    const CGFloat margin = 8.0;
    NSPoint target = visible.origin;

    if (y - margin < NSMinY(visible)) {
        target.y = y - margin;
    } else if (y + height + margin > NSMaxY(visible)) {
        target.y = y + height + margin - visible.size.height;
    }

    if (x - margin < NSMinX(visible)) {
        target.x = x - margin;
    } else if (x + width + margin > NSMaxX(visible)) {
        target.x = x + width + margin - visible.size.width;
    }

    if (!NSEqualPoints(target, visible.origin)) {
        [self scrollToDocumentPoint:target];
    }
}

- (BOOL)becomeFirstResponder {
    const BOOL result = [super becomeFirstResponder];
    if (content_ && app_ && app_->Editing() && app_->selection().Empty()) {
        content_->SetCaretVisible(true);
        [self startBlinking];
    }
    [self setNeedsDisplay:YES];
    return result;
}

- (BOOL)resignFirstResponder {
    [self stopBlinking];
    // The caret is hidden while the view is not focused, the way the
    // Windows window hides it.
    if (content_) content_->SetCaretVisible(false);
    [self setNeedsDisplay:YES];
    return [super resignFirstResponder];
}

- (void)rightMouseDown:(NSEvent*)event {
    if (!content_) return;

    const NSPoint point = [self convertPoint:[event locationInWindow]
                                    fromView:nil];
    platform::App* app = content_->app();
    id target = [NSApp delegate];
    bool movedCaret = false;
    if (app && app->HasSelection()) {
        const uint32_t clicked = content_->HitTestPoint(
            static_cast<float>(point.x), static_cast<float>(point.y));
        const Selection& selection = app->selection();
        if (!ContextMenuPreservesSelection(selection.Start(), selection.End(),
                                           clicked)) {
            content_->PlaceCaretAt(static_cast<float>(point.x),
                                   static_cast<float>(point.y));
            movedCaret = true;
        }
    } else {
        content_->PlaceCaretAt(static_cast<float>(point.x),
                               static_cast<float>(point.y));
        movedCaret = true;
    }
    if (movedCaret) [self caretMoved];
    [self setNeedsDisplay:YES];

    if (!app || !target) return;

    NSMenu* menu = [[NSMenu alloc] init];
    const bool hasSelection = app->HasSelection();

    NSMenuItem* undo = [menu addItemWithTitle:@"Undo"
                                        action:@selector(undo:)
                                 keyEquivalent:@""];
    undo.target = target;
    undo.enabled = app->undo().CanUndo();

    NSMenuItem* redo = [menu addItemWithTitle:@"Redo"
                                        action:@selector(redo:)
                                 keyEquivalent:@""];
    redo.target = target;
    redo.enabled = app->undo().CanRedo();

    [menu addItem:[NSMenuItem separatorItem]];

    NSMenuItem* cut = [menu addItemWithTitle:@"Cut"
                                       action:@selector(cut:)
                                keyEquivalent:@""];
    cut.target = target;
    cut.enabled = hasSelection;

    NSMenuItem* copy = [menu addItemWithTitle:@"Copy"
                                        action:@selector(copy:)
                                 keyEquivalent:@""];
    copy.target = target;
    copy.enabled = hasSelection;

    NSMenuItem* copyFormatted = [menu addItemWithTitle:@"Copy with Formatting"
                                                action:@selector(copyWithFormatting:)
                                         keyEquivalent:@""];
    copyFormatted.target = target;
    copyFormatted.enabled = hasSelection;

    NSMenuItem* paste = [menu addItemWithTitle:@"Paste"
                                         action:@selector(paste:)
                                  keyEquivalent:@""];
    paste.target = target;

    NSMenuItem* selectAll = [menu addItemWithTitle:@"Select All"
                                             action:@selector(selectAll:)
                                      keyEquivalent:@""];
    selectAll.target = target;

    [menu addItem:[NSMenuItem separatorItem]];

    // The format commands the menu bar carries, where the pointer is.
    // The document commands stand down while the page is read: the
    // controller refuses a text change in that mode, so an item that
    // stayed enabled would be a dead click. Highlight is the exception
    // the reader asked for: a mark is a reading note, so it works in
    // both modes.
    const bool editing = app->Editing();
    const bool canMark = hasSelection && !app->WelcomeMode();
    NSArray<NSArray<NSString*>*>* formatItems = @[
        @[ @"Bold", @"toggleBold:" ],
        @[ @"Italic", @"toggleItalic:" ],
        @[ @"Strikethrough", @"toggleStrike:" ],
        @[ @"Code", @"toggleCode:" ],
        @[ @"Link", @"toggleLink:" ],
        @[ @"Highlight", @"toggleMark:" ],
    ];
    for (NSArray<NSString*>* row in formatItems) {
        NSMenuItem* item = [menu addItemWithTitle:row[0]
                                          action:NSSelectorFromString(row[1])
                                   keyEquivalent:@""];
        item.target = target;
        const bool isMark = [row[1] isEqualToString:@"toggleMark:"];
        item.enabled = isMark ? canMark : editing;
    }

    [menu addItem:[NSMenuItem separatorItem]];
    NSArray<NSArray<NSString*>*>* blockItems = @[
        @[ @"Body Text", @"setBodyText:" ],
        @[ @"Heading 1", @"setHeading1:" ],
        @[ @"Heading 2", @"setHeading2:" ],
        @[ @"Heading 3", @"setHeading3:" ],
        @[ @"Bulleted List", @"toggleBullets:" ],
        @[ @"Numbered List", @"toggleNumbering:" ],
        @[ @"Quote", @"toggleQuote:" ],
    ];
    for (NSArray<NSString*>* row in blockItems) {
        NSMenuItem* item = [menu addItemWithTitle:row[0]
                                          action:NSSelectorFromString(row[1])
                                   keyEquivalent:@""];
        item.target = target;
        item.enabled = editing;
    }

    [menu addItem:[NSMenuItem separatorItem]];
    NSMenuItem* tableItem = [menu addItemWithTitle:@"Insert Table\u2026"
                                            action:@selector(insertTable:)
                                     keyEquivalent:@""];
    tableItem.target = target;
    tableItem.enabled = editing;
    NSMenuItem* clearItem = [menu addItemWithTitle:@"Clear Formatting"
                                            action:@selector(clearFormat:)
                                     keyEquivalent:@""];
    clearItem.target = target;
    clearItem.enabled = hasSelection && editing;

    [NSMenu popUpContextMenu:menu withEvent:event forView:self];
}

// The mouse moves are only sent when the view asks for them.
- (void)updateTrackingAreas {
    [super updateTrackingAreas];
    if (trackingArea_) {
        [self removeTrackingArea:trackingArea_];
        trackingArea_ = nil;
    }
    trackingArea_ = [[NSTrackingArea alloc]
        initWithRect:self.bounds
             options:NSTrackingMouseMoved | NSTrackingActiveInKeyWindow
               owner:self
            userInfo:nil];
    [self addTrackingArea:trackingArea_];
}

- (void)mouseMoved:(NSEvent*)event {
    if (content_) {
        const NSPoint point = [self convertPoint:[event locationInWindow]
                                        fromView:nil];
        svg::SvgHit hit;
        const bool svgHit = content_->SvgHitAt(static_cast<float>(point.x),
                                               static_cast<float>(point.y), &hit);
        content_->SvgSetHovered(svgHit ? hit.id : std::string());
        std::string href;
        if (content_->LinkAt(static_cast<float>(point.x),
                             static_cast<float>(point.y), &href)) {
            const svg::SvgLinkAction action = svg::ResolveLinkAction(href, "");
            if (action.kind == "OpenExternal" || action.kind == "ShowFragment") {
                [[NSCursor pointingHandCursor] set];
            }
        }
    }
    if (!content_ || !app_ || !app_->WelcomeMode()) return;
    const NSPoint point = [self convertPoint:[event locationInWindow]
                                    fromView:nil];
    const bool openHovered = content_->WelcomeOpenAt(
        static_cast<float>(point.x), static_cast<float>(point.y));
    const bool newHovered = content_->WelcomeNewAt(
        static_cast<float>(point.x), static_cast<float>(point.y));
    const int card = content_->WelcomeCardAt(static_cast<float>(point.x),
                                             static_cast<float>(point.y));
    if (card == content_->HoveredWelcomeCard() &&
        openHovered == content_->OpenButtonHovered() &&
        newHovered == content_->NewButtonHovered()) {
        return;
    }
    content_->SetHoveredWelcomeCard(card);
    content_->SetOpenButtonHovered(openHovered);
    content_->SetNewButtonHovered(newHovered);
    [self setNeedsDisplay:YES];
}

- (void)mouseDragged:(NSEvent*)event {
    if (!content_) return;
    // A swallowed press owns the movement too: the press opened a
    // document or followed a link, and it placed no caret to drag from.
    if (gesture_.Consumed()) return;
    const NSPoint point = [self convertPoint:[event locationInWindow]
                                    fromView:nil];
    lastDragPoint_ = point;

    // An armed text drag moves the drop target instead of the
    // selection (drag and drop 1-3).
    if (content_->textDragArmed() || content_->textDragActive()) {
        content_->DragTextTo(static_cast<float>(point.x),
                             static_cast<float>(point.y));
        [self updateAutoscroll];
        [self setNeedsDisplay:YES];
        return;
    }

    content_->ExtendSelectionTo(static_cast<float>(point.x),
                                 static_cast<float>(point.y), dragMode_);
    [self updateAutoscroll];
    [self setNeedsDisplay:YES];
}

- (void)mouseUp:(NSEvent*)event {
    [self stopAutoscroll];
    if (content_) content_->SvgSetActive(std::string());
    if (gesture_.Consumed()) {
        // The release ends the sequence the press took; it places nothing.
        gesture_.OnRelease();
        [self setNeedsDisplay:YES];
        return;
    }
    if (content_->textDragArmed() || content_->textDragActive()) {
        const bool dragged = content_->textDragActive();
        const uint32_t drop = content_->TextDragDropOffset();
        content_->CancelTextDrag();
        if (dragged) {
            // The drop is one undo entry, and the moved text
            // stays selected (drag and drop 3-4).
            if (drop != UINT32_MAX) app_->MoveSelectedText(drop);
            [self caretMoved];
        } else {
            // No drag: the release collapses the selection at
            // the normalized click position (drag and drop 1).
            const NSPoint point = [self convertPoint:[event locationInWindow]
                                            fromView:nil];
            content_->PlaceCaretAt(static_cast<float>(point.x),
                                   static_cast<float>(point.y));
            [self caretMoved];
        }
        [self setNeedsDisplay:YES];
        return;
    }
    (void)event;
    [self setNeedsDisplay:YES];
}

// The autoscroll: while a drag pulls past the top or the bottom of the
// view, a timer keeps scrolling and the selection keeps following the
// pointer, so a long drag can reach past the window.
- (void)updateAutoscroll {
    const NSRect visible = [self visibleRect];
    const BOOL outside = lastDragPoint_.y < NSMinY(visible) ||
                         lastDragPoint_.y > NSMaxY(visible);
    if (outside && !autoscrollTimer_) {
        autoscrollTimer_ =
            [NSTimer scheduledTimerWithTimeInterval:0.05
                                             target:self
                                           selector:@selector(autoscrollStep:)
                                           userInfo:nil
                                            repeats:YES];
    } else if (!outside && autoscrollTimer_) {
        [self stopAutoscroll];
    }
}

- (void)stopAutoscroll {
    [autoscrollTimer_ invalidate];
    autoscrollTimer_ = nil;
}

- (void)autoscrollStep:(NSTimer*)timer {
    (void)timer;
    if (!content_) return;
    // The step grows with how far the pointer is held past the edge,
    // with the Windows floor and ceiling: a drag a little outside
    // scrolls slowly, a drag far outside runs at the ceiling (spec:
    // drag selection with autoscroll).
    const NSRect visible = [self visibleRect];
    const bool above = lastDragPoint_.y < NSMinY(visible);
    const float outsideBy = above
        ? static_cast<float>(NSMinY(visible) - lastDragPoint_.y)
        : static_cast<float>(lastDragPoint_.y - NSMaxY(visible));
    const float step = std::min(96.0f, std::max(24.0f, outsideBy * 0.5f));
    const float direction = above ? -1.0f : 1.0f;
    NSClipView* clip = [self enclosingScrollView].contentView;
    if (clip) {
        NSRect bounds = [clip bounds];
        bounds.origin.y += direction * step;
        [clip scrollToPoint:[clip constrainBoundsRect:bounds].origin];
    }
    content_->ExtendSelectionTo(static_cast<float>(lastDragPoint_.x),
                                 static_cast<float>(lastDragPoint_.y),
                                 dragMode_);
    [self setNeedsDisplay:YES];
}

// The wheel with the command key zooms, with deltas that accumulate so
// a notched mouse and a smooth trackpad step alike (zoom guideline
// 1.6). The monitor is what makes the zoom possible without taking the
// wheel away from AppKit: a plain wheel event returns untouched and
// scrolls the document through the scroll view's own path, so the
// direction, the line step, the shift-to-sideways rule and the inertia
// are the system's. A view that overrode scrollWheel: and called super
// did not get that. The event reached the view and stopped there, and
// the document never panned (measured on a runner, 2026-11-08).
- (NSEvent*)monitoredZoomWheel:(NSEvent*)event {
    if (!content_) return event;
    if (event.window != self.window) return event;

    const NSEventModifierFlags flags =
        [event modifierFlags] & NSEventModifierFlagDeviceIndependentFlagsMask;
    if ((flags & NSEventModifierFlagCommand) == 0) return event;

    const CGFloat raw = [event scrollingDeltaY];
    wheelZoomAcc_ += [event hasPreciseScrollingDeltas] ? raw : raw * 120.0;
    const NSPoint anchor = [self convertPoint:[event locationInWindow]
                                     fromView:nil];
    while (wheelZoomAcc_ >= kZoomWheelUnitsPerStep) {
        wheelZoomAcc_ -= kZoomWheelUnitsPerStep;
        [self zoomStepAt:anchor increase:YES];
    }
    while (wheelZoomAcc_ <= -kZoomWheelUnitsPerStep) {
        wheelZoomAcc_ += kZoomWheelUnitsPerStep;
        [self zoomStepAt:anchor increase:NO];
    }
    // Nil, so the event that zoomed does not also scroll the document.
    return nil;
}

// A trackpad pinch zooms around the gesture, the way a magnifying
// gesture is expected to (zoom guideline 1.6).
- (void)magnifyWithEvent:(NSEvent*)event {
    if (!content_) return;

    pinchAcc_ += [event magnification];
    const NSPoint anchor = [self convertPoint:[event locationInWindow]
                                     fromView:nil];
    while (pinchAcc_ >= kPinchStepMagnification) {
        pinchAcc_ -= kPinchStepMagnification;
        [self zoomStepAt:anchor increase:YES];
    }
    while (pinchAcc_ <= -kPinchStepMagnification) {
        pinchAcc_ += kPinchStepMagnification;
        [self zoomStepAt:anchor increase:NO];
    }
}

- (void)keyDown:(NSEvent*)event {
    if (!app_) {
        [super keyDown:event];
        return;
    }

    if (app_->IsStandaloneSvg() && !app_->Editing()) {
        const unsigned short key = [event keyCode];
        const NSEventModifierFlags flags =
            [event modifierFlags] & NSEventModifierFlagDeviceIndependentFlagsMask;
        if (key == 48) { // Tab
            if ((flags & NSEventModifierFlagShift) != 0)
                content_->SvgFocusPrevious();
            else
                content_->SvgFocusNext();
            [self setNeedsDisplay:YES];
            return;
        }
        if (key == 36 || key == 49) { // Enter or Space
            std::string id;
            if (content_->SvgActivateFocused(key == 36, &id) && !id.empty()) {
                content_->ActivateSvgFragment("#" + id);
                [self setNeedsDisplay:YES];
            }
            return;
        }
    }
    // selector, which doCommandBySelector: handles below. That is what
    // makes typing, Return, Tab, the arrows and the deletions work.
    // The shift-return soft break is the one key AppKit does not
    // distinguish on its own.
    if ([event keyCode] == 36) {
        const NSEventModifierFlags flags =
            [event modifierFlags] & NSEventModifierFlagDeviceIndependentFlagsMask;
        if ((flags & NSEventModifierFlagShift) != 0) {
            app_->InsertSoftBreak();
            [self caretMoved];
            return;
        }
    }

    // Esc ends a text-drag attempt without changing anything
    // (drag and drop 7): the text, the selection and the history
    // stay as they were.
    if ([event keyCode] == 53 &&
        (content_->textDragArmed() || content_->textDragActive())) {
        content_->CancelTextDrag();
        [self setNeedsDisplay:YES];
        return;
    }

    // The Windows clipboard alias keys, for keyboards that carry them:
    // Ctrl+Insert copies, Shift+Insert pastes, Shift+Delete cuts and
    // Ctrl+Y redoes. Each reaches the same command its Cmd shortcut
    // reaches (spec: the required standard shortcuts).
    const NSEventModifierFlags aliasFlags =
        [event modifierFlags] & NSEventModifierFlagDeviceIndependentFlagsMask;
    const bool aliasCtrl = (aliasFlags & NSEventModifierFlagControl) != 0;
    const bool aliasCmd = (aliasFlags & NSEventModifierFlagCommand) != 0;
    const bool aliasShift = (aliasFlags & NSEventModifierFlagShift) != 0;
    if (!aliasCmd) {
        const unsigned short key = [event keyCode];
        if (aliasCtrl && !aliasShift && key == 114) {  // Ctrl+Insert
            app_->CopyToClipboard();
            return;
        }
        if (!aliasCtrl && aliasShift && key == 114) {  // Shift+Insert
            app_->PasteFromClipboard();
            [self documentEdited];
            return;
        }
        if (!aliasCtrl && aliasShift && key == 117) {  // Shift+Delete
            app_->CutToClipboard();
            [self setNeedsDisplay:YES];
            return;
        }
        if (aliasCtrl && !aliasShift && key == 16) {   // Ctrl+Y
            app_->Redo();
            [self documentEdited];
            return;
        }
    }

    [self interpretKeyEvents:@[event]];
}

- (void)insertText:(NSString*)text {
    if (!app_) {
        [super insertText:text];
        return;
    }
    // Read mode takes no text, and a keystroke there is not a query
    // either: the character is dropped here so nothing downstream can
    // read it as one.
    if (!app_->Editing()) return;
    const char* utf8 = [text UTF8String];
    if (utf8) {
        app_->InsertText(std::string(utf8));
    }
    [self documentEdited];
}

// The input method's commit, the one that carries a replacement range.
// The committed string replaces the marked text in the buffer; the
// shared controller turns that into exactly one undo entry.
- (void)insertText:(id)string replacementRange:(NSRange)replacementRange {
    (void)replacementRange;
    NSString* plain = [string isKindOfClass:[NSAttributedString class]]
        ? [string string]
        : string;
    if (!app_ || plain == nil) return;
    if (!app_->Editing()) return;
    const char* utf8 = [plain UTF8String];
    if (utf8) {
        app_->InsertText(std::string(utf8));
        [self documentEdited];
    }
}

// The input method asks whether a composition is being written. The
// marked text lives in the buffer, so the painter draws it like any
// other text and the history stays untouched until the confirmation
// (text editing spec, "Almindeligt tekstinput").
- (BOOL)hasMarkedText {
    return app_ && app_->HasMarkedText();
}

- (NSRange)markedRange {
    if (!app_ || !app_->HasMarkedText()) {
        return NSMakeRange(NSNotFound, 0);
    }
    uint32_t location = 0;
    uint32_t length = 0;
    app_->MarkedRangeUtf16(&location, &length);
    return NSMakeRange(location, length);
}

- (NSRange)selectedRange {
    if (!app_) return NSMakeRange(NSNotFound, 0);
    uint32_t location = 0;
    uint32_t length = 0;
    app_->SelectionRangeUtf16(&location, &length);
    return NSMakeRange(location, length);
}

- (void)setMarkedText:(id)string
        selectedRange:(NSRange)selectedRange
     replacementRange:(NSRange)replacementRange {
    (void)selectedRange;
    (void)replacementRange;
    NSString* plain = [string isKindOfClass:[NSAttributedString class]]
        ? [string string]
        : string;
    if (!app_ || plain == nil) return;
    const char* utf8 = [plain UTF8String];
    if (utf8) {
        app_->SetMarkedText(std::string(utf8));
        [self documentEdited];
    }
}

- (void)unmarkText {
    if (!app_) return;
    app_->UnmarkText();
    [self documentEdited];
}

- (NSArray*)validAttributesForMarkedText {
    return @[];
}

- (NSAttributedString*)attributedSubstringForProposedRange:(NSRange)range
    actualRange:(NSRangePointer)actualRange {
    (void)range;
    if (actualRange) *actualRange = NSMakeRange(NSNotFound, 0);
    return nil;
}

- (NSUInteger)characterIndexForPoint:(NSPoint)point {
    (void)point;
    return NSNotFound;
}

- (NSRect)firstRectForCharacterRange:(NSRange)range
    actualRange:(NSRangePointer)actualRange {
    (void)range;
    if (actualRange) *actualRange = NSMakeRange(NSNotFound, 0);
    // No rectangle: AppKit places the candidate window itself.
    return NSZeroRect;
}

// The accessibility layer (table spec 47). The document tells a screen
// reader where its tables, their rows, headers and cells sit, from the
// same geometry the painter and the hit test use.
- (BOOL)isAccessibilityElement {
    return YES;
}

- (NSString*)accessibilityRole {
    return NSAccessibilityTextAreaRole;
}

- (NSString*)accessibilityLabel {
    return @"Document";
}

- (NSRect)axFrameForRect:(const platform::Rect*)rect {
    NSRect inView = NSMakeRect(rect->x, rect->y, rect->width, rect->height);
    NSRect inWindow = [self convertRect:inView toView:nil];
    return [self.window convertRectToScreen:inWindow];
}

- (NSArray*)accessibilityChildren {
    NSMutableArray* children = [NSMutableArray array];
    if (!content_) return children;
    const std::vector<platform::ContentView::AxTable> tables =
        content_->AccessibilityTables();
    for (const platform::ContentView::AxTable& table : tables) {
        const platform::Rect tableRect{table.x, table.y, table.width, table.height};
        NSAccessibilityElement* tableElement =
            [NSAccessibilityElement accessibilityElementWithRole:
                                        NSAccessibilityTableRole
                                                       frame:[self axFrameForRect:&tableRect]
                                                       label:@"Table"
                                                      parent:self];
        NSMutableArray* rows = [NSMutableArray array];
        size_t i = 0;
        while (i < table.cells.size()) {
            const int rowIndex = table.cells[i].row;
            NSMutableArray* rowCells = [NSMutableArray array];
            const platform::ContentView::AxCell& first = table.cells[i];
            float minX = first.x, minY = first.y;
            float maxX = first.x + first.width;
            float maxY = first.y + first.height;
            while (i < table.cells.size() && table.cells[i].row == rowIndex) {
                const platform::ContentView::AxCell& cell = table.cells[i];
                if (cell.x < minX) minX = cell.x;
                if (cell.y < minY) minY = cell.y;
                if (cell.x + cell.width > maxX) maxX = cell.x + cell.width;
                if (cell.y + cell.height > maxY) maxY = cell.y + cell.height;
                const platform::Rect cellRect{cell.x, cell.y, cell.width, cell.height};
                NSAccessibilityElement* cellElement =
                    [NSAccessibilityElement accessibilityElementWithRole:
                                                NSAccessibilityStaticTextRole
                                                               frame:[self axFrameForRect:&cellRect]
                                                               label:[NSString
                                                                   stringWithUTF8String:
                                                                       cell.text.c_str()]
                                                              parent:self];
                [cellElement setAccessibilityRowIndexRange:
                    NSMakeRange(static_cast<NSUInteger>(cell.row), 1)];
                [cellElement setAccessibilityColumnIndexRange:
                    NSMakeRange(static_cast<NSUInteger>(cell.column), 1)];
                [cellElement setAccessibilitySelected:cell.caretCell];
                [rowCells addObject:cellElement];
                ++i;
            }
            const platform::Rect rowRect{minX, minY, maxX - minX, maxY - minY};
            NSAccessibilityElement* rowElement =
                [NSAccessibilityElement accessibilityElementWithRole:
                                            NSAccessibilityRowRole
                                                           frame:[self axFrameForRect:&rowRect]
                                                           label:(rowIndex == 0
                                                               ? @"Header row"
                                                               : @"Row")
                                                          parent:self];
            [rowElement setAccessibilityRowIndexRange:
                NSMakeRange(static_cast<NSUInteger>(rowIndex), 1)];
            [rowElement setAccessibilityChildren:rowCells];
            [rows addObject:rowElement];
        }
        [tableElement setAccessibilityChildren:rows];
        [children addObject:tableElement];
    }
    return children;
}

- (void)doCommandBySelector:(SEL)selector {
    if (!app_) {
        [super doCommandBySelector:selector];
        return;
    }

    if (selector == @selector(insertNewline:)) {
        app_->InsertParagraphBreak();
        [self documentEdited];
        return;
    }

    if (selector == @selector(insertTab:)) {
        // Tab is structural inside a table, and the column the vertical
        // moves aim for starts fresh after the caret changed.
        app_->HandleTab(false);
        [self documentEdited];
        return;
    }

    if (selector == @selector(insertBacktab:)) {
        app_->HandleTab(true);
        [self documentEdited];
        return;
    }

    if (selector == @selector(deleteBackward:)) {
        app_->DeleteBackward();
        [self documentEdited];
        return;
    }

    if (selector == @selector(deleteForward:)) {
        app_->DeleteForward();
        [self documentEdited];
        return;
    }

    // The word deletions use the shared word boundaries, the same ones
    // the double click and the word moves use. Command-backspace is the
    // line variant of it.
    if (selector == @selector(deleteWordBackward:) ||
        selector == @selector(deleteToBeginningOfLine:)) {
        app_->DeleteWordBackward();
        [self documentEdited];
        return;
    }

    if (selector == @selector(deleteWordForward:)) {
        app_->DeleteWordForward();
        [self documentEdited];
        return;
    }

    // The arrows: one grapheme per press, one word with the option key.
    if (selector == @selector(moveLeft:)) {
        [self moveHorizontal:YES word:NO extend:NO];
        return;
    }
    if (selector == @selector(moveRight:)) {
        [self moveHorizontal:NO word:NO extend:NO];
        return;
    }
    if (selector == @selector(moveLeftAndModifySelection:)) {
        [self moveHorizontal:YES word:NO extend:YES];
        return;
    }
    if (selector == @selector(moveRightAndModifySelection:)) {
        [self moveHorizontal:NO word:NO extend:YES];
        return;
    }
    if (selector == @selector(moveWordLeft:)) {
        [self moveHorizontal:YES word:YES extend:NO];
        return;
    }
    if (selector == @selector(moveWordRight:)) {
        [self moveHorizontal:NO word:YES extend:NO];
        return;
    }
    if (selector == @selector(moveWordLeftAndModifySelection:)) {
        [self moveHorizontal:YES word:YES extend:YES];
        return;
    }
    if (selector == @selector(moveWordRightAndModifySelection:)) {
        [self moveHorizontal:NO word:YES extend:YES];
        return;
    }

    // Up and down keep the column, and the page keys move by most of a
    // windowful.
    if (selector == @selector(moveUp:)) {
        [self moveVertical:YES extend:NO];
        return;
    }
    if (selector == @selector(moveDown:)) {
        [self moveVertical:NO extend:NO];
        return;
    }
    if (selector == @selector(moveUpAndModifySelection:)) {
        [self moveVertical:YES extend:YES];
        return;
    }
    if (selector == @selector(moveDownAndModifySelection:)) {
        [self moveVertical:NO extend:YES];
        return;
    }
    if (selector == @selector(scrollPageUp:)) {
        [self moveVerticalPage:YES extend:NO];
        return;
    }
    if (selector == @selector(scrollPageDown:)) {
        [self moveVerticalPage:NO extend:NO];
        return;
    }
    // Shift+Page selects the page it moves by (spec AC-02).
    if (selector == @selector(pageUpAndModifySelection:)) {
        [self moveVerticalPage:YES extend:YES];
        return;
    }
    if (selector == @selector(pageDownAndModifySelection:)) {
        [self moveVerticalPage:NO extend:YES];
        return;
    }

    // Home and End move inside the visual line; the command variants
    // reach the edges of the document.
    if (selector == @selector(moveToBeginningOfLine:)) {
        [self moveToLineEdge:YES extend:NO];
        return;
    }
    if (selector == @selector(moveToEndOfLine:)) {
        [self moveToLineEdge:NO extend:NO];
        return;
    }
    if (selector == @selector(moveToBeginningOfLineAndModifySelection:)) {
        [self moveToLineEdge:YES extend:YES];
        return;
    }
    if (selector == @selector(moveToEndOfLineAndModifySelection:)) {
        [self moveToLineEdge:NO extend:YES];
        return;
    }
    // The line-edge selectors carry Command+Left/Right and the Home and
    // End keys; the modify variants select (spec S7).
    if (selector == @selector(moveToLeftEndOfLine:)) {
        [self moveToLineEdge:YES extend:NO];
        return;
    }
    if (selector == @selector(moveToRightEndOfLine:)) {
        [self moveToLineEdge:NO extend:NO];
        return;
    }
    if (selector == @selector(moveToLeftEndOfLineAndModifySelection:)) {
        [self moveToLineEdge:YES extend:YES];
        return;
    }
    if (selector == @selector(moveToRightEndOfLineAndModifySelection:)) {
        [self moveToLineEdge:NO extend:YES];
        return;
    }
    if (selector == @selector(moveToBeginningOfDocument:) ||
        selector == @selector(scrollToBeginningOfDocument:)) {
        [self moveToDocumentEdge:YES extend:NO];
        return;
    }
    if (selector == @selector(moveToEndOfDocument:) ||
        selector == @selector(scrollToEndOfDocument:)) {
        [self moveToDocumentEdge:NO extend:NO];
        return;
    }
    if (selector == @selector(moveToBeginningOfDocumentAndModifySelection:)) {
        [self moveToDocumentEdge:YES extend:YES];
        return;
    }
    if (selector == @selector(moveToEndOfDocumentAndModifySelection:)) {
        [self moveToDocumentEdge:NO extend:YES];
        return;
    }

    [super doCommandBySelector:selector];
}

// Moves the caret one grapheme or one word to the left or right.
- (void)moveHorizontal:(bool)left word:(bool)word extend:(bool)extend {
    if (!app_ || !content_) return;
    desiredX_ = -1.0f;

    const Selection& selection = app_->selection();
    // One step from the active end, and then the shared rule says whether the
    // arrow takes it: with the shift key it does, even when a selection is
    // already there, so two presses select two letters. A plain arrow ends
    // the selection at the edge it moves from instead.
    const uint32_t from = selection.active.offset;
    const uint32_t stepped =
        word ? (left ? content_->StepWord(from, true)
                     : content_->StepWord(from, false))
             : (left ? content_->StepGrapheme(from, true)
                     : content_->StepGrapheme(from, false));
    const uint32_t target =
        HorizontalTarget(selection, left, extend, stepped);
    [self setCaret:target extend:extend];
    [self caretMoved];
}

// Moves the caret to the line above or below.
- (void)moveVertical:(bool)up extend:(bool)extend {
    // A vertical move without the shift key collapses a selection to
    // the edge it moves from: Up to the start, Down to the end, without
    // stepping to another line first, the Windows rule. The remembered
    // column is kept, exactly as the Windows build keeps it.
    if (app_ && !extend && !app_->selection().Empty()) {
        const Selection& selection = app_->selection();
        [self setCaret:(up ? selection.Start() : selection.End()) extend:NO];
        [self caretMoved];
        return;
    }
    // Inside a table cell Up and Down walk rows and keep the
    // column (spec AC-10): the logical move comes first and the
    // visual line move is the fallback, the order the Windows
    // build uses.
    if (app_ && content_ && app_->selection().Empty()) {
        uint32_t target = 0;
        if (app_->MoveTableRow(up, &target)) {
            desiredX_ = -1.0f;
            [self setCaret:target extend:extend];
            [self caretMoved];
            return;
        }
    }
    [self moveVerticallyBy:0.0f up:up extend:extend];
}

// Moves the caret by most of a windowful, which the page keys do.
- (void)moveVerticalPage:(bool)up extend:(bool)extend {
    if (!content_) return;
    [self moveVerticallyBy:content_->viewHeight() * 0.9f
                        up:up
                    extend:extend];
}

- (void)moveVerticallyBy:(float)distance up:(bool)up extend:(bool)extend {
    if (!app_ || !content_) return;

    const Selection& selection = app_->selection();
    const uint32_t caret = selection.active.offset;

    float x = 0.0f;
    float y = 0.0f;
    float width = 0.0f;
    float height = 0.0f;
    if (!content_->OffsetToRect(caret, &x, &y, &width, &height)) return;

    // The column the moves aim for, kept across the run until a fresh
    // click or a horizontal move drops it, so a short line does not
    // pull the caret left on the way down.
    if (desiredX_ < 0.0f) desiredX_ = x;

    const float step = distance > 0.0f
        ? distance
        : (height > 0.0f ? height : 16.0f);

    uint32_t target = UINT32_MAX;
    if (distance <= 0.0f) {
        // One line up or down, asked of the layout itself. The lines are
        // taken in the order the page draws them, so a block's gap, an
        // empty line and the end of the document all step the way the
        // eye reads them. A point probe could not do this: one step from
        // the last line of a block falls in the space below the block,
        // and the hit test answers with the same line.
        if (!content_->VerticalNeighbour(caret, desiredX_, up ? -1 : 1,
                                         &target)) {
            return;
        }
    } else {
        // A page is a distance, not a line. The target is the shared page
        // decision the Windows shell asks of the cache it holds, so the
        // two ports cannot probe for it differently and a page that
        // reaches past the last block runs through the nearest drawn line
        // on both.
        target = content_->PageTarget(caret, &desiredX_, step, up);
        if (target == caret) return;
    }

    [self setCaret:target extend:extend];
    [self caretMoved];
}

// Home and End: the edges of the visual line. A collapsed move with
// a selection goes to the first (Home) or the last (End) line of the
// selection, not to the active edge, the way the Windows build does
// it.
- (void)moveToLineEdge:(bool)start extend:(bool)extend {
    if (!app_ || !content_) return;
    desiredX_ = -1.0f;

    const Selection& selection = app_->selection();
    uint32_t from = selection.active.offset;
    if (!extend && !selection.Empty()) {
        from = start ? selection.Start() : selection.End();
    }

    const uint32_t target = content_->LineBoundary(from, !start);
    [self setCaret:target extend:extend];
    [self caretMoved];
}

// Command-up and command-down: the edges of the document.
- (void)moveToDocumentEdge:(bool)start extend:(bool)extend {
    if (!app_ || !content_) return;
    desiredX_ = -1.0f;

    // The shared edge decision, the same function the Windows Ctrl+Up and
    // Ctrl+Down ask of their cache, so the two ports cannot land the edge
    // key on different positions.
    const uint32_t target = content_->DocumentEdge(
        app_->selection().active.offset, start);
    [self setCaret:target extend:extend];
    content_->ScrollToOffset(target);
    [self caretMoved];
}

// Sets the caret, extending the selection when the shift key is down.
- (void)setCaret:(uint32_t)offset extend:(bool)extend {
    if (!app_) return;

    if (extend) {
        app_->SetSelection(app_->selection().anchor.offset, offset);
    } else {
        app_->SetCaret(offset);
    }
}

@end
