// The shared layout walk for the first block types of plan Batch 3:
// the thematic break and the heading. The measuring rules are ported
// from the two renderers, which had them in parallel; the numbers
// agree with both, and from now on there is one place to change them.

#include "layout/document_layout.h"

#include "blockspacing.h"
#include "layout/text_runs.h"

#include <algorithm>
#include <string>
#include <vector>

namespace layout {
namespace {

// A heading with no text of its own still owns its line. One blank run at
// the heading's own size keeps the band, the hairline the style puts under
// an H1 or H2, and a rect the caret can sit in: the same rule a blank
// paragraph follows, at the heading's metrics instead of the body's.
std::vector<platform::GlyphRun> EmptyHeadingRuns(
    const LayoutInput& in, float size, bool bold, const ThemeColor& color,
    const char* family) {
    Node blank;
    InlineBlock child;
    child.kind = InlineKind::Text;
    child.text = U" ";
    blank.children.push_back(child);
    return BuildRuns(blank, size, bold, false, ToColor(color), false, family,
                     in.metrics->codeFontSize, in.palette->link,
                     in.metrics->linkUnderline);
}

}  // namespace

LaidBlock LayoutBreak(const LayoutCtx& ctx, const Node& node,
                      uint32_t nodeIndex, float* y) {
    const LayoutInput& in = *ctx.in;
    LaidBlock block;
    block.kind = BlockKind::ThematicBreak;
    block.nodeIndex = nodeIndex;
    block.x = 0.0f;
    block.width = in.contentWidth;
    block.srcOffset = node.contentOffset;
    block.srcLength = node.contentLength;

    // The rule is the whole block: GitHub's .25em bar, or the style's
    // own thickness.
    display::FillRect rule;
    rule.rect.x = 0.0f;
    rule.rect.y = *y;
    rule.rect.width = in.contentWidth;
    rule.rect.height = ctx.in->metrics->thematicBreakThickness * in.zoom;
    rule.color = ToColor(ctx.in->palette->rule);
    ctx.list->items.push_back(rule);
    *y += rule.rect.height;

    block.height = rule.rect.height;
    block.y = *y - block.height;
    return block;
}

LaidBlock LayoutHeading(const LayoutCtx& ctx, const Node& node,
                        uint32_t nodeIndex, float* y) {
    const LayoutMetrics& m = *ctx.in->metrics;
    const LayoutInput& in = *ctx.in;
    LaidBlock block;
    block.kind = BlockKind::Heading;
    block.level = node.level;
    block.nodeIndex = nodeIndex;
    block.x = 0.0f;
    block.width = in.contentWidth;
    block.srcOffset = node.contentOffset;
    block.srcLength = node.contentLength;

    const int level =
        node.level < 1 ? 1 : (node.level > 6 ? 6 : node.level);
    const float size = m.headingSizes[level];
    // The smallest heading reads muted, like a caption.
    const ThemeColor headingColor =
        level >= 6 ? ctx.in->palette->quoteText
                   : ctx.in->palette->heading;
    // The style names the face per level: the semibold body face
    // (nullptr), or a family such as the serif the Wikipedia style
    // sets its H1 and H2 in, with its own weight.
    const char* headingFamily = m.headingFamily[level]
                                    ? m.headingFamily[level]
                                    : kSemiboldBodyFont;
    const std::vector<platform::GlyphRun> runs =
        BuildRuns(node, size, m.headingBold[level], false,
                  ToColor(headingColor), false, headingFamily,
                  m.codeFontSize, ctx.in->palette->link, m.linkUnderline);
    // An empty heading ("#" on its own line) keeps one blank run so the
    // block has a line: it is where the caret lands and where the style's
    // hairline belongs, the same way a browser draws an empty h1.
    std::vector<platform::GlyphRun> drawnRuns = runs;
    if (drawnRuns.empty()) {
        drawnRuns = EmptyHeadingRuns(in, size, m.headingBold[level],
                                     headingColor, headingFamily);
    }
    // No BeginLayout here. The pass brackets the engine once, in
    // LayoutDocument, and an engine that drops the measurements of the
    // pass before it answers the lines above this heading with an empty
    // hit test: a click in such a line landed at its start, and the
    // caret could not be drawn anywhere inside it.
    std::vector<platform::TextLine> lines =
        in.engine->MeasureWrapped(drawnRuns, in.contentWidth, 0.0f);
    ApplyLineSpacing(&lines, size, m.headingLineHeight, in.zoom, in.engine);

    float textHeight = 0.0f;
    RunSpanCursor spans(drawnRuns, SpanRuns(node));
    for (const platform::TextLine& line : lines) {
        display::Text item;
        item.x = 0.0f;
        item.top = *y;
        item.line = line;
        item.srcOffset = node.contentOffset;
        item.srcLength = node.contentLength;
        item.runSpans = spans.ForLine(line);
        ctx.list->items.push_back(item);
        *y += line.height;
        textHeight += line.height;
    }
    block.lines = lines;

    // The hairline under an H1 or H2: .3em of padding plus a one point
    // border, inside the block so the gap after the heading stays the
    // CSS margin.
    if (level <= 2 && !lines.empty() && m.headingRuleThickness > 0.0f) {
        const float pad =
            m.headingRulePadRatio * size * kPtToDip * in.zoom;
        display::FillRect rule;
        rule.rect.x = 0.0f;
        rule.rect.y = *y + pad;
        rule.rect.width = in.contentWidth;
        rule.rect.height = m.headingRuleThickness * in.zoom;
        rule.color = ToColor(ctx.in->palette->rule);
        ctx.list->items.push_back(rule);
        *y += pad + rule.rect.height;
        textHeight += pad + rule.rect.height;
    }

    block.height = textHeight;
    block.y = *y - block.height;
    return block;
}

DocumentLayout LayoutDocument(const LayoutInput& in) {
    DocumentLayout out;
    if (!in.doc || !in.metrics || !in.palette || !in.engine) return out;

    const LayoutMetrics& m = *in.metrics;

    // The pass begins here: the engine may drop the measurements of
    // the pass before it, so its retained lines answer hit tests
    // against the layout that is about to be made.
    in.engine->BeginLayout();

    // The document column starts at the top left of the content area;
    // the outer gutter riding the painter's translate.
    float curY = 0.0f;
    // One column width for the whole document, decided before the first
    // row and never changed by a scroll or a fold.
    linegutter::Metrics lineGutter;
    const bool hasLineGutter =
        in.doc->lineNumbers && in.doc->sourceMaxLine > 0;
    if (hasLineGutter) {
        lineGutter = linegutter::Measure(in.doc->sourceMaxLine, m, in.engine,
                                         in.zoom);
    }
    bool havePrev = false;
    BlockKind prev = BlockKind::Paragraph;

    for (uint32_t i = 0; i < in.doc->nodes.size(); ++i) {
        const Node& node = in.doc->nodes[i];

        // The parser inserts a virtual blank paragraph next to a list so
        // the caret has somewhere to land on that source line while
        // editing. While reading there is no caret to place there, and
        // next to a list the blank line is not a block anyone reads:
        // skip it so the margin collapse sees the list and its real
        // neighbor directly, with no extra gap for an invisible line.
        // A blank line elsewhere (say, alone in an empty document)
        // still gets its reading strip: it is the only content there
        // is, not a line the list layout owns. Leaving havePrev/prev
        // untouched when skipped means the next owned block's gap is
        // still measured against its true predecessor.
        const bool blankNextToList = node.block == BlockKind::Paragraph &&
            node.virtualEmptyParagraph &&
            ((havePrev && prev == BlockKind::List) ||
             (i + 1 < in.doc->nodes.size() &&
              in.doc->nodes[i + 1].block == BlockKind::List));
        if (blankNextToList && !in.editing) {
            continue;
        }

        // While editing the block stays, because the caret has to be able
        // to sit on that source line. It draws no ink, though: the walk
        // lays it out as the bare strip paragraph_layout gives it, at the
        // list's own edge, and leaves the predecessor on the list, so the
        // next block keeps the gap it has while reading. The modes then
        // differ by the strip's few points, not by an empty row.
        if (blankNextToList) {
            LayoutCtx strip;
            strip.in = &in;
            strip.list = &out.list;
            out.blocks.push_back(LayoutParagraph(strip, node, i, &curY));
            continue;
        }

        // The block kinds this module owns. Everything else still
        // belongs to the renderers, one block type at a time. A
        // skipped kind is remembered anyway, because the gap of the
        // next owned block is measured from its real predecessor,
        // the same gap the renderers give over the full node list.
        const bool owned =
            node.block == BlockKind::ThematicBreak ||
            node.block == BlockKind::Heading ||
            node.block == BlockKind::Paragraph ||
            node.block == BlockKind::List ||
            node.block == BlockKind::BlockQuote ||
            node.block == BlockKind::CodeBlock ||
            node.block == BlockKind::Table ||
            node.block == BlockKind::MermaidFlowchart ||
            node.block == BlockKind::MermaidPie ||
            node.block == BlockKind::MermaidSequence ||
            node.block == BlockKind::MermaidGantt ||
            node.block == BlockKind::MermaidState ||
            node.block == BlockKind::JsonRow;
        if (!owned) {
            havePrev = true;
            prev = node.block;
            continue;
        }

        if (havePrev) curY += GapForTransition(prev, node.block, m);
        havePrev = true;
        prev = node.block;

        LayoutCtx ctx;
        ctx.in = &in;
        ctx.list = &out.list;
        ctx.lineGutter = lineGutter;
        ctx.hasLineGutter = hasLineGutter;

        LaidBlock block;
        switch (node.block) {
            case BlockKind::ThematicBreak:
                block = LayoutBreak(ctx, node, i, &curY);
                break;
            case BlockKind::Heading:
                block = LayoutHeading(ctx, node, i, &curY);
                break;
            case BlockKind::Paragraph:
                block = LayoutParagraph(ctx, node, i, &curY);
                break;
            case BlockKind::List:
                block = LayoutListBlock(ctx, node, i, &curY);
                break;
            case BlockKind::BlockQuote:
                block = LayoutQuote(ctx, node, i, &curY);
                break;
            case BlockKind::CodeBlock:
                // A standalone svg fence is the picture form; the code
                // card only when the size is unknown or the caller
                // holds the caret inside the fence.
                if (node.lang == "svg") {
                    block = LayoutSvgBlock(ctx, node, i, &curY);
                    break;
                }
                block = LayoutCodeBlock(ctx, node, i, &curY);
                break;
            case BlockKind::MermaidFlowchart:
            case BlockKind::MermaidPie:
            case BlockKind::MermaidSequence:
            case BlockKind::MermaidGantt:
            case BlockKind::MermaidState:
                block = LayoutMermaidBlock(ctx, node, i, &curY);
                break;
            case BlockKind::Table:
                block = LayoutTableBlock(ctx, node, i, &curY);
                break;
            case BlockKind::JsonRow:
                block = LayoutJsonRow(ctx, node, i, &curY);
                break;
            default:
                break;
        }
        // A JSON row that opens a container carries its fold mark: the
        // walk collects them so a shell answers a press with one lookup.
        if (block.jsonToggle) {
            JsonToggle toggle;
            toggle.rect = block.jsonToggleRect;
            toggle.path = block.jsonPath;
            out.jsonToggles.push_back(std::move(toggle));
        }
        out.blocks.push_back(block);
    }

    out.list.height = curY;
    float widest = in.contentWidth;
    for (const LaidBlock& block : out.blocks) {
        widest = (std::max)(widest, block.x + block.width);
    }
    out.list.width = widest;
    return out;
}

}  // namespace layout
