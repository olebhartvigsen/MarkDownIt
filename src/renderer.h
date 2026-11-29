#pragma once
#include <memory>

#include <d2d1.h>
#include <d2d1_3.h>
#include <dwrite.h>
#include <map>
#include <cstdint>
#include <string>
#include <vector>
#include "dom.h"
#include "svglink.h"
#include "theme.h"
// windows.h reaches some translation units that include this header
// before it reaches them and turns DrawText into a DrawTextW macro,
// which would rip the text seam's virtual out of the shared layout
// classes; same removal render_target_win.h performs.
#ifdef DrawText
#undef DrawText
#endif
#include "layout/document_layout.h"
// The shared frame. It comes after the DrawText undef above, because it
// reads the seam, and before the rest of the layout headers for the same
// reason.
#include "document_renderer.h"
#include "windows/text_engine_win.h"
#include "layoutcache.h"
#include "svgdoc.h"
#include "caret.h"
#include "zoommodel.h"
#include "searchreplace.h"
#include "mermaid/layout_cache.h"

namespace platform {
// The Windows seam adapters the shared frame draws with; their headers
// stay out of this one, which is included before the seam-reading ones.
class WinSvgRaster;
class WinImageSource;
}  // namespace platform

class Renderer {
public:
    Renderer();
    ~Renderer();

    // Builds the roles the blocks are laid out in, on the renderer's own
    // text engine. The renderer owns that engine (layoutEngine_ below),
    // so the shell hands in no factory; the engine's factory serves the
    // SVG pictures too.
    bool Init();
    void Release();

    // Zoom model: default 100%, clamped to 25%..400%, step x1.25.
    // The constants and clamp live in zoommodel.h (namespace zoom)
    // so the model is unit-testable headless; the Renderer::k* names
    // below are aliases so callers keep a single spelling.
    //
    // Zoom is a GLOBAL view setting, not per-document state: it is
    // never reset when a document opens or closes, so every file shares
    // the factor within a session. AppWindow persists the factor in
    // AppSettings (HKCU registry) on every change and restores it in
    // OnCreate before the renderer is first initialized, so the last
    // zoom survives a restart as well.
    static constexpr float kMinZoom     = zoom::kMinZoom;
    static constexpr float kMaxZoom     = zoom::kMaxZoom;
    static constexpr float kDefaultZoom = zoom::kDefaultZoom;

    // Column width used when word wrap is off. Render then lays the text
    // out on one very wide line and lets the user scroll to its end.
    static constexpr float kNoWrapContentWidthDip = 10000.0f;
    // The height of a blank line while reading: the caret paragraph
    // next to a list keeps its line, but not a full empty row.
    static constexpr float kReadBlankLineStripDip = 4.0f;

    // Set a specific zoom factor. The value is clamped to
    // [kMinZoom, kMaxZoom] before it is stored.
    // Line height of the face per the engine's font metrics (ascent +
    // descent + line gap) at the spec's size, cached. This is the natural
    // font line height the cursor-blinking guide requires for the caret,
    // distinct from both the em size and the rendered line box (the app's
    // line spacing multiplier is deliberately excluded). The spec is a
    // seam question, not a platform format: the engine resolves the face.
    float LineHeightOf(const platform::FontSpec& font);
    void SetZoom(float z);
    float GetZoom() const { return zoom_; }
    float Zoom() const { return zoom_; }  // legacy alias for GetZoom
    void SetWrap(bool w);
    bool Wrap() const { return wrapEnabled_; }

    // Content width mode: 0=Standard(800), 1=960, 2=1600, 3=Full width.
    void SetContentWidthMode(int mode);
    int  ContentWidthMode() const { return contentWidthMode_; }

    // Width of the drawn content column in DIPs at the current zoom. This
    // is the horizontal scroll range, so it has to describe what Render
    // actually paints: the smaller of the capped column width and the
    // width the viewport leaves after padding, extended to the right edge
    // of the widest picture when one is wider than the column. The
    // uncapped width mode therefore reports the viewport width and never
    // scrolls sideways.
    float ContentWidthDip(float viewportWidthDip) const;

    // Column width at 100% zoom for the current width mode, which is the
    // denominator for fit width. Zero means the mode sets no column width,
    // so the content already fills the viewport and fit width does nothing.
    float BaseContentWidthDip() const;

    // True when the document on screen is a standalone .svg file, not
    // markdown. Only then is a ```svg fence drawn as a picture; inside a
    // .md file a ```svg fence is code the author wrote, so it stays code.
    void SetStandaloneSvg(bool v) {
        standaloneSvg_ = v;
        frame_.SetStandaloneSvg(v);
    }
    bool StandaloneSvg() const { return standaloneSvg_; }

    void SetLayoutCache(LayoutCache* cache) { cache_ = cache; }

    // Batch 5.3 test seam: replaces the DirectWrite engine the shared
    // walk and the selection rect twin measure through, the injection
    // the mac renderer's SetTextEngine gives its tests. The replacement
    // carries the same two duties the real engine carries here (the
    // zoom rides the WalkTextEngine adapter either way). Null restores
    // the renderer's own DirectWrite engine; production never calls
    // this, so the default build is untouched.
    void SetWalkEngineForTesting(platform::TextEngine* engine) {
        walkEngineForTesting_ = engine;
    }

    // Search-result highlighting. The matches are DOCUMENT ranges, given as
    // source byte offsets exactly like Selection::Start()/Length(), never as
    // screen coordinates: zoom, scroll and re-layout therefore cannot change
    // which text is highlighted. currentIndex is the position of the match
    // find is standing on, or -1 when there is no current match. Passing a
    // null pointer clears the highlighting.
    void SetSearchMatches(const std::vector<TextMatch>* matches,
                          int currentIndex);
    void ClearSearchMatches() {
        SetSearchMatches(nullptr, -1);
        frame_.ClearSearchMatches();
    }

    // Marker (highlight annotation) layer. Same contract as the search
    // highlights: the pointer is borrowed and outlives the paint, and the
    // visible flag hides the layer without dropping any data.
    void SetMarkers(const std::vector<TextMatch>* markers, bool visible);

    // While editing, a blank line next to a list keeps a full line so
    // the caret has a place to sit. While reading it renders as a thin
    // strip, so the blank lines in the source do not open wide holes
    // around lists in the text.
    void SetEditing(bool v) {
        editing_ = v;
        frame_.SetEditing(v);
    }
    // True for a frame that only scrolled: the last layout may be reused.
    void SetLayoutReuse(bool v) {
        layoutReuse_ = v;
        frame_.SetLayoutReuse(v);
    }
    const std::vector<TextMatch>* SearchMatches() const {
        return searchMatches_;
    }
    int SearchCurrentIndex() const { return searchCurrentIndex_; }

    // Set pointer to the source text for offset calculations.
    void SetSourceText(const std::string* src) {
        srcText_ = src;
        frame_.SetSourceText(src);
    }

    // The directory holding the open .md file, so a relative image or
    // SVG path resolves next to the document instead of against the
    // process's working directory. Empty for a new, unsaved document,
    // in which case a relative path is used exactly as written (the
    // behavior before this existed).
    void SetBaseDir(const std::string& dir) {
        baseDir_ = dir;
        frame_.SetImageBaseDir(dir);
    }
    const std::string* SourceText() const { return srcText_; }
    // Draw the document. scrollY is the vertical offset in DIPs.
    // widthDip is the client width in DIPs.
    // Returns the total rendered height in DIPs (unscrolled).
    // scrollX scrolls the content column horizontally; it is zero unless
    // the column is wider than the viewport, which happens at high zoom.
    //
    // The target is the seam, not the platform interface: every drawing
    // call in the frame, the clip and the scroll offset included, is
    // platform::RenderTarget. viewportHeightDip is the visible height the
    // frame culls and clips to; the seam has no size query, so the caller
    // that owns the window hands it in.
    float Render(platform::RenderTarget& rt, const Document& doc,
                 float widthDip, float viewportHeightDip, float scrollY,
                 float topOffsetDip, float scrollX = 0.0f,
                 const Selection* sel = nullptr);

    // Measure the total content height in DIPs without drawing.
    // Use this when only the scrollbar range needs updating.
    float Measure(const Document& doc, float widthDip, float topOffsetDip);

    // The selection rectangles of a source byte range, the Batch 3.3
    // twin of the mac renderer's RectsForRange: one rect per wrapped
    // line the range crosses, tight on the drawn text, inside the
    // bands the shared walk laid the glyphs in. The rule itself lives
    // in layout/selection_rects.h, the one header both renderers
    // answer from, so the selection wash holds one shape on both
    // ports. The rects are in frame coordinates, the space Render
    // paints its washes in, so a caller adds its own scroll origin
    // exactly like the paint pass. The walk record is re-derived from
    // the same SharedLayoutPass the frame runs, so the answer is the
    // geometry the last frame painted.
    std::vector<platform::Rect> RectsForRange(
        const Document& doc, float widthDip, float topOffsetDip,
        uint32_t start, uint32_t end, const Selection* sel = nullptr);

    // Draw the raw markdown source with monospace font and word wrap.
    // Returns the total rendered height in DIPs.
    float RenderSourceView(platform::RenderTarget& rt, const std::string& src,
                           float widthDip, float viewportHeightDip,
                           float scrollY, float topOffsetDip,
                           float scrollX = 0.0f,
                           const Selection* sel = nullptr);
    // Measure the source view height without drawing.
    // The metrics of one printed page: the reading view's own at 100%, with
    // no column cap, because the paper decides how wide the text is. Printing
    // never inherits the window's zoom, its width setting or its edits mode:
    // paper is paper, and the same document prints the same on both ports.
    LayoutMetrics PrintMetrics() const;

    // The layout of a whole document for a printed page, at the width the
    // page leaves for text. It goes through the one shared walk, so the page
    // is the reading view's rendering of the same document, not a screenshot.
    // It runs outside the frame cache, and never fills it: a print must not
    // change what the window is showing.
    std::shared_ptr<const layout::DocumentLayout> PrintLayout(
        const Document& document, float contentWidthSeam);

    float MeasureSourceView(const std::string& src, float widthDip,
                            float topOffsetDip);

    // The colours the window is drawn in. The shell resolves the
    // appearance and hands the matching palette in; the renderer never
    // asks the OS and never builds a palette of its own, so measure and
    // paint cannot disagree about a colour.
    void SetTheme(const Palette& palette) {
        palette_ = palette;
        ++themeRevision_;
    }
    const Palette& ThemePalette() const { return palette_; }

    // The link under a document point, in the space the frame paints in
    // (document points, before the scroll translation). The areas are
    // recorded during the last frame, so an answer always describes what
    // is on screen.
    bool SvgLinkAt(float docX, float docY, std::string* href) const;

private:
    // The role a block is laid out in: the face, the line box as a
    // multiple of its size and the wrap rule. What a platform text
    // format used to carry per role, in seam terms. The engine owns the
    // format a role becomes; the renderer owns the role.
    struct BlockRole {
        platform::FontSpec font;
        float lineHeightEm = 0.0f;
        bool wholeWordWrap = false;
    };
    BlockRole bodyRole_;
    BlockRole codeRole_;
    BlockRole headingRole_[7];
    // The engine the renderer asks its text questions, its block layouts
    // and its diagram measure. It is the renderer's own DWriteEngine
    // below, so Init needs no factory from the shell.
    platform::TextEngine* engine_ = nullptr;
    // Bumped by Init: the role set a source layout was built with, so a
    // zoom change rebuilds it even when every other key matches.
    int styleEpoch_ = 0;
    float zoom_ = kDefaultZoom;  // 100%
    bool wrapEnabled_ = true;
    bool editing_ = true;
    bool standaloneSvg_ = false;
    int  contentWidthMode_ = 0;  // 0=Standard(800), 1=960, 2=1600, 3=Full
    LayoutCache* cache_ = nullptr;
    ID2D1Factory* d2d_factory_ = nullptr;
    // The engine's factory, lent to the SVG pictures' text. The renderer
    // measures through the seam and never names this type in its own
    // source; Init takes it from the engine it owns.
    IDWriteFactory* dw_factory_ = nullptr;
    const std::string* srcText_ = nullptr;  // source text for offset calc
    // The open .md file's own directory; see SetBaseDir.
    std::string baseDir_;
    // Search results to highlight. Borrowed, not owned: the find state owns
    // the vector and outlives the paint that reads it. Null means no
    // highlighting at all, which keeps the empty case free of work.
    const std::vector<TextMatch>* searchMatches_ = nullptr;
    int searchCurrentIndex_ = -1;
    // Marker ranges to paint. Borrowed like the search matches, and drawn
    // before them so the find hit and the text stay readable on top.
    const std::vector<TextMatch>* markerRanges_ = nullptr;
    bool markersVisible_ = false;
    // Cache of the line height per face, in DIP at the current zoom,
    // used for caret sizing (cursor-blinking guide). Keyed by the seam's
    // font spec: a face is its family, its size and its weight and slant,
    // and a zoom change re-creates the specs, so the key moves with it.
    std::map<std::string, float> lineHeightCache_;
    // The palette the frame is painted in. Light until the shell says
    // otherwise, which is what every existing caller expects.
    Palette palette_ = BasePalette();

    // Where the last frame drew each linked SVG picture, and the links
    // inside it, in the picture's own user units.
    using SvgLinkArea = svg::LinkArea;
    std::vector<SvgLinkArea> svg_link_areas_;

    // The test replacement of the walk's engine, SetWalkEngineForTesting
    // above. Null in every production build.
    platform::TextEngine* walkEngineForTesting_ = nullptr;
    ID2D1DeviceContext5* d2d_ctx5_ = nullptr;  // may be null
    mutable mermaid::MermaidLayoutCache mermaid_layout_cache_;
    // The DirectWrite engine behind the shared block layout, Batch 3
    // first slice. Self contained (own factory, format cache keyed by
    // font roles): a plain value member, needs nothing from Init.
    platform::DWriteEngine layoutEngine_;

public:
    // The device the shared frame's SVG scenes are read and drawn on.
    // Defined in the source, where the adapter's type is complete.
    void SetD2DDeviceContext5(ID2D1DeviceContext5* ctx);
    // The column whose filter button holds this document point, from the
    // buttons of the layout the last paint drew.
    bool TableFilterAt(float docX, float docY, size_t* column) const {
        // The shared frame records the buttons where the reader sees
        // them, which is the space the press arrives in.
        return frame_.TableFilterAt(docX, docY, column);
    }
    void ClearSvgCache();
    svg::SvgDoc* GetSvgDoc(const Node& n, float availW);

private:
    // SVG document cache: keyed by srcOffset.
    struct SvgCacheEntry {
        uint32_t srcOffset = 0;
        // What the fence says. A standalone SVG file becomes a fence at
        // the same offset in every document, so the offset alone handed
        // the next file the last file's drawing.
        uint64_t rawHash = 0;
        svg::SvgDoc doc;
        float lastWidth = 0;
        float lastHeight = 0;
    };
    std::vector<SvgCacheEntry> svg_cache_;

    // Decoded inline-image cache: keyed by the URL/alt string, so a remote
    // image is fetched once per document view instead of once per paint
    // frame (every scroll tick used to re-download it on the UI thread).
    struct InlineImageCacheEntry {
        std::string url;
        // The seam's opaque bitmap handle (the decoded Direct2D bitmap on
        // Windows). The cache is shared-level, so it names no platform
        // type; ImageHelper owns the release and the size.
        platform::BitmapHandle bmp = nullptr;
        // A URL that already failed to load or decode. Kept so a repaint
        // does not retry it: the fetch is synchronous and on the paint
        // thread, so an unreachable URL in the document would otherwise be
        // re-requested on every scroll tick and every mouse-move repaint.
        bool failed = false;
        // SVG images cache their source text rather than a bitmap, so the
        // same entry serves the load once and every later repaint.
        std::string svgText;
    };
    std::vector<InlineImageCacheEntry> img_cache_;

    // Intrinsic size of an inline image, keyed by URL. Measure needs the
    // height before the draw pass has run, and the draw pass fills in what
    // it learned (a remote image is only known once it has been fetched).
    struct ImageSizeEntry {
        std::string url;
        float w = 0.0f;
        float h = 0.0f;
        bool known = false;
    };
    std::vector<ImageSizeEntry> img_size_cache_;
    bool InlineImageSize(const std::string& url, float* w, float* h);
    void RememberImageSize(const std::string& url, float w, float h);

    // Right edge of the widest block drawn, in DIPs, including the page
    // padding. A standalone .svg is drawn at natural size and an image
    // grows with the zoom, so either can be wider than the text column;
    // the horizontal scroll range has to cover it or the right-hand part
    // of the picture is unreachable. Set by Measure, read by
    // ContentWidthDip.
    float widestBlockRight_ = 0.0f;

    LayoutMetrics ComputeMetrics() const;

    // The seam's request for one role in a column: the face, the line box
    // and the wrap rule, with the alignment the block is drawn at.
    static platform::BlockStyle BlockStyleOf(const BlockRole& role,
                                             float width,
                                             platform::TextAlign align);

private:
    // Batch 3.3, the rect twin's private half. The source map of one
    // block's drawn text (the builders layout/selection_rects.h owns,
    // the same ones the mac record adopts), the frame placement of a
    // record's own text (the shared BlockTextInsetFor rule plus the
    // frame origin), the rect rule over one whole record, the map
    // builder the kinds share, and the engine picker the walk and the
    // twin share.
    platform::TextEngine* TextEngineForWalk();
    void BuildBlockMapping(const Node& n,
                           std::vector<uint32_t>* visToSrc,
                           std::vector<uint32_t>* visToSrcEnd) const;
    static void TextOriginOf(const layout::LaidBlock& b,
                             const LayoutMetrics& m, float originX,
                             float frameTop, float* x, float* top);
    void AppendBlockRangeRects(const layout::LaidBlock& b, const Node& n,
                               const LayoutMetrics& m,
                               const platform::TextEngine& engine,
                               float originX, float frameTop,
                               uint32_t start, uint32_t end,
                               std::vector<platform::Rect>* rects) const;

    // One shared layout pass, Batch 3: the whole document through
    // layout::LayoutDocument. Every owned kind is consumed from it:
    // heights and display items by the frame, the caret side of the
    // text blocks by the per node pass in Render. sel answers the
    // picture question of a ```svg fence (the caret keeping the fence
    // a code specimen); Measure passes null because its band choice
    // cannot depend on the caret.
    std::shared_ptr<const layout::DocumentLayout> SharedLayoutPass(
        const Document& doc, const LayoutMetrics& metrics,
        const Palette* palette, float contentWidth,
        std::vector<const layout::LaidBlock*>* byNode, const Selection* sel);
    std::shared_ptr<const layout::DocumentLayout> RunSharedLayoutPass(
        const Document& doc, const LayoutMetrics& metrics,
        const Palette* palette, float contentWidth, const Selection* sel);
    // The same walk with the inputs the caller names, so the print path can
    // lay a page out at 100% in reading mode while the window keeps its own
    // zoom and mode. RunSharedLayoutPass hands the window's own in.
    std::shared_ptr<const layout::DocumentLayout> BuildSharedLayout(
        const Document& doc, const LayoutMetrics& metrics,
        const Palette* palette, float contentWidth, const Selection* sel,
        float zoom, bool editing);

    // The walk of a whole document is the dominant cost of a frame, and a
    // scroll frame asks the very question the previous frame answered. The
    // app marks such a frame (SetLayoutReuse), and the last layout is then
    // handed out again as long as every input that shaped it is unchanged.
    // Any other repaint lays out afresh, so an edit or a resize can never
    // see a stale layout. Two slots: one for the caret aware paint pass,
    // one for the height only measure.
    struct LayoutCacheKey {
        const Document* doc = nullptr;
        uint64_t fingerprint = 0;
        float contentWidth = 0.0f;
        float zoom = 0.0f;
        bool editing = false;
        bool wrap = false;
        bool standaloneSvg = false;
        int widthMode = 0;
        size_t pictures = 0;
        uint32_t caret = 0xffffffffu;
        // The appearance the layout was built in. Colours are baked into
        // the display list at layout time, so a light layout replayed on
        // the dark page is a white page: without this field a theme
        // switch hands back the previous layout.
        bool dark = false;
        bool operator==(const LayoutCacheKey& o) const {
            return doc == o.doc && fingerprint == o.fingerprint &&
                   contentWidth == o.contentWidth && zoom == o.zoom &&
                   editing == o.editing && wrap == o.wrap &&
                   standaloneSvg == o.standaloneSvg &&
                   widthMode == o.widthMode && pictures == o.pictures &&
                   caret == o.caret && dark == o.dark;
        }
    };
    struct LayoutCacheSlot {
        LayoutCacheKey key;
        std::shared_ptr<const layout::DocumentLayout> layout;
    };
    LayoutCacheSlot layoutSlots_[2];
    bool layoutReuse_ = false;
    // The source view's layout of the whole buffer. Building it (UTF-16
    // conversion, one DirectWrite layout over every byte, the offset
    // tables) costs hundreds of milliseconds on a long file, so a scroll
    // frame keeps the one it has. It is held only while nothing it was
    // built from can have changed: same width, zoom, wrap, format and
    // buffer size, and the app granting reuse (a scroll never edits).
    struct SourceLayoutState {
        float width = -1.0f;
        float zoom = 0.0f;
        bool wrap = false;
        int widthMode = -1;
        size_t srcSize = 0;
        // The role set the block was laid out with; a re-init (a zoom
        // change) bumps the epoch, so the cached block is rebuilt.
        int styleEpoch = -1;
        std::u16string text16;
        // The seam's handle on the block: one reference held here.
        platform::TextLayoutHandle layout;
        float height = 0.0f;
        std::vector<uint32_t> u16ToSrc;
        std::vector<uint32_t> u16ToSrcEnd;
        bool fresh = false;  // built by this frame's measure
    };
    SourceLayoutState srcState_;
    bool EnsureSourceLayout(const std::string& src, float widthDip, float textW,
                            float contentWidth, bool forceRebuild);
    void DropSourceLayout();
    // The last Measure's answer, valid while the shared layout it walked
    // is the one still held (a new layout is a new pointer).
    std::shared_ptr<const layout::DocumentLayout> measureHold_;
    // The filter buttons of the last painted shared layout: document
    // coordinates, so a scroll does not age them.
    std::vector<platform::Rect> tableFilterButtons_;
    float measureWidth_ = 0.0f;
    float measureTop_ = 0.0f;
    float measureWidest_ = 0.0f;
    float measureHeight_ = 0.0f;

    // The image size answers of the shared walk: "svg:" urls answer
    // the SvgDoc natural size of their fence (unknown when the caret
    // sits in it, so the walk lays the code form), raster urls answer
    // the intrinsic size the inline cache knows.
    layout::ImageSize ImageSizeForUrl(const Document& doc,
                                      const std::string& url,
                                      const Selection* sel,
                                      float drawW);
    // The handle the display list replay draws a raster image with:
    // the cached ID2D1Bitmap of that url, or null when nothing is
    // decoded yet. The vector pictures answer null here and are drawn
    // by the renderer's own painters from the cached SvgDoc.
    platform::BitmapHandle ImageHandleFor(const display::Image& item);

    // The layer above the shared replay: the opaque surfaces whose
    // painters own their whole band (the code card, the table rows)
    // re-run after the list has drawn, so their washes and glyphs sit
    // back above the card the replay painted, the svg fence pictures
    // draw from the SvgDoc cache and the mermaid painters draw the
    // walk's measured band. Every band sits at the shared record's y,
    // so the frame never drifts from the walk that measured it.
    void PaintSharedOverlays(platform::RenderTarget& rt,
                             const Document& doc,
                             const std::vector<const layout::LaidBlock*>& byNode,
                             const layout::DocumentLayout& shared,
                             const LayoutMetrics& m, float contentWidth,
                             float originX, float topOffsetDip,
                             float viewportHeightDip, float scrollX,
                             const Selection* sel, float scrollY);

    // The parsed document of a ```svg fence in picture form: a
    // standalone .svg file, a caret outside it and a parse that
    // produced a positive size. Null for every other fence, which
    // the caller then lays and paints as the code specimen it is.
    svg::SvgDoc* SvgPictureDocFor(const Node& n, const Selection* sel,
                                  float drawW);

    // True when there is at least one match to paint. The four paint paths
    // check this before creating any brush, so a closed find bar costs
    // nothing per frame.
    bool HasSearchMatches() const {
        return searchMatches_ && !searchMatches_->empty();
    }

    // True when the marker layer has anything to paint. The paint paths
    // check this before creating the marker brushes.
    bool HasMarkers() const {
        return markersVisible_ && markerRanges_ && !markerRanges_->empty();
    }

    // Paint the search-match fills for one block of text, using the same
    // line-by-line hit test as the selection highlight so the fill follows
    // wrapping, zoom and scroll. `source` answers where the range's glyphs
    // ended up (platform::DWriteRangeSource on Windows); u16ToSrc maps each
    // UTF-16 index of the block layout to its source byte offset;
    // blockStart/blockEnd are the source byte range the block covers;
    // matches outside it are skipped. Other matches get matchColor, the
    // match at searchCurrentIndex_ gets currentColor. The mapping is read
    // with a binary search when it is non-decreasing, with the linear scan
    // kept as the fallback.
    //
    // The body is layout::PaintMatchHighlights: the policy is shared, the
    // geometry comes from the range source through the seam.
    void FillMatchHighlights(platform::RenderTarget& target,
                             platform::TextRangeSource& source,
                             const ThemeColor& matchColor,
                             const ThemeColor& currentColor,
                             const std::vector<uint32_t>& u16ToSrc,
                             UINT32 u16Len,
                             uint32_t blockStart, uint32_t blockEnd,
                             float scrollY, float viewportH);

    // Paint the marker fills for one block. Same shape as the search
    // highlights: one colour for the fill and one for the thin bottom line
    // that keeps a mark off colour alone. There is no current-marker
    // concept, every mark gets the same fill.
    void FillMarkerHighlights(platform::RenderTarget& target,
                             platform::TextRangeSource& source,
                             const ThemeColor& fillColor,
                             const ThemeColor& lineColor,
                             const std::vector<uint32_t>& u16ToSrc,
                             UINT32 u16Len,
                             uint32_t blockStart, uint32_t blockEnd,
                             float scrollY, float viewportH);

    void DrawCodeBlock(platform::RenderTarget& target, const Node& n, float x,
                       float y, float width, float& outH,
                       const Selection* sel = nullptr, float scrollY = 0.0f,
                       const std::vector<platform::Rect>& washRects = {},
                       const layout::LaidBlock* record = nullptr,
                       float viewportH = 0.0f);
    void DrawTable(platform::RenderTarget& target, const Node& n, float x,
                   float y, float width, float& outH,
                   const Selection* sel = nullptr, float scrollY = 0.0f,
                   const std::vector<platform::Rect>& washRects = {},
                   const layout::LaidTable* record = nullptr,
                   float viewportH = 0.0f);

    // The Direct2D frame's own body, kept alive behind the forwarder
    // until the deletion step. It is the pass every earlier slice was
    // verified against, so the comparison stays possible while the two
    // bodies stand side by side.
    float RenderDirect2D(platform::RenderTarget& rt, const Document& doc,
                         float widthDip, float viewportHeightDip,
                         float scrollY, float topOffsetDip, float scrollX,
                         const Selection* sel);

    // Pushes the shell's state into the shared frame: the engine, the
    // theme, the zoom, the width mode, the wrap, the mode flags and the
    // borrowed source text. Only what changed is re-applied, because a
    // theme or a zoom setter drops caches the frame keeps.
    void SyncFrame();

    // The shared frame, and the Windows seam adapters it needs.
    platform::DocumentRenderer frame_;
    std::unique_ptr<platform::WinSvgRaster> frameSvg_;
    std::unique_ptr<platform::WinImageSource> frameImages_;
    bool frameAdapters_ = false;
    float frameZoom_ = -1.0f;
    int frameMode_ = -1;
    bool frameWrap_ = true;
    bool frameEditing_ = true;
    bool frameStandalone_ = false;
    int frameThemeRevision_ = -1;
    // The code role size last handed to the frame. The role carries the
    // zoom in its size and is rebuilt by Release and Init, so the class
    // hears about a new one by comparing this number.
    float frameCodeSize_ = -1.0f;
    std::string frameBaseDir_;
    // Bumped by SetTheme and Init, so the frame's theme is re-applied
    // only when the shell changed it.
    int themeRevision_ = 0;
    // The source view's Direct2D body, kept alive behind the forwarder
    // until the deletion step, like RenderDirect2D.
    float RenderSourceViewDirect2D(platform::RenderTarget& rt,
                                   const std::string& src, float widthDip,
                                   float viewportHeightDip, float scrollY,
                                   float topOffsetDip, float scrollX,
                                   const Selection* sel);

    std::shared_ptr<mermaid::LaidOutFlowchart> GetMermaidLayout(
        const Node& n) const;
};