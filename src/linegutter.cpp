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
    const std::string& source, const std::vector<platform::TextLine>& lines) {
    std::vector<Mark> marks;
    size_t pos = 0;          // the next source byte no display line drew
    uint32_t lineNo = 1;
    bool startsLine = true;  // the next display line begins a source line
    float top = 0.0f;
    for (const platform::TextLine& line : lines) {
        if (startsLine && pos < source.size()) {
            Mark mark;
            mark.line = lineNo;
            mark.top = top;
            mark.height = line.height;
            mark.ascent = line.ascent;
            marks.push_back(mark);
        }
        std::string drawn;
        for (const platform::GlyphRun& run : line.runs) drawn += run.text;
        if (!drawn.empty()) {
            // The source view draws the buffer verbatim, so the display
            // line is a slice of it. Finding the slice skips whatever the
            // engine did not report (a break, a dropped trailing space)
            // without guessing at the bytes.
            const size_t found = source.find(drawn, pos);
            if (found != std::string::npos) {
                pos = found + drawn.size();
            } else if (pos + drawn.size() <= source.size()) {
                pos += drawn.size();
            } else {
                pos = source.size();
            }
        }
        // What stands between the drawn bytes and the next line: spaces
        // and tabs are still part of this source line, a break ends it,
        // and anything else means the column wrapped it. An engine that
        // keeps the break in the drawn text has already moved past it.
        bool endedLine = !drawn.empty() && drawn.back() == '\n';
        if (!endedLine) {
            size_t probe = pos;
            while (probe < source.size() &&
                   (source[probe] == ' ' || source[probe] == '\t')) {
                ++probe;
            }
            if (probe < source.size() && source[probe] == '\n') {
                pos = probe + 1;
                endedLine = true;
            }
        }
        if (endedLine) {
            ++lineNo;
            startsLine = true;
        } else {
            // A wrapped continuation of the same source line, or the end
            // of the buffer.
            startsLine = false;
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
        // The row's own baseline wins: the number's face may answer a
        // taller natural box on one engine, and a number a line below its
        // text reads as a different line.
        if (mark.ascent > 0.0f) {
            line.ascent = mark.ascent;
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
