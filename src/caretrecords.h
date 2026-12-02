#pragma once

// One caret record, built from the block's drawn lines.
//
// The caret seam speaks UTF-16 code units, and the layout cache keeps one
// BlockLayout per drawn block and per table cell. Both ports have those
// three facts: the lines the walk measured, the region's rendered byte to
// source map, and the region's geometry. This builder turns them into the
// entry, so a caret record has one shape and one filler on both ports
// instead of one per renderer.
//
// The index space is the one the seam speaks: each code point of the drawn
// text takes one unit, or two when it is a surrogate pair, and its source
// bytes come from the region's own rendered byte map. Converting here,
// once per layout, is what keeps every caret question on the shared model.
// A region with no drawn text keeps one addressable position, the sentinel
// the shared caret model parks a caret at.

#include <cstdint>
#include <string>
#include <vector>

#include "dom.h"
#include "layout/selection_rects.h"
#include "layoutcache.h"
#include "platform/seams.h"

namespace caret {

// The caret's block: the seam's portable lines for the record's own line
// boxes, and the engine's own per line answer for the one question the
// portable lines cannot answer honestly, where inside a run a character
// boundary sits. The portable answer spreads a run's advance evenly over
// its characters, which on a proportional face puts the caret inside a wide
// glyph (an m is the visible case). The engine measured those very lines,
// so its answer is the drawn advance and it never disagrees with the
// wrapping the painter used.
class CaretLayout final : public platform::TextLayout {
public:
    CaretLayout(platform::TextLayoutHandle lines, platform::TextEngine* engine,
                std::vector<uint32_t> u16ToSrc)
        : lines_(std::move(lines)),
          engine_(engine),
          u16ToSrc_(std::move(u16ToSrc)) {}

    float Width() const override { return lines_->Width(); }
    float Height() const override { return lines_->Height(); }
    const std::vector<platform::TextLine>* Lines() const override {
        return lines_->Lines();
    }
    float LineX(const platform::TextLine& line) const override {
        return lines_->LineX(line);
    }
    uint32_t LineCount() const override { return lines_->LineCount(); }
    float LineHeightAt(uint32_t lineIndex) const override {
        return lines_->LineHeightAt(lineIndex);
    }
    bool LineTextRange(uint32_t lineIndex, float layoutWidth,
                       uint32_t* outStart, uint32_t* outEnd) const override {
        return lines_->LineTextRange(lineIndex, layoutWidth, outStart, outEnd);
    }
    platform::TextHit HitTestPoint(float x, float y) const override {
        return lines_->HitTestPoint(x, y);
    }
    platform::TextHit CaretAtOffset(uint32_t textPosition) const override {
        platform::TextHit hit = lines_->CaretAtOffset(textPosition);
        const std::vector<platform::TextLine>* lines = lines_->Lines();
        if (!engine_ || !lines || lines->empty() || u16ToSrc_.empty()) return hit;

        // The line the position is on, from the same ranges the portable
        // answer used, and the byte the position names inside it.
        uint32_t lineIndex = 0;
        uint32_t lineStart = 0;
        uint32_t lineEnd = 0;
        float layoutWidth = lines_->Width();
        bool found = false;
        for (uint32_t i = 0; i < lines->size(); ++i) {
            uint32_t start = 0;
            uint32_t end = 0;
            if (!lines_->LineTextRange(i, layoutWidth, &start, &end)) continue;
            lineIndex = i;
            if (textPosition < end || i + 1 == lines->size()) {
                lineStart = start;
                lineEnd = end;
                found = true;
                break;
            }
        }
        (void)lineEnd;
        if (!found || lineStart >= u16ToSrc_.size()) return hit;

        const uint32_t lineSrc = u16ToSrc_[lineStart];
        // The line's own byte length: a caret at the end of the block or of
        // a wrapped line sits past the last drawn character, and its byte is
        // that length, not the start of the last character (which would step
        // the caret back onto the glyph it just left).
        uint32_t lineBytes = 0;
        for (const platform::GlyphRun& run : (*lines)[lineIndex].runs) {
            lineBytes += static_cast<uint32_t>(run.text.size());
        }
        uint32_t inLine = lineBytes;
        if (textPosition < u16ToSrc_.size()) {
            const uint32_t src = u16ToSrc_[textPosition];
            inLine = src > lineSrc ? src - lineSrc : 0;
            if (inLine > lineBytes) inLine = lineBytes;
        }

        const platform::Rect rect =
            engine_->OffsetToRect((*lines)[lineIndex], inLine);
        hit.x = lines_->LineX((*lines)[lineIndex]) + rect.x;
        hit.trailing = false;
        return hit;
    }
    uint32_t SnapCaretOffset(uint32_t textPosition) const override {
        return lines_->SnapCaretOffset(textPosition);
    }

private:
    platform::TextLayoutHandle lines_;
    platform::TextEngine* engine_ = nullptr;
    std::vector<uint32_t> u16ToSrc_;
};

// The height of a region: the sum of its line boxes, or the empty height
// when it draws no line at all (a cell keeps its row's height).
inline float LinesHeight(const std::vector<platform::TextLine>& lines,
                         float emptyHeight) {
    float height = 0.0f;
    for (const platform::TextLine& line : lines) height += line.height;
    return height > 0.0f ? height : emptyHeight;
}

// The record of one drawn region. `height` is used as given (`emptyHeight`
// at the call site: the row height of a cell that draws nothing, zero for
// a text block). `visToSrc` and `visToSrcEnd` are indexed by the region's
// rendered UTF-8 bytes; a short or missing entry falls back to the start
// of the region.
inline BlockLayout Record(const std::vector<platform::TextLine>& lines,
                          float x, float y, float width, float height,
                          uint32_t srcOffset, uint32_t srcLength,
                          uint32_t srcCellStart, uint32_t srcCellEnd,
                          bool isTableCell, ColumnAlign align, float trackX,
                          size_t nodeIndex, float fontHeight,
                          const std::vector<uint32_t>& visToSrc,
                          const std::vector<uint32_t>& visToSrcEnd,
                          platform::TextEngine* engine = nullptr) {
    BlockLayout bl;
    bl.x = x;
    bl.y = y;
    bl.width = width;
    bl.height = height;
    bl.srcOffset = srcOffset;
    bl.srcLength = srcLength;
    bl.textStartOffset = srcOffset;
    bl.srcCellStart = srcCellStart;
    bl.srcCellEnd = srcCellEnd;
    bl.isTableCell = isTableCell;
    bl.trackX = trackX;
    bl.nodeIndex = nodeIndex;
    bl.fontHeight = fontHeight;

    platform::TextAlign textAlign = platform::TextAlign::Left;
    if (align == ColumnAlign::Center) {
        textAlign = platform::TextAlign::Center;
    } else if (align == ColumnAlign::Right) {
        textAlign = platform::TextAlign::Right;
    }
    // A region that draws no line keeps no layout: the empty cell's caret
    // parks at the sentinel below, and the painter has nothing to draw.
    platform::TextLayoutHandle linesLayout;
    if (!lines.empty()) {
        linesLayout = platform::MakeLineLayout(lines, width, textAlign);
        uint32_t vis = 0;
        for (const platform::TextLine& line : lines) {
            for (const platform::GlyphRun& run : line.runs) {
                const std::string& text = run.text;
                for (size_t i = 0; i < text.size();) {
                    const size_t len = layout::Utf8CharLen(text, i);
                    uint32_t start = srcOffset;
                    uint32_t end = srcOffset;
                    if (vis < visToSrc.size()) {
                        start = visToSrc[vis];
                        end = vis < visToSrcEnd.size()
                            ? visToSrcEnd[vis]
                            : start + static_cast<uint32_t>(len);
                    }
                    const uint32_t units = len == 4 ? 2u : 1u;
                    for (uint32_t k = 0; k < units; ++k) {
                        bl.u16ToSrc.push_back(start);
                        bl.u16ToSrcEnd.push_back(end);
                    }
                    vis += static_cast<uint32_t>(len);
                    i += len;
                }
            }
        }
    }

    // A region with no drawn text keeps one addressable position, the
    // sentinel the shared caret model parks a caret at.
    if (bl.u16ToSrc.empty()) {
        bl.u16ToSrc.push_back(srcOffset);
        bl.u16ToSrcEnd.push_back(srcOffset);
    }

    // The caret answers its advances from the engine that measured these
    // lines, so a boundary inside a run sits on the drawn glyph edge. The
    // record's own map is handed over with it: it is the position space the
    // seam speaks, not a second layout that could wrap differently.
    if (engine && linesLayout) {
        bl.layout = std::make_shared<CaretLayout>(
            std::move(linesLayout), engine, bl.u16ToSrc);
    } else {
        bl.layout = std::move(linesLayout);
    }
    return bl;
}

}  // namespace caret
