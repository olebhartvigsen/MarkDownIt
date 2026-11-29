#include "linegutter.h"

#include <string>
#include <vector>

#include "layout/text_runs.h"

namespace linegutter {
namespace {

platform::FontSpec NumberFont(const LayoutMetrics& m) {
    return layout::fontSpecific(m.codeFontSize, false, false, true,
                                layout::kCodeFont);
}

}  // namespace

int DigitsFor(uint32_t maxLine) {
    int digits = 1;
    while (maxLine >= 10) {
        maxLine /= 10;
        ++digits;
    }
    return digits;
}

Metrics Measure(uint32_t maxLine, const LayoutMetrics& metrics,
                platform::TextEngine* engine, float zoom) {
    Metrics gutter;
    gutter.zoom = zoom;
    if (maxLine == 0 || engine == nullptr) return gutter;
    gutter.digits = DigitsFor(maxLine);
    // The width of the widest number the document can show, measured in
    // the code face the numbers are drawn in. One measurement decides the
    // column, so it never moves while the reader scrolls.
    std::vector<platform::GlyphRun> runs;
    platform::GlyphRun run;
    run.text.assign(static_cast<std::size_t>(gutter.digits), '0');
    run.font = NumberFont(metrics);
    runs.push_back(run);
    const std::vector<platform::TextLine> lines =
        engine->MeasureWrapped(runs, 1.0e6f, 0.0f);
    float digitsWidth = 0.0f;
    if (!lines.empty()) digitsWidth = lines.front().width;
    gutter.pad = metrics.codePad * 0.5f;
    gutter.width = digitsWidth + 2.0f * gutter.pad;
    return gutter;
}

void Append(const Metrics& gutter, const std::vector<Mark>& marks,
            const LayoutMetrics& metrics, const Palette& palette,
            platform::TextEngine* engine, display::DisplayList* list) {
    if (gutter.width <= 0.0f || engine == nullptr || list == nullptr) return;
    const platform::Color ink = layout::ToColor(palette.textMuted);
    for (const Mark& mark : marks) {
        if (mark.line == 0) continue;
        std::vector<platform::GlyphRun> runs;
        platform::GlyphRun run;
        run.text = std::to_string(mark.line);
        run.font = NumberFont(metrics);
        run.color = ink;
        runs.push_back(run);
        std::vector<platform::TextLine> lines =
            engine->MeasureWrapped(runs, gutter.width, 0.0f);
        if (lines.empty()) continue;
        layout::ApplyLineSpacing(&lines, metrics.codeFontSize,
                                 metrics.codeLineHeight, gutter.zoom, engine);
        platform::TextLine& line = lines.front();
        // The row's own box decides where the number sits, so a number
        // and the row's text share a baseline even when the row's line
        // height and the number's differ.
        if (mark.height > 0.0f) {
            line.height = mark.height;
            if (line.ascent > line.height) line.ascent = line.height;
        }
        display::Text item;
        item.x = gutter.width - gutter.pad - line.width;
        if (item.x < 0.0f) item.x = 0.0f;
        item.top = mark.top;
        item.srcOffset = 0;
        item.srcLength = 0;
        item.line = std::move(line);
        list->items.push_back(std::move(item));
    }
}

}  // namespace linegutter
