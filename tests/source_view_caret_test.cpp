// The source view's caret over its own lines.
//
// The source view lays the raw buffer out as one monospaced block, one
// display line per source line plus the continuations a wide line wraps
// into, and hands that block to the caret cache through the same shared
// record the rest of the document uses (src/caretrecords.h). The vertical
// step reads the record's line bands (src/navigation.cpp, MoveVertical),
// so the bands and the drawn lines have to be the same lines.
//
// These cases build the cache the way the source view does, with the
// fixed width engine, and ask the questions the arrow keys ask: where a
// line starts, and where one step up or down lands. The documents are the
// ones the reader edits as text: a fenced .svg, a fenced .mmd, a .csv and
// a .json buffer, and a buffer with a short line, an empty line and a line
// wider than the column. The keys that share the step are pinned here too:
// Home and End, and the page probe.

#include "gtest_lite.h"

#include "caretrecords.h"
#include "fake_text_engine.h"
#include "layout/selection_rects.h"
#include "layoutcache.h"
#include "navigation.h"

#include <string>
#include <vector>

namespace {

constexpr float kTextX = 96.0f;   // the column after the line numbers
constexpr float kTextY = 32.0f;   // the first line's top
constexpr float kCodeEm = 20.0f;  // the fake engine's line box is 30

// The source view's block: one monospaced run over the whole buffer, the
// lines the engine broke at the column, and the identity map from every
// drawn byte to its source byte.
struct SourceView {
    std::string text;
    BlockLayout block;
    LayoutCache cache;
};

SourceView Build(fake::FakeTextEngine& engine, const std::string& text,
                 float width) {
    SourceView view;
    view.text = text;

    platform::FontSpec font;
    font.size = kCodeEm;
    font.monospace = true;

    // The pieces a source paragraph goes to the engine as: one word at a
    // time, the closing byte (a space or the break) riding the piece, so
    // the engine wraps at the column and every byte sits in exactly one
    // slice. It is the shape DocumentRenderer::LayoutSourceBlocks hands
    // its engine, word by word, so the fixed width engine wraps here the
    // way DirectWrite and Core Text wrap on the ports.
    std::vector<platform::GlyphRun> pieces;
    size_t at = 0;
    while (at < text.size()) {
        size_t end = at;
        while (end < text.size() && text[end] != '\n' && text[end] != ' ') {
            ++end;
        }
        platform::GlyphRun piece;
        piece.font = font;
        if (end >= text.size()) {
            piece.text = text.substr(at);
            at = end;
        } else {
            piece.text = text.substr(at, end - at + 1);
            at = end + 1;
        }
        if (!piece.text.empty()) pieces.push_back(piece);
    }

    std::vector<platform::TextLine> lines =
        engine.MeasureWrapped(pieces, width, 0.0f);
    // The code role's line box, the rule the source view applies to every
    // drawn line.
    for (platform::TextLine& line : lines) line.height = kCodeEm * 1.5f;
    float height = 0.0f;
    for (const platform::TextLine& line : lines) height += line.height;

    std::vector<uint32_t> visToSrc;
    std::vector<uint32_t> visToSrcEnd;
    layout::AppendCodeMapping(text, 0, &visToSrc, &visToSrcEnd);

    view.block = caret::Record(lines, kTextX, kTextY, width, height, 0,
                               static_cast<uint32_t>(text.size()), 0,
                               static_cast<uint32_t>(text.size()), false,
                               ColumnAlign::Default, kTextX, 0, 0.0f,
                               visToSrc, visToSrcEnd);
    view.cache.SetSourceText(&view.text);
    view.cache.SetSyntaxRevealed(true);
    // The side of a soft wrap is the frame's own answer, and the frame
    // starts on the upper one (DocumentRenderer::BuildCaretCache). The
    // cache's own default is the other side, so the state is set here,
    // the way the source view hands it in.
    view.cache.SetCaretOnLowerLine(false);
    view.cache.Add(view.block);
    return view;
}

// The offsets that start a source line: the first byte of the buffer and
// the byte after every break.
std::vector<uint32_t> SourceLineStarts(const std::string& text) {
    std::vector<uint32_t> starts;
    starts.push_back(0);
    for (uint32_t i = 0; i < text.size(); ++i) {
        if (text[i] == '\n' && i + 1 < text.size()) starts.push_back(i + 1);
    }
    return starts;
}

// The display line whose band holds the offset, the drawn line a reader
// sees the caret on. A position at a line start belongs to the line that
// starts there, the side a downward step lands on.
int DisplayLineOf(const BlockLayout& block, uint32_t offset) {
    if (!block.layout) return -1;
    const uint32_t count = block.layout->LineCount();
    int found = -1;
    for (uint32_t i = 0; i < count; ++i) {
        uint32_t start = 0;
        uint32_t end = 0;
        if (!block.layout->LineTextRange(i, block.width, &start, &end)) break;
        const uint32_t srcStart =
            start < block.u16ToSrc.size() ? block.u16ToSrc[start] : 0;
        const uint32_t srcEnd = end < block.u16ToSrc.size()
                                    ? block.u16ToSrc[end]
                                    : block.srcOffset + block.srcLength;
        if (offset >= srcStart && offset <= srcEnd) found = static_cast<int>(i);
    }
    return found;
}

float LineTop(const BlockLayout& block, int index) {
    float top = block.y;
    for (int i = 0; i < index; ++i) top += block.layout->LineHeightAt(i);
    return top;
}

float LineRight(const BlockLayout& block) { return block.x + block.width; }

const char kSvgFence[] =
    "```svg\n"
    "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"120\" height=\"80\">\n"
    "  <rect x=\"10\" y=\"10\" width=\"100\" height=\"60\" fill=\"#336699\"/>\n"
    "  <circle cx=\"60\" cy=\"40\" r=\"20\" fill=\"white\"/>\n"
    "</svg>\n"
    "```\n";

const char kMmdFence[] =
    "```mermaid\n"
    "flowchart TD\n"
    "    A[Start] --> B{Ready}\n"
    "    B -->|yes| C[Ship it]\n"
    "    B -->|no| D[Wait]\n"
    "```\n";

// A document with a short line under a long one, an empty line, and a
// line wider than the column so it wraps.
const char kMixed[] =
    "```svg\n"
    "<svg viewBox=\"0 0 640 480\" xmlns=\"http://www.w3.org/2000/svg\" "
    "preserveAspectRatio=\"xMidYMid meet\" role=\"img\" aria-label=\"chart\">\n"
    "  <g id=\"frame\">\n"
    "\n"
    "  </g>\n"
    "</svg>\n"
    "```\n";

}  // namespace

// A position at the start of a source line is drawn at the top of that
// line. The step down lands on exactly such a position, so a model that
// draws it at the end of the line above answers the reader's Down with a
// caret that did not move (the owner's report: the source view of an .svg
// keeps its caret on line 1). This is the gap the suite closed.
TEST(SourceViewCaret, EverySourceLineStartIsDrawnOnItsOwnLine) {
    fake::FakeTextEngine engine;
    engine.BeginLayout();
    SourceView view = Build(engine, kSvgFence, 620.0f);
    const std::vector<uint32_t> starts = SourceLineStarts(view.text);
    for (size_t i = 1; i < starts.size(); ++i) {
        float x = 0.0f;
        float y = 0.0f;
        float h = 0.0f;
        ASSERT_TRUE(view.cache.OffsetToCaretRect(starts[i], &x, &y, &h));
        EXPECT_NEAR(y, LineTop(view.block, static_cast<int>(i)), 0.01);
    }
}

// Down from the first column of a line lands on the next line, at the
// same column, and the caret's rect follows it there.
TEST(SourceViewCaret, DownFromTheFirstColumnLandsOnTheNextLine) {
    fake::FakeTextEngine engine;
    engine.BeginLayout();
    SourceView view = Build(engine, kSvgFence, 620.0f);

    float x = 0.0f;
    float y = 0.0f;
    float h = 0.0f;
    ASSERT_TRUE(view.cache.OffsetToCaretRect(0, &x, &y, &h));
    float desiredX = x;
    const uint32_t moved =
        MoveVertical(view.cache, 0, 1, &desiredX, 0.0f, 30.0f);
    ASSERT_TRUE(moved != 0u);
    EXPECT_EQ(DisplayLineOf(view.block, moved), 1);
    float mx = 0.0f;
    float my = 0.0f;
    float mh = 0.0f;
    ASSERT_TRUE(view.cache.OffsetToCaretRect(moved, &mx, &my, &mh));
    EXPECT_NEAR(my, LineTop(view.block, 1), 0.01);
    EXPECT_NEAR(mx, x, 9.0);
}

// The same one line at a time, down the whole document and back up.
TEST(SourceViewCaret, DownThenUpWalksTheSourceLinesOneAtATime) {
    fake::FakeTextEngine engine;
    engine.BeginLayout();
    SourceView view = Build(engine, kMmdFence, 620.0f);
    const std::vector<uint32_t> starts = SourceLineStarts(view.text);

    float x = 0.0f, y = 0.0f, h = 0.0f;
    ASSERT_TRUE(view.cache.OffsetToCaretRect(starts.front(), &x, &y, &h));
    float desiredX = x;
    uint32_t caret = starts.front();
    for (size_t line = 1; line < starts.size(); ++line) {
        const uint32_t moved =
            MoveVertical(view.cache, caret, 1, &desiredX, 0.0f, 30.0f);
        ASSERT_TRUE(moved != caret);
        EXPECT_EQ(DisplayLineOf(view.block, moved), static_cast<int>(line));
        float mx = 0.0f;
        float my = 0.0f;
        float mh = 0.0f;
        ASSERT_TRUE(view.cache.OffsetToCaretRect(moved, &mx, &my, &mh));
        EXPECT_NEAR(my, LineTop(view.block, static_cast<int>(line)), 0.01);
        caret = moved;
    }
    // Up walks the same lines back to the top.
    desiredX = -1.0f;
    for (size_t line = starts.size(); line-- > 1;) {
        const uint32_t moved =
            MoveVertical(view.cache, caret, -1, &desiredX, 0.0f, 30.0f);
        ASSERT_TRUE(moved != caret);
        EXPECT_EQ(DisplayLineOf(view.block, moved),
                  static_cast<int>(line - 1));
        caret = moved;
    }
    EXPECT_EQ(caret, starts.front());
}

// The step keeps the reader's column across a short line, an empty line
// and a line that wraps at the column. The offsets already answer
// correctly here; this case pins them beside the rects the suite above
// holds to the drawn lines.
TEST(SourceViewCaret, TheStepKeepsItsColumnOverShortEmptyAndWrappedLines) {
    fake::FakeTextEngine engine;
    engine.BeginLayout();
    SourceView view = Build(engine, kMixed, 400.0f);
    const std::vector<uint32_t> starts = SourceLineStarts(view.text);

    // From inside the wide first body line, at its right edge, the step
    // stays inside that source line, on its next display line.
    const uint32_t inWide = starts[1] + 4;
    float x = 0.0f, y = 0.0f, h = 0.0f;
    ASSERT_TRUE(view.cache.OffsetToCaretRect(inWide, &x, &y, &h));
    float desiredX = 120.0f;
    const uint32_t downOne =
        MoveVertical(view.cache, inWide, 1, &desiredX, 0.0f, 30.0f);
    ASSERT_TRUE(downOne > inWide);
    EXPECT_LT(downOne, starts[2]);
    float my = 0.0f;
    float mx = 0.0f;
    float mh = 0.0f;
    ASSERT_TRUE(view.cache.OffsetToCaretRect(downOne, &mx, &my, &mh));
    EXPECT_NEAR(my - y, kCodeEm * 1.5f, 0.01);

    // Into the empty line: it keeps its break as one addressable
    // position, and the step lands on it.
    const uint32_t emptyLine = starts[3];
    EXPECT_EQ(view.text.substr(emptyLine, 1), "\n");
    desiredX = 100.0f;
    const uint32_t intoEmpty = MoveVertical(view.cache, starts[2] + 4, 1,
                                            &desiredX, 0.0f, 30.0f);
    ASSERT_TRUE(intoEmpty > starts[2]);
    EXPECT_GE(intoEmpty, emptyLine);
    EXPECT_LE(intoEmpty, emptyLine + 1);

    // A short line under a longer one: the column clamps into the short
    // line, and the caret is drawn one drawn line lower.
    const uint32_t inShort = starts[4] + 2;
    float fromX = 0.0f;
    float fromY = 0.0f;
    float fromH = 0.0f;
    ASSERT_TRUE(view.cache.OffsetToCaretRect(inShort, &fromX, &fromY, &fromH));
    desiredX = 120.0f;
    const uint32_t intoShort =
        MoveVertical(view.cache, inShort, 1, &desiredX, 0.0f, 30.0f);
    ASSERT_TRUE(intoShort > inShort);
    float sx = 0.0f;
    float sy = 0.0f;
    ASSERT_TRUE(view.cache.OffsetToCaretRect(intoShort, &sx, &sy, &h));
    EXPECT_NEAR(sy - fromY, kCodeEm * 1.5f, 0.01);
    EXPECT_LE(sx, LineRight(view.block));
}

// The edges: the first line has nowhere to go up, the last nowhere to go
// down, and neither step leaves the line it started on.
TEST(SourceViewCaret, TheFirstAndLastLinesAreWalls) {
    fake::FakeTextEngine engine;
    engine.BeginLayout();
    SourceView view = Build(engine, kSvgFence, 620.0f);
    float desiredX = 100.0f;
    EXPECT_EQ(MoveVertical(view.cache, 0, -1, &desiredX, 0.0f, 30.0f), 0u);

    const uint32_t atLast = static_cast<uint32_t>(view.text.size()) - 4;
    const uint32_t down =
        MoveVertical(view.cache, atLast, 1, &desiredX, 0.0f, 30.0f);
    EXPECT_EQ(DisplayLineOf(view.block, down),
              DisplayLineOf(view.block, atLast));
}

// Home and End are the drawn line's own edges. The source view draws the
// break as its line's last byte, so End stops on the break instead of
// landing on the first byte of the next line, and the page probe names a
// drawn line below the caret.
TEST(SourceViewCaret, HomeAndEndKeepToTheDrawnLine) {
    fake::FakeTextEngine engine;
    engine.BeginLayout();
    SourceView view = Build(engine, kSvgFence, 620.0f);
    const std::vector<uint32_t> starts = SourceLineStarts(view.text);

    const uint32_t inside = starts[2] + 8;
    EXPECT_EQ(MoveLineStart(view.cache, inside), starts[2]);
    EXPECT_EQ(MoveLineEnd(view.cache, inside), starts[3] - 1);

    // The first line's edges, and the last line's end.
    EXPECT_EQ(MoveLineStart(view.cache, starts[1] + 3), starts[1]);
    EXPECT_EQ(MoveLineEnd(view.cache, starts[1] + 3), starts[2] - 1);
    EXPECT_EQ(MoveLineStart(view.cache, 5), 0u);
    const uint32_t last = static_cast<uint32_t>(view.text.size());
    EXPECT_GT(MoveLineEnd(view.cache, last - 5), last - 5);

    // A page probe below the caret lands on a drawn line, not at the
    // block's edge: this is the primitive the mac page keys ask for.
    float x = 0.0f, y = 0.0f, h = 0.0f;
    ASSERT_TRUE(view.cache.OffsetToCaretRect(2, &x, &y, &h));
    const uint32_t page =
        view.cache.PointToOffsetNearestLine(x, y + h * 3.0f);
    ASSERT_TRUE(page != UINT32_MAX);
    EXPECT_GT(page, 2u);
    float py = 0.0f;
    ASSERT_TRUE(view.cache.OffsetToCaretRect(page, &x, &py, &h));
    EXPECT_GT(py, y);
}

// A .csv and a .json file edit as text in the source view now, so their
// buffers are the same one block of monospaced lines. Their rows have
// commas, quotes and braces, and their lines differ in length, which is
// what the step has to survive: every line start is drawn on its own
// line, and Down from the first column lands on the next one.
TEST(SourceViewCaret, CsvAndJsonSourceLinesStepLikeTheSvgOne) {
    const std::string documents[] = {
        "name,qty,price\n"
        "widget,3,9.50\n"
        "\"long part, with a comma\",12,1.25\n"
        "gadget,0,4.00\n",
        "{\n"
        "  \"name\": \"MarkDownIt\",\n"
        "  \"items\": [1, 2, 3],\n"
        "  \"nested\": {\"a\": true}\n"
        "}\n",
    };
    for (const std::string& text : documents) {
        fake::FakeTextEngine engine;
        engine.BeginLayout();
        SourceView view = Build(engine, text, 620.0f);
        const std::vector<uint32_t> starts = SourceLineStarts(view.text);
        ASSERT_TRUE(starts.size() >= 3u);

        for (size_t i = 0; i < starts.size(); ++i) {
            float x = 0.0f, y = 0.0f, h = 0.0f;
            ASSERT_TRUE(view.cache.OffsetToCaretRect(starts[i], &x, &y, &h));
            EXPECT_NEAR(y, LineTop(view.block, static_cast<int>(i)), 0.01);
        }

        float x = 0.0f, y = 0.0f, h = 0.0f;
        ASSERT_TRUE(view.cache.OffsetToCaretRect(0, &x, &y, &h));
        float desiredX = x;
        const uint32_t down =
            MoveVertical(view.cache, 0, 1, &desiredX, 0.0f, 30.0f);
        EXPECT_EQ(down, starts[1]);
        float my = 0.0f;
        ASSERT_TRUE(view.cache.OffsetToCaretRect(down, &x, &my, &h));
        EXPECT_NEAR(my, y + kCodeEm * 1.5f, 0.01);

        desiredX = x;
        const uint32_t up =
            MoveVertical(view.cache, down, -1, &desiredX, 0.0f, 30.0f);
        EXPECT_EQ(up, 0u);
    }
}
