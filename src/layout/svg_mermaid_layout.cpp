// The shared charging of the picture blocks of plan Batch 3.2 step 7:
// the standalone SVG fence and the three Mermaid fences. Both entry
// points RESERVE the room of the picture; the renderers keep the
// drawing, because the SVG parsers and the mermaid painters are
// platform code.
//
// SVG, the picture form of a CodeBlock whose info string is "svg". It
// is a page image, not a code specimen: normally natural size times the
// zoom, but a data-fit-document="width" SVG fits the document column at
// 100% and still honours zoom. The natural size comes from the LayoutInput image
// size seam under the url convention "svg:" plus the raw fence text:
// the caller owns the parse and the cache and answers ImageSize over
// that string. An unknown size or a failed parse charges the code
// card instead, through LayoutCodeBlock, the fallback both renderers
// take for an SVG document that will not load (renderer.cpp 2569-2591).
//
// The caret: LayoutInput has no notion of one, so LayoutSvgBlock always
// lays out the picture form. The caller that can see the caret picks
// layout::LayoutCodeBlock for the fence it sits in while editing, the
// same code view the renderers switch to, and routes here only a
// stand alone .svg file's fence, another caller fact layout cannot see.
//
// Mermaid: the three kinds charge from the layouts of the node,
// mermaid_pie and mermaid_seq always, a flowchart through the relaid
// the calling renderer's painter will draw, which arrives on the
// LayoutInput flowchartRelaid seam. Without a hook, or on an empty
// answer, the provisional layout the parser left on the node keeps the
// room. The charged room and the painted ink are then one story on
// both platforms: each painter draws the very layout it handed over,
// its own diagram engine's metrics, and the walk charges that band.
// A node with no layout at all, because mermaid_source never measured
// up, keeps the 100 DIP placeholder and no width, so the block still
// holds its room. Mermaid blocks emit NO display items: the renderers
// keep painting the diagrams themselves from the node layouts.

#include "layout/document_layout.h"
#include "layout/text_runs.h"
#include "mermaid/layout_cache.h"

#include <algorithm>
#include <string>

namespace layout {
namespace {

// The url identity of a standalone SVG fence under the image size
// callback: the "svg:" convention in front of the raw fence text,
// verbatim, the string the caller's parser consumes, so its cache can
// key the parsed document by it.
std::string SvgUrlOf(const Node& node) {
    return "svg:" + Utf32ToUtf8(node.raw);
}

// The width a mermaid diagram is measured against. The split is the
// shared one: a flowchart fits into the column less twice the block pad,
// a pie and a sequence take the full column, because their painters do.
float MermaidMeasureWidth(const mermaid::MermaidRender& diagram,
                          float width) {
    const float pad = mermaid::kMermaidBlockPad;
    if (diagram.kind != mermaid::MermaidKind::Flowchart) return width;
    return width > 2.0f * pad ? width - 2.0f * pad : 0.0f;
}

// The natural width of the diagram kind at hand, or negative when the
// layout is absent.
float MermaidNaturalWidth(const mermaid::MermaidRender& diagram) {
    switch (diagram.kind) {
        case mermaid::MermaidKind::Pie:
            return diagram.pie ? static_cast<float>(diagram.pie->width)
                               : -1.0f;
        case mermaid::MermaidKind::Sequence:
            return diagram.seq ? static_cast<float>(diagram.seq->width)
                               : -1.0f;
        case mermaid::MermaidKind::Gantt:
            return diagram.gantt ? static_cast<float>(diagram.gantt->width)
                                 : -1.0f;
        case mermaid::MermaidKind::State:
            return diagram.state ? static_cast<float>(diagram.state->width)
                                 : -1.0f;
        case mermaid::MermaidKind::Flowchart:
        default:
            return diagram.flow ? static_cast<float>(diagram.flow->width)
                                : -1.0f;
    }
}

}  // namespace

LaidBlock LayoutSvgBlock(const LayoutCtx& ctx, const Node& node,
                         uint32_t nodeIndex, float* y) {
    const LayoutInput& in = *ctx.in;
    const LayoutMetrics& m = *in.metrics;

    ImageSize size;
    if (node.lang == "svg" && in.imageSize) {
        size = in.imageSize(SvgUrlOf(node));
    }

    // No svg fence, or no answer with a positive size yet: the block
    // is the code specimen the fence is, measured and painted by the
    // shared code path. Everything below charges the picture instead.
    if (node.lang != "svg" || !size.known || size.width <= 0.0f ||
        size.height <= 0.0f) {
        return LayoutCodeBlock(ctx, node, nodeIndex, y);
    }

    LaidBlock block;
    block.kind = BlockKind::CodeBlock;
    block.nodeIndex = nodeIndex;
    block.x = 0.0f;
    block.srcOffset = node.contentOffset;
    block.srcLength = node.contentLength;

    // A standalone .svg is normally a page image at its natural size.
    // Backlog maps opt in with data-fit-document="width": at 100% they use
    // the available document column instead of forcing horizontal scroll,
    // while the user's zoom still scales that fitted view.
    float baseWidth = size.width;
    if (node.raw.find(U"data-fit-document=\"width\"") != std::u32string::npos ||
        node.raw.find(U"data-fit-document='width'") != std::u32string::npos) {
        const float available = in.contentWidth - 2.0f * m.codePad;
        if (available > 0.0f) baseWidth = std::min(baseWidth, available);
    }
    const float drawScale = baseWidth / size.width;
    const float drawnW = baseWidth * in.zoom;
    const float drawnH = size.height * drawScale * in.zoom;
    const float blockH = drawnH + 2.0f * m.codePad;

    // The picture is one handle free Vector image, carried by the
    // list for a painter to resolve against its own SVG cache. The
    // renderers draw the document themselves today; an item painted
    // straight from this record lands at the same place.
    display::Image item;
    item.url = SvgUrlOf(node);
    item.kind = platform::ImageKind::Vector;
    item.rect.x = m.codePad;
    item.rect.y = *y + m.codePad;
    item.rect.width = drawnW;
    item.rect.height = drawnH;
    item.naturalWidth = size.width;
    item.naturalHeight = size.height;
    ctx.list->items.push_back(item);

    block.y = *y;
    block.width = drawnW + 2.0f * m.codePad;
    block.height = blockH;
    *y += blockH;
    return block;
}

LaidBlock LayoutMermaidBlock(const LayoutCtx& ctx, const Node& node,
                             uint32_t nodeIndex, float* y) {
    const LayoutInput& in = *ctx.in;

    LaidBlock block;
    block.kind = node.block;
    block.nodeIndex = nodeIndex;
    block.x = 0.0f;
    block.srcOffset = node.contentOffset;
    block.srcLength = node.contentLength;

    // The layouts of the parse, never a second pass: pie and sequence
    // arrive measured at parse time, a flowchart keeps the provisional
    // layout the parser produced. The re-layout through the text
    // engine is the mac renderer's own step, one this module skips on
    // purpose; see the file comment.
    mermaid::MermaidRender diagram;
    switch (node.block) {
        case BlockKind::MermaidPie:
            diagram.kind = mermaid::MermaidKind::Pie;
            diagram.pie = node.mermaid_pie;
            break;
        case BlockKind::MermaidSequence:
            diagram.kind = mermaid::MermaidKind::Sequence;
            diagram.seq = node.mermaid_seq;
            break;
        case BlockKind::MermaidGantt:
            diagram.kind = mermaid::MermaidKind::Gantt;
            diagram.gantt = node.mermaid_gantt;
            break;
        case BlockKind::MermaidState:
            diagram.kind = mermaid::MermaidKind::State;
            diagram.state = node.mermaid_state;
            break;
        default:
            diagram.kind = mermaid::MermaidKind::Flowchart;
            diagram.flow = node.mermaid_layout;
            break;
    }

    // The band holds the relaid the painter will draw when the caller
    // answers one, the same layout object its paint path measured and
    // cached for this fence; the parse provisional layout keeps the
    // room when no relaid comes back, a painter without its diagram
    // engine or a fence that never measured up.
    if (node.block == BlockKind::MermaidFlowchart && in.flowchartRelaid) {
        if (std::shared_ptr<mermaid::LaidOutFlowchart> relaid =
                in.flowchartRelaid(node)) {
            if (!relaid->nodes.empty()) diagram.flow = relaid;
        }
    }

    const float natural = MermaidNaturalWidth(diagram);
    block.y = *y;
    if (natural >= 0.0f) {
        const float measureW =
            MermaidMeasureWidth(diagram, in.contentWidth);
        const float measured =
            mermaid::MeasureMermaidHeight(diagram, in.zoom, measureW);
        // The measure can answer nothing for a zero height diagram;
        // both renderers then keep the 100 DIP placeholder.
        block.height = measured > 0.0f ? measured : 100.0f;
        // The width contribution, like the widest right rule the mac
        // renderer keeps for a picture: the natural width shrunk to
        // the measure width when wider, never below 1:1, plus the two
        // block pads.
        float fit = 1.0f;
        if (measureW > 0.0f) fit = std::min(1.0f, measureW / natural);
        block.width = 2.0f * mermaid::kMermaidBlockPad + natural * fit;
    } else {
        // No layout at all: the placeholder room, no width. The gap
        // walk and the caret still see a charged block record.
        block.height = 100.0f;
        block.width = 0.0f;
    }
    *y += block.height;
    return block;
}

}  // namespace layout
