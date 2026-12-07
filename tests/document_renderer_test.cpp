// The app layer's renderer, laid out against a fixed text engine.
//
// The shared suite covers the parser and the document model; the mac
// renderer talks to Core Text, so its layout arithmetic is checked here
// with an engine that measures on a fixed grid. What the tests pin is
// the Windows parity: the reading width and its centered column, the
// line spacing, the gaps between blocks, the equal table columns with
// per row heights, the list marker gutter, the air under an H1, the
// quote bar and the zoom.

#include "gtest_lite.h"

#include "../src/layoutcache.h"
#include "document_renderer.h"
#include "../src/macos/svg_mac.h"
#include "../src/layout/text_runs.h"
#include "../src/parser.h"
#include "../src/csv.h"
#include "../src/csvdocument.h"

#include <cmath>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

using platform::FontSpec;
using platform::GlyphRun;
using platform::LaidOutBlock;
using platform::DocumentRenderer;
using platform::Rect;
using platform::TextEngine;
using platform::TextLine;

namespace {

// A text engine with fixed metrics: a character is half an em wide, a
// line is as tall as the em, and every hard line break starts a new
// line. The renderer's own arithmetic is what the tests check, so the
// engine stays simple and deterministic.
class FakeEngine : public TextEngine {
public:
    struct Call {
        float maxWidth = 0.0f;
        float size = 0.0f;
        std::string text;
    };
    std::vector<Call> calls;

    std::vector<TextLine> MeasureWrapped(const std::vector<GlyphRun>& runs,
                                          float maxWidth,
                                          float lineSpacing) override {
        (void)lineSpacing;

        std::string text;
        for (const GlyphRun& run : runs) text += run.text;
        if (text.empty()) return {};

        Call call;
        call.maxWidth = maxWidth;
        call.size = runs[0].font.size;
        call.text = text;
        calls.push_back(call);

        const float charWidth = runs[0].font.size * 0.5f;
        const float width = maxWidth > 0.0f ? maxWidth : 1.0e9f;
        size_t perLine = static_cast<size_t>(std::floor(width / charWidth));
        if (perLine < 1) perLine = 1;

        // One line per hard break, wrapped at the width. The runs are
        // sliced at the line window the way the real engine slices
        // them, so the styles travel with the text.
        std::vector<TextLine> lines;
        size_t start = 0;
        while (start < text.size()) {
            const size_t hard = text.find('\n', start);
            const size_t stop =
                hard == std::string::npos ? text.size() : hard + 1;
            size_t pos = start;
            while (pos < stop) {
                size_t count = stop - pos;
                if (count > perLine) count = perLine;
                const size_t lineEnd = pos + count;

                TextLine line;
                line.width = static_cast<float>(count) * charWidth;
                line.height = runs[0].font.size;
                line.ascent = line.height;

                size_t offset = 0;
                for (const GlyphRun& run : runs) {
                    const size_t runEnd = offset + run.text.size();
                    if (runEnd > pos && offset < lineEnd) {
                        const size_t from = pos > offset ? pos - offset : 0;
                        const size_t to = lineEnd < runEnd ? lineEnd - offset
                                                           : run.text.size();
                        GlyphRun sliced = run;
                        sliced.text = run.text.substr(from, to - from);
                        sliced.x = static_cast<float>(offset + from - start) *
                                   charWidth;
                        line.runs.push_back(sliced);
                    }
                    offset = runEnd;
                }
                lines.push_back(line);
                pos = lineEnd;
            }
            start = stop;
        }
        return lines;
    }

    uint32_t HitTestOffset(const TextLine& line, float x,
                            bool* outTrailing) const override {
        if (outTrailing) *outTrailing = false;
        const float charWidth = CharWidth(line);
        if (charWidth <= 0.0f) return 0;
        const long index = static_cast<long>(x / charWidth);
        return index <= 0 ? 0u : static_cast<uint32_t>(index);
    }

    Rect OffsetToRect(const TextLine& line, uint32_t offset) const override {
        const float charWidth = CharWidth(line);
        Rect rect;
        rect.x = static_cast<float>(offset) * charWidth;
        rect.width = charWidth;
        rect.height = line.height;
        return rect;
    }

    float LineHeight(const FontSpec& font) const override {
        return font.size;
    }

private:
    static float CharWidth(const TextLine& line) {
        for (const GlyphRun& run : line.runs) {
            if (run.font.size > 0.0f) return run.font.size * 0.5f;
        }
        return 0.0f;
    }
};

// A target that records what was drawn, so the paint side can be
// checked without a screen.
class RecordingTarget : public platform::RenderTarget {
public:
    struct Fill {
        Rect rect;
        float radius = 0.0f;
        platform::Color color;
        bool roundLeft = true;
        bool roundRight = true;
    };
    struct Stroke {
        float x0 = 0.0f;
        float y0 = 0.0f;
        float x1 = 0.0f;
        float y1 = 0.0f;
        float width = 0.0f;
        float radius = 0.0f;
        platform::Color color;
    };
    struct Polygon {
        std::vector<platform::Point> points;
        bool closed = false;
        bool filled = false;
    };
    struct Text {
        std::string text;
        float x = 0.0f;
        float baseline = 0.0f;
        platform::Color color;
        FontSpec font;
    };

    std::vector<Fill> fills;
    std::vector<Stroke> strokes;
    std::vector<Text> texts;
    std::vector<Polygon> polygons;
    int clips = 0;

    void FillRect(const Rect& rect, const platform::Color& color) override {
        Fill fill;
        fill.rect = rect;
        fill.color = color;
        fills.push_back(fill);
    }
    void FillRoundedRect(const Rect& rect, float radius,
                          const platform::Color& color) override {
        Fill fill;
        fill.rect = rect;
        fill.radius = radius;
        fill.color = color;
        fills.push_back(fill);
    }
    void FillRoundedRectSides(const Rect& rect, float radius,
                              const platform::Color& color, bool roundLeft,
                              bool roundRight) override {
        Fill fill;
        fill.rect = rect;
        fill.radius = radius;
        fill.color = color;
        fill.roundLeft = roundLeft;
        fill.roundRight = roundRight;
        fills.push_back(fill);
    }
    void StrokeRect(const Rect& rect, const platform::Color& color,
                    float lineWidth) override {
        Stroke stroke;
        stroke.x0 = rect.x;
        stroke.y0 = rect.y;
        stroke.x1 = rect.x + rect.width;
        stroke.y1 = rect.y + rect.height;
        stroke.width = lineWidth;
        stroke.color = color;
        strokes.push_back(stroke);
    }
    void StrokeRoundedRect(const Rect& rect, float radius,
                            const platform::Color& color,
                            float lineWidth) override {
        StrokeRect(rect, color, lineWidth);
        strokes.back().radius = radius;
    }
    void StrokeLine(float x0, float y0, float x1, float y1,
                    const platform::Color& color, float lineWidth) override {
        Stroke stroke;
        stroke.x0 = x0;
        stroke.y0 = y0;
        stroke.x1 = x1;
        stroke.y1 = y1;
        stroke.width = lineWidth;
        stroke.color = color;
        strokes.push_back(stroke);
    }
    void DrawText(const std::string& utf8, const FontSpec& font, float x,
                  float baselineY, const platform::Color& color) override {
        Text text;
        text.text = utf8;
        text.x = x;
        text.baseline = baselineY;
        text.color = color;
        text.font = font;
        texts.push_back(text);
    }
    void DrawBitmap(platform::BitmapHandle image, const Rect& rect) override {
        (void)image;
        (void)rect;
    }
    void FillEllipse(const Rect& rect, const platform::Color& color) override {
        (void)rect;
        (void)color;
    }
    void StrokeEllipse(const Rect& rect, const platform::Color& color,
                        float lineWidth) override {
        (void)rect;
        (void)color;
        (void)lineWidth;
    }
    void FillPolygon(const std::vector<platform::Point>& points,
                      const platform::Color& color) override {
        (void)color;
        Polygon polygon;
        polygon.points = points;
        polygon.filled = true;
        polygon.closed = true;
        polygons.push_back(polygon);
    }
    void StrokePolygon(const std::vector<platform::Point>& points,
                        const platform::Color& color, float lineWidth,
                        bool closed) override {
        (void)color;
        (void)lineWidth;
        Polygon polygon;
        polygon.points = points;
        polygon.closed = closed;
        polygons.push_back(polygon);
    }
    void FillPieSlice(const Rect& rect, float startAngle, float endAngle,
                       const platform::Color& color) override {
        (void)rect;
        (void)startAngle;
        (void)endAngle;
        (void)color;
    }
    void PushClip(const Rect& rect) override {
        (void)rect;
        ++clips;
    }
    void PopClip() override { --clips; }
};

// --- The hand-built documents -------------------------------------------
//
// The tests build their documents directly, so the layout numbers do
// not depend on the parser's block splitting.

std::u32string Utf32(const std::string& text) {
    std::u32string out;
    for (unsigned char c : text) out.push_back(static_cast<char32_t>(c));
    return out;
}

struct NodeBuilder {
    Node node;
    NodeBuilder(BlockKind kind, const std::string& text) {
        node.block = kind;
        InlineBlock child;
        child.kind = InlineKind::Text;
        child.text = Utf32(text);
        node.children.push_back(child);
        node.contentLength = static_cast<uint32_t>(text.size());
    }
};

Node Para(const std::string& text) {
    return NodeBuilder(BlockKind::Paragraph, text).node;
}

Node Heading(int level, const std::string& text) {
    Node node = Para(text);
    node.block = BlockKind::Heading;
    node.level = level;
    return node;
}

Node ListItem(bool ordered, int depth, const std::string& text) {
    Node node = Para(text);
    node.block = BlockKind::List;
    node.ordered = ordered;
    node.depth = depth;
    return node;
}

Node Code(const std::string& text) {
    Node node;
    node.block = BlockKind::CodeBlock;
    // The parser keeps a fenced block's text in raw, not in inline
    // children; build the node the same way so the tests match the
    // document the renderer actually sees.
    node.raw = Utf32(text);
    return node;
}

Node Table(const std::vector<std::vector<std::string>>& rows) {
    Node node;
    node.block = BlockKind::Table;
    for (size_t r = 0; r < rows.size(); ++r) {
        TableRow row;
        for (const std::string& text : rows[r]) {
            TableCell cell;
            cell.text = Utf32(text);
            cell.isHeader = (r == 0);
            row.cells.push_back(cell);
        }
        node.rows.push_back(row);
    }
    return node;
}

Document Doc(std::vector<Node> nodes) {
    Document doc;
    doc.nodes = std::move(nodes);
    return doc;
}

// The theme metrics the renderer starts from. The tests read the
// numbers from the theme instead of repeating them, so a metric
// change cannot leave an assertion behind.
const LayoutMetrics kBase = BaseMetrics();
const float kPadX = kBase.padX;
const float kPadTop = kBase.padTop;
// The content width of a 1400-point window once the padding is taken
// out. The mac renderer no longer caps the measure at a fixed value.
const float kWide = 1400.0f - 2.0f * kPadX;
constexpr float kPtToDip = 96.0f / 72.0f;
const float kBodyEm = kBase.bodyFontSize * kPtToDip;
const float kH1Em = kBase.headingSizes[1] * kPtToDip;
const float kCodeEm = kBase.codeFontSize * kPtToDip;

bool SameColor(const platform::Color& a, const platform::Color& b) {
    return std::fabs(a.r - b.r) < 1e-6f && std::fabs(a.g - b.g) < 1e-6f &&
           std::fabs(a.b - b.b) < 1e-6f && std::fabs(a.a - b.a) < 1e-6f;
}

bool SameColor(const platform::Color& a, const ThemeColor& b) {
    return std::fabs(a.r - b.r) < 1e-6f && std::fabs(a.g - b.g) < 1e-6f &&
           std::fabs(a.b - b.b) < 1e-6f && std::fabs(a.a - b.a) < 1e-6f;
}

}  // namespace

TEST(DocumentRenderer, FollowsTheWindowWidth) {
    FakeEngine engine;
    DocumentRenderer renderer;
    renderer.SetTextEngine(&engine);
    renderer.SetTheme(BaseMetrics(), BasePalette());

    const Document doc = Doc({Para("body text")});
    renderer.Measure(doc, 1400.0f);
    EXPECT_NEAR(renderer.contentWidth(), kWide, 0.01f);
    ASSERT_EQ(renderer.blocks().size(), 1u);
    const LaidOutBlock& para = renderer.blocks()[0];
    EXPECT_NEAR(para.x, kPadX, 0.01f);
    EXPECT_NEAR(para.width, kWide, 0.01f);
    // The first block has no gap before it.
    EXPECT_NEAR(para.y, kPadTop, 0.01f);

    // A narrow window: the padding slides down from the theme's value
    // toward its minimum, and what is left is the column.
    renderer.Measure(doc, 500.0f);
    const float narrowPad = 16.0f + (kPadX - 16.0f) * (100.0f / 240.0f);
    EXPECT_NEAR(renderer.contentWidth(), 500.0f - 2.0f * narrowPad, 0.01f);
    EXPECT_NEAR(renderer.blocks()[0].x, narrowPad, 0.01f);

    // A window well past the old desktop width still gets the whole
    // column: the default mode is the full pane, the mac rule.
    const float kVeryWide = 2200.0f - 2.0f * kPadX;
    renderer.Measure(doc, 2200.0f);
    EXPECT_NEAR(renderer.contentWidth(), kVeryWide, 0.01f);
    EXPECT_NEAR(renderer.blocks()[0].width, kVeryWide, 0.01f);

    // The width modes are shared with the Windows shell now (plan 2.2,
    // the mechanical parity items): mode 0 caps the column at 800 points
    // and centres it in the pane, mode 3 leaves the pane alone.
    renderer.SetContentWidthMode(0);
    renderer.Measure(doc, 2200.0f);
    EXPECT_NEAR(renderer.contentWidth(), 800.0f, 0.01f);
    EXPECT_NEAR(renderer.blocks()[0].x, (2200.0f - 800.0f) * 0.5f, 0.01f);
    EXPECT_NEAR(renderer.blocks()[0].width, 800.0f, 0.01f);
    renderer.SetContentWidthMode(3);
    renderer.Measure(doc, 2200.0f);
    EXPECT_NEAR(renderer.contentWidth(), kVeryWide, 0.01f);

    // With the wrap off the text gets one wide line, and the column
    // sits at the left padding.
    renderer.SetWrap(false);
    renderer.Measure(doc, 1400.0f);
    EXPECT_NEAR(renderer.contentWidth(), 10000.0f, 0.01f);
    EXPECT_NEAR(renderer.blocks()[0].x, kPadX, 0.01f);
}

TEST(DocumentRenderer, KeepsTheGitHubTypeScale) {
    // The measured GitHub values, in DIP at the default zoom. The
    // body is 16px at 1.5, code is 85% of it at 1.45. The theme caps
    // every heading against that body, so the first three come down
    // from the raw 2 / 1.5 / 1.25 em scale to 28.8 / 23.2 / 19.2 DIP.
    const LayoutMetrics m = BaseMetrics();
    EXPECT_NEAR(m.bodyFontSize * kPtToDip, 16.0f, 0.01f);
    EXPECT_NEAR(m.codeFontSize * kPtToDip, 13.6f, 0.01f);
    EXPECT_NEAR(m.headingSizes[1] * kPtToDip, 28.8f, 0.01f);
    EXPECT_NEAR(m.headingSizes[2] * kPtToDip, 23.2f, 0.01f);
    EXPECT_NEAR(m.headingSizes[3] * kPtToDip, 19.2f, 0.01f);
    EXPECT_NEAR(m.headingSizes[4] * kPtToDip, 16.0f, 0.01f);
    EXPECT_NEAR(m.headingSizes[5] * kPtToDip, 14.0f, 0.01f);
    EXPECT_NEAR(m.headingSizes[6] * kPtToDip, 13.6f, 0.01f);
    EXPECT_NEAR(m.bodyLineHeight, 1.5f, 0.001f);
    EXPECT_NEAR(m.headingLineHeight, 1.25f, 0.001f);
    EXPECT_NEAR(m.codeLineHeight, 1.45f, 0.001f);
    EXPECT_NEAR(m.paraGap, 16.0f, 0.01f);
    EXPECT_NEAR(m.headingGapBefore, 24.0f, 0.01f);
    EXPECT_NEAR(m.headingGapAfter, 16.0f, 0.01f);
    EXPECT_NEAR(m.listGap, 16.0f, 0.01f);
    EXPECT_NEAR(m.listItemGap, 4.0f, 0.01f);
    EXPECT_NEAR(m.codeBlockGap, 16.0f, 0.01f);
    EXPECT_NEAR(m.ruleGapAbove, 24.0f, 0.01f);
    EXPECT_NEAR(m.ruleGapBelow, 24.0f, 0.01f);
    EXPECT_NEAR(m.codePad, 16.0f, 0.01f);
    EXPECT_NEAR(m.codeRadius, 6.0f, 0.01f);
    EXPECT_NEAR(m.cellPadX, 13.0f, 0.01f);
    EXPECT_NEAR(m.cellPadY, 6.0f, 0.01f);
}

TEST(DocumentRenderer, AppliesTheLineSpacingAndTheReadingLead) {
    FakeEngine engine;
    DocumentRenderer renderer;
    renderer.SetTextEngine(&engine);
    renderer.SetTheme(BaseMetrics(), BasePalette());

    const Document doc =
        Doc({Heading(1, "Title"), Para("body text"), Code("code")});
    renderer.Measure(doc, 1400.0f);
    ASSERT_EQ(renderer.blocks().size(), 3u);

    // H1: GitHub's 1.25 line box, with the glyphs centred in it, plus
    // .3em of padding and the 1px rule the heading carries.
    const LaidOutBlock& heading = renderer.blocks()[0];
    ASSERT_EQ(heading.lines.size(), 1u);
    EXPECT_NEAR(heading.lines[0].height, kH1Em * kBase.headingLineHeight, 0.02f);
    EXPECT_NEAR(heading.lines[0].ascent,
                (kH1Em * kBase.headingLineHeight - kH1Em) * 0.5f + kH1Em, 0.02f);
    EXPECT_NEAR(heading.height, kH1Em * kBase.headingLineHeight + 0.3f * kH1Em + 1.0f, 0.02f);

    // Body: GitHub's 1.5 line box, the glyphs centred in it.
    const LaidOutBlock& body = renderer.blocks()[1];
    ASSERT_EQ(body.lines.size(), 1u);
    EXPECT_NEAR(body.lines[0].height, kBodyEm * kBase.bodyLineHeight, 0.02f);
    EXPECT_NEAR(body.lines[0].ascent,
                (kBodyEm * kBase.bodyLineHeight - kBodyEm) * 0.5f + kBodyEm, 0.02f);

    // Code: 1.45 times the 13.6px code em, plus 16px of padding on
    // each side of the card.
    const LaidOutBlock& code = renderer.blocks()[2];
    ASSERT_EQ(code.lines.size(), 1u);
    EXPECT_NEAR(code.lines[0].height, kCodeEm * kBase.codeLineHeight, 0.02f);
    EXPECT_NEAR(code.height, kCodeEm * kBase.codeLineHeight +
                            2.0f * kBase.codePad, 0.02f);
}

TEST(DocumentRenderer, SpacesBlocksLikeWindows) {
    FakeEngine engine;
    DocumentRenderer renderer;
    renderer.SetTextEngine(&engine);
    renderer.SetTheme(BaseMetrics(), BasePalette());

    const Document doc = Doc({
        Para("one"), Para("two"), Heading(2, "Head"), Para("three"),
        ListItem(true, 0, "item"), ListItem(true, 0, "item"), Code("code"),
        Para("tail"),
    });
    renderer.Measure(doc, 1400.0f);
    const std::vector<LaidOutBlock>& blocks = renderer.blocks();
    ASSERT_EQ(blocks.size(), 8u);

    auto gap = [&](size_t i) {
        return blocks[i + 1].y - (blocks[i].y + blocks[i].height);
    };
    EXPECT_NEAR(gap(0), 16.0f, 0.02f);  // paragraph to paragraph
    EXPECT_NEAR(gap(1), 24.0f, 0.02f);  // the gap before a heading
    EXPECT_NEAR(gap(2), 16.0f, 0.02f);  // the gap after a heading
    EXPECT_NEAR(gap(3), 16.0f, 0.02f);  // the gap before a list
    EXPECT_NEAR(gap(4), 4.0f, 0.02f);   // between two list items
    EXPECT_NEAR(gap(5), 16.0f, 0.02f);  // the gap after a list
    EXPECT_NEAR(gap(6), 16.0f, 0.02f);  // the gap around a code block
}

TEST(DocumentRenderer, ScalesEverythingWithTheZoom) {
    FakeEngine engine;
    DocumentRenderer renderer;
    renderer.SetTextEngine(&engine);
    renderer.SetTheme(BaseMetrics(), BasePalette());
    renderer.SetZoom(2.0f);

    const Document doc = Doc({Para("body")});
    renderer.Measure(doc, 3000.0f);
    const float zoomColumn = 3000.0f - 4.0f * kPadX;
    EXPECT_NEAR(renderer.contentWidth(), zoomColumn, 0.01f);
    ASSERT_EQ(renderer.blocks().size(), 1u);
    EXPECT_NEAR(renderer.blocks()[0].x, 2.0f * kPadX, 0.01f);

    // The font the engine measured with is the point size converted
    // and zoomed: 12 * 4/3 * 2 = 32, and the line follows at 1.5.
    ASSERT_TRUE(!engine.calls.empty());
    EXPECT_NEAR(engine.calls.back().size, kBodyEm * 2.0f, 0.01f);
    ASSERT_EQ(renderer.blocks()[0].lines.size(), 1u);
    EXPECT_NEAR(renderer.blocks()[0].lines[0].height, kBodyEm * 2.0f * kBase.bodyLineHeight,
                0.02f);
}

TEST(DocumentRenderer, MeasuresTablesTheWayColumnsCarryWords) {
    FakeEngine engine;
    DocumentRenderer renderer;
    renderer.SetTextEngine(&engine);
    renderer.SetTheme(BaseMetrics(), BasePalette());

    // A single word of one hundred twenty glyphs in the second
    // column of the second row: the column grows to carry the whole
    // word instead of slicing it at the cell edge, the ether column
    // keeps the rest of the frame, and every row stays one line
    // tall.
    const Document doc = Doc({Table({
        {"a", "b"},
        {"c", std::string(120, 'x')},
    })});
    renderer.Measure(doc, 1400.0f);
    ASSERT_EQ(renderer.blocks().size(), 1u);
    const LaidOutBlock& table = renderer.blocks()[0];
    ASSERT_TRUE(table.table != nullptr);

    EXPECT_NEAR(table.width, renderer.contentWidth(), 0.01f);
    ASSERT_EQ(table.tableLayout.rowHeights.size(), 2u);
    ASSERT_EQ(table.tableLayout.columnCount, 2u);
    ASSERT_EQ(table.tableLayout.colWs.size(), 2u);

    // The token walk of the second column's long word, answered by
    // the engine the cells are measured with: its width is the
    // demand the column takes, padding both sides included.
    float charW = 0.0f;
    for (const FakeEngine::Call& call : engine.calls) {
        if (call.text.size() == 120u && call.size > 0.0f) {
            charW = call.size * 0.5f;
            break;
        }
    }
    ASSERT_GE(charW, 0.01f);
    const float word = 120.0f * charW;
    const float growCol = word + 2.0f * kBase.cellPadX;
    EXPECT_GT(growCol, renderer.contentWidth() / 2.0f);
    EXPECT_NEAR(table.tableLayout.colWs[1], growCol, 0.01f);
    EXPECT_NEAR(table.tableLayout.colWs[0],
                renderer.contentWidth() - growCol, 0.01f);
    EXPECT_NEAR(table.tableLayout.colWs[0] + table.tableLayout.colWs[1],
                renderer.contentWidth(), 0.02f);

    // The word's own cell is measured at the grown column less the
    // side padding, never at a clipped share.
    const float grownInner = growCol - 2.0f * kBase.cellPadX;
    bool sawGrown = false;
    for (const FakeEngine::Call& call : engine.calls) {
        if (std::fabs(call.maxWidth - grownInner) < 0.01f) sawGrown = true;
    }
    EXPECT_TRUE(sawGrown);

    const float lineH = kBodyEm * kBase.bodyLineHeight;
    EXPECT_NEAR(table.tableLayout.rowHeights[0],
                lineH + 2.0f * kBase.cellPadY, 0.02f);
    // The long word fits its grown column, so the row it sits in is
    // one line, the same height as the first.
    EXPECT_NEAR(table.tableLayout.rowHeights[1],
                table.tableLayout.rowHeights[0], 0.02f);
    EXPECT_NEAR(table.height,
                table.tableLayout.rowHeights[0] + table.tableLayout.rowHeights[1],
                0.01f);
}

TEST(DocumentRenderer, MeasuresTablesEquallyWhenWordsFit) {
    FakeEngine engine;
    DocumentRenderer renderer;
    renderer.SetTextEngine(&engine);
    renderer.SetTheme(BaseMetrics(), BasePalette());

    // Short words everywhere: no column needs more than the equal
    // share, so the split stays equal, the rule both renderers
    // painted before any column carried a word.
    const Document doc = Doc({Table({
        {"a", "b"},
        {"c", "d e f"},
    })});
    renderer.Measure(doc, 1400.0f);
    ASSERT_EQ(renderer.blocks().size(), 1u);
    const LaidOutBlock& table = renderer.blocks()[0];
    ASSERT_TRUE(table.table != nullptr);

    const float colW = renderer.contentWidth() / 2.0f;
    EXPECT_NEAR(table.tableLayout.colW, colW, 0.01f);
    ASSERT_EQ(table.tableLayout.colWs.size(), 2u);
    EXPECT_NEAR(table.tableLayout.colWs[0], colW, 0.01f);
    EXPECT_NEAR(table.tableLayout.colWs[1], colW, 0.01f);

    const float innerW = colW - 2.0f * kBase.cellPadX;
    bool sawInner = false;
    for (const FakeEngine::Call& call : engine.calls) {
        if (std::fabs(call.maxWidth - innerW) < 0.01f) sawInner = true;
    }
    EXPECT_TRUE(sawInner);

    const float lineH = kBodyEm * kBase.bodyLineHeight;
    ASSERT_EQ(table.tableLayout.rowHeights.size(), 2u);
    EXPECT_NEAR(table.tableLayout.rowHeights[0],
                lineH + 2.0f * kBase.cellPadY, 0.02f);
    EXPECT_NEAR(table.tableLayout.rowHeights[1],
                table.tableLayout.rowHeights[0], 0.02f);
}

TEST(DocumentRenderer, PaintsTheGitHubTableGrid) {
    FakeEngine engine;
    DocumentRenderer renderer;
    renderer.SetTextEngine(&engine);
    renderer.SetTheme(BaseMetrics(), BasePalette());
    RecordingTarget target;
    renderer.SetRenderTarget(&target);

    const Document doc = Doc({Table({
        {"h1", "h2"},
        {"a", "b"},
    })});
    renderer.Measure(doc, 1400.0f);
    ASSERT_EQ(renderer.blocks().size(), 1u);
    renderer.Render(doc, 0.0f);

    const LaidOutBlock& table = renderer.blocks()[0];
    ASSERT_EQ(table.tableLayout.rowHeights.size(), 2u);
    const Palette pal = BasePalette();

    int headerFills = 0, altFills = 0, borderFills = 0;
    for (const RecordingTarget::Fill& fill : target.fills) {
        if (SameColor(fill.color, pal.tableHeaderBg)) ++headerFills;
        if (SameColor(fill.color, pal.tableRowAlt)) ++altFills;
        if (SameColor(fill.color, pal.tableBorder)) ++borderFills;
    }
    // GitHub's header is the page's paper, and the stripe begins on
    // the first body row.
    EXPECT_EQ(headerFills, 0);
    EXPECT_EQ(altFills, 1);
    // Two columns: three vertical edges on each of the two rows, plus
    // the table's top edge and each row's bottom edge.
    EXPECT_EQ(borderFills, 9);

    bool sawColumnEdge = false;
    for (const RecordingTarget::Fill& fill : target.fills) {
        if (!SameColor(fill.color, pal.tableBorder)) continue;
        if (std::fabs(fill.rect.x -
                      (table.x + table.tableLayout.colW)) < 0.01f &&
            std::fabs(fill.rect.height -
                      table.tableLayout.rowHeights[0]) < 0.01f) {
            sawColumnEdge = true;
        }
    }
    EXPECT_TRUE(sawColumnEdge);
}

TEST(DocumentRenderer, HorizontalScrollShiftsTheFrameByTheOffset) {
    FakeEngine engine;
    DocumentRenderer renderer;
    renderer.SetTextEngine(&engine);
    renderer.SetTheme(BaseMetrics(), BasePalette());

    const Document doc = Doc({
        Para("a paragraph wide enough to wrap at a narrow column"),
        Table({{"h1", "h2"}, {"a", "b"}}),
    });
    renderer.Measure(doc, 480.0f);

    RecordingTarget plain;
    renderer.SetRenderTarget(&plain);
    renderer.Render(doc, 0.0f, 0.0f);

    // The same frame, scrolled sideways. The offset is the transform:
    // every call the frame makes moves by exactly minus the offset on x
    // and by nothing on y, the overlays included.
    const float kHScroll = 37.0f;
    RecordingTarget shifted;
    renderer.SetRenderTarget(&shifted);
    renderer.Render(doc, 0.0f, kHScroll);

    ASSERT_EQ(shifted.fills.size(), plain.fills.size());
    for (size_t i = 0; i < plain.fills.size(); ++i) {
        EXPECT_NEAR(shifted.fills[i].rect.x,
                    plain.fills[i].rect.x - kHScroll, 0.01f);
        EXPECT_NEAR(shifted.fills[i].rect.y, plain.fills[i].rect.y, 0.01f);
        EXPECT_NEAR(shifted.fills[i].rect.width, plain.fills[i].rect.width,
                    0.01f);
    }
    ASSERT_EQ(shifted.texts.size(), plain.texts.size());
    ASSERT_TRUE(!plain.texts.empty());
    for (size_t i = 0; i < plain.texts.size(); ++i) {
        EXPECT_NEAR(shifted.texts[i].x, plain.texts[i].x - kHScroll, 0.01f);
        EXPECT_NEAR(shifted.texts[i].baseline, plain.texts[i].baseline, 0.01f);
        EXPECT_EQ(shifted.texts[i].text, plain.texts[i].text);
    }
    ASSERT_EQ(shifted.strokes.size(), plain.strokes.size());
    for (size_t i = 0; i < plain.strokes.size(); ++i) {
        EXPECT_NEAR(shifted.strokes[i].x0, plain.strokes[i].x0 - kHScroll,
                    0.01f);
        EXPECT_NEAR(shifted.strokes[i].x1, plain.strokes[i].x1 - kHScroll,
                    0.01f);
        EXPECT_NEAR(shifted.strokes[i].y0, plain.strokes[i].y0, 0.01f);
    }
}

TEST(DocumentRenderer, GivesListsTheMarkerGutter) {
    FakeEngine engine;
    DocumentRenderer renderer;
    renderer.SetTextEngine(&engine);
    renderer.SetTheme(BaseMetrics(), BasePalette());
    RecordingTarget target;
    renderer.SetRenderTarget(&target);

    const Document doc = Doc({
        ListItem(true, 0, "first"),
        ListItem(true, 0, "second"),
        ListItem(true, 0, "third"),
    });
    renderer.Measure(doc, 1400.0f);
    const std::vector<LaidOutBlock>& blocks = renderer.blocks();
    ASSERT_EQ(blocks.size(), 3u);

    // The marker sits at 1.25em; the text edge is that plus the gutter
    // the list layout measured for this marker's glyphs, not a copy of
    // the fixed formula (a measured marker can be wider than it).
    const float originX = kPadX;
    EXPECT_NEAR(blocks[0].x, originX + kBase.listIndent, 0.01f);
    // The list layout measures the marker itself first (maxWidth 0,
    // unconstrained) before it measures the item text against the
    // gutter it just found, so the text call is the second one.
    ASSERT_TRUE(engine.calls.size() >= 2u);
    EXPECT_NEAR(engine.calls[1].maxWidth,
                renderer.contentWidth() - kBase.listIndent -
                    blocks[0].markerWidth,
                0.01f);

    renderer.Render(doc, 0.0f);
    bool sawFirst = false, sawSecond = false, sawThird = false;
    for (const RecordingTarget::Text& text : target.texts) {
        if (text.text == "1. " &&
            std::fabs(text.x - (originX + kBase.listIndent)) < 0.01f) {
            sawFirst = true;
        }
        if (text.text == "2. ") sawSecond = true;
        if (text.text == "3. ") sawThird = true;
    }
    EXPECT_TRUE(sawFirst);
    EXPECT_TRUE(sawSecond);
    EXPECT_TRUE(sawThird);

    // The count restarts when the list is interrupted.
    target.texts.clear();
    const Document split = Doc({
        ListItem(true, 0, "one"),
        Para("break"),
        ListItem(true, 0, "two"),
    });
    renderer.Measure(split, 1400.0f);
    renderer.Render(split, 0.0f);
    int ones = 0;
    for (const RecordingTarget::Text& text : target.texts) {
        if (text.text == "1. ") ++ones;
    }
    EXPECT_EQ(ones, 2);
}

TEST(DocumentRenderer, PaintsTheHeadingRuleTheBarAndTheBreak) {
    FakeEngine engine;
    DocumentRenderer renderer;
    renderer.SetTextEngine(&engine);
    renderer.SetTheme(BaseMetrics(), BasePalette());
    RecordingTarget target;
    renderer.SetRenderTarget(&target);

    Node quote = Para("quote");
    quote.block = BlockKind::BlockQuote;
    Node breaking;
    breaking.block = BlockKind::ThematicBreak;

    const Document doc =
        Doc({Heading(1, "Title"), quote, breaking, Para("tail")});
    renderer.Measure(doc, 1400.0f);
    const std::vector<LaidOutBlock>& blocks = renderer.blocks();
    ASSERT_EQ(blocks.size(), 4u);
    renderer.Render(doc, 0.0f);

    // The H1 wears GitHub's hairline, .3em under the text.
    const float ruleY = blocks[0].y + kH1Em * kBase.headingLineHeight + 0.3f * kH1Em;
    bool sawRule = false;
    for (const RecordingTarget::Fill& fill : target.fills) {
        if (std::fabs(fill.rect.y - ruleY) < 0.02f &&
            std::fabs(fill.rect.x - blocks[0].x) < 0.01f &&
            std::fabs(fill.rect.width - blocks[0].width) < 0.01f &&
            std::fabs(fill.rect.height - 1.0f) < 0.01f) {
            sawRule = true;
        }
    }
    EXPECT_TRUE(sawRule);

    // The quote bar: centered four points left of the indented text,
    // as tall as the text.
    const float barX = blocks[1].x - 20.0f + 4.0f - 2.0f;
    bool sawBar = false;
    for (const RecordingTarget::Fill& fill : target.fills) {
        if (std::fabs(fill.rect.x - barX) < 0.02f &&
            std::fabs(fill.rect.width - 4.0f) < 0.01f &&
            std::fabs(fill.rect.height - kBodyEm * kBase.bodyLineHeight) < 0.02f) {
            sawBar = true;
        }
    }
    EXPECT_TRUE(sawBar);

    // The thematic break: GitHub's 4px bar at the top of its block.
    EXPECT_NEAR(blocks[2].height, 4.0f, 0.01f);
    bool sawBreak = false;
    for (const RecordingTarget::Fill& fill : target.fills) {
        if (std::fabs(fill.rect.y - blocks[2].y) < 0.02f &&
            std::fabs(fill.rect.height - 4.0f) < 0.01f) {
            sawBreak = true;
        }
    }
    EXPECT_TRUE(sawBreak);
}

TEST(DocumentRenderer, FillsTheInlineCodeBackground) {
    FakeEngine engine;
    DocumentRenderer renderer;
    renderer.SetTextEngine(&engine);
    renderer.SetTheme(BaseMetrics(), BasePalette());
    RecordingTarget target;
    renderer.SetRenderTarget(&target);

    Node para;
    para.block = BlockKind::Paragraph;
    InlineBlock before;
    before.kind = InlineKind::Text;
    before.text = Utf32("text ");
    before.srcOffset = 0;
    before.srcLength = 5;
    InlineBlock span;
    span.kind = InlineKind::Text;
    span.text = Utf32("code");
    span.code = true;
    // The parser hands the content of a code span over, without the
    // backticks, so its source range is the four characters.
    span.srcOffset = 6;
    span.srcLength = 4;
    InlineBlock after;
    after.kind = InlineKind::Text;
    after.text = Utf32(" tail");
    after.srcOffset = 11;
    after.srcLength = 5;
    para.children = {before, span, after};

    const Document doc = Doc({para});
    renderer.Measure(doc, 1400.0f);
    renderer.Render(doc, 0.0f);

    // The fill behind the span: the four characters of the span plus
    // the style's side padding on either side.
    const float charW = kBodyEm * 0.5f;
    const float expectedWidth =
        4.0f * charW + 2.0f * BaseMetrics().inlineCodePadX * kCodeEm;
    bool sawBackground = false;
    for (const RecordingTarget::Fill& fill : target.fills) {
        if (std::fabs(fill.rect.width - expectedWidth) < 0.05f) {
            sawBackground = true;
        }
    }
    EXPECT_TRUE(sawBackground);
}

TEST(DocumentRenderer, PaintsInlineCodeAfterHiddenMarkers) {
    FakeEngine engine;
    DocumentRenderer renderer;
    renderer.SetTextEngine(&engine);
    renderer.SetTheme(BaseMetrics(), BasePalette());
    RecordingTarget target;
    renderer.SetRenderTarget(&target);

    Document doc;
    ASSERT_TRUE(ParseMarkdown(
        "The paragraph carries **bold**, *italic*, `inline code`, and more "
        "text after it.\n",
        doc));
    renderer.Measure(doc, 1400.0f);
    renderer.Render(doc, 0.0f);

    // The code span follows bold and italic markers. The wash belongs
    // under its glyphs, not in a zero-width pill at the end of the line.
    const float pad = 2.0f * BaseMetrics().inlineCodePadX * kCodeEm;
    float widest = 0.0f;
    int backgrounds = 0;
    int pills = 0;
    for (const RecordingTarget::Fill& fill : target.fills) {
        if (!SameColor(fill.color, BasePalette().inlineCodeBg)) continue;
        ++backgrounds;
        widest = std::max(widest, fill.rect.width);
        if (fill.rect.width < pad + 0.1f) ++pills;
    }
    EXPECT_EQ(backgrounds, 1);
    EXPECT_GT(widest, pad + 0.1f);
    EXPECT_EQ(pills, 0);
}

TEST(DocumentRenderer, PaintsMarkersInBothModes) {
    const std::string markdown =
        "The system MUST use managed identities for authentication.\n";
    for (const bool editing : {false, true}) {
        FakeEngine engine;
        DocumentRenderer renderer;
        renderer.SetTextEngine(&engine);
        renderer.SetTheme(BaseMetrics(), BasePalette());
        RecordingTarget target;
        renderer.SetRenderTarget(&target);

        Document doc;
        ASSERT_TRUE(ParseMarkdown(markdown, doc));
        renderer.Measure(doc, 700.0f);
        renderer.SetEditing(editing);

        const std::size_t start = markdown.find("MUST");
        ASSERT_TRUE(start != std::string::npos);
        std::vector<TextMatch> markers;
        markers.push_back({static_cast<uint32_t>(start), 4});
        renderer.SetMarkers(&markers);
        renderer.Render(doc, 0.0f);

        int fills = 0;
        for (const RecordingTarget::Fill& fill : target.fills) {
            if (SameColor(fill.color, BasePalette().markerBg)) ++fills;
        }
        EXPECT_GT(fills, 0);
    }
}

TEST(DocumentRenderer, PaintsAMarkerAboveTheCodeCardAndUnderItsText) {
    FakeEngine engine;
    DocumentRenderer renderer;
    renderer.SetTextEngine(&engine);
    renderer.SetTheme(BaseMetrics(), BasePalette());
    RecordingTarget target;
    renderer.SetRenderTarget(&target);

    const std::string markdown = "```\nmarked code\n```\n";
    Document doc;
    ASSERT_TRUE(ParseMarkdown(markdown, doc));
    renderer.Measure(doc, 400.0f);

    const std::size_t start = markdown.find("marked");
    ASSERT_TRUE(start != std::string::npos);
    std::vector<TextMatch> markers;
    markers.push_back({static_cast<uint32_t>(start), 6});
    renderer.SetMarkers(&markers);
    renderer.Render(doc, 0.0f);

    // The code card is opaque. Its marker must be painted after the card
    // and before the glyphs, so the wash is visible and the code stays
    // readable (highlighting spec 8).
    int codeCard = -1;
    int markerFill = -1;
    for (std::size_t i = 0; i < target.fills.size(); ++i) {
        const RecordingTarget::Fill& fill = target.fills[i];
        if (SameColor(fill.color, BasePalette().codeBg)) codeCard = i;
        if (SameColor(fill.color, BasePalette().markerBg)) markerFill = i;
    }
    EXPECT_GE(codeCard, 0);
    EXPECT_GE(markerFill, 0);
    EXPECT_GT(markerFill, codeCard);
}

TEST(DocumentRenderer, FillsTheInlineCodeBackgroundOnEveryWrappedLine) {
    FakeEngine engine;
    DocumentRenderer renderer;
    renderer.SetTextEngine(&engine);
    renderer.SetTheme(BaseMetrics(), BasePalette());
    RecordingTarget target;
    renderer.SetRenderTarget(&target);

    const std::string codeText =
        "an_inline_code_span_that_is_long_enough_to_wrap_over_two_lines";
    Node para;
    para.block = BlockKind::Paragraph;
    InlineBlock before;
    before.kind = InlineKind::Text;
    before.text = Utf32("before ");
    before.srcOffset = 0;
    before.srcLength = 7;
    InlineBlock span;
    span.kind = InlineKind::Text;
    span.text = Utf32(codeText);
    span.code = true;
    span.srcOffset = 7;
    span.srcLength = static_cast<uint32_t>(codeText.size());
    InlineBlock after;
    after.kind = InlineKind::Text;
    after.text = Utf32(" after");
    after.srcOffset = 7 + static_cast<uint32_t>(codeText.size());
    after.srcLength = 6;
    para.children = {before, span, after};

    const Document doc = Doc({para});
    renderer.Measure(doc, 240.0f);
    ASSERT_EQ(renderer.blocks().size(), 1u);
    renderer.Render(doc, 0.0f);

    std::vector<const RecordingTarget::Fill*> backgrounds;
    for (const RecordingTarget::Fill& fill : target.fills) {
        if (SameColor(fill.color, BasePalette().inlineCodeBg)) {
            backgrounds.push_back(&fill);
        }
    }
    // The span is wider than the measure, so the fill has to be split
    // across the lines the engine wrapped it onto.
    EXPECT_TRUE(backgrounds.size() >= 2u);
    if (backgrounds.size() >= 2u) {
        EXPECT_TRUE(backgrounds[1]->rect.y > backgrounds[0]->rect.y);
        // The run has one outer left cap and one outer right cap; a
        // cap at every line edge was the artefact at line starts and
        // ends.
        EXPECT_TRUE(backgrounds.front()->roundLeft);
        EXPECT_FALSE(backgrounds.front()->roundRight);
        EXPECT_FALSE(backgrounds.back()->roundLeft);
        EXPECT_TRUE(backgrounds.back()->roundRight);
    }
}

TEST(DocumentRenderer, FillsCodeBackgroundInsideATableCell) {
    FakeEngine engine;
    DocumentRenderer renderer;
    renderer.SetTextEngine(&engine);
    renderer.SetTheme(BaseMetrics(), BasePalette());
    RecordingTarget target;
    renderer.SetRenderTarget(&target);

    Document doc;
    ParseMarkdown(std::string("| head | text |\n"
                              "| --- | --- |\n"
                              "| `code span` | plain |\n"), doc);
    renderer.Measure(doc, 1400.0f);
    renderer.Render(doc, 0.0f);

    // A code span inside a cell has the same wash as one in a
    // paragraph; the table painter used to draw only the text runs.
    bool sawBackground = false;
    for (const RecordingTarget::Fill& fill : target.fills) {
        if (SameColor(fill.color, BasePalette().inlineCodeBg)) {
            sawBackground = true;
        }
    }
    EXPECT_TRUE(sawBackground);
}

TEST(DocumentRenderer, PaintsTheCodeCardWithoutABorder) {
    FakeEngine engine;
    DocumentRenderer renderer;
    renderer.SetTextEngine(&engine);
    renderer.SetTheme(BaseMetrics(), BasePalette());
    RecordingTarget target;
    renderer.SetRenderTarget(&target);

    const Document doc = Doc({Code("x = 1")});
    renderer.Measure(doc, 1400.0f);
    ASSERT_EQ(renderer.blocks().size(), 1u);
    renderer.Render(doc, 0.0f);

    // GitHub's fenced block is a borderless 6px card.
    EXPECT_TRUE(target.strokes.empty());
    bool sawCard = false;
    for (const RecordingTarget::Fill& fill : target.fills) {
        if (SameColor(fill.color, BasePalette().codeBg) &&
            std::fabs(fill.radius - 6.0f) < 0.01f &&
            std::fabs(fill.rect.height - renderer.blocks()[0].height) < 0.01f) {
            sawCard = true;
        }
    }
    EXPECT_TRUE(sawCard);
}

TEST(DocumentRenderer, UnderlinesLinks) {
    FakeEngine engine;
    DocumentRenderer renderer;
    renderer.SetTextEngine(&engine);
    renderer.SetTheme(BaseMetrics(), BasePalette());
    RecordingTarget target;
    renderer.SetRenderTarget(&target);

    Node para;
    para.block = BlockKind::Paragraph;
    InlineBlock before;
    before.kind = InlineKind::Text;
    before.text = Utf32("go ");
    InlineBlock link;
    link.kind = InlineKind::Link;
    link.text = Utf32("here");
    link.url = "https://example.invalid/";
    InlineBlock after;
    after.kind = InlineKind::Text;
    after.text = Utf32(" now");
    para.children = {before, link, after};

    const Document doc = Doc({para});
    renderer.Measure(doc, 1400.0f);
    renderer.Render(doc, 0.0f);

    // The underline runs under the link, from its own characters, two
    // points under the baseline.
    const float charW = kBodyEm * 0.5f;
    const float columnX = kPadX;
    const float underlineY =
        32.0f + (kBodyEm * kBase.bodyLineHeight - kBodyEm) * 0.5f + kBodyEm + 2.0f;
    bool sawUnderline = false;
    for (const RecordingTarget::Stroke& stroke : target.strokes) {
        if (std::fabs(stroke.y0 - underlineY) < 0.02f &&
            std::fabs(stroke.x0 - (columnX + 3.0f * charW)) < 0.02f &&
            std::fabs(stroke.x1 - (columnX + 7.0f * charW)) < 0.02f) {
            sawUnderline = true;
        }
    }
    EXPECT_TRUE(sawUnderline);
}

TEST(DocumentRenderer, DrawsImagesAboveTheirParagraph) {
    FakeEngine engine;
    DocumentRenderer renderer;
    renderer.SetTextEngine(&engine);
    renderer.SetTheme(BaseMetrics(), BasePalette());
    RecordingTarget target;
    renderer.SetRenderTarget(&target);

    Node para;
    para.block = BlockKind::Paragraph;
    InlineBlock before;
    before.kind = InlineKind::Text;
    before.text = Utf32("text ");
    InlineBlock image;
    image.kind = InlineKind::Image;
    image.url = "no-such-file.png";
    InlineBlock after;
    after.kind = InlineKind::Text;
    after.text = Utf32(" after");
    para.children = {before, image, after};

    const Document doc = Doc({para});
    renderer.Measure(doc, 1400.0f);
    ASSERT_EQ(renderer.blocks().size(), 1u);
    const LaidOutBlock& block = renderer.blocks()[0];

    // The image keeps its reserved room above the text: the fallback
    // height and the paragraph gap the Windows layout charges.
    EXPECT_NEAR(block.imagesHeight, 100.0f + 16.0f, 0.01f);

    renderer.Render(doc, 0.0f);
    bool sawText = false;
    for (const RecordingTarget::Text& text : target.texts) {
        if (text.text.find("text") != std::string::npos &&
            text.baseline > block.y + block.imagesHeight) {
            sawText = true;
        }
    }
    EXPECT_TRUE(sawText);

    // The hit tester puts the caret in the text, not in the image
    // slot.
    float x = 0.0f, y = 0.0f, w = 0.0f, h = 0.0f;
    EXPECT_TRUE(renderer.OffsetToRect(0, &x, &y, &w, &h));
    EXPECT_GE(y, block.y + block.imagesHeight - 0.01f);
}

TEST(DocumentRenderer, KeepsACaretLineForABlankParagraph) {
    FakeEngine engine;
    DocumentRenderer renderer;
    renderer.SetTextEngine(&engine);
    renderer.SetTheme(BaseMetrics(), BasePalette());

    Node blank;
    blank.block = BlockKind::Paragraph;
    blank.virtualEmptyParagraph = true;

    const Document doc = Doc({blank});
    renderer.Measure(doc, 1400.0f);
    ASSERT_EQ(renderer.blocks().size(), 1u);

    // The blank paragraph keeps one line, so the caret has a place to
    // sit.
    const LaidOutBlock& block = renderer.blocks()[0];
    ASSERT_EQ(block.lines.size(), 1u);
    EXPECT_NEAR(block.height, kBodyEm * kBase.bodyLineHeight, 0.02f);
    float x = 0.0f, y = 0.0f, w = 0.0f, h = 0.0f;
    EXPECT_TRUE(renderer.OffsetToRect(0, &x, &y, &w, &h));
    EXPECT_NEAR(h, kBodyEm * kBase.bodyLineHeight, 0.02f);
}

TEST(DocumentRenderer, GivesAnEmptyParagraphNoHeight) {
    FakeEngine engine;
    DocumentRenderer renderer;
    renderer.SetTextEngine(&engine);
    renderer.SetTheme(BaseMetrics(), BasePalette());

    Node blank;
    blank.block = BlockKind::Paragraph;

    const Document doc = Doc({blank});
    renderer.Measure(doc, 1400.0f);
    ASSERT_EQ(renderer.blocks().size(), 1u);
    EXPECT_NEAR(renderer.blocks()[0].height, 0.0f, 0.01f);
    float x = 0.0f, y = 0.0f, w = 0.0f, h = 0.0f;
    EXPECT_TRUE(!renderer.OffsetToRect(0, &x, &y, &w, &h));
}

// --- The caret model ---------------------------------------------------
//
// The Windows app gets its caret rules from the shared LayoutCache; the
// mac renderer carries its own source-to-rendered map and the same
// rules on top of it. These tests pin the map, the marker rules, the
// hit test and the steps.

// A paragraph whose inline children carry their source offsets, the
// way the parser hands them over: "a **b** c".
Node MarkedPara() {
    Node node;
    node.block = BlockKind::Paragraph;
    node.srcOffset = 0;
    node.srcLength = 9;
    node.contentOffset = 0;
    node.contentLength = 9;

    InlineBlock first;
    first.kind = InlineKind::Text;
    first.text = Utf32("a ");
    first.srcOffset = 0;
    first.srcLength = 2;
    node.children.push_back(first);

    InlineBlock strong;
    strong.kind = InlineKind::Strong;
    strong.strong = true;
    strong.text = Utf32("b");
    strong.srcOffset = 4;
    strong.srcLength = 1;
    node.children.push_back(strong);

    InlineBlock rest;
    rest.kind = InlineKind::Text;
    rest.text = Utf32(" c");
    rest.srcOffset = 7;
    rest.srcLength = 2;
    node.children.push_back(rest);
    return node;
}

TEST(DocumentRenderer, MapsTheRenderedTextBackToTheSource) {
    FakeEngine engine;
    DocumentRenderer renderer;
    renderer.SetTextEngine(&engine);
    renderer.SetTheme(BaseMetrics(), BasePalette());
    const std::string source = "a **b** c";
    renderer.SetSourceText(&source);

    const Document doc = Doc({MarkedPara()});
    renderer.Measure(doc, 1400.0f);
    ASSERT_EQ(renderer.blocks().size(), 1u);

    // Only the drawn bytes are rendered positions; the markers are the
    // gaps.
    EXPECT_TRUE(renderer.OffsetIsRendered(0u));
    EXPECT_TRUE(renderer.OffsetIsRendered(4u));
    EXPECT_TRUE(renderer.OffsetIsRendered(7u));
    EXPECT_TRUE(!renderer.OffsetIsRendered(2u));
    EXPECT_TRUE(!renderer.OffsetIsRendered(3u));

    // A position at the visual end of the bold text stays outside the
    // closing markers.
    EXPECT_EQ(renderer.NormalizeToRenderedCaret(2u), 4u);
    EXPECT_EQ(renderer.NormalizeToRenderedCaret(5u), 7u);
    // A position between the marker bytes snaps to the nearer rendered
    // end.
    EXPECT_EQ(renderer.NormalizeToRenderedCaret(3u), 2u);
    EXPECT_EQ(renderer.NormalizeToRenderedCaret(6u), 5u);
}

TEST(DocumentRenderer, ClipsRangesToTheDrawnText) {
    FakeEngine engine;
    DocumentRenderer renderer;
    renderer.SetTextEngine(&engine);
    renderer.SetTheme(BaseMetrics(), BasePalette());
    const std::string source = "a **b** c";
    renderer.SetSourceText(&source);

    const Document doc = Doc({MarkedPara()});
    renderer.Measure(doc, 1400.0f);

    // A range that covers the marked text clips down to the drawn
    // characters.
    uint32_t clipStart = 0;
    uint32_t clipEnd = 0;
    EXPECT_TRUE(renderer.ClipToRendered(2u, 5u, &clipStart, &clipEnd));
    EXPECT_EQ(clipStart, 4u);
    EXPECT_EQ(clipEnd, 5u);
    // A range that touches nothing drawn has no clip at all.
    EXPECT_TRUE(!renderer.ClipToRendered(2u, 2u, &clipStart, &clipEnd));
    // The whole paragraph, markers included, clips to the whole drawn
    // text.
    EXPECT_TRUE(renderer.ClipToRendered(0u, 9u, &clipStart, &clipEnd));
    EXPECT_EQ(clipStart, 0u);
    EXPECT_EQ(clipEnd, 9u);

    // A plain drawn word is fully rendered; the marked text is not.
    EXPECT_TRUE(renderer.RangeIsRendered(4u, 1u));
    EXPECT_TRUE(!renderer.RangeIsRendered(0u, 9u));
}

TEST(DocumentRenderer, StepsSkipTheHiddenMarkers) {
    FakeEngine engine;
    DocumentRenderer renderer;
    renderer.SetTextEngine(&engine);
    renderer.SetTheme(BaseMetrics(), BasePalette());
    const std::string source = "a **b** c";
    renderer.SetSourceText(&source);

    const Document doc = Doc({MarkedPara()});
    renderer.Measure(doc, 1400.0f);

    // One step to the right from 'b' crosses the closing markers and
    // lands on the text after them.
    EXPECT_EQ(renderer.StepGrapheme(4u, false), 7u);
    // One step to the left lands before the space.
    EXPECT_EQ(renderer.StepGrapheme(4u, true), 1u);
    // From the end of the paragraph, a step left lands before 'c'.
    EXPECT_EQ(renderer.StepGrapheme(9u, true), 8u);
    // The right at the end of the document stays put.
    EXPECT_EQ(renderer.StepGrapheme(9u, false), 9u);
    // A word step shares the boundaries of the shared navigation.
    EXPECT_EQ(renderer.StepWord(9u, true), 8u);
}

// Ctrl+Right has to land on drawn text on every press. The raw word step
// walks from byte to byte, so it stops inside the markers, inside the gap
// bytes between blocks, and inside a table's separator row — a row that
// draws a rule and no text. The caret then stood in the middle of a word
// or on a table border. The renderer's step snaps to the drawn text.
TEST(DocumentRenderer, WordStepsStayOnDrawnTextPastATable) {
    FakeEngine engine;
    DocumentRenderer renderer;
    renderer.SetTextEngine(&engine);
    renderer.SetTheme(BaseMetrics(), BasePalette());
    const std::string source =
        "IT Hub organiserer AU's data i syv artifact-kategorier.\n"
        "\n"
        "| Kategori | Antal |\n"
        "| --- | --- |\n"
        "| Informationsmodel | 1 |\n";
    Document doc;
    ASSERT_TRUE(ParseMarkdown(source, doc));
    renderer.SetSourceText(&source);
    renderer.Measure(doc, 1400.0f);
    ASSERT_GE(renderer.blocks().size(), 2u);

    const uint32_t separator = static_cast<uint32_t>(source.find("| --- | --- |"));
    ASSERT_TRUE(separator != UINT32_MAX);
    const uint32_t separatorEnd = separator + 13u;

    auto landsOnDrawnLine = [&](uint32_t at) {
        // The rule of the separator row draws, but nothing in that row is
        // text, so a caret there is a caret on a border.
        if (at >= separator && at < separatorEnd) return false;
        float x = 0.0f, y = 0.0f, w = 0.0f, h = 0.0f;
        if (!renderer.OffsetToRect(at, &x, &y, &w, &h)) return false;
        return h > 5.0f;  // a drawn line, not a bare strip
    };

    uint32_t offset = 0;
    int advances = 0;
    for (int step = 0; step < 64 && offset < source.size(); ++step) {
        const uint32_t next = renderer.StepWord(offset, false);
        if (next == offset) break;
        EXPECT_TRUE(landsOnDrawnLine(next));
        offset = next;
        ++advances;
    }
    EXPECT_GE(advances, 8);
    EXPECT_GT(offset, static_cast<uint32_t>(source.find("kategorier")));

    // And back again: never onto a byte that draws nothing.
    for (int step = 0; step < 64 && offset > 0; ++step) {
        const uint32_t back = renderer.StepWord(offset, true);
        if (back == offset) break;
        EXPECT_TRUE(landsOnDrawnLine(back));
        offset = back;
    }
    EXPECT_EQ(offset, 0u);
}

TEST(DocumentRenderer, PointToOffsetIsExactBetweenCharacters) {
    FakeEngine engine;
    DocumentRenderer renderer;
    renderer.SetTextEngine(&engine);
    renderer.SetTheme(BaseMetrics(), BasePalette());

    const Document doc = Doc({Para("ab")});
    renderer.Measure(doc, 1400.0f);
    ASSERT_EQ(renderer.blocks().size(), 1u);
    const LaidOutBlock& block = renderer.blocks()[0];
    ASSERT_EQ(block.lines.size(), 1u);

    // The character grid of the fake engine: half an em per character.
    const float charW = kBodyEm * 0.5f;
    const float midY = block.y + block.lines[0].height * 0.5f;

    uint32_t offset = 0;
    // Between the two characters.
    EXPECT_TRUE(renderer.PointToOffset(block.x + charW * 1.2f, midY, &offset));
    EXPECT_EQ(offset, 1u);
    // Before the first character.
    EXPECT_TRUE(renderer.PointToOffset(block.x + charW * 0.1f, midY, &offset));
    EXPECT_EQ(offset, 0u);
    // Past the right end of the line: its last insertion position, the
    // paragraph end.
    EXPECT_TRUE(renderer.PointToOffset(block.x + charW * 9.0f, midY, &offset));
    EXPECT_EQ(offset, 2u);
    // The left margin of the column is not a caret; the caller keeps
    // the line selection.
    EXPECT_TRUE(!renderer.PointToOffset(block.x - 20.0f, midY, &offset));
    EXPECT_EQ(renderer.HitTestPoint(block.x - 20.0f, midY), UINT32_MAX);
}

TEST(DocumentRenderer, WrappedLineClicksLandOnTheLine) {
    FakeEngine engine;
    DocumentRenderer renderer;
    renderer.SetTextEngine(&engine);
    renderer.SetTheme(BaseMetrics(), BasePalette());

    // A pane narrow enough that the padding has slid to its minimum:
    // the column that is left wraps the word.
    const Document doc = Doc({Para("abcdef")});
    renderer.Measure(doc, 60.0f);
    ASSERT_EQ(renderer.blocks().size(), 1u);
    const LaidOutBlock& block = renderer.blocks()[0];
    ASSERT_EQ(block.lines.size(), 2u);
    const float mid1 = block.y + block.lines[0].height * 0.5f;
    const float mid2 =
        block.y + block.lines[0].height + block.lines[1].height * 0.5f;

    uint32_t offset = 0;
    // Far right on the first line: the end of that line, not of the
    // paragraph.
    EXPECT_TRUE(renderer.PointToOffset(block.x + 200.0f, mid1, &offset));
    EXPECT_EQ(offset, 3u);
    // The second line ends the paragraph.
    EXPECT_TRUE(renderer.PointToOffset(block.x + 200.0f, mid2, &offset));
    EXPECT_EQ(offset, 6u);
}

TEST(DocumentRenderer, ListClicksAndCaretRectsUseTheMarkerGutter) {
    FakeEngine engine;
    DocumentRenderer renderer;
    renderer.SetTextEngine(&engine);
    renderer.SetTheme(BaseMetrics(), BasePalette());

    Node item = ListItem(false, 0, "item");
    item.contentOffset = 2;
    item.contentLength = 4;
    item.children[0].srcOffset = 2;
    item.children[0].srcLength = 4;

    const Document doc = Doc({item});
    renderer.Measure(doc, 1400.0f);
    ASSERT_EQ(renderer.blocks().size(), 1u);
    const LaidOutBlock& block = renderer.blocks()[0];
    ASSERT_EQ(block.lines.size(), 1u);

    // The bullet glyph measures wider than the fixed formula once the
    // list layout clears it against the engine, so read the gutter the
    // layout actually reserved instead of recomputing the old formula.
    const float markerW = block.markerWidth;

    // A caret rect on the item text starts after the marker gutter.
    float x = 0.0f;
    float y = 0.0f;
    float w = 0.0f;
    float h = 0.0f;
    EXPECT_TRUE(renderer.OffsetToRect(2, &x, &y, &w, &h));
    EXPECT_NEAR(x, block.x + markerW, 0.01f);

    // A click on the marker gutter is a caret at the start of the
    // item's text, never on the bullet.
    uint32_t offset = 0;
    EXPECT_TRUE(renderer.PointToOffset(
        block.x + 2.0f, block.y + block.lines[0].height * 0.5f, &offset));
    EXPECT_EQ(offset, 2u);
}

TEST(DocumentRenderer, TableClicksLandInTheClickedCell) {
    FakeEngine engine;
    DocumentRenderer renderer;
    renderer.SetTextEngine(&engine);
    renderer.SetTheme(BaseMetrics(), BasePalette());

    Node table = Table({{"A", "B"}, {"C", "D"}});
    uint32_t src = 0;
    for (TableRow& row : table.rows) {
        for (TableCell& cell : row.cells) {
            cell.srcOffset = src;
            cell.srcEnd = src + 1;
            cell.u16ToSrc = {src};
            cell.u16ToSrcEnd = {src + 1};
            ++src;
        }
    }

    const Document doc = Doc({table});
    renderer.Measure(doc, 1400.0f);
    ASSERT_EQ(renderer.blocks().size(), 1u);
    const LaidOutBlock& block = renderer.blocks()[0];
    ASSERT_EQ(block.tableLayout.rows.size(), 2u);

    const float colW = block.tableLayout.colW;
    const float rowH = block.tableLayout.rowHeights[0];
    const float midY = block.y + rowH * 0.5f;

    // The second cell of the first row owns the source byte 1.
    uint32_t offset = 0;
    EXPECT_TRUE(renderer.PointToOffset(
        block.x + colW + BaseMetrics().cellPadX + 2.0f, midY, &offset));
    EXPECT_EQ(offset, 1u);

    // The fourth cell owns the source byte 3.
    const float midY2 =
        block.y + rowH + block.tableLayout.rowHeights[1] * 0.5f;
    EXPECT_TRUE(renderer.PointToOffset(
        block.x + colW + BaseMetrics().cellPadX + 2.0f, midY2, &offset));
    EXPECT_EQ(offset, 3u);
}

// Regression (empty-cell click): an empty cell renders no text, so the
// nearest drawn span lives in a different cell. A click must activate
// the clicked cell itself: the caret parks at the cell's own content
// start and has a rect to draw at (table guideline 7).
TEST(DocumentRenderer, EmptyTableCellClickKeepsCaretInClickedCell) {
    FakeEngine engine;
    DocumentRenderer renderer;
    renderer.SetTextEngine(&engine);
    renderer.SetTheme(BaseMetrics(), BasePalette());

    Node table = Table({{"A"}, {""}});
    table.rows[0].cells[0].srcOffset = 2;
    table.rows[0].cells[0].srcEnd = 3;
    table.rows[0].cells[0].u16ToSrc = {2};
    table.rows[0].cells[0].u16ToSrcEnd = {3};
    table.rows[1].cells[0].srcOffset = 24;
    table.rows[1].cells[0].srcEnd = 24;

    const Document doc = Doc({table});
    renderer.Measure(doc, 1400.0f);
    ASSERT_EQ(renderer.blocks().size(), 1u);
    const LaidOutBlock& block = renderer.blocks()[0];
    ASSERT_EQ(block.tableLayout.rows.size(), 2u);

    const float emptyY =
        block.y + block.tableLayout.rowHeights[0] +
        block.tableLayout.rowHeights[1] * 0.5f;
    uint32_t offset = 0;
    EXPECT_TRUE(renderer.PointToOffset(
        block.x + BaseMetrics().cellPadX + 2.0f, emptyY, &offset));
    EXPECT_EQ(offset, 24u);
    EXPECT_EQ(renderer.NormalizeToRenderedCaret(24u), 24u);

    // Cursor visible: the empty cell has a rect to draw the caret at.
    float rx = 0.0f, ry = 0.0f, rw = 0.0f, rh = 0.0f;
    EXPECT_TRUE(renderer.OffsetToRect(24u, &rx, &ry, &rw, &rh));
}

// Regression (CSV cell click): a data table's columns are as wide as
// their widest word, so most of a cell is empty space beside the glyphs.
// The click is a document point, and a point in a cell's padding must
// resolve to that cell's own field, not to whichever cell of the row the
// walk happened to visit first or last. csv::FieldAt is the reader of the
// field a caret sits in, so the test asks it the same question the edit
// path asks, and the cases are the ones a reader meets: a click on the
// glyphs, a click in the padding on either side of them, a row below the
// first, the header row, the line-number gutter, and past the last
// column. The same records serve a markdown table, which is checked at
// the end.
TEST(DocumentRenderer, CsvClicksResolveTheClickedField) {
    FakeEngine engine;
    DocumentRenderer renderer;
    renderer.SetTextEngine(&engine);
    renderer.SetTheme(BaseMetrics(), BasePalette());
    renderer.SetContentWidthMode(3);

    // Row 1 has an empty first field, the case that used to hand the
    // whole row's clicks to the first column.
    const std::string csv = "name,age,city\n,30,oslo\nbob,41,rome\n";
    const Document doc = csvdoc::BuildDocument(csv, "t.csv");
    renderer.SetSourceText(&csv);
    renderer.Measure(doc, 900.0f);

    const LaidOutBlock* table = nullptr;
    for (const LaidOutBlock& block : renderer.blocks()) {
        if (block.kind == BlockKind::Table) table = &block;
    }
    ASSERT_TRUE(table != nullptr);
    ASSERT_EQ(table->tableLayout.colXs.size(), 4u);

    const float pad = BaseMetrics().cellPadX;
    float rowTop = table->y;
    for (size_t r = 0; r < table->tableLayout.rows.size(); ++r) {
        const float rowH = table->tableLayout.rowHeights[r];
        const float midY = rowTop + rowH * 0.5f;
        for (size_t c = 0; c < table->tableLayout.rows[r].size(); ++c) {
            const TableCell& cell = doc.nodes[0].rows[r].cells[c];
            const float colX =
                table->x + table->tableLayout.colXs[c];
            const float colW = table->tableLayout.colWs[c];
            // The glyphs, the cell's left padding and its right padding
            // are one column: every one of them names this field.
            for (const float x : {colX + pad + 2.0f, colX + 2.0f,
                                  colX + colW - 2.0f}) {
                uint32_t offset = 0;
                ASSERT_TRUE(renderer.PointToOffset(x, midY, &offset));
                csv::FieldRange field;
                ASSERT_TRUE(csv::FieldAt(csv, ',', offset, &field));
                EXPECT_EQ(field.start, cell.srcOffset);
            }
        }
        rowTop += rowH;
    }

    // The line-number column and the page margin left of the table own
    // no field, and neither does a point past the last column.
    const float midHeaderY =
        table->y + table->tableLayout.rowHeights[0] * 0.5f;
    EXPECT_FALSE(renderer.PointToOffset(table->x + 2.0f, midHeaderY, nullptr));
    const float pastRight =
        table->x + table->tableLayout.colXs[3] + 40.0f;
    EXPECT_FALSE(renderer.PointToOffset(pastRight, midHeaderY, nullptr));

    // A markdown table shares the cell records, so a click in the padding
    // of its second or third column names that cell too.
    const std::string mdSrc = "| a | b | c |\n|---|---|---|\n| 1 | 2 | 3 |\n";
    Document md;
    ASSERT_TRUE(ParseMarkdown(mdSrc, md));
    renderer.SetSourceText(&mdSrc);
    renderer.Measure(md, 900.0f);
    const LaidOutBlock* mdTable = nullptr;
    for (const LaidOutBlock& block : renderer.blocks()) {
        if (block.kind == BlockKind::Table) mdTable = &block;
    }
    ASSERT_TRUE(mdTable != nullptr);
    const Node& node = md.nodes[mdTable->nodeIndex];
    ASSERT_EQ(node.rows.size(), 2u);
    const float mdMidY =
        mdTable->y + mdTable->tableLayout.rowHeights[0] * 0.5f;
    for (size_t c = 1; c < 3; ++c) {
        const float colX = mdTable->x + mdTable->tableLayout.colXs[c];
        const float colW = mdTable->tableLayout.colWs[c];
        uint32_t offset = 0;
        ASSERT_TRUE(renderer.PointToOffset(colX + colW - 2.0f, mdMidY,
                                           &offset));
        const TableCell& cell = node.rows[0].cells[c];
        EXPECT_GE(offset, cell.srcOffset);
        EXPECT_LE(offset, cell.srcEnd);
    }
}

// Regression (blank paragraph click): a blank line between
// paragraphs is a node of its own, and a click on its band must park
// the caret there, on the placeholder line, not in a neighbour.
TEST(DocumentRenderer, BlankParagraphClickKeepsTheCaretOnTheLine) {
    FakeEngine engine;
    DocumentRenderer renderer;
    renderer.SetTextEngine(&engine);
    renderer.SetTheme(BaseMetrics(), BasePalette());

    Node blank;
    blank.block = BlockKind::Paragraph;
    blank.virtualEmptyParagraph = true;
    blank.contentOffset = 7;

    const Document doc = Doc({Para("First"), blank, Para("Second")});
    renderer.Measure(doc, 1400.0f);
    ASSERT_EQ(renderer.blocks().size(), 3u);
    const LaidOutBlock& block = renderer.blocks()[1];
    ASSERT_TRUE(!block.lines.empty());

    uint32_t offset = 0xFFFFFFFFu;
    EXPECT_TRUE(renderer.PointToOffset(
        block.x + 30.0f, block.y + block.lines[0].height * 0.5f, &offset));
    EXPECT_EQ(offset, 7u);
    EXPECT_EQ(renderer.NormalizeToRenderedCaret(offset), 7u);
}


TEST(DocumentRenderer, SourceModeDrawsTheRawBufferWithEveryByteAddressable) {
    FakeEngine engine;
    DocumentRenderer renderer;
    renderer.SetTextEngine(&engine);
    renderer.SetTheme(BaseMetrics(), BasePalette());

    // The find guide's view-modes clause (4): the raw buffer, markers
    // and all, is what the source view draws.
    const std::string source = "# Title\n\nA **bold** line.\n";
    renderer.SetSourceText(&source);
    renderer.SetSourceMode(true);

    // The document is deliberately empty: the raw buffer replaces it.
    const Document empty;
    renderer.Measure(empty, 600.0f);

    ASSERT_EQ(renderer.blocks().size(), 1u);
    const LaidOutBlock& block = renderer.blocks()[0];
    EXPECT_EQ(block.lines.size(), 3u);

    // Every byte of the buffer is drawn, so the map to the source is
    // the identity over the whole buffer, with the end sentinel the
    // mapping always carries.
    EXPECT_EQ(block.visToSrc.size(), source.size() + 1);
    EXPECT_EQ(block.visToSrc.front(), 0u);
    EXPECT_EQ(block.visToSrc.back(),
              static_cast<uint32_t>(source.size()));

    // The find scope accepts raw bytes here: the '#' and the '**'
    // markers are text on screen.
    EXPECT_TRUE(renderer.RangeIsRendered(0, 1));
    EXPECT_TRUE(renderer.RangeIsRendered(11, 2));

    // Nothing is stepped over in the source view, so the caret
    // normalization keeps every offset exactly where it is.
    const uint32_t samples[] = {0u, 7u, 11u, 17u, 25u};
    for (uint32_t at : samples) {
        EXPECT_EQ(renderer.NormalizeToRenderedCaret(at), at);
    }

    // Switching back returns to the document layout.
    renderer.SetSourceMode(false);
    const Document doc = Doc({Para("hello")});
    renderer.Measure(doc, 600.0f);
    ASSERT_EQ(renderer.blocks().size(), 1u);
    EXPECT_EQ(renderer.blocks()[0].visToSrc.size(), 6u);
}

// The source view's line numbers, always on. The column sits left of the
// text, the text starts after it, a press in it lands where a press at
// the text's own left edge lands, and no selection covers a digit.
TEST(DocumentRenderer, SourceModeNumbersTheLinesOutsideTheText) {
    FakeEngine engine;
    DocumentRenderer renderer;
    renderer.SetTextEngine(&engine);
    renderer.SetTheme(BaseMetrics(), BasePalette());

    const std::string source = "alpha\nbeta\ngamma\n";
    renderer.SetSourceText(&source);
    renderer.SetSourceMode(true);
    const Document empty;
    renderer.Measure(empty, 800.0f);

    ASSERT_EQ(renderer.blocks().size(), 1u);
    const LaidOutBlock& block = renderer.blocks()[0];
    // One number per source line, not per display line.
    EXPECT_EQ(renderer.LineNumbersDrawn(), 3u);

    // The column is measured from the buffer's line count, at the em the
    // raw text is drawn in, and the text starts after it.
    LayoutMetrics gutterMetrics = BaseMetrics();
    // The shell hands no code role size here, so the frame's own base
    // metric at the zoom is the em, the same rule the raw text follows.
    gutterMetrics.codeFontSize =
        BaseMetrics().codeFontSize;
    const linegutter::Metrics gutter =
        linegutter::Measure(3, gutterMetrics, &engine, 1.0f);
    EXPECT_TRUE(gutter.width > 0.0f);
    EXPECT_NEAR(block.x,
                BaseMetrics().padX + BaseMetrics().codePad + gutter.width,
                0.01f);

    // The second line's own top, and the offset its first byte holds.
    ASSERT_TRUE(block.lines.size() >= 2u);
    const float lineTop = block.y + block.lines[0].height;
    const float y = lineTop + block.lines[1].height * 0.5f;
    const uint32_t atEdge = renderer.HitTestPoint(block.x + 0.5f, y);
    const uint32_t inGutter = renderer.HitTestPoint(block.x - 3.0f, y);
    EXPECT_EQ(atEdge, static_cast<uint32_t>(6));
    // A press in the column is a press left of the text: no caret, so the
    // shell keeps the Word-like line selection, which names the line's own
    // source range and never a digit.
    EXPECT_EQ(inGutter, UINT32_MAX);
    uint32_t lineStart = 0;
    uint32_t lineEnd = 0;
    ASSERT_TRUE(renderer.LineRangeAtPoint(block.x - 3.0f, y, &lineStart,
                                          &lineEnd));
    EXPECT_EQ(lineStart, 6u);
    // The line's own range, its break included or not, and never a digit.
    EXPECT_TRUE(lineEnd == 10u || lineEnd == 11u);

    // A selection over the whole buffer never reaches into the column.
    const std::vector<Rect> rects =
        renderer.SelectionRects(0, static_cast<uint32_t>(source.size()));
    ASSERT_TRUE(!rects.empty());
    for (const Rect& rect : rects) {
        EXPECT_GE(rect.x, block.x - 0.01f);
    }
}

// The numbers reach the target, in the column, and nowhere in the text.
TEST(DocumentRenderer, SourceModePaintsTheNumbersInTheColumn) {
    FakeEngine engine;
    RecordingTarget target;
    DocumentRenderer renderer;
    renderer.SetTextEngine(&engine);
    renderer.SetTheme(BaseMetrics(), BasePalette());

    const std::string source = "alpha\nbeta\n";
    renderer.SetRenderTarget(&target);
    const float height = renderer.RenderSourceView(source, 800.0f, 0.0f, 0.0f);
    EXPECT_TRUE(height > 0.0f);

    ASSERT_EQ(renderer.blocks().size(), 1u);
    const LaidOutBlock& block = renderer.blocks()[0];
    int numbers = 0;
    const char* expected[] = {"1", "2"};
    std::size_t next = 0;
    const auto isNumber = [&](const std::string& text) {
        return text == "1" || text == "2";
    };
    for (const RecordingTarget::Text& drawn : target.texts) {
        if (next < 2 && drawn.text == expected[next]) {
            // Painted left of the text column...
            EXPECT_LT(drawn.x, block.x);
            // ...and on the baseline of the line it numbers, so the two
            // engines' natural boxes cannot drop a number a line low.
            bool onLineBaseline = false;
            for (const RecordingTarget::Text& other : target.texts) {
                if (isNumber(other.text)) continue;
                if (other.baseline == drawn.baseline) onLineBaseline = true;
            }
            EXPECT_TRUE(onLineBaseline);
            ++numbers;
            ++next;
        }
    }
    EXPECT_EQ(numbers, 2);
}

// A find jump into a table: the offsets of a cell live in the cell's
// own rendered map, so the jump's y has to come from the cell's region.
// Before this the table match had no y at all and the jump went
// nowhere.
TEST(DocumentRenderer, YForOffsetFindsTextInsideTableCells) {
    FakeEngine engine;
    DocumentRenderer renderer;
    renderer.SetTextEngine(&engine);
    renderer.SetTheme(BaseMetrics(), BasePalette());

    Node table = Table({{"A", "B"}, {"C", "D"}});
    uint32_t src = 0;
    for (TableRow& row : table.rows) {
        for (TableCell& cell : row.cells) {
            cell.srcOffset = src;
            cell.srcEnd = src + 1;
            cell.u16ToSrc = {src};
            cell.u16ToSrcEnd = {src + 1};
            ++src;
        }
    }

    const Document doc = Doc({table});
    renderer.Measure(doc, 1400.0f);
    ASSERT_EQ(renderer.blocks().size(), 1u);
    const LaidOutBlock& block = renderer.blocks()[0];
    ASSERT_EQ(block.tableLayout.rows.size(), 2u);

    // Byte 0 is the first cell of the first row.
    float y = -1.0f;
    ASSERT_TRUE(renderer.YForOffset(0, y));
    EXPECT_TRUE(std::fabs(y - (block.y + BaseMetrics().cellPadY)) < 0.5f);

    // Byte 2 opens the second row, so the jump lands one row down.
    const float rowTwo = block.y + block.tableLayout.rowHeights[0];
    y = -1.0f;
    ASSERT_TRUE(renderer.YForOffset(2, y));
    EXPECT_TRUE(std::fabs(y - (rowTwo + BaseMetrics().cellPadY)) < 0.5f);
}

// A mark or a selection in a table cell must sit on the drawn line, and
// a cell draws its line at the column alignment. The range rectangles
// read the same alignment, so the highlight is not stuck at the left
// padding (highlighting spec 8).
TEST(DocumentRenderer, RangeRectsFollowTheCellAlignment) {
    FakeEngine engine;
    DocumentRenderer renderer;
    renderer.SetTextEngine(&engine);
    renderer.SetTheme(BaseMetrics(), BasePalette());

    Node table = Table({{"A", "B"}});
    table.aligns = {ColumnAlign::Center, ColumnAlign::Right};
    uint32_t src = 0;
    for (TableRow& row : table.rows) {
        for (TableCell& cell : row.cells) {
            cell.srcOffset = src;
            cell.srcEnd = src + 1;
            cell.u16ToSrc = {src};
            cell.u16ToSrcEnd = {src + 1};
            ++src;
        }
    }

    const Document doc = Doc({table});
    renderer.Measure(doc, 1400.0f);
    ASSERT_EQ(renderer.blocks().size(), 1u);
    const LaidOutBlock& block = renderer.blocks()[0];

    const float leftEdge = block.x + BaseMetrics().cellPadX;
    const float innerW = block.tableLayout.colW - 2.0f * BaseMetrics().cellPadX;

    // The centered cell: the rect is pushed toward the middle.
    const std::vector<Rect> centered = renderer.SelectionRects(0, 1);
    ASSERT_EQ(centered.size(), 1u);
    EXPECT_TRUE(centered[0].x > leftEdge + 1.0f);

    // The right-aligned cell: the rect ends at the right edge of its
    // own column's line box, inside the padding.
    const std::vector<Rect> right = renderer.SelectionRects(1, 2);
    ASSERT_EQ(right.size(), 1u);
    const float secondLeftEdge = leftEdge + block.tableLayout.colW;
    EXPECT_TRUE(std::fabs((right[0].x + right[0].width) -
                          (secondLeftEdge + innerW)) < 1.0f);
}

// Owner decision 5, 2026-11-28: the two caret models must answer the
// same rectangle for a centred and a right-aligned cell before the mac
// record adoption lands. The shared model is the cache's answer from a
// block built with the column's alignment; the mac model is the
// renderer's own OffsetToRect over the same measured lines. Before this
// test the mac answer ignored the alignment, so the caret of a centred
// header cell sat at the cell's left edge while its glyphs sat in the
// middle.
TEST(DocumentRenderer, CaretRectsAgreeForAlignedCells) {
    FakeEngine engine;
    DocumentRenderer renderer;
    renderer.SetTextEngine(&engine);
    renderer.SetTheme(BaseMetrics(), BasePalette());

    Node table = Table({{"A", "B"}});
    table.aligns = {ColumnAlign::Center, ColumnAlign::Right};
    uint32_t src = 0;
    for (TableRow& row : table.rows) {
        for (TableCell& cell : row.cells) {
            cell.srcOffset = src;
            cell.srcEnd = src + 1;
            cell.u16ToSrc = {src};
            cell.u16ToSrcEnd = {src + 1};
            ++src;
        }
    }

    const Document doc = Doc({table});
    renderer.Measure(doc, 1400.0f);
    ASSERT_EQ(renderer.blocks().size(), 1u);
    const LaidOutBlock& block = renderer.blocks()[0];
    ASSERT_EQ(block.tableLayout.rows.size(), 1u);

    LayoutCache cache;
    for (size_t c = 0; c < block.tableLayout.rows[0].size(); ++c) {
        const LaidOutBlock::TableCellLayout& cell =
            block.tableLayout.rows[0][c];
        const float innerW = block.tableLayout.colWs[c] -
                             2.0f * BaseMetrics().cellPadX;
        const ColumnAlign align = c == 0 ? ColumnAlign::Center
                                         : ColumnAlign::Right;
        const platform::TextAlign seamAlign =
            align == ColumnAlign::Center ? platform::TextAlign::Center
                                         : platform::TextAlign::Right;
        const platform::TextLayoutHandle layout =
            platform::MakeLineLayout(cell.lines, innerW, seamAlign);
        ASSERT_TRUE(layout != nullptr);

        BlockLayout bl;
        bl.layout = layout;
        bl.x = block.x + block.tableLayout.colXs[c] +
               BaseMetrics().cellPadX;
        bl.y = block.y + BaseMetrics().cellPadY;
        bl.width = innerW;
        bl.srcOffset = static_cast<uint32_t>(c);
        bl.srcLength = 1;
        bl.u16ToSrc = {static_cast<uint32_t>(c)};
        bl.u16ToSrcEnd = {static_cast<uint32_t>(c + 1)};
        cache.Add(bl);

        float cacheX = 0.0f, cacheY = 0.0f, cacheH = 0.0f;
        ASSERT_TRUE(cache.OffsetToCaretRect(static_cast<uint32_t>(c),
                                            &cacheX, &cacheY, &cacheH));

        float macX = 0.0f, macY = 0.0f, macW = 0.0f, macH = 0.0f;
        ASSERT_TRUE(renderer.OffsetToRect(static_cast<uint32_t>(c), &macX,
                                          &macY, &macW, &macH));
        EXPECT_NEAR(macX, cacheX, 0.01f);
    }
}

// The laid-out runs carry the palette's colours inside them, so a
// theme change must lay the document out again before it can draw in
// the new appearance: dark mode once kept the light theme's dark ink
// on the dark page.
TEST(DocumentRenderer, RecoloursTheRunsWhenTheThemeChanges) {
    FakeEngine engine;
    DocumentRenderer renderer;
    renderer.SetTextEngine(&engine);
    renderer.SetTheme(BaseMetrics(), BasePalette());

    const Document doc = Doc({Para("one")});
    renderer.Measure(doc, 1400.0f);
    ASSERT_EQ(renderer.blocks().size(), 1u);
    ASSERT_EQ(renderer.blocks()[0].lines.size(), 1u);
    const TextLine& light = renderer.blocks()[0].lines[0];
    ASSERT_EQ(light.runs.size(), 1u);
    EXPECT_TRUE(light.runs[0].color.r < 0.3f);  // the light theme's dark ink

    Palette dark = BasePalette();
    dark.textPrimary = ThemeColor{0.9f, 0.9f, 0.9f, 1.0f};
    renderer.SetTheme(BaseMetrics(), dark);
    renderer.Measure(doc, 1400.0f);
    const TextLine& fresh = renderer.blocks()[0].lines[0];
    ASSERT_EQ(fresh.runs.size(), 1u);
    EXPECT_TRUE(fresh.runs[0].color.r > 0.8f);  // the new appearance's ink
}

// A blank line next to a list is a caret paragraph in the model (the
// word-processor guidelines keep it addressable). While reading it is
// not a block anyone sees: it drops out of the layout entirely, so
// the list's own gap runs straight into its neighbor.
TEST(DocumentRenderer, DrawsTheBlankLineNextToListBareInBothModes) {
    FakeEngine engine;
    DocumentRenderer renderer;
    renderer.SetTextEngine(&engine);
    renderer.SetTheme(BaseMetrics(), BasePalette());

    Node heading = Para("H");
    heading.block = BlockKind::Heading;
    heading.level = 2;
    Node blank;
    blank.block = BlockKind::Paragraph;
    blank.virtualEmptyParagraph = true;
    const Document doc = Doc({heading, blank, ListItem(false, 0, "i")});

    renderer.SetEditing(true);
    const float editing = renderer.Measure(doc, 1400.0f);
    renderer.SetEditing(false);
    const float reading = renderer.Measure(doc, 1400.0f);

    // The blank line next to the list is bare in both modes: editing
    // keeps the block for the caret at the strip's few points, and
    // reading drops it. The modes differ by that strip, not by an empty
    // row, which is what a reader saw before.
    EXPECT_TRUE(editing - reading >= 0.0f);
    EXPECT_TRUE(editing - reading < 8.0f);
}


// --- Standalone SVG documents ------------------------------------------------
//
// A diagram file is drawn by the SVG reader, so its placement rules are
// checked here against the same fixed text engine the rest of the suite
// uses. A browser is the reference for every one of them.

TEST(DocumentRenderer, SvgFeatureBackgroundFitsRepackedVisibleStories) {
    platform::SvgDoc doc;
    ASSERT_TRUE(doc.Load(
        "<svg width='300' height='360'>"
        "<rect id='feature-background-63879' x='0' y='10' width='240' height='300' fill='#eee'/>"
        "<rect id='story-a' x='10' y='100' width='200' height='60' fill='#fff'/>"
        "<rect id='story-b' x='10' y='180' width='200' height='60' fill='#fff'/>"
        "</svg>"));
    doc.SetHiddenIds({"story-a"});
    RecordingTarget target;
    FakeEngine engine;
    doc.Draw(&target, &engine, 0.0f, 0.0f, 300.0f, 360.0f);

    const RecordingTarget::Fill* background = nullptr;
    for (const RecordingTarget::Fill& fill : target.fills) {
        if (std::abs(fill.rect.x) < 0.01f &&
            std::abs(fill.rect.width - 240.0f) < 0.01f) {
            background = &fill;
            break;
        }
    }
    ASSERT_TRUE(background != nullptr);
    EXPECT_NEAR(10.0f, background->rect.y, 0.01f);
    EXPECT_NEAR(168.0f, background->rect.height, 0.01f);

    // When no card remains, the background stops just below the header.
    RecordingTarget empty;
    doc.SetHiddenIds({"story-a", "story-b"});
    doc.Draw(&empty, &engine, 0.0f, 0.0f, 300.0f, 360.0f);
    background = nullptr;
    for (const RecordingTarget::Fill& fill : empty.fills) {
        if (std::abs(fill.rect.x) < 0.01f &&
            std::abs(fill.rect.width - 240.0f) < 0.01f) {
            background = &fill;
            break;
        }
    }
    ASSERT_TRUE(background != nullptr);
    EXPECT_NEAR(94.0f, background->rect.height, 0.01f);
}

TEST(DocumentRenderer, SvgCentresAMiddleAnchoredLabel) {
    platform::SvgDoc doc;
    ASSERT_TRUE(doc.Load(
        "<svg width='200' height='100'>"
        "<text x='100' y='40' text-anchor='middle' font-size='10'>abcd</text>"
        "</svg>"));
    RecordingTarget target;
    FakeEngine engine;
    doc.Draw(&target, &engine, 0.0f, 0.0f, 200.0f, 100.0f);

    ASSERT_EQ(target.texts.size(), 1u);
    // Four characters at five points each is twenty wide, so the label
    // starts ten points left of its anchor. Drawing from the anchor
    // itself would shift every label in a diagram right by half.
    EXPECT_NEAR(target.texts[0].x, 90.0f, 0.01f);
}

TEST(DocumentRenderer, WindowsSetEditCaretAndTypingGate) {
    std::ifstream app("../src/app.cpp");
    if (!app) app.open("src/app.cpp");
    ASSERT_TRUE(app.good());
    std::string source((std::istreambuf_iterator<char>(app)),
                       std::istreambuf_iterator<char>());

    const std::size_t begin = source.find("void AppWindow::SetEdit(bool on)");
    ASSERT_TRUE(begin != std::string::npos);
    const std::size_t end = source.find("// The format state query", begin);
    ASSERT_TRUE(end != std::string::npos);
    const std::string setEdit = source.substr(begin, end - begin);

    const std::size_t setFocus = setEdit.find("SetFocus(hwnd_content_);");
    const std::size_t paint = setEdit.find("ForceRepaintNow();");
    const std::size_t ensure = setEdit.find("EnsureCaretVisible();");
    ASSERT_TRUE(setFocus != std::string::npos);
    ASSERT_TRUE(paint != std::string::npos);
    ASSERT_TRUE(ensure != std::string::npos);
    EXPECT_TRUE(setFocus < paint);
    EXPECT_TRUE(paint < ensure);
    const std::size_t update = setEdit.find("UpdateCaretPosition();", ensure);
    EXPECT_TRUE(update != std::string::npos);
    EXPECT_TRUE(update > ensure);
    EXPECT_TRUE(setEdit.find("SetTimer(hwnd_content_, 7") != std::string::npos);

    const std::size_t ensureBegin = source.find("bool AppWindow::EnsureCaretVisible()");
    ASSERT_TRUE(ensureBegin != std::string::npos);
    const std::size_t ensureEnd = source.find("void AppWindow::OnSetFocus", ensureBegin);
    const std::string ensureBody = source.substr(ensureBegin, ensureEnd - ensureBegin);
    EXPECT_TRUE(ensureBody.find("layout_cache_.OffsetToCaretRect") != std::string::npos);
    // The caret is painted into the page, not created as a system caret: the
    // page is a Direct2D surface, and the DC caret never showed on it.
    EXPECT_TRUE(ensureBody.find("ShowPaintedCaret(") != std::string::npos);
    EXPECT_TRUE(ensureBody.find("CreateCaret") == std::string::npos);
    EXPECT_TRUE(ensureBody.find("ShowCaret(") == std::string::npos);

    const std::size_t showBegin = source.find("void AppWindow::ShowPaintedCaret");
    ASSERT_TRUE(showBegin != std::string::npos);
    const std::size_t showEnd = source.find("void AppWindow::HidePaintedCaret", showBegin);
    const std::string showBody = source.substr(showBegin, showEnd - showBegin);
    // The rect goes to the shared frame, which paints the bar above the page.
    EXPECT_TRUE(showBody.find("renderer_.SetCaretRect(true") != std::string::npos);
    // ... and it blinks on the system's own interval.
    EXPECT_TRUE(showBody.find("GetCaretBlinkTime()") != std::string::npos);
    EXPECT_TRUE(showBody.find("SetTimer(hwnd_content_, 8") != std::string::npos);
    EXPECT_TRUE(source.find("void AppWindow::BlinkPaintedCaret") != std::string::npos);
    EXPECT_TRUE(source.find("case WM_TIMER:") != std::string::npos);

    const std::size_t timerCase = source.find("else if (wp == 7)");
    ASSERT_TRUE(timerCase != std::string::npos);
    EXPECT_TRUE(source.find("UpdateCaretPosition();", timerCase) != std::string::npos);
    const std::size_t charCase = source.find("case WM_CHAR:");
    ASSERT_TRUE(charCase != std::string::npos);
    const std::size_t setFocusCase = source.find("case WM_SETFOCUS:", charCase);
    EXPECT_TRUE(setFocusCase != std::string::npos);
    EXPECT_TRUE(source.find("OnChar(hwnd,", charCase) != std::string::npos);
}

TEST(DocumentRenderer, SvgKeepsTheStartAnchorAtItsOwnX) {
    platform::SvgDoc doc;
    ASSERT_TRUE(doc.Load(
        "<svg width='200' height='100'>"
        "<text x='100' y='40' text-anchor='start' font-size='10'>abcd</text>"
        "</svg>"));
    RecordingTarget target;
    FakeEngine engine;
    doc.Draw(&target, &engine, 0.0f, 0.0f, 200.0f, 100.0f);

    ASSERT_EQ(target.texts.size(), 1u);
    EXPECT_NEAR(target.texts[0].x, 100.0f, 0.01f);
}

TEST(DocumentRenderer, SvgAppliesTheGroupTranslate) {
    platform::SvgDoc doc;
    ASSERT_TRUE(doc.Load(
        "<svg width='200' height='200'>"
        "<g transform='translate(0,44)'>"
        "<text x='10' y='26' font-size='10'>a</text>"
        "</g></svg>"));
    RecordingTarget target;
    FakeEngine engine;
    doc.Draw(&target, &engine, 0.0f, 0.0f, 200.0f, 200.0f);

    ASSERT_EQ(target.texts.size(), 1u);
    EXPECT_NEAR(target.texts[0].baseline, 70.0f, 0.01f);
}

TEST(DocumentRenderer, SvgDrawsARoundedRectRounded) {
    platform::SvgDoc doc;
    ASSERT_TRUE(doc.Load(
        "<svg width='200' height='100'>"
        "<rect x='10' y='10' width='80' height='40' rx='10'"
        " fill='#fff' stroke='#000' stroke-width='2'/>"
        "</svg>"));
    RecordingTarget target;
    FakeEngine engine;
    doc.Draw(&target, &engine, 0.0f, 0.0f, 200.0f, 100.0f);

    ASSERT_EQ(target.fills.size(), 1u);
    EXPECT_NEAR(target.fills[0].radius, 10.0f, 0.01f);
    ASSERT_EQ(target.strokes.size(), 1u);
    EXPECT_NEAR(target.strokes[0].radius, 10.0f, 0.01f);
}

TEST(DocumentRenderer, SvgSplitsADashedPathIntoSegments) {
    platform::SvgDoc doc;
    ASSERT_TRUE(doc.Load(
        "<svg width='200' height='100'>"
        "<path d='M0,0 L100,0' fill='none' stroke='#c00'"
        " stroke-width='1' stroke-dasharray='6 4'/>"
        "</svg>"));
    RecordingTarget target;
    FakeEngine engine;
    doc.Draw(&target, &engine, 0.0f, 0.0f, 200.0f, 100.0f);

    // A hundred points of 6-on/4-off is ten dashes, not one solid line.
    EXPECT_EQ(target.strokes.size(), 10u);
}

TEST(DocumentRenderer, SvgDoesNotCloseAnOpenPath) {
    platform::SvgDoc doc;
    ASSERT_TRUE(doc.Load(
        "<svg width='200' height='200'>"
        "<path d='M10,10 L10,100 L100,100' fill='none' stroke='#000'"
        " stroke-width='1'/>"
        "</svg>"));
    RecordingTarget target;
    FakeEngine engine;
    doc.Draw(&target, &engine, 0.0f, 0.0f, 200.0f, 200.0f);

    ASSERT_EQ(target.polygons.size(), 1u);
    // Closing this path would add a diagonal from its end back to its
    // start, which the browser does not draw.
    EXPECT_FALSE(target.polygons[0].closed);
}

TEST(DocumentRenderer, SvgDrawsEverySegmentOfABentPolyline) {
    platform::SvgDoc doc;
    ASSERT_TRUE(doc.Load(
        "<svg width='200' height='200'>"
        "<polyline points='10,150 10,100 90,100 90,40' fill='none'"
        " stroke='#000' stroke-width='1'/>"
        "</svg>"));
    RecordingTarget target;
    FakeEngine engine;
    doc.Draw(&target, &engine, 0.0f, 0.0f, 200.0f, 200.0f);

    // A routed relation has bends. Drawing only its first segment left the
    // horizontal run and the final rise out of the diagram.
    ASSERT_EQ(target.polygons.size(), 1u);
    EXPECT_EQ(target.polygons[0].points.size(), 4u);
    EXPECT_FALSE(target.polygons[0].closed);
}

TEST(DocumentRenderer, SvgTurnsAMarkerEndIntoAnArrowhead) {
    platform::SvgDoc doc;
    ASSERT_TRUE(doc.Load(
        "<svg width='200' height='200'>"
        "<defs><marker id='a' markerWidth='10' markerHeight='8' refX='9'"
        " refY='4' orient='auto-start-reverse'>"
        "<path d='M0,0 L10,4 L0,8 z' fill='#000'/></marker></defs>"
        "<path d='M20,20 L20,120' fill='none' stroke='#000'"
        " stroke-width='1' marker-end='url(#a)'/>"
        "</svg>"));
    RecordingTarget target;
    FakeEngine engine;
    doc.Draw(&target, &engine, 0.0f, 0.0f, 200.0f, 200.0f);

    // The arrowhead is a filled triangle, the line itself a stroke.
    int filled = 0;
    for (const RecordingTarget::Polygon& polygon : target.polygons) {
        if (polygon.filled && polygon.points.size() == 4) ++filled;
    }
    EXPECT_EQ(filled, 1);
    // The definition inside <defs> is not drawn as a shape of its own.
    EXPECT_EQ(target.polygons.size(), 2u);
}

TEST(DocumentRenderer, SvgIgnoresAClosedPathInsideDefs) {
    platform::SvgDoc doc;
    ASSERT_TRUE(doc.Load(
        "<svg width='200' height='200'>"
        "<defs><path d='M0,0 L10,4 L0,8 z' fill='#000'/></defs>"
        "<rect x='0' y='0' width='10' height='10' fill='#000'/>"
        "</svg>"));
    RecordingTarget target;
    FakeEngine engine;
    doc.Draw(&target, &engine, 0.0f, 0.0f, 200.0f, 200.0f);

    EXPECT_TRUE(target.polygons.empty());
}

TEST(DocumentRenderer, SvgKeepsTheItalicOfALabel) {
    platform::SvgDoc doc;
    ASSERT_TRUE(doc.Load(
        "<svg width='200' height='100' font-family='Arial, Helvetica, sans-serif'>"
        "<text x='10' y='40' font-size='10' font-style='italic'>a</text>"
        "</svg>"));
    RecordingTarget target;
    FakeEngine engine;
    doc.Draw(&target, &engine, 0.0f, 0.0f, 200.0f, 100.0f);

    ASSERT_EQ(target.texts.size(), 1u);
    EXPECT_TRUE(target.texts[0].font.italic);
    // Core Text takes one family, so the list is reduced to its first name.
    EXPECT_EQ(target.texts[0].font.family, std::string("Arial"));
}


TEST(DocumentRenderer, SvgRotatesAMarkerWithItsLine) {
    platform::SvgDoc doc;
    ASSERT_TRUE(doc.Load(
        "<svg width='200' height='200'>"
        "<defs><marker id='a' markerWidth='10' markerHeight='8' refX='9'"
        " refY='4' orient='auto-start-reverse'>"
        "<path d='M0,0 L10,4 L0,8 z' fill='#000'/></marker></defs>"
        "<path d='M20,20 L20,120' fill='none' stroke='#000'"
        " stroke-width='1' marker-end='url(#a)'/>"
        "</svg>"));
    RecordingTarget target;
    FakeEngine engine;
    doc.Draw(&target, &engine, 0.0f, 0.0f, 200.0f, 200.0f);

    const std::vector<platform::Point>* head = nullptr;
    for (const RecordingTarget::Polygon& polygon : target.polygons) {
        if (polygon.filled && polygon.points.size() == 4) head = &polygon.points;
    }
    ASSERT_TRUE(head != nullptr);
    // The line runs downward, so the triangle tips down: its point sits
    // below the two back corners. Leaving the rotation out of the marker
    // transform pointed every arrowhead in a diagram to the right.
    EXPECT_NEAR((*head)[1].x, 20.0f, 0.01f);
    EXPECT_NEAR((*head)[1].y, 121.0f, 0.01f);
    EXPECT_NEAR((*head)[0].x, 24.0f, 0.01f);
    EXPECT_NEAR((*head)[0].y, 111.0f, 0.01f);
    EXPECT_NEAR((*head)[2].x, 16.0f, 0.01f);
    EXPECT_NEAR((*head)[2].y, 111.0f, 0.01f);
}

TEST(DocumentRenderer, SvgAppliesAScaleBeforeTheTranslate) {
    platform::SvgDoc doc;
    ASSERT_TRUE(doc.Load(
        "<svg width='300' height='100'>"
        "<g transform='translate(100,0) scale(2)'>"
        "<rect x='10' y='10' width='5' height='5' fill='#000'/>"
        "</g></svg>"));
    RecordingTarget target;
    FakeEngine engine;
    doc.Draw(&target, &engine, 0.0f, 0.0f, 300.0f, 100.0f);

    ASSERT_EQ(target.fills.size(), 1u);
    // A transform list reads right to left: the rect is scaled first and
    // then moved, so it lands at 100 + 2*10. Composing the other way round
    // would put it at 220.
    EXPECT_NEAR(target.fills[0].rect.x, 120.0f, 0.01f);
    EXPECT_NEAR(target.fills[0].rect.y, 20.0f, 0.01f);
    EXPECT_NEAR(target.fills[0].rect.width, 10.0f, 0.01f);
    EXPECT_NEAR(target.fills[0].rect.height, 10.0f, 0.01f);
}

TEST(DocumentRenderer, SvgDrawsAnEllipticalArc) {
    platform::SvgDoc doc;
    ASSERT_TRUE(doc.Load(
        "<svg width='100' height='100'>"
        "<path d='M10,10 L40,10 a6,6 0 0 1 0,12 L40,40' fill='none'"
        " stroke='#000' stroke-width='1'/>"
        "</svg>"));
    RecordingTarget target;
    FakeEngine engine;
    doc.Draw(&target, &engine, 0.0f, 0.0f, 100.0f, 100.0f);

    ASSERT_EQ(target.polygons.size(), 1u);
    float furthest = 0.0f;
    for (const platform::Point& point : target.polygons[0].points) {
        if (point.x > furthest) furthest = point.x;
    }
    // The half circle bulges six points to the right of the elbow at x=40.
    // Dropping the arc left a sharp corner there instead.
    EXPECT_NEAR(furthest, 46.0f, 0.05f);
}

// A paragraph sits on the plain left margin; a list item's text starts
// inside its marker gutter. A vertical step holds the reader's column
// and takes the nearest position inside the line it lands on. Asking
// the hit test for the paragraph's own column read "no line here" from
// every indented line, so one Down arrow jumped clean over the list.
TEST(DocumentRenderer, VerticalMoveEntersTheListBelow) {
    const std::string source =
        "Before the list.\n"
        "\n"
        "- first item\n"
        "- second item\n"
        "\n"
        "After the list.\n";
    Document doc;
    ASSERT_TRUE(ParseMarkdown(source, doc));

    FakeEngine engine;
    DocumentRenderer renderer;
    renderer.SetTextEngine(&engine);
    renderer.SetTheme(BaseMetrics(), BasePalette());
    renderer.SetSourceText(&source);
    renderer.Measure(doc, 640.0f);
    renderer.Render(doc, 0.0f);

    // The caret stands three characters into the paragraph, on a column
    // the list's text never reaches.
    const uint32_t caret = 3;
    float x = 0.0f, y = 0.0f, width = 0.0f, height = 0.0f;
    ASSERT_TRUE(renderer.OffsetToRect(caret, &x, &y, &width, &height));

    // One step down is the list's first item. The blank source line next
    // to the list is a bare strip with no ink, so the arrows pass it: a
    // caret parked there stands on the heading or the block gap, on a
    // line the reader cannot see.
    uint32_t intoList = 0;
    ASSERT_TRUE(renderer.VerticalNeighbour(caret, x, 1, &intoList));
    EXPECT_EQ(intoList, static_cast<uint32_t>(source.find("first item")));

    // The step back up returns to the paragraph above, not to the strip.
    float ix = 0.0f, iy = 0.0f, iw = 0.0f, ih = 0.0f;
    ASSERT_TRUE(renderer.OffsetToRect(intoList, &ix, &iy, &iw, &ih));
    uint32_t back = 0;
    ASSERT_TRUE(renderer.VerticalNeighbour(intoList, ix, -1, &back));
    EXPECT_LT(back, static_cast<uint32_t>(source.find("first item")));
    float bx = 0.0f, by = 0.0f, bw = 0.0f, bh = 0.0f;
    ASSERT_TRUE(renderer.OffsetToRect(back, &bx, &by, &bw, &bh));
    EXPECT_LT(by, iy);  // above the list, on a drawn line
    EXPECT_GT(bh, 5.0f);  // never the bare strip
}

// The arrows walk the page one drawn line at a time, through a list's
// own items, into a nested item and back out again. A step that skips a
// line is a step the reader cannot take with the keyboard.
TEST(DocumentRenderer, VerticalMoveStepsThroughANestedListOneLineAtATime) {
    const std::string source =
        "Intro line.\n"
        "\n"
        "- parent item\n"
        "  - child one\n"
        "  - child two\n"
        "- sibling item\n"
        "\n"
        "Tail line.\n";
    Document doc;
    ASSERT_TRUE(ParseMarkdown(source, doc));

    FakeEngine engine;
    DocumentRenderer renderer;
    renderer.SetTextEngine(&engine);
    renderer.SetTheme(BaseMetrics(), BasePalette());
    renderer.SetSourceText(&source);
    renderer.Measure(doc, 640.0f);
    renderer.Render(doc, 0.0f);

    uint32_t caret = 3;
    float x = 0.0f, y = 0.0f, width = 0.0f, height = 0.0f;
    ASSERT_TRUE(renderer.OffsetToRect(caret, &x, &y, &width, &height));

    const uint32_t tail = static_cast<uint32_t>(source.find("Tail line"));
    int steps = 0;
    uint32_t lineToLine = 0;
    while (steps < 40) {
        uint32_t next = 0;
        if (!renderer.VerticalNeighbour(caret, x, 1, &next)) break;
        EXPECT_GT(next, caret);
        float nx = 0.0f, ny = 0.0f, nw = 0.0f, nh = 0.0f;
        ASSERT_TRUE(renderer.OffsetToRect(next, &nx, &ny, &nw, &nh));
        EXPECT_GT(ny, y);
        // A bare blank line is not a stop: the layout's own gaps make a
        // legitimate step taller than one line, so the bound is that the
        // step never lands on a strip that draws nothing.
        EXPECT_GT(nh, 5.0f);
        caret = next;
        y = ny;
        ++steps;
        if (next == tail) break;
    }
    EXPECT_GT(steps, 4);
    EXPECT_GE(caret, tail);
}

// The space the layout draws where the source has a newline is a
// position in the block. A run md4c builds itself used to arrive with
// offset zero, so that space mapped to byte zero and the caret that
// stepped onto it jumped to the top of the document.
TEST(DocumentRenderer, SoftBreakKeepsTheCaretInItsBlock) {
    const std::string source = "> quote one\n> quote two\n";
    Document doc;
    ASSERT_TRUE(ParseMarkdown(source, doc));

    FakeEngine engine;
    DocumentRenderer renderer;
    renderer.SetTextEngine(&engine);
    renderer.SetTheme(BaseMetrics(), BasePalette());
    renderer.SetSourceText(&source);
    renderer.Measure(doc, 640.0f);
    renderer.Render(doc, 0.0f);

    ASSERT_EQ(renderer.blocks().size(), 1u);
    const LaidOutBlock& block = renderer.blocks()[0];
    ASSERT_TRUE(!block.visToSrc.empty());
    ASSERT_TRUE(block.node != nullptr);
    const uint32_t blockStart = block.node->srcOffset;
    const uint32_t blockEnd = blockStart + block.node->srcLength;
    for (uint32_t at : block.visToSrc) {
        EXPECT_GE(at, blockStart);
        EXPECT_LE(at, blockEnd);
    }

    // A click on the drawn space answers a caret inside the quote.
    const float charW = kBodyEm * 0.5f;
    const float midY = block.y + block.lines[0].height * 0.5f;
    uint32_t offset = 0;
    ASSERT_TRUE(renderer.PointToOffset(block.x + charW * 9.5f, midY, &offset));
    EXPECT_GT(offset, 0u);
    EXPECT_LT(offset, static_cast<uint32_t>(source.find("quote two")));
}

// One source position at a soft wrap has two homes on the page: the end
// of the upper line after a horizontal move, and the start of the lower
// one after a vertical step. The step has to start from the line the
// caret is drawn on, or pressing Up lands two rows higher than the row
// above and the line in between cannot be reached with the keyboard.
TEST(DocumentRenderer, VerticalCaretKnowsWhichSideOfAWrapItIsOn) {
    const std::string source =
        "A paragraph long enough that the fixed grid has to break it in two lines here\n"
        "\n"
        "Below paragraph.\n";
    Document doc;
    ASSERT_TRUE(ParseMarkdown(source, doc));

    FakeEngine engine;
    DocumentRenderer renderer;
    renderer.SetTextEngine(&engine);
    renderer.SetTheme(BaseMetrics(), BasePalette());
    renderer.SetSourceText(&source);
    renderer.Measure(doc, 640.0f);
    renderer.Render(doc, 0.0f);

    ASSERT_TRUE(renderer.blocks().size() >= 2u);
    const LaidOutBlock& block = renderer.blocks()[0];
    ASSERT_EQ(block.lines.size(), 2u);
    uint32_t firstLineChars = 0;
    for (const GlyphRun& run : block.lines[0].runs) {
        firstLineChars += static_cast<uint32_t>(run.text.size());
    }
    ASSERT_TRUE(firstLineChars > 0);
    ASSERT_TRUE(firstLineChars < block.visToSrc.size());
    const uint32_t wrap = block.visToSrc[firstLineChars];

    // The two homes of that one position are one line apart.
    float x = 0.0f, y = 0.0f, w = 0.0f, h = 0.0f;
    renderer.SetWrappedCaretOnLowerLine(false);
    ASSERT_TRUE(renderer.OffsetToRect(wrap, &x, &y, &w, &h));
    const float upperY = y;
    renderer.SetWrappedCaretOnLowerLine(true);
    ASSERT_TRUE(renderer.OffsetToRect(wrap, &x, &y, &w, &h));
    const float lowerY = y;
    EXPECT_NEAR(lowerY - upperY, block.lines[0].height, 0.01f);

    // Up from the paragraph below, at its own left margin, lands on that
    // wrap. It belongs on the lower line: one line above, not two.
    const uint32_t belowStart =
        static_cast<uint32_t>(source.find("Below paragraph."));
    float bx = 0.0f, by = 0.0f, bw = 0.0f, bh = 0.0f;
    ASSERT_TRUE(renderer.OffsetToRect(belowStart, &bx, &by, &bw, &bh));
    uint32_t up = UINT32_MAX;
    ASSERT_TRUE(renderer.VerticalNeighbour(belowStart, bx, -1, &up));
    EXPECT_EQ(up, wrap);
    EXPECT_LT(by - lowerY, block.lines[1].height * 2.0f);

    // And from there the step keeps going up the paragraph.
    uint32_t further = UINT32_MAX;
    ASSERT_TRUE(renderer.VerticalNeighbour(up, bx, -1, &further));
    EXPECT_LT(further, up);
}

TEST(DocumentRenderer, PaintsTheSelectionUnderTheInlinePill) {
    // One body means one layer order, and the order is the display
    // list's: the selection wash goes down before the inline code pills
    // (owner decision, 2026-11-28). A code span inside the selection
    // keeps its pill readable, and the wash shows on both sides of it.
    FakeEngine engine;
    DocumentRenderer renderer;
    renderer.SetTextEngine(&engine);
    renderer.SetTheme(BaseMetrics(), BasePalette());
    RecordingTarget target;
    renderer.SetRenderTarget(&target);

    const std::string markdown = "before `code` after\n";
    Document doc;
    ASSERT_TRUE(ParseMarkdown(markdown, doc));
    renderer.Measure(doc, 700.0f);
    renderer.SetSelection(0, static_cast<uint32_t>(markdown.size()),
                          layout::ToColor(BasePalette().selectionBg));
    renderer.Render(doc, 0.0f);

    int wash = -1;
    int pill = -1;
    for (std::size_t i = 0; i < target.fills.size(); ++i) {
        if (wash < 0 && SameColor(target.fills[i].color,
                                  BasePalette().selectionBg)) {
            wash = static_cast<int>(i);
        }
        if (pill < 0 &&
            SameColor(target.fills[i].color, BasePalette().inlineCodeBg)) {
            pill = static_cast<int>(i);
        }
    }
    EXPECT_GE(wash, 0);
    EXPECT_GE(pill, 0);
    EXPECT_LT(wash, pill);
}

TEST(DocumentRenderer, PaintsTheSelectionInsideATableCell) {
    // The row stripe is opaque and the replay draws it after the global
    // washes, so a cell's selection has to run again above the stripe,
    // under the cell pills and the cell words.
    FakeEngine engine;
    DocumentRenderer renderer;
    renderer.SetTextEngine(&engine);
    renderer.SetTheme(BaseMetrics(), BasePalette());
    RecordingTarget target;
    renderer.SetRenderTarget(&target);

    const std::string markdown =
        "| a | b |\n|---|---|\n| one | two |\n";
    Document doc;
    ASSERT_TRUE(ParseMarkdown(markdown, doc));
    renderer.Measure(doc, 600.0f);
    const std::size_t start = markdown.find("one");
    ASSERT_TRUE(start != std::string::npos);
    renderer.SetSelection(static_cast<uint32_t>(start),
                          static_cast<uint32_t>(start + 3),
                          layout::ToColor(BasePalette().selectionBg));
    renderer.Render(doc, 0.0f);

    EXPECT_FALSE(renderer.blocks().empty());
    if (renderer.blocks().empty()) return;
    const LaidOutBlock& table = renderer.blocks()[0];
    ASSERT_EQ(table.kind, BlockKind::Table);
    int wash = -1;
    for (std::size_t i = 0; i < target.fills.size(); ++i) {
        const RecordingTarget::Fill& fill = target.fills[i];
        if (!SameColor(fill.color, BasePalette().selectionBg)) continue;
        if (fill.rect.y < table.y || fill.rect.y > table.y + table.height) {
            continue;
        }
        wash = static_cast<int>(i);
        EXPECT_GT(fill.rect.width, 1.0f);
        break;
    }
    EXPECT_GE(wash, 0);
}

TEST(DocumentRenderer, KeepsTheThemePadAtEveryWidthWhenTold) {
    // The Windows shell keeps the theme padding at every pane width and
    // centres a capped column instead. The class takes that rule from
    // the shell so both ports keep the pixels they had.
    FakeEngine engine;
    DocumentRenderer renderer;
    renderer.SetTextEngine(&engine);
    renderer.SetTheme(BaseMetrics(), BasePalette());
    renderer.SetNarrowPadSlide(false);

    const Document doc = Doc({Para("body text")});
    renderer.Measure(doc, 500.0f);
    ASSERT_EQ(renderer.blocks().size(), 1u);
    EXPECT_NEAR(renderer.blocks()[0].x, kPadX, 0.01f);
    EXPECT_NEAR(renderer.contentWidth(), 500.0f - 2.0f * kPadX, 0.01f);
}

namespace {

bool IsAllDigits(const std::string& text) {
    if (text.empty()) return false;
    for (const char c : text) {
        if (c < '0' || c > '9') return false;
    }
    return true;
}

}  // namespace

// The line-number setting is off by default, so a rendered document is
// exactly the frame it was before the setting existed: the text column
// keeps its own place and no number is painted. The toggle also leaves
// no residue, because turning it on and off again restores the frame.
TEST(DocumentRenderer, TheLineNumberSettingIsOffByDefault) {
    const std::string source = "# Head\n\none\n\ntwo\n";
    Document doc;
    ASSERT_TRUE(ParseMarkdown(source, doc));

    FakeEngine engine;
    DocumentRenderer renderer;
    renderer.SetTextEngine(&engine);
    renderer.SetTheme(BaseMetrics(), BasePalette());
    renderer.SetSourceText(&source);

    EXPECT_FALSE(renderer.documentLineNumbers());
    renderer.Measure(doc, 1400.0f);
    ASSERT_TRUE(!renderer.blocks().empty());
    const float offX = renderer.blocks()[0].x;
    const float offWidth = renderer.blocks()[0].width;
    // The reading column sits where FollowsTheWindowWidth puts it.
    EXPECT_NEAR(offX, BaseMetrics().padX, 0.01f);
    EXPECT_EQ(renderer.LineNumbersDrawn(), 0u);

    // On and off again: the same column, the same count.
    renderer.SetDocumentLineNumbers(true);
    renderer.Measure(doc, 1400.0f);
    EXPECT_TRUE(renderer.LineNumbersDrawn() > 0u);
    renderer.SetDocumentLineNumbers(false);
    renderer.Measure(doc, 1400.0f);
    EXPECT_NEAR(renderer.blocks()[0].x, offX, 0.01f);
    EXPECT_NEAR(renderer.blocks()[0].width, offWidth, 0.01f);
    EXPECT_EQ(renderer.LineNumbersDrawn(), 0u);
}

// With the setting on, the shared gutter draws in the normal document
// view too: one number per source line the document draws, at the line
// it starts on. A blank source line has no row to sit on, and a wrapped
// line keeps a single number, so the numbers are source lines rather
// than display indices.
TEST(DocumentRenderer, TheSettingNumbersEveryDrawnSourceLine) {
    const std::string source = "# Head\n\none\n\ntwo\n";
    Document doc;
    ASSERT_TRUE(ParseMarkdown(source, doc));

    FakeEngine engine;
    RecordingTarget target;
    DocumentRenderer renderer;
    renderer.SetTextEngine(&engine);
    renderer.SetTheme(BaseMetrics(), BasePalette());
    renderer.SetSourceText(&source);
    renderer.SetDocumentLineNumbers(true);
    renderer.SetRenderTarget(&target);
    renderer.Measure(doc, 1400.0f);
    renderer.Render(doc, 0.0f);

    ASSERT_TRUE(!renderer.blocks().empty());
    const LaidOutBlock& head = renderer.blocks()[0];
    // The column is the shared one, measured from the buffer's largest
    // line number in the code face, and the text starts after it.
    const linegutter::Metrics gutter = linegutter::Measure(
        5, BaseMetrics(), &engine, 1.0f);
    EXPECT_TRUE(gutter.width > 0.0f);
    EXPECT_NEAR(head.x, BaseMetrics().padX + gutter.width, 0.01f);
    EXPECT_NEAR(renderer.contentWidth(),
                (1400.0f - 2.0f * BaseMetrics().padX) - gutter.width, 0.01f);

    // Three drawn source lines: the heading, and the two paragraphs on
    // lines 3 and 5. The blank lines draw no row and get no number.
    EXPECT_EQ(renderer.LineNumbersDrawn(), 3u);
    int numbers = 0;
    const char* expected[] = {"1", "3", "5"};
    for (const RecordingTarget::Text& drawn : target.texts) {
        if (!IsAllDigits(drawn.text)) continue;
        bool matches = false;
        for (const char* want : expected) {
            if (drawn.text == want) matches = true;
        }
        EXPECT_TRUE(matches);
        // Every number sits left of the text column and on a row's own
        // baseline, the same rule the source view follows.
        EXPECT_LT(drawn.x, head.x);
        bool onLineBaseline = false;
        for (const RecordingTarget::Text& other : target.texts) {
            if (IsAllDigits(other.text)) continue;
            if (other.baseline == drawn.baseline) onLineBaseline = true;
        }
        EXPECT_TRUE(onLineBaseline);
        ++numbers;
    }
    EXPECT_EQ(numbers, 3);
}

// A wrapped continuation belongs to the source line above it, so one
// long source line wrapped over several display rows keeps one number.
TEST(DocumentRenderer, AWrappedLineKeepsOneNumber) {
    const std::string source =
        "A single source line long enough that the narrow column wraps it "
        "over several display rows without ever reaching a break.\n";
    Document doc;
    ASSERT_TRUE(ParseMarkdown(source, doc));

    FakeEngine engine;
    DocumentRenderer renderer;
    renderer.SetTextEngine(&engine);
    renderer.SetTheme(BaseMetrics(), BasePalette());
    renderer.SetSourceText(&source);
    renderer.SetDocumentLineNumbers(true);
    renderer.Measure(doc, 260.0f);

    EXPECT_EQ(renderer.LineNumbersDrawn(), 1u);
}

// The column is display only. A press in it is a press left of the text,
// the Word style line selection, and a selection never reaches into it.
TEST(DocumentRenderer, TheDocumentGutterIsOutsideTheText) {
    const std::string source = "# Head\n\none\n\ntwo\n";
    Document doc;
    ASSERT_TRUE(ParseMarkdown(source, doc));

    FakeEngine engine;
    DocumentRenderer renderer;
    renderer.SetTextEngine(&engine);
    renderer.SetTheme(BaseMetrics(), BasePalette());
    renderer.SetSourceText(&source);
    renderer.SetDocumentLineNumbers(true);
    renderer.Measure(doc, 1400.0f);

    ASSERT_TRUE(!renderer.blocks().empty());
    const LaidOutBlock& head = renderer.blocks()[0];
    const float y = head.y + head.lines[0].height * 0.5f;
    // On the text's own left edge there is a caret; three points into
    // the column there is none, so the shell keeps the line selection.
    EXPECT_NE(renderer.HitTestPoint(head.x + 0.5f, y), UINT32_MAX);
    EXPECT_EQ(renderer.HitTestPoint(head.x - 3.0f, y), UINT32_MAX);
    uint32_t lineStart = 0;
    uint32_t lineEnd = 0;
    EXPECT_TRUE(renderer.LineRangeAtPoint(head.x - 3.0f, y, &lineStart,
                                          &lineEnd));

    const std::vector<Rect> rects =
        renderer.SelectionRects(0, static_cast<uint32_t>(source.size()));
    ASSERT_TRUE(!rects.empty());
    for (const Rect& rect : rects) {
        EXPECT_GE(rect.x, head.x - 0.01f);
    }
}

// ---------------------------------------------------------------------------
// The source view's arrow keys. The view is one block of monospaced text
// with every drawn line in the caret cache, so a vertical step has to move
// one drawn line at a time, from the first column as well as from a column
// inside a line, and it has to stop at the top and the bottom. The owner's
// report was Down in the source view of an .svg document: the caret stayed
// on line 1 while the numbered column showed ten.
// ---------------------------------------------------------------------------

namespace {

const char kSourceSvg[] =
    "```svg\n"
    "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"120\" height=\"80\">\n"
    "  <rect x=\"10\" y=\"10\" width=\"100\" height=\"60\" fill=\"#336699\"/>\n"
    "  <circle cx=\"60\" cy=\"40\" r=\"20\" fill=\"white\"/>\n"
    "</svg>\n"
    "```\n";

// The offsets of the source lines, the first byte and each byte after a
// break.
std::vector<uint32_t> SourceStarts(const std::string& text) {
    std::vector<uint32_t> starts;
    starts.push_back(0);
    for (uint32_t i = 0; i < text.size(); ++i) {
        if (text[i] == '\n' && i + 1 < text.size()) starts.push_back(i + 1);
    }
    return starts;
}

// The keys as the mac view drives them: the wrapped side of the caret is
// remembered from the step that landed it, so a position at a wrap is
// drawn on the line below the one it came from. A step is taken through
// DocumentRenderer::VerticalNeighbour, the shared answer both shells run.
struct SourceKeys {
    uint32_t lowerSide = UINT32_MAX;

    bool Press(DocumentRenderer& renderer, uint32_t caret, float desiredX,
               int delta, uint32_t* out) {
        renderer.SetWrappedCaretOnLowerLine(caret == lowerSide);
        const bool moved =
            renderer.VerticalNeighbour(caret, desiredX, delta, out);
        renderer.SetWrappedCaretOnLowerLine(false);
        if (moved) lowerSide = *out;
        return moved;
    }

    bool Rect(DocumentRenderer& renderer, uint32_t caret, float* x, float* y,
              float* w, float* h) {
        renderer.SetWrappedCaretOnLowerLine(caret == lowerSide);
        const bool ok = renderer.OffsetToRect(caret, x, y, w, h);
        renderer.SetWrappedCaretOnLowerLine(false);
        return ok;
    }
};

}  // namespace

// Down from the first column of line 1 lands on line 2, at the same
// column, and the drawn caret follows it.
TEST(DocumentRenderer, SourceViewDownFromTheFirstColumnMovesTheCaret) {
    FakeEngine engine;
    RecordingTarget target;
    DocumentRenderer renderer;
    renderer.SetTextEngine(&engine);
    renderer.SetTheme(BaseMetrics(), BasePalette());
    renderer.SetRenderTarget(&target);

    const std::string source = kSourceSvg;
    renderer.RenderSourceView(source, 800.0f, 0.0f, 0.0f);
    ASSERT_EQ(renderer.blocks().size(), 1u);
    const LaidOutBlock& block = renderer.blocks()[0];
    ASSERT_GE(block.lines.size(), 3u);
    const float lineHeight = block.lines[0].height;

    SourceKeys keys;
    float x = 0.0f, y = 0.0f, w = 0.0f, h = 0.0f;
    ASSERT_TRUE(keys.Rect(renderer, 0, &x, &y, &w, &h));
    uint32_t moved = 0;
    ASSERT_TRUE(keys.Press(renderer, 0, x, 1, &moved));
    EXPECT_EQ(moved, SourceStarts(source)[1]);

    float mx = 0.0f, my = 0.0f, mw = 0.0f, mh = 0.0f;
    ASSERT_TRUE(keys.Rect(renderer, moved, &mx, &my, &mw, &mh));
    EXPECT_NEAR(my, y + lineHeight, 0.01);
    EXPECT_NEAR(mx, x, 9.0);
}

// The same step down the whole document and back up, one drawn line per
// press, with the first and last lines as walls.
TEST(DocumentRenderer, SourceViewDownAndUpWalkOneLineAtATime) {
    FakeEngine engine;
    RecordingTarget target;
    DocumentRenderer renderer;
    renderer.SetTextEngine(&engine);
    renderer.SetTheme(BaseMetrics(), BasePalette());
    renderer.SetRenderTarget(&target);

    const std::string source = kSourceSvg;
    renderer.RenderSourceView(source, 800.0f, 0.0f, 0.0f);
    const LaidOutBlock& block = renderer.blocks()[0];
    const std::vector<uint32_t> starts = SourceStarts(source);
    const float lineHeight = block.lines[0].height;

    SourceKeys keys;
    float x = 0.0f, y = 0.0f, w = 0.0f, h = 0.0f;
    ASSERT_TRUE(keys.Rect(renderer, starts.front(), &x, &y, &w, &h));
    const float top = y;
    uint32_t caret = starts.front();
    for (size_t line = 1; line < starts.size(); ++line) {
        uint32_t moved = 0;
        ASSERT_TRUE(keys.Press(renderer, caret, x, 1, &moved));
        EXPECT_EQ(moved, starts[line]);
        float mx = 0.0f;
        float my = 0.0f;
        ASSERT_TRUE(keys.Rect(renderer, moved, &mx, &my, &w, &h));
        EXPECT_NEAR(my, top + lineHeight * static_cast<float>(line), 0.01);
        caret = moved;
    }
    // Nothing below the last line.
    uint32_t past = 0;
    EXPECT_FALSE(keys.Press(renderer, caret, x, 1, &past));

    // Up the same ladder, back to the first byte.
    for (size_t line = starts.size() - 1; line-- > 0;) {
        uint32_t moved = 0;
        ASSERT_TRUE(keys.Press(renderer, caret, x, -1, &moved));
        EXPECT_EQ(moved, starts[line]);
        caret = moved;
    }
    uint32_t above = 0;
    EXPECT_FALSE(keys.Press(renderer, caret, x, -1, &above));
}

// A source line wider than the column wraps, and a step down from its
// first column reaches the continuation, one drawn line lower.
TEST(DocumentRenderer, SourceViewDownStepsIntoAWrappedLine) {
    FakeEngine engine;
    RecordingTarget target;
    DocumentRenderer renderer;
    renderer.SetTextEngine(&engine);
    renderer.SetTheme(BaseMetrics(), BasePalette());
    renderer.SetRenderTarget(&target);

    const std::string source =
        "```svg\n"
        "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 640 480\" "
        "preserveAspectRatio=\"xMidYMid meet\" role=\"img\" "
        "aria-label=\"a chart with a long description\">\n"
        "</svg>\n"
        "```\n";
    renderer.RenderSourceView(source, 320.0f, 0.0f, 0.0f);
    const LaidOutBlock& block = renderer.blocks()[0];
    ASSERT_GE(block.lines.size(), 5u);  // the wide line wraps
    const float lineHeight = block.lines[0].height;
    const std::vector<uint32_t> starts = SourceStarts(source);

    SourceKeys keys;
    float x = 0.0f, y = 0.0f, w = 0.0f, h = 0.0f;
    ASSERT_TRUE(keys.Rect(renderer, starts[1], &x, &y, &w, &h));
    uint32_t moved = 0;
    ASSERT_TRUE(keys.Press(renderer, starts[1], x, 1, &moved));
    EXPECT_GT(moved, starts[1]);
    // Still inside the same source line: the continuation, not the next.
    EXPECT_LT(moved, starts[2]);
    float mx = 0.0f;
    float my = 0.0f;
    ASSERT_TRUE(keys.Rect(renderer, moved, &mx, &my, &w, &h));
    EXPECT_NEAR(my, y + lineHeight, 0.01);
}

// Home and End move inside the drawn line, and never into the next one.
TEST(DocumentRenderer, SourceViewHomeAndEndStayOnTheDrawnLine) {
    FakeEngine engine;
    RecordingTarget target;
    DocumentRenderer renderer;
    renderer.SetTextEngine(&engine);
    renderer.SetTheme(BaseMetrics(), BasePalette());
    renderer.SetRenderTarget(&target);

    const std::string source = kSourceSvg;
    renderer.RenderSourceView(source, 800.0f, 0.0f, 0.0f);
    const std::vector<uint32_t> starts = SourceStarts(source);

    const uint32_t inside = starts[2] + 8;
    EXPECT_EQ(renderer.LineBoundary(inside, false), starts[2]);
    // End stops inside the line, on its break.
    EXPECT_EQ(renderer.LineBoundary(inside, true), starts[3] - 1);

    // On a line that wraps, Home and End stay on the visual line the
    // caret is drawn on.
    const std::string wide =
        "```svg\n"
        "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 640 480\" "
        "preserveAspectRatio=\"xMidYMid meet\" role=\"img\">\n"
        "```\n";
    renderer.RenderSourceView(wide, 320.0f, 0.0f, 0.0f);
    const uint32_t inWide = SourceStarts(wide)[1] + 40;
    float x = 0.0f, y = 0.0f, w = 0.0f, h = 0.0f;
    ASSERT_TRUE(renderer.OffsetToRect(inWide, &x, &y, &w, &h));
    const uint32_t home = renderer.LineBoundary(inWide, false);
    const uint32_t end = renderer.LineBoundary(inWide, true);
    EXPECT_GE(home, SourceStarts(wide)[1]);
    EXPECT_LE(home, inWide);
    EXPECT_GT(end, inWide);
    float endX = 0.0f, endY = 0.0f, endW = 0.0f, endH = 0.0f;
    ASSERT_TRUE(renderer.OffsetToRect(end, &endX, &endY, &endW, &endH));
    EXPECT_NEAR(endY, y, 0.01);
}

// The page keys and the document edges reach the drawn lines too: a page
// distance below the caret names a line, and the document's ends answer a
// caret rect on the first and last line.
TEST(DocumentRenderer, SourceViewPageAndDocumentEdgesLand) {
    FakeEngine engine;
    RecordingTarget target;
    DocumentRenderer renderer;
    renderer.SetTextEngine(&engine);
    renderer.SetTheme(BaseMetrics(), BasePalette());
    renderer.SetRenderTarget(&target);

    const std::string source = kSourceSvg;
    renderer.RenderSourceView(source, 800.0f, 0.0f, 0.0f);
    const LaidOutBlock& block = renderer.blocks()[0];

    float x = 0.0f, y = 0.0f, w = 0.0f, h = 0.0f;
    ASSERT_TRUE(renderer.OffsetToRect(2, &x, &y, &w, &h));
    // Page Down: a point most of a window below, in the page's own
    // coordinates, which the mac view asks for.
    const float page = 240.0f;
    const uint32_t down = renderer.HitTestPoint(x, y + page);
    ASSERT_TRUE(down != UINT32_MAX);
    EXPECT_GT(down, 2u);
    float py = 0.0f;
    float px = 0.0f;
    ASSERT_TRUE(renderer.OffsetToRect(down, &px, &py, &w, &h));
    EXPECT_GT(py, y);
    // Page Up from there reaches a line above.
    const uint32_t up = renderer.HitTestPoint(px, py - page);
    EXPECT_NE(up, UINT32_MAX);
    EXPECT_LT(up, down);

    // Document edges: the first byte draws on the first line, the last on
    // the last one.
    float ex = 0.0f, ey = 0.0f, ew = 0.0f, eh = 0.0f;
    EXPECT_TRUE(renderer.OffsetToRect(0, &ex, &ey, &ew, &eh));
    EXPECT_NEAR(ey, block.y, 0.01);
    EXPECT_TRUE(renderer.OffsetToRect(static_cast<uint32_t>(source.size()),
                                      &ex, &ey, &ew, &eh));
    EXPECT_GT(ey, block.y);
}

// The page keys ask the one shared page decision (PageTarget) of this
// renderer's cache, the same function the Windows shell asks of its own.
// A page that reaches past the last block lands on the last drawn line, and
// one above the first block lands on the first, in the source view the mac
// page keys have always worked in.
TEST(DocumentRenderer, SourceViewPageTargetLandsOnADrawnLine) {
    FakeEngine engine;
    RecordingTarget target;
    DocumentRenderer renderer;
    renderer.SetTextEngine(&engine);
    renderer.SetTheme(BaseMetrics(), BasePalette());
    renderer.SetRenderTarget(&target);

    const std::string source = kSourceSvg;
    renderer.RenderSourceView(source, 800.0f, 0.0f, 0.0f);
    const LaidOutBlock& block = renderer.blocks()[0];
    ASSERT_GE(block.lines.size(), 3u);

    float x = 0.0f, y = 0.0f, w = 0.0f, h = 0.0f;
    ASSERT_TRUE(renderer.OffsetToRect(2, &x, &y, &w, &h));

    // One page down from a caret in the middle of the document.
    float desiredX = -1.0f;
    const uint32_t down = renderer.PageKeyTarget(2, &desiredX, 240.0f, false);
    ASSERT_TRUE(down != 2u);
    float dx = 0.0f, dy = 0.0f, dw = 0.0f, dh = 0.0f;
    ASSERT_TRUE(renderer.OffsetToRect(down, &dx, &dy, &dw, &dh));
    EXPECT_GT(dy, y);

    // A page that reaches past the last block lands on its last drawn line.
    float lastTop = block.y;
    for (size_t i = 0; i + 1 < block.lines.size(); ++i)
        lastTop += block.lines[i].height;
    desiredX = -1.0f;
    const uint32_t past = renderer.PageKeyTarget(2, &desiredX, 10000.0f, false);
    float px = 0.0f, py = 0.0f, pw = 0.0f, ph = 0.0f;
    ASSERT_TRUE(renderer.OffsetToRect(past, &px, &py, &pw, &ph));
    EXPECT_NEAR(py, lastTop, 0.01f);

    // And one above the start lands on the first drawn line.
    desiredX = -1.0f;
    const uint32_t top = renderer.PageKeyTarget(2, &desiredX, 10000.0f, true);
    float tx = 0.0f, ty = 0.0f, tw = 0.0f, th = 0.0f;
    ASSERT_TRUE(renderer.OffsetToRect(top, &tx, &ty, &tw, &th));
    EXPECT_NEAR(ty, block.y, 0.01f);
}

// The edge key (Command+Up and Command+Down here, Ctrl+Up and Ctrl+Down on
// Windows) asks the one shared decision, DocumentEdgeTarget, through this
// renderer's cache. In the rendered view the edges are the document's first
// and last byte, and in the source view they draw on the first and the last
// drawn line.
TEST(DocumentRenderer, DocumentEdgeTargetsTheFirstAndLastDrawnLine) {
    FakeEngine engine;
    RecordingTarget target;
    DocumentRenderer renderer;
    renderer.SetTextEngine(&engine);
    renderer.SetTheme(BaseMetrics(), BasePalette());
    renderer.SetRenderTarget(&target);

    const std::string renderedSource =
        "First paragraph here\n\nSecond paragraph";
    renderer.SetSourceText(&renderedSource);
    Node p1 = Para("First paragraph here");
    p1.srcOffset = 0;
    p1.srcLength = 20;
    Node p2 = Para("Second paragraph");
    p2.srcOffset = 22;
    p2.srcLength = 16;
    const Document doc = Doc({p1, p2});
    renderer.Measure(doc, 1400.0f);
    ASSERT_GE(renderer.blocks().size(), 2u);

    const uint32_t middle = 10;
    EXPECT_EQ(renderer.DocumentEdge(middle, /*start=*/true), 0u);
    EXPECT_EQ(renderer.DocumentEdge(middle, /*start=*/false),
              static_cast<uint32_t>(renderedSource.size()));

    // The first edge sits in the document's first block. The exact line
    // top of both edges is pinned on both runners by
    // Navigation.DocumentEdgeKeysLandOnTheFirstAndLastDrawnLine, which
    // reads the same shared decision; this checks that the renderer's own
    // cache answers a caret for it rather than a position off the page.
    float x = 0.0f, y = 0.0f, w = 0.0f, h = 0.0f;
    ASSERT_TRUE(renderer.OffsetToRect(0, &x, &y, &w, &h));
    EXPECT_GE(y, renderer.blocks()[0].y);

    // The source view asks the same function of its own blocks.
    const std::string source = kSourceSvg;
    renderer.RenderSourceView(source, 800.0f, 0.0f, 0.0f);
    const LaidOutBlock& block = renderer.blocks()[0];
    ASSERT_GE(block.lines.size(), 3u);
    float lastTop = block.y;
    for (size_t i = 0; i + 1 < block.lines.size(); ++i)
        lastTop += block.lines[i].height;

    EXPECT_EQ(renderer.DocumentEdge(2, /*start=*/true), 0u);
    EXPECT_EQ(renderer.DocumentEdge(2, /*start=*/false),
              static_cast<uint32_t>(source.size()));
    ASSERT_TRUE(renderer.OffsetToRect(0, &x, &y, &w, &h));
    EXPECT_NEAR(y, block.y, 0.01f);
    ASSERT_TRUE(renderer.OffsetToRect(static_cast<uint32_t>(source.size()),
                                      &x, &y, &w, &h));
    EXPECT_NEAR(y, lastTop, 0.01f);
}
