#pragma once

// The document renderer: the frame, the surface replay order and the
// queries an editor asks of one laid out document.
//
// It draws through the RenderTarget seam and measures through the
// TextEngine seam, so it names no platform graphics type. The layout is
// the shared one; the images and the SVG reader arrive through their own
// seams. The mac editor is its one user today, and the Windows shell
// keeps the Direct2D renderer until its own frame adopts this class. The
// file is free of platform headers; the mac theme aliases it reads are
// what keeps the Windows build out for now.

#include <cstdint>
#include <cstdlib>
#include <memory>
#include <utility>
#include <string>
#include <vector>

#include "dom.h"
#include "layout/document_layout.h"
#include "layoutcache.h"
#include "linegutter.h"
#include "platform/seams.h"
#include "imagerender.h"
#include "svgscene.h"
#include "searchreplace.h"
#include "svglink.h"
#include "svgtree.h"
#include "svginteraction.h"
#include "svgsmil.h"
#include "theme.h"
#include "mermaid/layout_cache.h"
#include "navigation.h"

namespace platform {

// A laid out piece of the document. The renderer produces a list of these
// when it lays the document out, and draws them when it paints.
struct LaidOutBlock {
    // The block this came from.
    const Node* node = nullptr;
    // The index of that node in the document, which the app's outline and
    // the caret's navigation read off the caret records.
    size_t nodeIndex = 0;
    // The y of the block's top, relative to the document.
    float y = 0.0f;
    // The height of the block.
    float height = 0.0f;
    // The x of the text column, relative to the document.
    float x = 0.0f;
    // The width of the text column.
    float width = 0.0f;
    // The lines of the block, for a text block.
    std::vector<TextLine> lines;
    // The kind of block, so the painter knows what to draw.
    BlockKind kind = BlockKind::Paragraph;
    // The heading level, for a heading.
    int level = 0;
    // The table rows, for a table.
    const Node* table = nullptr;
    // The walk's own record of the table: the column split, the row heights,
    // the filter buttons and the header band. Shared with the layout pass,
    // which owns it, so the block keeps its share alive.
    std::shared_ptr<layout::LaidTable> tableRecord;
    // The images of the block, drawn above its text.
    std::vector<std::string> images;
    // The height the images take above the text.
    float imagesHeight = 0.0f;
    // A JSON row that opens a container: the fold mark's hit area (in
    // document coordinates) and the path of the value it folds. A press
    // inside the rect asks the controller to toggle that path.
    bool jsonToggle = false;
    platform::Rect jsonToggleRect;
    std::string jsonPath;
    // The marker gutter the shared layout measured, widened past the
    // fixed listIndent*markerRatio+markerGutter formula when the
    // marker text itself (a two-digit ordinal like "10.") needs more
    // room. Zero means no marker, so TextX/TextWidth fall back to the
    // fixed formula.
    float markerWidth = 0.0f;
    // The map from the rendered text of the block to the source.
    //
    // One entry per byte of the drawn text: the source byte the
    // character at that position starts at, in visToSrc, and the source
    // byte just past it, in visToSrcEnd. A trailing entry holds the end
    // of the last character. The Markdown markers between the inline
    // children are the gaps the map does not cover, which is what keeps
    // the caret out of them.
    std::vector<uint32_t> visToSrc;
    std::vector<uint32_t> visToSrcEnd;
    // The table cells, laid out: the lines and the row heights, so the
    // painter draws exactly what the layout measured.
    struct TableCellLayout {
        std::vector<TextLine> lines;
        ColumnAlign align = ColumnAlign::Default;
        // The cell's own rendered-to-source map, the same shape the
        // block carries, and the byte range the cell owns. A click in a
        // cell never normalizes into a different cell.
        std::vector<uint32_t> visToSrc;
        std::vector<uint32_t> visToSrcEnd;
        uint32_t srcCellStart = 0;
        uint32_t srcCellEnd = 0;
    };
    struct TableLayout {
        float colW = 0.0f;
        size_t columnCount = 0;
        // The per column split the walk measured, a column wide
        // enough to carry its longest word. Empty falls back to the
        // equal split, the single value above.
        std::vector<float> colWs;
        std::vector<float> colXs;
        std::vector<float> rowHeights;
        std::vector<std::vector<TableCellLayout>> rows;
    };
    TableLayout tableLayout;
};

// The document renderer.
class DocumentRenderer {
public:
    // The place of a source offset in the layout, in points. The return
    // value is false when the offset is not in the layout.
    bool YForOffset(uint32_t offset, float& y) const;

    DocumentRenderer();
    ~DocumentRenderer();

    // Sets the engine and the target the renderer draws with.
    void SetTextEngine(TextEngine* engine) { engine_ = engine; }
    void SetRenderTarget(RenderTarget* target) { target_ = target; }

    // Sets the text engine the mermaid diagrams are measured with.
    //
    // The renderer takes the engine over. The text engine keeps only
    // its last measurement, and the hit tester needs the one the layout
    // pass made, so the diagrams cannot use the document engine.
    void SetDiagramTextEngine(std::unique_ptr<TextEngine> engine) {
        diagramEngine_ = std::move(engine);
    }

    // Sets the zoom of the document.
    //
    // The metrics are resolved again, so the text, the spacing and the
    // diagrams all follow the zoom, the way they do on Windows.
    void SetZoom(float zoom) {
        zoom_ = zoom;
        metrics_ = ComputeMetrics();
        ++themeEpoch_;
        // The diagrams are measured at the new zoom from now on. The
        // cache is keyed by source and zoom, so this is hygiene.
        mermaid_layout_cache_.Clear();
    }

    // The zoom the layout is at.
    float zoom() const { return zoom_; }

    // The code role's size, in DIPs, as the shell holds it.
    //
    // The source view draws the raw buffer in the code role, and the shell
    // is the one that built that role: its size already carries the theme,
    // the points-to-DIPs factor and the zoom the shell applies. The frame
    // must not derive the number a second time, because two shells that
    // resolve it differently (a different zoom at capture time, a DPI
    // factor, a theme chosen at a different moment) then draw the same
    // buffer at two pitches. The caller hands the number in; a shell that
    // hands nothing gets the frame's own base metrics, which is the rule
    // the mac view has always used.
    void SetCodeRoleSize(float dip) {
        codeRoleSizeDip_ = dip;
        ++themeEpoch_;
    }

    // Turns the word wrap on or off.
    //
    // With the wrap off the text is laid out on one very wide line and
    // the user scrolls to its end, the same way the Windows renderer
    // does it.
    void SetWrap(bool wrap) {
        wrap_ = wrap;
        ++themeEpoch_;
    }

    // Whether the text is wrapped.
    bool Wrap() const { return wrap_; }

    // When true (the default) the side padding slides down to a narrow
    // pane minimum below 640 points, the mac rule. A shell that keeps
    // the theme padding at every width turns it off; the Windows shell
    // does, because its column is capped and centred there instead.
    void SetNarrowPadSlide(bool on) { narrowPadSlide_ = on; }

    // True when the shell only scrolled: the last layout may be handed
    // back while every input that shaped it is unchanged. Any other
    // repaint lays out afresh, so an edit or a resize can never see a
    // stale layout.
    void SetLayoutReuse(bool on) { layoutReuse_ = on; }

    // Sets the width of the text column.
    //
    // The modes are the ones the settings keep: 0 is the standard
    // width, 3 is the full window width. A capped mode centres its
    // column in the view, the Windows reading measure.
    void SetContentWidthMode(int mode);

    // Says whether the document is a standalone SVG file, which is
    // drawn as a picture.
    void SetStandaloneSvg(bool value) { standaloneSvg_ = value; }

    void SetSvgDocumentSource(const std::string& xml) {
        // The draw pass calls this every frame. Parsing again would clear
        // the active filter set, the hit rects and the focus list, so a
        // click on a filter button would be forgotten at the next paint
        // and only one button could ever be on. A source that has not
        // changed keeps its interaction state.
        if (!svgSourceGate_.NeedsParse(xml)) return;
        svgTimeline_.Parse(xml);
        svgAnimationSourceActive_ =
            xml.find("<animate") != std::string::npos ||
            xml.find("<set") != std::string::npos;
        svgAnimationDriver_.SetActive(
            svgAnimationSourceActive_);
        if (!svgAnimationDriver_.Active()) svgAnimationTime_ = 0.0;

        svgInteraction_.ClearFocusables();
        svg::SvgTree tree;
        if (tree.Parse(xml)) {
            tree.RegisterHitShapes(svgInteraction_);
            std::size_t index = 0;
            for (const svg::SvgElement& element : tree.Elements()) {
                const bool isAnchor = element.tag == "a";
                const std::string& tabindex = element.Attribute("tabindex");
                int tab = 0;
                bool hasTab = false;
                if (!tabindex.empty()) {
                    char* end = nullptr;
                    const long parsed = std::strtol(tabindex.c_str(), &end, 10);
                    if (end != tabindex.c_str()) { tab = static_cast<int>(parsed); hasTab = true; }
                }
                if (!element.id.empty() && (isAnchor || hasTab)) {
                    std::string title;
                    std::string description;
                    for (const svg::SvgElement& child : tree.Elements()) {
                        if (child.parent == index && child.tag == "title") title = child.text;
                        if (child.parent == index && child.tag == "desc") description = child.text;
                    }
                    svgInteraction_.AddFocusable(element.id, tab, index,
                                                 title, description, isAnchor);
                }
                ++index;
            }
        }
    }

    void TickSvgAnimation(double seconds) {
        double time = 0.0;
        if (svgAnimationDriver_.Tick(seconds, &time)) {
            svgAnimationTime_ = time;
        }
    }

    void ResetSvgView() {
        svgInteraction_.ResetVisibility();
        svgSourceGate_.Invalidate();  // next draw parses again: filters start cleared
        svgAnimationTime_ = 0.0;
        svgAnimationDriver_.SetActive(false);
    }

    std::string SvgFocusNext() { return svgInteraction_.FocusNext(); }
    std::string SvgFocusPrevious() { return svgInteraction_.FocusPrevious(); }
    bool SvgActivateFocused(bool enter, std::string* id) {
        return svgInteraction_.ActivateFocused(enter, id);
    }

    void ActivateSvgElement(const std::string& id) {
        if (sourceMode_ || id.empty()) return;
        svgTimeline_.OnClick(id, svgInteraction_);
        svgInteraction_.RecompactStoryCards(8.0f);
    }

    void ActivateSvgFragment(const std::string& href) {
        if (sourceMode_ || href.empty() || href.front() != '#') return;
        const std::string id = href.substr(1);
        svgInteraction_.SetTarget(id);
        svgTimeline_.OnClick(id, svgInteraction_);
        svgInteraction_.RecompactStoryCards(8.0f);
    }

    // The source text the caret normalization reads. The renderer keeps
    // the pointer, the way the shared LayoutCache does, and the App
    // owns the string.
    void SetSourceText(const std::string* text) {
        sourceText_ = text;
        caretCache_.SetSourceText(text);
    }

    // The image service the renderer asks for pictures and sizes.
    void SetImageSource(ImageSource* images) {
        images_ = images ? images : &NoImageSource();
    }

    // The directory holding the open .md file; see ImageSource::SetBaseDir.
    void SetImageBaseDir(const std::string& dir) {
        images_->SetBaseDir(dir);
    }

    // The platform's SVG rasterizer; see platform::SvgRaster. A renderer
    // that is given none draws an SVG fence as a code specimen.
    void SetSvgRaster(SvgRaster* raster) { svgRaster_ = raster; }

    // Draw the raw source text instead of the document: the source
    // view the find guide's view-modes clause needs (guide 4).
    // Every byte is on screen in this mode, so the caret, the
    // selection and the find scope all work on the raw buffer.
    void SetSourceMode(bool on) {
        sourceMode_ = on;
        svgInteraction_.SetMode(on ? svg::SvgMode::Edit : svg::SvgMode::View);
        svgAnimationDriver_.SetActive(on ? false : svgAnimationSourceActive_);
        if (on) {
            svgAnimationTime_ = 0.0;
            svgInteraction_.ResetVisibility();
            svgSourceGate_.Invalidate();
        }
        caretCache_.SetSyntaxRevealed(on);
        ++themeEpoch_;
    }
    bool inSourceMode() const { return sourceMode_; }

    // Line numbers in the normal document view: one setting, off by
    // default, so a rendered document looks exactly as it does without
    // it. When it is on the shared gutter draws one number per source
    // line left of the text, with the column's width taken from the
    // buffer's largest line number. The source view ignores the switch
    // and always numbers its lines.
    void SetDocumentLineNumbers(bool on) {
        if (documentLineNumbers_ == on) return;
        documentLineNumbers_ = on;
        ++themeEpoch_;
    }
    bool documentLineNumbers() const { return documentLineNumbers_; }

    // The theme. The mac theme variant supplies macOS font names, the
    // shared one supplies the spacing.
    void SetTheme(const LayoutMetrics& metrics, const Palette& palette) {
        baseMetrics_ = metrics;
        metrics_ = ComputeMetrics();
        ++themeEpoch_;
        palette_ = palette;
        // The SVG scenes were read with the previous appearance, and a
        // light-dark() colour is baked in at read time. Dropping them is
        // the only way the branch follows the page.
        svgDocs_.clear();
    }

    // Lays the document out at the given width. Returns the total height.
    float Measure(const Document& doc, float widthDip);

    // The layout of a whole document for one printed page, at 100% and in
    // reading mode, across the width the page leaves for text. It runs the
    // one shared walk and leaves the frame's own layout alone (the display
    // list, the blocks, the content width and the needs-layout flag are not
    // touched), so printing never changes what the window shows.
    std::shared_ptr<const layout::DocumentLayout> PrintLayout(
        const Document& doc, float contentWidthSeam);

    // Resolves one raster/SVG image for the print band player. SVG scenes
    // stay renderer-owned; raster images come from the frame image cache.
    BitmapHandle ResolvePrintImage(const display::Image& item);

    // Draws the laid out document.
    // `scrollOffset` is the vertical scroll in points and
    // `scrollOffsetX` the horizontal one. The mac view scrolls its own
    // surface, so it passes zero for both; the Windows shell draws the
    // page itself and passes the offsets its scroll bars report, which
    // is what keeps a picture wider than the column reachable. A
    // horizontal offset shifts every coordinate the frame paints by the
    // same amount, so nothing else in the frame has to know about it.
    void Render(const Document& doc, float scrollOffset,
                float scrollOffsetX = 0.0f);

    // The link under a point in the view's own space, which is the space
    // the last frame painted in (block position minus the scroll). Nil
    // href is allowed when the caller only needs the hit.
    bool SvgLinkInView(float viewX, float viewY, std::string* href) const;

    // The selection wash. It joins the block washes: above an opaque
    // card and under the glyphs, because a code block's background is
    // painted over anything drawn before the frame.
    void SetSelection(uint32_t from, uint32_t to, Color colour);

    // The text caret, in document points: its document position (before the
    // frame's scroll translation) and its height. The frame paints it above
    // everything it drew, which is what makes it visible over the Direct2D
    // surface Windows paints the page into. A view that draws the caret
    // itself leaves this off.
    void SetCaretRect(bool visible, float x, float y, float height);

    // The column whose filter button holds this document point, from the
    // buttons of the layout the last render built.
    bool TableFilterAt(float docX, float docY, size_t* column) const {
        return layout::FilterButtonAt(tableFilterButtons_, docX, docY, column);
    }

    // The JSON row whose fold mark holds this document point, and the
    // path of the value it folds. False when the point is not on one.
    bool JsonToggleAt(float docX, float docY, std::string* path) const;

    // The laid out blocks, which the content view uses for hit testing.
    const std::vector<LaidOutBlock>& blocks() const { return blocks_; }

    // The line numbers the last layout drew, one per source line the
    // viewer shows. The QA walk logs it so a walk that lost the column
    // fails on a count instead of passing as a quiet frame.
    uint32_t LineNumbersDrawn() const { return lineNumbersDrawn_; }

    // The document offset at a point, in document coordinates.
    //
    // The point must be on drawn text: a click in the left margin of
    // the text column has no caret and the return value is UINT32_MAX,
    // so the caller keeps the Word-like line selection.
    uint32_t HitTestPoint(float x, float y) const;

    // The caret position on the line delta lines above (negative) or
    // below (positive) the line the offset sits on, at the column
    // nearest desiredX. The lines are taken in the order they are drawn,
    // so a block's gap, an empty line and the end of the document all
    // step the way the eye reads them. False when there is no such line.
    bool VerticalNeighbour(uint32_t offset, float desiredX, int delta,
                           uint32_t* outOffset) const;

    // Where a page key lands: the drawn line nearest the point one page
    // away from the caret, in the direction the key moves. Shared with the
    // Windows shell, which asks the same function of the cache it holds, so
    // a page that reaches past the last block lands on its last line on
    // both ports.
    uint32_t PageKeyTarget(uint32_t offset, float* desiredX, float distance,
                           bool up) const;

    // The first or the last drawn line of the document, the target of the
    // edge key (Command+Up and Command+Down here). Shared with the Windows
    // shell, which asks the same function of the cache it holds.
    uint32_t DocumentEdge(uint32_t offset, bool start) const;

    // Where a point lands, as a source offset, under the caret rules
    // the two platforms share.
    //
    // The x decides the character, a point past the right end of a line
    // is that line's last insertion position (the paragraph-end rule),
    // a point between two blocks is the nearer line, and a point in a
    // table cell is a caret in that cell. The offset that comes back is
    // always a rendered position, never a Markdown marker. The return
    // value is false when the point is in the left margin of the text.
    bool PointToOffset(float x, float y, uint32_t* outOffset) const;

    // The nearest rendered position to a source offset: a caret never
    // sits inside a Markdown marker, and a cell owns its whole range.
    uint32_t NormalizeToRenderedCaret(uint32_t offset) const;

    // True when the source byte at the offset is drawn as text.
    bool OffsetIsRendered(uint32_t offset) const;

    // True when every byte of the range is drawn text.
    bool RangeIsRendered(uint32_t start, uint32_t length) const;

    // Tightens a range to the part of it that is drawn text. Returns
    // false when nothing in the range is rendered.
    bool ClipToRendered(uint32_t start, uint32_t length, uint32_t* outStart,
                        uint32_t* outEnd) const;

    // The source offset one grapheme cluster to the left or right. The
    // step goes through the rendered text, so a hidden marker is never
    // a caret position and the boundary of a block is a step of its
    // own.
    uint32_t StepGrapheme(uint32_t offset, bool left) const;

    // The source offset one word to the left or right, on the shared
    // word boundaries.
    uint32_t StepWord(uint32_t offset, bool left) const;

    // The first or the last source offset of the visual line the
    // offset is on.
    uint32_t LineBoundary(uint32_t offset, bool end) const;

    // The bottom of the last drawn line, in document coordinates.
    float TextBottom() const;

    // The rectangle a document offset occupies, in document coordinates.
    // Returns false when the offset is not in a text block.
    bool OffsetToRect(uint32_t offset, float* outX, float* outY,
                      float* outWidth, float* outHeight) const;

    // Which of two lines owns a position that sits at a soft wrap. The
    // position is the same source byte either way, so the caret is drawn
    // at the end of the upper line after a horizontal move and at the
    // start of the lower one after a vertical step. The step has to
    // start from the line the caret is drawn on, or it lands a line off.
    void SetWrappedCaretOnLowerLine(bool lower) {
        wrappedCaretOnLowerLine_ = lower;
        caretCache_.SetCaretOnLowerLine(lower);
    }

    // Marks the ranges the find bar matched.
    //
    // The matches are document byte offsets, the same unit the document
    // uses, so a zoom or a scroll cannot change which text is marked.
    // A null pointer clears the marks.
    // Paints the marked ranges behind the text.
    void PaintMarkerHighlights(float scrollOffset);

    // Paints the marker and search fills of a block whose own background
    // is painted after the global layer: a code card and a table row.
    // The fill goes over that background and under the block's text.
    void PaintBlockHighlights(const LaidOutBlock& block,
                              float scrollOffset) const;
    void PaintTableRowHighlights(const LaidOutBlock& block, std::size_t row,
                                 float rowTop, float rowHeight,
                                 float scrollOffset);

    // The shared wash pass over one region of the page: a block's own
    // lines, or one table cell's. `visToSrc` is the region's own rendered
    // to source map, the index space the shared pass is handed, and
    // topDoc is the region's text top in document coordinates, which the
    // scroll offset moves into the frame. The fills come from
    // layout::PaintMarkerHighlights and PaintMatchHighlights, the one
    // policy both ports run.
    void PaintWashesInRegion(const std::vector<TextLine>& lines,
                             const std::vector<uint32_t>& visToSrc, float x,
                             float topDoc, ColumnAlign align,
                             float innerWidth, uint32_t blockStart,
                             uint32_t blockEnd, float scrollOffset,
                             bool withMarkers, bool withSearch) const;

    // The text markers, the highlights the user marked. They are drawn
    // behind the text, like the search matches.
    void SetMarkers(const std::vector<TextMatch>* markers);

    // While editing, a blank line next to a list keeps a full line so
    // the caret has a place to sit. While reading it renders as a thin
    // strip, so the blank lines in the source do not open wide holes
    // around lists in the text.
    void SetEditing(bool on) {
        editing_ = on;
        ++themeEpoch_;
    }

    // The band a table keeps at the viewport's top edge. The view calls it
    // after the page, with the visible top in the page's coordinates: only
    // the scroll view knows where its edge is, and the renderer draws the
    // whole page.
    void DrawPinnedHeaders(RenderTarget* target, float visibleTop);

    // The height of the header band the last paint pinned at the viewport's
    // top edge, zero when nothing was pinned. The QA walk traces it, so a
    // capture run reports the band instead of only photographing it.
    float PinnedHeaderHeightForQA() const { return qaPinnedHeaderHeight_; }

    // What the last paint knew about the first table it met: where the
    // block sits, how tall it is, the header row's height, how many table
    // blocks the page has, and the mode. The QA walk traces this line, so a
    // band that does not appear can be read instead of guessed at.
    std::string PinnedProbeForQA() const;

    // The blocks the last paint walked, as kind:top:height, so a capture run
    // can tell a stale list from a page that really has two tables.
    std::string BlocksForQA() const;

    void SetSearchMatches(const std::vector<TextMatch>* matches,
                          int currentIndex);

    // The rectangles a range of offsets covers, in document coordinates.
    //
    // A range that spans several lines gets one rectangle per line, the
    // way a text selection is drawn. The rectangles are empty when the
    // range is not in a text block.
    std::vector<Rect> SelectionRects(uint32_t start, uint32_t end) const;

    // The source range of the line at the point.
    //
    // The x is ignored, so a click in the left margin finds the line it
    // is level with. Returns false when the point is not on a line.
    bool LineRangeAtPoint(float x, float y, uint32_t* outStart,
                          uint32_t* outEnd) const;

    // The content width, the width of the text column.
    float contentWidth() const { return contentWidth_; }

    // True when an image of the document is still on its way.
    //
    // A remote image is fetched in the background, so the first layout
    // cannot know its size. The content view lays the document out
    // again when this turns true, so the image gets the room it needs.
    bool NeedsLayout() const { return needsLayout_; }

    // The drawn content width at the current zoom: the capped column the
    // width mode allows, extended to the right edge of the widest picture
    // when one is wider than the column. It is the horizontal scroll
    // range, so it has to describe what Render paints.
    float ContentWidthDip(float viewportWidthDip) const;

    // Drops the parsed SVG scenes, so the next frame reads them again
    // (the appearance changed, or the file did).
    void ClearSvgCache() { svgDocs_.clear(); }

    // Clears the find highlights without touching the marker layer.
    void ClearSearchMatches() { SetSearchMatches(nullptr, -1); }

    // The link of a picture under a document point, the space before the
    // scroll. The areas were recorded by the last frame.
    bool SvgLinkAt(float docX, float docY, std::string* href) const;
    bool SvgHitAt(float docX, float docY, svg::SvgHit* hit) const;
    void SvgSetHovered(const std::string& id);
    void SvgSetActive(const std::string& id);
    const std::string& SvgHoveredId() const;

    // The raw source view: the whole buffer in one monospaced block, so
    // every byte is addressable by the caret and the find scope, with the
    // selection and the washes under the glyphs. MeasureSourceView lays it
    // out; RenderSourceView paints it and answers the height the app
    // scrolls. The string is borrowed, the way SetSourceText borrows it.
    float MeasureSourceView(const std::string& src, float widthDip);
    float RenderSourceView(const std::string& src, float widthDip,
                           float scrollOffsetY, float topOffsetDip = 0.0f,
                           float scrollOffsetX = 0.0f);

    // The layers above the replayed surface: the washes of the opaque
    // card and table row re-run, the selection and the code card's words,
    // and the diagrams and pictures, each at its own band.
    void PaintOverlays(float scrollOffset);

    // Draws the table layers that sit above the replayed stripe and
    // grid: the row washes, the code chips of the cells, and the cell
    // glyphs above them. The stripe is opaque, so every washed row runs
    // again; the chips and the glyphs re-run with them because the
    // replayed text sits under the chips it needs a background for.
    void PaintTableOverlays(const LaidOutBlock& block, float scrollOffset);

private:
    // The line the caret at a soft wrap is drawn on, see the setter.
    bool wrappedCaretOnLowerLine_ = false;

    // The blocks of the current pass, laid out by the shared walk.
    void AppendBlockFromLaid(const Document& doc,
                             const layout::LaidBlock& lb);

    // The image size seam of the shared layout: the parsed svg
    // pictures answer their natural size, the raster URLs answer the
    // cache, and an image still on its way is unknown so the pass
    // charges the placeholder and asks for a re-layout.
    layout::ImageSize ImageSizeForUrl(const Document& doc,
                                      const std::string& url);

    // The bitmap an Image item of the replayed list draws with. The
    // svg picture answers nothing, because the renderer paints it
    // itself from its own parsed document.
    BitmapHandle ImageHandleFor(const display::Image& item);

    // Lays the raw buffer out as one monospaced block whose
    // map to the source is the identity (find guide 4), inside the
    // line-number column every source view carries.
    void LayoutSourceBlocks(float x, float width, float* y);

    // The numbers of the source view's column, above its text.
    void PaintSourceLineNumbers(float scrollOffset);

    // One mark per source line the rendered document draws, read from
    // the display list's per line source spans. Called when the
    // line-number setting is on.
    void BuildDocumentLineMarks();

    // The numbers of the rendered document's column, when the setting
    // is on, painted left of the text.
    void PaintDocumentLineNumbers(float scrollOffset);

    // The mermaid layout of a block, with flowcharts laid out again
    // through the diagram text engine and cached by source and zoom,
    // the way the Windows renderer does it with DirectWrite.
    mermaid::MermaidRender MermaidRenderFor(const Node& node) const;
    std::shared_ptr<mermaid::LaidOutFlowchart> FlowRelaidFor(
        const Node& node) const;

    // The font of the mermaid painters: the unzoomed points form,
    // because the painters scale their text by the zoom themselves.
    FontSpec DiagramFontFor(const Node& node, float baseSize, bool bold,
                            bool italic, bool monospace) const;

    // The metrics of the current zoom and width mode, resolved the way
    // the Windows renderer resolves them.
    LayoutMetrics ComputeMetrics() const;

public:
    // The caret records the renderer answers from: one entry per drawn
    // block and per table cell, in the shared cache's shape and in
    // UTF-16, the index space the caret seam speaks. The accessibility
    // layer reads the cell entries, and the view reads nothing else.
    const std::vector<BlockLayout>& CaretBlocks() const {
        return caretCache_.Blocks();
    }

private:
    // Builds the caret records from the laid out blocks: one entry per
    // drawn block and per table cell, with its UTF-16 to source map.
    void BuildCaretCache();

    // The caret records of one block, appended while the layout pass is
    // still holding the block's lines and maps.
    void AppendCaretRecords(const LaidOutBlock& block);

public:
    // The caret records a shell fills itself, in the shared cache's shape
    // (BlockLayout, UTF-16 maps, src/caretrecords.h). The Windows
    // renderer builds its entries during its paint pass, from the same
    // walk, so it hands them in here instead of having the class rebuild
    // them; a shell that hands in nothing keeps the class's own build.
    // The set is replaced by the next Measure, so a shell that keeps its
    // own records sets them again after every layout.
    void SetCaretRecords(std::vector<BlockLayout> records);

    // The x of the first glyph of a block's lines.
    float TextX(const LaidOutBlock& block) const;

    // The y of the top of a block's text, relative to the document.
    float TextTop(const LaidOutBlock& block) const;

    // The width the text of a block wraps at.
    float TextWidth(const LaidOutBlock& block) const;

    // The rectangles a source range covers inside one region. A cell
    // draws its lines at the column alignment, so the caller passes
    // the alignment and the inner width and the rectangles land on
    // the drawn text (highlighting spec 8).
    // `trimBlanks` is for the marker washes: a mark covers the drawn
    // words, never the blank beside them. The selection and the inline
    // code surface pass false and keep their exact range.
    void AppendRangeRects(const std::vector<TextLine>& lines,
                          const std::vector<uint32_t>& visToSrc, float x,
                          float top, uint32_t start, uint32_t end,
                          std::vector<Rect>* rects,
                          ColumnAlign align = ColumnAlign::Default,
                          float innerWidth = 0.0f,
                          bool trimBlanks = false) const;

    // Paints the marks of the find bar under the text.
    void PaintSearchHighlights(float scrollOffset);

public:
    // The rectangles a range of offsets covers.
    std::vector<Rect> RectsForRange(uint32_t start, uint32_t end) const;

private:
    // The rectangles of a range inside one block.
    std::vector<Rect> RectsForRangeInBlock(const LaidOutBlock& block,
                                            uint32_t start, uint32_t end,
                                            bool trimBlanks = false) const;

    // The code role's size the source view lays out with, in DIPs: the
    // shell's number when it handed one in, else the frame's own base
    // metric at the current zoom.
    float CodeRoleSizeDip() const;

    // Whether the engine left a source break inside a run, which the seam's
    // wrap rule says a caller must break itself.
    bool SourceBreaksLeftUnsplit(const std::vector<TextLine>& lines) const;

    // The raw buffer's lines, broken at its own breaks and wrapped at the
    // column, every byte in exactly one piece.
    std::vector<TextLine> BreakSourceLines(const GlyphRun& run,
                                           float width) const;

    // Applies the CSS line box to measured lines: every line is
    // lineHeightEm times the em tall and the glyphs are centred in it
    // with half-leading, the rule both engines apply in BuildBlock.
    void ApplyLineSpacingForEm(std::vector<TextLine>* lines, float emDip,
                               float lineHeightEm) const;

    // The same rule for a caller that holds the role in points: the em is
    // the point size through the points-to-DIPs factor and the zoom.
    void ApplyLineSpacing(std::vector<TextLine>* lines, float ptSize,
                          float lineHeightEm) const;

    // The side padding for a pane width: the theme's own value, sliding
    // down to a narrow-window minimum as the pane narrows.
    float EffectivePadX(float widthDip) const;

    TextEngine* engine_ = nullptr;
    // The mermaid layouts measured at a zoom, keyed by fence source.
    // It is mutable because the layout pass caches what it measures.
    mutable mermaid::MermaidLayoutCache mermaid_layout_cache_;

    // The engine the mermaid diagrams are measured with. It belongs to
    // the renderer, which deletes it.
    std::unique_ptr<TextEngine> diagramEngine_;
    RenderTarget* target_ = nullptr;

    // The theme metrics as given, and the ones the renderer works with
    // (scaled by the zoom, with the width cap of the mode applied).
    LayoutMetrics baseMetrics_{};
    LayoutMetrics metrics_{};
    Palette palette_{};

    // Where each linked picture was drawn last frame, in view space.
    using SvgLinkArea = svg::LinkArea;
    std::vector<SvgLinkArea> svgLinkAreas_;

    // The selection the owning view set for this frame.
    bool hasSelection_ = false;
    uint32_t selFrom_ = 0;
    uint32_t selTo_ = 0;
    Color selColour_ = {};

    // The caret the frame paints last, in document points. Off by default:
    // a port that draws its own caret never turns it on.
    bool hasCaret_ = false;
    float caretX_ = 0.0f;
    float caretY_ = 0.0f;
    float caretHeight_ = 0.0f;

    // The blocks of the laid out document, which the content view uses
    // for hit testing, and the display list they were laid out into,
    // which the replay paints. The spans name the item range of each
    // block, in walk order: the list keeps no block tags, so Measure
    // assigns every item to its block once by merging the item stream
    // with the ordered block records.
    std::vector<LaidOutBlock> blocks_;
    // The caret's record of the same pass, in the shared cache's shape:
    // one entry per drawn block and per table cell, its UTF-16 to source
    // map, and the seam handle the caret's questions are asked of. The
    // records are filled by the append pass (or by a shell through
    // SetCaretRecords), and the cache installs them.
    std::vector<BlockLayout> caretRecords_;
    LayoutCache caretCache_;
    // The filter buttons of the last rendered shared layout, in document
    // coordinates.
    std::vector<platform::Rect> tableFilterButtons_;
    display::DisplayList displayList_;
    // The item range of each block, the shared merge's answer
    // (src/itemspans.h): first item index, one past the last.
    std::vector<std::pair<uint32_t, uint32_t>> blockItemSpans_;
    float contentWidth_ = 0.0f;
    // Right edge of the widest block drawn, in points. A standalone .svg is
    // drawn at its natural size and an image grows with the zoom, so either
    // can be wider than the column; the horizontal scroll range has to cover
    // it or the right-hand part of the picture is unreachable.
    float widestRight_ = 0.0f;
    // The x of the left edge of the text column, which centers the
    // column when it is narrower than the view.
    float originX_ = 0.0f;
    float totalHeight_ = 0.0f;
    // True when an image of the document is still being fetched.
    bool needsLayout_ = false;
    // Whether the text is wrapped.
    bool wrap_ = true;
    bool editing_ = true;
    // Set by every paint, read by the QA walk (PinnedHeaderHeightForQA and
    // PinnedProbeForQA).
    float qaPinnedHeaderHeight_ = 0.0f;
    int qaRenderCount_ = 0;
    float qaViewportTopSeen_ = -1.0f;
    float qaPinBlockY_ = -1.0f;
    float qaPinBlockHeight_ = 0.0f;
    float qaPinHeaderHeight_ = 0.0f;
    int qaPinTableBlocks_ = 0;
    // The width of the text column. Full pane by default, the mac rule;
    // a shell with the width setting turns the cap on per mode.
    int contentWidthMode_ = 3;
    // The image service, which holds and fetches the document's pictures.
    ImageSource* images_ = &NoImageSource();
    // The ranges the find bar matched, and the one that is current.
    std::vector<TextMatch> searchMatches_;
    std::vector<TextMatch> markers_;

    // The parsed SVG documents, one for each block that holds one. The
    // key is where the block sits *and* what it says: a standalone SVG
    // file is wrapped in a fence that starts at the same offset every
    // time, so offset alone let a second file show the first one's
    // drawing.
    struct SvgEntry {
        uint32_t srcOffset = 0;
        uint64_t rawHash = 0;
        std::unique_ptr<SvgScene> scene;
    };
    std::vector<SvgEntry> svgDocs_;

    // The SVG scene of a block, which is read the first time the block
    // is drawn.
    SvgScene* GetSvgDoc(const Node& node);
    // The page an SVG picture is painted on: the palette's ink, paper and
    // the card the picture sits in. The scene decides each colour from it
    // at draw time.
    svg::Appearance PictureAppearance() const;

    // The platform's SVG rasterizer. Null in a renderer that has none,
    // which draws an SVG fence as the code specimen it is.
    SvgRaster* svgRaster_ = nullptr;

    // Whether the document is a standalone SVG file.
    bool standaloneSvg_ = false;
    svg::SvgInteraction svgInteraction_;
    svg::SvgSmilTimeline svgTimeline_;
    svg::SvgSourceGate svgSourceGate_;
    svg::SvgAnimationDriver svgAnimationDriver_;
    double svgAnimationTime_ = 0.0;
    bool svgAnimationSourceActive_ = false;
    int searchCurrent_ = -1;
    // The zoom of the document.
    float zoom_ = 1.0f;
    // The code role's size as the owning shell holds it, in DIPs. Zero
    // means the shell handed none, and the base metric at the zoom
    // answers instead.
    float codeRoleSizeDip_ = 0.0f;
    // Whether the side padding slides below a narrow pane (the mac rule),
    // and the theme epoch, bumped when the metrics change, so a reused
    // layout can never outlive the numbers it was measured with.
    bool narrowPadSlide_ = true;
    int themeEpoch_ = 0;
    // The scroll the last frame painted at, so a picture link can be
    // answered from document coordinates.
    float lastScrollX_ = 0.0f;
    float lastScrollY_ = 0.0f;
    // The inputs a layout was measured from, for SetLayoutReuse. A key
    // that does not match rebuilds; only a scroll frame asks for reuse.
    bool layoutReuse_ = false;
    bool hasMeasureKey_ = false;
    const Document* measuredDoc_ = nullptr;
    uint64_t measuredFingerprint_ = 0;
    float measuredWidth_ = -1.0f;
    float measuredPadding_ = -1.0f;
    int measuredEpoch_ = -1;
    // The source text, which the caret normalization reads to skip the
    // markers that follow a link. The App owns the string.
    const std::string* sourceText_ = nullptr;
    // Whether the raw source text is what is drawn.
    bool sourceMode_ = false;
    // The line-number column of the source view, its metrics, and the
    // marks it draws: one per source line the view shows. Always on, so
    // the only thing that decides the column is the buffer's line count.
    linegutter::Metrics sourceGutter_;
    LayoutMetrics sourceGutterMetrics_{};
    std::vector<linegutter::Mark> sourceMarks_;
    // The line-number column of the normal document view when the
    // setting is on: the same metrics and marks the source view keeps,
    // measured from the buffer and painted left of the text column.
    bool documentLineNumbers_ = false;
    linegutter::Metrics documentGutter_;
    LayoutMetrics documentGutterMetrics_{};
    std::vector<linegutter::Mark> documentMarks_;
    // The numbers drawn by the last layout, the QA walk's count: the
    // source view's column, or the CSV and JSON tables' columns.
    uint32_t lineNumbersDrawn_ = 0;
};

}  // namespace platform
