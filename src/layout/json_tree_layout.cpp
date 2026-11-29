// The shared layout of one row of a .json document's tree.
//
// A row is not a paragraph: the tree gives it an indent from its depth
// and a disclosure mark in the gutter to its left, and the row's own
// bytes carry no leading spaces because indentation is layout, not
// data. The thread of colours is the one a ```json fence already uses
// (Palette::jsonKey and its three neighbours), so a key, a string, a
// number and a literal read apart the same way they did in the fence,
// and there is no card behind the tree: a .json file is drawn as data,
// not as a code specimen.

#include "layout/document_layout.h"
#include "layout/text_runs.h"

#include <string>
#include <vector>

namespace layout {
namespace {

// The indent of one depth, in ems of the code face: two monospace
// characters, the step the pretty printer itself uses, so a row's
// indent and its text sit the way the text file reads.
constexpr float kJsonIndentEm = 1.2f;
// The disclosure mark's half width and height, in ems. It is a little
// smaller than the text so it reads as a marker, not a glyph.
constexpr float kJsonMarkEm = 0.26f;

platform::Color InkFor(JsonInk ink, const Palette& p) {
    switch (ink) {
        case JsonInk::Key: return ToColor(p.jsonKey);
        case JsonInk::String: return ToColor(p.jsonString);
        case JsonInk::Number: return ToColor(p.jsonNumber);
        case JsonInk::Literal: return ToColor(p.jsonLiteral);
        case JsonInk::Punct: break;
    }
    return ToColor(p.textPrimary);
}

std::vector<platform::GlyphRun> RowRuns(const Node& node,
                                        const LayoutMetrics& m,
                                        const Palette& p) {
    std::vector<platform::GlyphRun> runs;
    for (const JsonSpan& span : node.jsonSpans) {
        if (span.text.empty()) continue;
        platform::GlyphRun run;
        run.text = span.text;
        run.font = fontSpecific(m.codeFontSize, false, false, true, kCodeFont);
        run.color = InkFor(span.ink, p);
        runs.push_back(std::move(run));
    }
    return runs;
}

}  // namespace

LaidBlock LayoutJsonRow(const LayoutCtx& ctx, const Node& node,
                        uint32_t nodeIndex, float* y) {
    const LayoutInput& in = *ctx.in;
    const LayoutMetrics& m = *in.metrics;
    LaidBlock block;
    block.kind = BlockKind::JsonRow;
    block.nodeIndex = nodeIndex;
    block.srcOffset = node.contentOffset;
    block.srcLength = node.contentLength;
    block.jsonPath = node.jsonPath;

    const float em = m.codeFontSize * kPtToDip * in.zoom;
    const float step = em * kJsonIndentEm;
    const float gutter = step;
    const float numbersWidth = ctx.hasLineGutter ? ctx.lineGutter.width : 0.0f;
    block.x = numbersWidth + gutter + step * static_cast<float>(node.jsonDepth);
    block.width = in.contentWidth - block.x;
    if (block.width < 1.0f) block.width = 1.0f;

    std::vector<platform::GlyphRun> runs = RowRuns(node, m, *in.palette);
    std::vector<platform::TextLine> lines =
        in.engine->MeasureWrapped(runs, block.width, 0.0f);
    ApplyLineSpacing(&lines, m.codeFontSize, m.codeLineHeight, in.zoom,
                     in.engine);

    float height = 0.0f;
    for (const platform::TextLine& line : lines) height += line.height;

    // The disclosure mark sits in the gutter to the left of the row's
    // own text, centred on the first line. Open points down, folded
    // points right, the two shapes every tree view uses.
    if (node.jsonCanCollapse) {
        const float mark = em * kJsonMarkEm;
        const float cx = block.x - step * 0.55f;
        const float firstHeight = lines.empty() ? em : lines.front().height;
        const float cy = *y + firstHeight * 0.5f;
        display::FillPolygon triangle;
        if (node.jsonCollapsed) {
            triangle.points = {platform::Point{cx - mark, cy - mark},
                               platform::Point{cx - mark, cy + mark},
                               platform::Point{cx + mark, cy}};
        } else {
            triangle.points = {platform::Point{cx - mark, cy - mark * 0.7f},
                               platform::Point{cx + mark, cy - mark * 0.7f},
                               platform::Point{cx, cy + mark * 1.3f}};
        }
        triangle.color = ToColor(in.palette->textMuted);
        ctx.list->items.push_back(triangle);

        // The hit area is wider than the mark, the way a tree view
        // gives the reader a target a finger can find: the whole gutter
        // cell the mark lives in, as tall as the row's first line.
        block.jsonToggle = true;
        block.jsonToggleRect = platform::Rect{
            block.x - step, *y, step, firstHeight};
    }

    // One Text item per measured line, the bytes walking the row in
    // order: the paragraph rule, and the same rule the caret map reads.
    float lineY = *y;
    for (const platform::TextLine& line : lines) {
        display::Text item;
        item.x = block.x;
        item.top = lineY;
        item.line = line;
        item.srcOffset = node.contentOffset;
        item.srcLength = node.contentLength;
        ctx.list->items.push_back(item);
        lineY += line.height;
    }

    // The row's source line, in the document's column. A folded row keeps
    // its own number and the rows under it are gone, numbers and all.
    if (ctx.hasLineGutter && node.sourceLine > 0) {
        linegutter::Mark mark;
        mark.line = node.sourceLine;
        mark.top = *y;
        mark.height = lines.empty() ? em : lines.front().height;
        if (!lines.empty()) mark.ascent = lines.front().ascent;
        linegutter::Append(ctx.lineGutter, {mark}, m, *in.palette, in.engine,
                           ctx.list);
    }

    block.lines = std::move(lines);
    block.height = height;
    *y += height;
    block.y = *y - height;
    return block;
}

bool JsonToggleAt(const std::vector<JsonToggle>& toggles, float docX,
                  float docY, std::string* path) {
    for (const JsonToggle& toggle : toggles) {
        const platform::Rect& r = toggle.rect;
        if (docX < r.x || docX >= r.x + r.width) continue;
        if (docY < r.y || docY >= r.y + r.height) continue;
        if (path) *path = toggle.path;
        return true;
    }
    return false;
}

}  // namespace layout
