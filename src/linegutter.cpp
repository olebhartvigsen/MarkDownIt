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

std::vector<Mark> MarksForSourceLines(
    const std::string& source, const std::vector<platform::TextLine>& lines,
    const std::vector<uint32_t>& visToSrc) {
    std::vector<Mark> marks;
    size_t drawn = 0;      // bytes the display lines above have drawn
    uint32_t scanned = 0;  // source bytes counted into lineNo
    uint32_t lineNo = 1;
    float top = 0.0f;
    for (const platform::TextLine& line : lines) {
        const size_t here = drawn;
        for (const platform::GlyphRun& run : line.runs) {
            drawn += run.text.size();
        }
        // The source byte this display line starts at, through the block's
        // own map when it covers the position.
        const uint32_t at =
            here < visToSrc.size() ? visToSrc[here]
                                   : static_cast<uint32_t>(here);
        if (at > scanned && at <= source.size()) {
            for (uint32_t i = scanned; i < at; ++i) {
                if (source[i] == '\n') ++lineNo;
            }
            scanned = at;
        }
        // A display line begins a source line when the byte before it is a
        // break. A wrapped continuation does not, so it draws no second
        // number for one line.
        const bool startsLine =
            at <= source.size() &&
            (at == 0 || (at > 0 && source[at - 1] == '\n'));
        if (startsLine && at < source.size()) {
            Mark mark;
            mark.line = lineNo;
            mark.top = top;
            mark.height = line.height;
            marks.push_back(mark);
        }
        // A blank source line reaches the layout as a display line with no
        // runs on some engines; its break is still one byte of the buffer,
        // so it is consumed here. Without this the line after a blank one
        // would be numbered with the line above it.
        if (here == drawn && drawn < source.size() && source[drawn] == '\n') {
            ++drawn;
        }
        top += line.height;
    }
    return marks;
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
