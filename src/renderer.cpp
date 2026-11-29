#include "renderer.h"

#include "windows/image_source_win.h"
#include "windows/svg_raster_win.h"
#include "blocktext.h"
#include "itemspans.h"
#include "mermaidrender.h"
#include "blockspacing.h"
#include "hash.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cassert>
#include <algorithm>
#include <d2d1.h>
#include <dwrite.h>
#include <string>
#include <array>
#include <vector>
#include <cmath>
#include "colortext.h"
#include "crash_trace.h"
#include "imagehelper.h"
#include "json.h"
#include "textenc.h"
#include "svgtext.h"
#include "layout/text_runs.h"
#include "layout/block_overlays.h"
#include "layout/chips.h"
#include "layout/frame.h"
#include "layout/range_highlights.h"
#include "layout/selection_rects.h"
#include "mermaid/model.h"
#include "mermaid/layout_internal.h"
#include "mermaid/layout.h"
#include "mermaid/layout_cache.h"
#include <cmath>

// crash_trace.h above brings windows.h, which redefines DrawText
// after renderer.h's removal; the player and the seam target the
// shared layout hands back must keep the seam's spelling.
#ifdef DrawText
#undef DrawText
#endif
#include "layout/display_player.h"
#include "mermaid/painter.h"
#include "platform/offset_target.h"
#include "windows/qa_trace_win.h"
#include "windows/render_target_win.h"
#include "windows/text_range_source_win.h"

#include <utility>

static const float kPtToDip = 96.0f / 72.0f;

// The shared walk answers a textless heading with one phantom line,
// the caret line the spec wants, so both passes charge and paint the
// record as the walk hands it back. The phantom keeps Measure and
// Render on the same advance, and it matches the mac walk the shared
// layout is ported from.

// The engine the shared walk measures through, Batch 3. The renderer
// wraps its DWriteEngine in this adapter, the same role the mac
// renderer's ZoomEngine plays, plus one Windows specific duty the mac
// engine does not need:
//
// 1. Zoom: the shared modules speak point sized runs into the seam
//    and bake the zoom into neither the font sizes nor the wrap
//    width. The raw DWriteEngine measures exactly what it is given,
//    so the zoom goes on here, on the way in.
//
// 2. Words: the modules hand each span as ONE run, and the seam's
//    wrap rule is "a run never breaks inside itself" (the rule the
//    golden engine spells, and the DWrite twin follows; the CoreText
//    twin breaks inside runs, which is the mac engine's own affair).
//    A plain paragraph is a single unbroken run of a whole sentence,
//    so against the raw engine it would be one long line that runs
//    past the column. The adapter splits each run at its newline
//    boundaries (the hard break a code card carries inside itself)
//    and at its spaces, so every break the old DirectWrite layout
//    ever took at a word edge is taken here too. A piece with no
//    space and no break in it (a URL, a run of ideographs) stays one
//    unbreakable piece, the documented consensus of the seam.
class WalkTextEngine final : public platform::TextEngine {
public:
    WalkTextEngine(platform::TextEngine* inner, float zoom)
        : inner_(inner), zoom_(zoom) {}

    void BeginLayout() override { inner_->BeginLayout(); }

    std::vector<platform::TextLine> MeasureWrapped(
        const std::vector<platform::GlyphRun>& runs,
        float maxWidth, float lineSpacing) override {
        std::vector<platform::TextLine> lines;
        std::vector<platform::GlyphRun> words;
        auto flush = [&]() {
            std::vector<platform::GlyphRun> scaled;
            scaled.reserve(words.size());
            for (const platform::GlyphRun& word : words) {
                platform::GlyphRun piece = word;
                if (zoom_ != 1.0f) piece.font.size *= zoom_;
                scaled.push_back(std::move(piece));
            }
            std::vector<platform::TextLine> part =
                inner_->MeasureWrapped(scaled, maxWidth, lineSpacing);
            lines.insert(lines.end(), part.begin(), part.end());
            words.clear();
        };
        for (const platform::GlyphRun& run : runs) {
            size_t at = 0;
            while (at < run.text.size()) {
                size_t end = at;
                while (end < run.text.size() &&
                       run.text[end] != '\n' && run.text[end] != ' ') {
                    ++end;
                }
                platform::GlyphRun piece = run;
                if (end >= run.text.size()) {
                    piece.text = run.text.substr(at, end - at);
                    at = end;
                } else if (run.text[end] == ' ') {
                    // The space closes its word: a trailing space rides
                    // the line as an invisible overhang, never as the
                    // first thing on the next one.
                    piece.text = run.text.substr(at, end - at + 1);
                    at = end + 1;
                } else {
                    piece.text = run.text.substr(at, end - at);
                    if (!piece.text.empty() && piece.text.back() == '\r') {
                        piece.text.pop_back();
                    }
                    at = end + 1;
                }
                if (!piece.text.empty()) words.push_back(std::move(piece));
                if (end < run.text.size() && run.text[end] == '\n') {
                    // A newline ends its line: an empty source line
                    // flushes an empty word set and the engine answers
                    // the one empty line a code row needs.
                    flush();
                }
            }
        }
        flush();
        if (lines.empty()) {
            platform::TextLine line;
            line.height = 12.0f;
            lines.push_back(line);
        }
        return lines;
    }

    uint32_t HitTestOffset(const platform::TextLine& line, float x,
                           bool* outTrailing) const override {
        return inner_->HitTestOffset(line, x, outTrailing);
    }

    platform::Rect OffsetToRect(const platform::TextLine& line,
                                uint32_t offset) const override {
        return inner_->OffsetToRect(line, offset);
    }

    // The spacing question arrives about a font of a measured line, so
    // its size already carries the zoom.
    float LineHeight(const platform::FontSpec& font) const override {
        return inner_->LineHeight(font);
    }

private:
    platform::TextEngine* inner_;
    float zoom_;
};

// ---------------------------------------------------------------------------
// Search highlight helpers
// ---------------------------------------------------------------------------
//
// The pass itself is layout::PaintMatchHighlights and
// layout::PaintMarkerHighlights, shared with the mac painter, so the mapping
// rule, the "does this block carry any match at all" probe and the viewport
// skip exist once instead of twice. What stays here is the platform half: the
// DirectWrite layout is asked where the range sits, through the
// platform::TextRangeSource seam, and the fills go through the seam target.
// Both objects are cheap and scoped to one block.

Renderer::Renderer() {}
Renderer::~Renderer() { Release(); }

void Renderer::SetSearchMatches(const std::vector<TextMatch>* matches,
                                int currentIndex) {
    // A null pointer means no highlighting. Clearing here rather than at the
    // paint sites means a closed find bar can never leave a stale fill on
    // screen, and the paint paths only have to test the pointer.
    if (!matches) {
        searchMatches_ = nullptr;
        searchCurrentIndex_ = -1;
        return;
    }
    searchMatches_ = matches;
    searchCurrentIndex_ = currentIndex;
    frame_.SetSearchMatches(matches, currentIndex);
    // An index past the end, or one that only makes sense for a non-empty
    // list, would highlight nothing at all. Normalise it so every match still
    // gets the weaker fill instead of silently losing its highlight.
    if (!matches->empty() &&
        (currentIndex < 0 ||
         currentIndex >= static_cast<int>(matches->size()))) {
        searchCurrentIndex_ = -1;
    }
}

void Renderer::SetMarkers(const std::vector<TextMatch>* markers,
                          bool visible) {
    // The marker layer is driven by a borrowed pointer plus a visibility
    // flag, the same contract as the search highlights. A null pointer or
    // a hidden layer skips the pass entirely.
    markerRanges_ = markers;
    markersVisible_ = visible;
    frame_.SetMarkers(visible ? markers : nullptr);
}

LayoutMetrics Renderer::ComputeMetrics() const {
    LayoutMetrics m = ScaleMetrics(BaseMetrics(), zoom_);
    // Override the content width cap based on the user's width setting.
    // Mode 3 (Full) means no cap, so we use a very large value.
    if (contentWidthMode_ == 0) {
        m.maxContentWidth = 800.0f * zoom_;      // Standard (default)
    } else if (contentWidthMode_ == 1) {
        m.maxContentWidth = 960.0f * zoom_;
    } else if (contentWidthMode_ == 2) {
        m.maxContentWidth = 1600.0f * zoom_;
    } else {
        m.maxContentWidth = 100000.0f;           // Full window width
    }
    return m;
}

std::shared_ptr<const layout::DocumentLayout> Renderer::BuildSharedLayout(
    const Document& doc, const LayoutMetrics& metrics,
    const Palette* palette, float contentWidth,
    const Selection* sel, float zoom, bool editing) {
    // The walk measures through the adapter, never the raw engine:
    // the adapter owns the zoom and the word splitting (the same two
    // duties the mac renderer hands its ZoomEngine; see WalkTextEngine
    // at the top of this file). The engine itself is the renderer's
    // own, or the test replacement SetWalkEngineForTesting installed.
    WalkTextEngine engine(TextEngineForWalk(), zoom);
    layout::LayoutInput in;
    in.doc = &doc;
    in.metrics = &metrics;
    in.palette = palette;
    in.contentWidth = contentWidth;
    in.zoom = zoom;
    in.editing = editing;
    in.engine = &engine;
    // The image size answers, the same seam the mac renderer fills:
    // a "svg:" url questions a fence picture, a raster url questions
    // the intrinsic size the inline cache knows.
    in.imageSize = [this, &doc, sel, contentWidth](const std::string& url) {
        return ImageSizeForUrl(doc, url, sel, contentWidth);
    };
    // The flowchart relaid the shared painter draws: the very layout
    // object the paint lays its hands on, its cache and its measure
    // format, so the charged band is the ink the frame paints. Without an
    // engine the parse provisional layout stands.
    in.flowchartRelaid = [this](const Node& n) {
        return GetMermaidLayout(n);
    };
    layout::DocumentLayout out = layout::LayoutDocument(in);

    // The one Text item the modules build by hand is the list marker:
    // its line box borrows the measured first line, but the run in it
    // never passed the engine, so unlike every other run it is still
    // in point space when the zoom is not one. The marker is the only
    // Text item of the list with no source length of its own, no
    // measured width on its line, and the clip of the gutter around
    // it, so it is found here once and scaled to the zoomed space the
    // replay draws the rest of the document at, the mac pass's own
    // fixup applied to both callers so the list it hands out stays
    // coherent.
    if (zoom != 1.0f) {
        bool insideMarkerClip = false;
        for (display::Item& item : out.list.items) {
            if (std::holds_alternative<display::PushClip>(item)) {
                insideMarkerClip = true;
            } else if (std::holds_alternative<display::PopClip>(item)) {
                insideMarkerClip = false;
            } else if (auto* text =
                           std::get_if<display::Text>(&item)) {
                if (insideMarkerClip && text->srcLength == 0 &&
                    text->line.width == 0.0f) {
                    for (platform::GlyphRun& run : text->line.runs) {
                        run.font.size *= zoom;
                    }
                }
            }
        }
    }

    return std::make_shared<const layout::DocumentLayout>(std::move(out));
}

LayoutMetrics Renderer::PrintMetrics() const {
    // The paper sizes, from the one shared rule: the reading view's sizes are
    // too large for a sheet, and a page scaled down from them would still set
    // an airy column.
    return PaperMetrics(BaseMetrics());
}

std::shared_ptr<const layout::DocumentLayout> Renderer::PrintLayout(
    const Document& document, float contentWidthSeam) {
    const LayoutMetrics metrics = PrintMetrics();
    // The light palette, whatever the window is wearing: paper is white, and
    // a dark theme printed onto it would be unreadable.
    const Palette palette = BasePalette();
    return BuildSharedLayout(document, metrics, &palette, contentWidthSeam,
                             nullptr, 1.0f, false);
}

layout::ImageSize Renderer::ImageSizeForUrl(const Document& doc,
                                            const std::string& url,
                                            const Selection* sel,
                                            float drawW) {
    layout::ImageSize size;
    if (url.rfind("svg:", 0) == 0) {
        // The picture question of a ```svg fence arrives under the
        // "svg:" convention, the fence text itself. It answers only
        // when the picture form is a fact here: a standalone viewer,
        // the caret outside the fence and a parse with a positive
        // size. Anything else answers nothing and the walk lays the
        // fence out as the code specimen it is.
        for (const Node& n : doc.nodes) {
            if (n.block != BlockKind::CodeBlock || n.lang != "svg") {
                continue;
            }
            if (url != "svg:" + layout::Utf32ToUtf8(n.raw)) continue;
            svg::SvgDoc* docPicture = SvgPictureDocFor(n, sel, drawW);
            if (docPicture && docPicture->Width() > 0.0f &&
                docPicture->Height() > 0.0f) {
                size.width = docPicture->Width();
                size.height = docPicture->Height();
                size.known = true;
            }
            break;
        }
        return size;
    }
    // A raster image: the intrinsic size the inline cache knows. A
    // local file is read here, the way Measure always did; a remote
    // one stays unknown until the draw pass has fetched it, and the
    // walk charges the placeholder band until RememberImageSize
    // corrects the height on a later pass.
    float w = 0.0f;
    float h = 0.0f;
    if (InlineImageSize(url, &w, &h) && w > 0.0f && h > 0.0f) {
        size.width = w;
        size.height = h;
        size.known = true;
    }
    return size;
}

svg::SvgDoc* Renderer::SvgPictureDocFor(const Node& n, const Selection* sel,
                                        float drawW) {
    // The picture form of a ```svg fence: the standalone setting, the
    // svg language and a parse that produced a positive size. The caret
    // inside the fence keeps the code specimen, the edit view of the
    // raw text, exactly as the inline pass always read it.
    if (!standaloneSvg_ || n.block != BlockKind::CodeBlock ||
        n.lang != "svg" || !d2d_ctx5_) {
        return nullptr;
    }
    // Only while editing: a reader's caret (left behind by the source
    // view, or a click) must not turn the picture into its code.
    if (sel && editing_) {
        const uint32_t off = sel->active.offset;
        if (off >= n.srcOffset && off < n.srcOffset + n.srcLength) {
            return nullptr;
        }
    }
    const float availW = drawW - 2.0f * ComputeMetrics().codePad;
    svg::SvgDoc* doc = GetSvgDoc(n, availW);
    if (!doc || doc->Width() <= 0.0f || doc->Height() <= 0.0f) {
        return nullptr;
    }
    return doc;
}

// A pin decision, written where the QA walk reads: a state that quietly did
// nothing and one that ran look the same in a picture, and this is the only
// place the numbers exist. The writer is the platform's (windows/qa_trace_win),
// so the shared frame can log the same way once it paints this pass.

bool Renderer::Init() {
    engine_ = &layoutEngine_;
    dw_factory_ = layoutEngine_.Factory();
    if (!engine_ || !dw_factory_) return false;

    // The shared frame's adapters and its own diagram engine: the frame
    // measures through the same engine the walk does, and the diagrams
    // need an engine whose last measurement is theirs alone.
    frameSvg_ = std::make_unique<platform::WinSvgRaster>();
    frameImages_ = std::make_unique<platform::WinImageSource>();
    frameSvg_->SetDevice(d2d_ctx5_, dw_factory_);
    frame_.SetSvgRaster(frameSvg_.get());
    frame_.SetImageSource(frameImages_.get());
    frame_.SetDiagramTextEngine(std::make_unique<platform::DWriteEngine>());
    // The Windows shell keeps the theme padding at every pane width; the
    // capped and centred column is what narrows there instead.
    frame_.SetNarrowPadSlide(false);
    frameAdapters_ = true;
    frameZoom_ = -1.0f;
    frameMode_ = -1;
    frameThemeRevision_ = -1;
    frameCodeSize_ = -1.0f;
    frameBaseDir_.clear();
    ++themeRevision_;

    ++styleEpoch_;
    return true;
}

void Renderer::Release() {
    mermaid_layout_cache_.Clear();
    // A bitmap belongs to the device that made it, so the shared
    // frame's image cache goes with the device.
    if (frameImages_) frameImages_->Clear();
}

void Renderer::SetZoom(float z) {
    // Clamp to the supported range: 25% (kMinZoom) .. 400% (kMaxZoom).
    zoom_ = zoom::Clamp(z);
}

void Renderer::SetWrap(bool w) {
    wrapEnabled_ = w;
}

void Renderer::SetContentWidthMode(int mode) {
    if (mode < 0 || mode > 3) mode = 0;
    contentWidthMode_ = mode;
}

float Renderer::ContentWidthDip(float viewportWidthDip) const {
    // The shared frame holds the widest picture the last walk met, so it
    // answers the scroll range for the same column.
    return frame_.ContentWidthDip(viewportWidthDip);
}

float Renderer::BaseContentWidthDip() const {
    switch (contentWidthMode_) {
        case 1:  return 960.0f;
        case 2:  return 1600.0f;
        case 3:  return 0.0f;   // uncapped: no fixed column to fit
        default: return 800.0f;
    }
}

// ---------------------------------------------------------------------------
// Batch 3.3: the selection rect twin over the shared walk records
// ---------------------------------------------------------------------------

// The engine the walk and the twin measure through: the test
// replacement when one is installed, the renderer's own DirectWrite
// engine otherwise. The zoom rides the WalkTextEngine adapter around
// the answer either way, so the caller wraps this in one.
platform::TextEngine* Renderer::TextEngineForWalk() {
    return walkEngineForTesting_ ? walkEngineForTesting_
                                 : static_cast<platform::TextEngine*>(
                                       &layoutEngine_);
}

std::vector<platform::Rect> Renderer::RectsForRange(
    const Document& doc, float widthDip,
    float topOffsetDip, uint32_t start, uint32_t end, const Selection* sel) {
    (void)sel;
    std::vector<platform::Rect> rects;
    if (!engine_ || !frameAdapters_ || widthDip <= 0.0f) return rects;
    SyncFrame();
    frame_.Measure(doc, widthDip);
    rects = frame_.RectsForRange(start, end);
    if (topOffsetDip != 0.0f) {
        for (platform::Rect& r : rects) r.y += topOffsetDip;
    }
    return rects;
}

float Renderer::Measure(const Document& doc, float widthDip,
                        float topOffsetDip) {
    if (!engine_ || !frameAdapters_) return 0.0f;
    SyncFrame();
    const float height = frame_.Measure(doc, widthDip);
    return height + topOffsetDip;
}

void Renderer::SyncFrame() {
    if (!frameAdapters_) return;
    frame_.SetTextEngine(TextEngineForWalk());
    if (frameZoom_ != zoom_) {
        frame_.SetZoom(zoom_);
        frameZoom_ = zoom_;
    }
    if (frameMode_ != contentWidthMode_) {
        frame_.SetContentWidthMode(contentWidthMode_);
        frameMode_ = contentWidthMode_;
    }
    if (frameWrap_ != wrapEnabled_) {
        frame_.SetWrap(wrapEnabled_);
        frameWrap_ = wrapEnabled_;
    }
    if (frameEditing_ != editing_) {
        frame_.SetEditing(editing_);
        frameEditing_ = editing_;
    }
    if (frameStandalone_ != standaloneSvg_) {
        frame_.SetStandaloneSvg(standaloneSvg_);
        frameStandalone_ = standaloneSvg_;
    }
    if (frameThemeRevision_ != themeRevision_) {
        frame_.SetTheme(BaseMetrics(), palette_);
        frameThemeRevision_ = themeRevision_;
    }
    // The source view's em is this shell's code role size, the number the
    // code card and the pills are drawn at. The frame must not derive it
    // again: it did, from its own base metric, and the buffer then came
    // out 10 px tighter per line than the Direct2D view this replaces.
    if (frameCodeSize_ != codeRole_.font.size) {
        frame_.SetCodeRoleSize(codeRole_.font.size);
        frameCodeSize_ = codeRole_.font.size;
    }
    if (frameBaseDir_ != baseDir_) {
        frame_.SetImageBaseDir(baseDir_);
        frameBaseDir_ = baseDir_;
    }
    frame_.SetSourceText(srcText_);
    frame_.SetSourceMode(false);
    frame_.SetLayoutReuse(layoutReuse_);
}

// The frame the shell draws through: the shared one. The display list,
// the washes, the pills, the selection and the overlay order are its
// body, so both ports paint one list in one order. What stays here is
// what a shell owns: the clip below the ribbon, the caller's top offset,
// the target hand off, and the caret records the app's LayoutCache
// reads.
float Renderer::Render(platform::RenderTarget& rt, const Document& doc,
                       float widthDip, float viewportHeightDip, float scrollY,
                       float topOffsetDip, float scrollX,
                       const Selection* sel) {
    if (!dw_factory_ || !frameAdapters_) return 0.0f;
    if (widthDip <= 0.0f) return ComputeMetrics().padTop;

    SyncFrame();
    if (cache_) cache_->Clear();

    // A bitmap belongs to the device that made it, so the image service
    // gets the target of this frame before the layout asks for a size or
    // the replay asks for a bitmap.
    frameImages_->SetTarget(&rt);

    // Clip to the content area (below the ribbon); the clip is in target
    // coordinates, so it goes on before the top offset.
    rt.PushClip(platform::Rect{0.0f, topOffsetDip, widthDip,
                               viewportHeightDip});
    float height = 0.0f;
    {
        platform::OffsetTarget top(&rt, 0.0f, topOffsetDip);
        frame_.SetRenderTarget(&top);
        height = frame_.Measure(doc, widthDip);
        if (sel && !sel->Empty()) {
            frame_.SetSelection(sel->Start(), sel->Start() + sel->Length(),
                                layout::ToColor(palette_.selectionBg));
        } else {
            frame_.SetSelection(0, 0, platform::Color{});
        }
        frame_.Render(doc, scrollY, scrollX);
        // The band a table keeps at the viewport's top edge, above the
        // page, the same call the mac view makes after its frame. The
        // visible top is the scroll in the page's own coordinates, which
        // is also the space the filter buttons are answered in, so the
        // target carries the scroll the page was drawn at: the band's own
        // items are page coordinates and its top has to land on the
        // caller's top offset, not at the scroll it was pinned from.
        platform::OffsetTarget pinned(&rt, 0.0f, topOffsetDip - scrollY);
        frame_.DrawPinnedHeaders(&pinned, scrollY);
    }
    rt.PopClip();

    // The app's caret cache reads the same records the frame answered
    // its own caret questions from: one entry per drawn block and cell.
    if (cache_) {
        for (const BlockLayout& bl : frame_.CaretBlocks()) cache_->Add(bl);
    }
    return height + topOffsetDip;
}

// --- Source view: the shell's clip and target hand off to the frame ---

float Renderer::MeasureSourceView(const std::string& src, float widthDip,
                                  float topOffsetDip) {
    if (!engine_ || !frameAdapters_) return 0.0f;
    SyncFrame();
    const float height = frame_.MeasureSourceView(src, widthDip);
    return height + topOffsetDip;
}

float Renderer::RenderSourceView(platform::RenderTarget& rt,
                                  const std::string& src, float widthDip,
                                  float viewportHeightDip, float scrollY,
                                  float topOffsetDip, float scrollX,
                                  const Selection* sel) {
    if (!dw_factory_ || !engine_ || !frameAdapters_) return topOffsetDip;
    SyncFrame();
    if (cache_) cache_->Clear();

    rt.PushClip(platform::Rect{0.0f, topOffsetDip, widthDip,
                               viewportHeightDip});
    float height = 0.0f;
    {
        platform::OffsetTarget top(&rt, 0.0f, topOffsetDip);
        frame_.SetRenderTarget(&top);
        if (sel && !sel->Empty()) {
            frame_.SetSelection(sel->Start(), sel->Start() + sel->Length(),
                                layout::ToColor(palette_.selectionBg));
        } else {
            frame_.SetSelection(0, 0, platform::Color{});
        }
        height = frame_.RenderSourceView(src, widthDip, scrollY, 0.0f,
                                         scrollX);
    }
    rt.PopClip();

    if (cache_) {
        for (const BlockLayout& bl : frame_.CaretBlocks()) cache_->Add(bl);
    }
    return height + topOffsetDip;
}


// --- SVG block rendering ---

void Renderer::ClearSvgCache() {
    // The shell's own cache is the print layout's SVG reader; the frame
    // keeps its own scenes and clears those too.
    for (auto& e : svg_cache_) {
        e.doc.Release();
    }
    svg_cache_.clear();
    // Inline bitmaps belong to the render target; drop them whenever the
    // target is recreated or the document changes.
    for (auto& e : img_cache_) {
        ImageHelper::ReleaseBitmap(e.bmp);
    }
    img_cache_.clear();
    // Intrinsic sizes are read from the files on disk, so a document change
    // (or a file the watcher reloaded) can make them stale. Dropping them
    // costs one header read per picture on the next measure.
    img_size_cache_.clear();
    frame_.ClearSvgCache();
}

bool Renderer::InlineImageSize(const std::string& url, float* w, float* h) {
    for (const auto& e : img_size_cache_) {
        if (e.url != url) continue;
        if (!e.known) return false;
        *w = e.w;
        *h = e.h;
        return true;
    }
    float iw = 0.0f, ih = 0.0f;
    bool known = false;
    std::string lower = url;
    for (auto& c : lower) {
        c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
    }
    // A remote picture is not fetched during measure: that would block the
    // UI thread on the network on the first paint. The draw pass fetches it
    // and RememberImageSize corrects the height on the next measure.
    if (lower.find("http://") == 0 || lower.find("https://") == 0) {
        return false;
    }
    const bool isSvg =
        (lower.size() > 4 && lower.substr(lower.size() - 4) == ".svg") ||
        (lower.find("data:image/svg+xml") == 0);
    if (isSvg) {
        const std::string text = ImageHelper::LoadSvgText(url, baseDir_);
        if (!text.empty()) known = svg::ReadSize(text, &iw, &ih);
    } else {
        known = ImageHelper::LoadImageSize(url, &iw, &ih, baseDir_);
    }
    if (img_size_cache_.size() >= 128) {
        img_size_cache_.erase(img_size_cache_.begin());
    }
    img_size_cache_.push_back({url, iw, ih, known});
    if (!known) return false;
    *w = iw;
    *h = ih;
    return true;
}

void Renderer::RememberImageSize(const std::string& url, float w, float h) {
    if (!(w > 0.0f) || !(h > 0.0f)) return;
    for (auto& e : img_size_cache_) {
        if (e.url == url) {
            e.w = w;
            e.h = h;
            e.known = true;
            return;
        }
    }
    if (img_size_cache_.size() >= 128) {
        img_size_cache_.erase(img_size_cache_.begin());
    }
    img_size_cache_.push_back({url, w, h, true});
}

bool Renderer::SvgLinkAt(float docX, float docY, std::string* href) const {
    // The shared frame recorded the areas of the last paint, in the space
    // it painted them in; it also knows the scroll it painted at.
    return frame_.SvgLinkAt(docX, docY, href);
}

svg::SvgDoc* Renderer::GetSvgDoc(const Node& n, float availW) {
    // The width only mattered to the old inline painter; the cache key is
    // the fence's place and its bytes.
    (void)availW;
    if (!d2d_ctx5_) return nullptr;

    // Check the cache by where the fence sits and by what it says
    const uint64_t rawHash = Fnv1aUtf32(n.raw);
    for (auto& e : svg_cache_) {
        if (e.srcOffset == n.srcOffset && e.rawHash == rawHash) {
            return &e.doc;
        }
    }

    // Cache miss: parse the SVG
    std::string utf8 = layout::Utf32ToUtf8(n.raw);
    if (utf8.empty()) return nullptr;

    SvgCacheEntry entry;
    entry.srcOffset = n.srcOffset;
    entry.rawHash = rawHash;
    // The picture path is the one a standalone .svg file takes, and it
    // needs the same two rewrites as every other SVG load: resolve
    // light-dark(), then recolour the diagram for the page it lands on.
    // The cache is cleared on a theme switch, so a doc parsed here never
    // outlives the appearance it was read in.
    utf8 = svg::PrepareSvgForAppearance(utf8, palette_.dark,
                                        Rgb24(palette_.pageBg),
                                        Rgb24(palette_.textPrimary));
    bool loaded = entry.doc.Load(d2d_ctx5_, utf8);
    diag::TraceFmt("SVGLOAD off=%u bytes=%zu ok=%d w=%.1f h=%.1f",
                   n.srcOffset, utf8.size(), loaded ? 1 : 0,
                   entry.doc.Width(), entry.doc.Height());
    if (!loaded) {
        return nullptr;
    }
    // A reader who opens a hundred documents should not keep a hundred
    // drawings alive.
    if (svg_cache_.size() >= 32) svg_cache_.clear();
    svg_cache_.push_back(std::move(entry));
    return &svg_cache_.back().doc;
}

// -----------------------------------------------------------------------------
// Mermaid flowchart preparation.
// -----------------------------------------------------------------------------

// The diagram labels' line box, as multiples of the label size: the same
// 1.3 box the page's reading measure is not. It is mermaid's metric, not
// the document's, so it lives here rather than in the theme.
static constexpr float kMermaidLabelHeightEm = 1.3f;
static constexpr float kMermaidLabelBaselineEm = 1.24f;

// Every diagram measure and paint entry asks the same shared preparation
// (src/mermaidrender.h): the label measure, the relaid flowchart and its
// cache, and the block kind switch. This shell brings the label face and
// the 1.3 em line box the flowchart measure has always used. The paint
// itself is the shared painter's, all five kinds.

// Note: layout is computed once at parse time (parser.cpp) and stored on
// Node::mermaid_layout, so we never re-run layout on WM_PAINT. Height is
// derived through mermaid::MeasureLayoutHeight so measure and paint agree.
std::shared_ptr<mermaid::LaidOutFlowchart> Renderer::GetMermaidLayout(
        const Node& n) const {
    const LayoutMetrics base = BaseMetrics();
    MermaidLabelMeasure ctx;
    ctx.engine = engine_;
    ctx.font.family = textenc::WideToUtf8(std::wstring(base.bodyFont));
    ctx.font.size = base.bodyFontSize * kPtToDip;
    ctx.box.heightEm = kMermaidLabelHeightEm;
    ctx.box.baselineEm = kMermaidLabelBaselineEm;
    return MermaidRelaidFlowchart(n, engine_, &ctx, &mermaid_layout_cache_,
                                  zoom_);
}
