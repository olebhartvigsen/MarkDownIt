// The shared line-number gutter: one column for every viewer that shows
// source, and the rules it must keep wherever it is used.
//
// The numbers are display only, they are source lines rather than
// display indices, and the column's width is decided once for the whole
// document so the text never shifts while the reader scrolls.

#include "linegutter.h"

#include "gtest_lite.h"

#include "fake_text_engine.h"

#include <string>
#include <vector>

TEST(LineGutter, DigitsFollowTheLargestLine) {
    EXPECT_EQ(linegutter::DigitsFor(1), 1);
    EXPECT_EQ(linegutter::DigitsFor(9), 1);
    EXPECT_EQ(linegutter::DigitsFor(10), 2);
    EXPECT_EQ(linegutter::DigitsFor(99), 2);
    EXPECT_EQ(linegutter::DigitsFor(100), 3);
}

// Nine lines reserve one digit, ten reserve two: the column widens by
// exactly one digit at the power of ten, and nothing else moves.
TEST(LineGutter, TheColumnWidensByOneDigitAtTen) {
    fake::FakeTextEngine engine;
    const linegutter::Metrics nine =
        linegutter::Measure(9, BaseMetrics(), &engine, 1.0f);
    const linegutter::Metrics ten =
        linegutter::Measure(10, BaseMetrics(), &engine, 1.0f);
    EXPECT_EQ(nine.digits, 1);
    EXPECT_EQ(ten.digits, 2);
    ASSERT_TRUE(nine.width > 0.0f);
    // The fake engine advances every glyph by the same amount, so the
    // one extra digit is the width of a single digit.
    const float oneDigit = nine.width - 2.0f * nine.pad;
    EXPECT_NEAR(ten.width - nine.width, oneDigit, 0.01f);
    // A document with no lines reserves nothing and paints nothing.
    const linegutter::Metrics none =
        linegutter::Measure(0, BaseMetrics(), &engine, 1.0f);
    EXPECT_EQ(none.width, 0.0f);
}

// The numbers are drawn per source line, and a line wrapped at the
// column carries its number once, on the display line it starts on.
TEST(LineGutter, ASourceLineIsNumberedOnceEvenWhenItWraps) {
    const std::string source = "one\n longer line\n\nlast\n";
    std::vector<platform::TextLine> lines;
    const char* drawn[] = {"one\n", " longer ", "line\n", "\n", "last\n"};
    for (const char* text : drawn) {
        platform::TextLine line;
        platform::GlyphRun run;
        run.text = text;
        run.font.size = 16.0f;
        line.runs.push_back(run);
        line.height = 20.0f;
        lines.push_back(std::move(line));
    }

    // No map: the source view's drawn text is the buffer, so the byte
    // index is the source offset.
    const std::vector<linegutter::Mark> marks =
        linegutter::MarksForSourceLines(source, lines);
    ASSERT_EQ(marks.size(), static_cast<std::size_t>(4));
    const uint32_t expected[] = {1, 2, 3, 4};
    // The wrapped continuation takes its own row, so line 3's number sits
    // two rows down, not one.
    const float tops[] = {0.0f, 20.0f, 60.0f, 80.0f};
    for (std::size_t i = 0; i < marks.size(); ++i) {
        EXPECT_EQ(marks[i].line, expected[i]);
        EXPECT_NEAR(marks[i].top, tops[i], 0.001f);
    }
}

// An engine that reports a blank source line as a display line with no
// runs, and drops the breaks from its run text (DirectWrite does both),
// must still number every source line once.
TEST(LineGutter, ABlankLineKeepsItsOwnNumber) {
    const std::string source = "a\n\nb\n";
    std::vector<platform::TextLine> lines;
    // The DirectWrite shape: no break in any run, a blank line with no
    // runs at all.
    const char* drawn[] = {"a", "", "b"};
    for (const char* text : drawn) {
        platform::TextLine line;
        if (*text != '\0') {
            platform::GlyphRun run;
            run.text = text;
            run.font.size = 16.0f;
            line.runs.push_back(run);
        }
        line.height = 20.0f;
        lines.push_back(std::move(line));
    }
    const std::vector<linegutter::Mark> marks =
        linegutter::MarksForSourceLines(source, lines);
    ASSERT_EQ(marks.size(), static_cast<std::size_t>(3));
    const uint32_t expected[] = {1, 2, 3};
    for (std::size_t i = 0; i < marks.size(); ++i) {
        EXPECT_EQ(marks[i].line, expected[i]);
    }

    // The Core Text shape keeps the breaks in the run text and gives the
    // same three numbers.
    std::vector<platform::TextLine> kept;
    const char* withBreaks[] = {"a\n", "\n", "b\n"};
    for (const char* text : withBreaks) {
        platform::TextLine line;
        platform::GlyphRun run;
        run.text = text;
        run.font.size = 16.0f;
        line.runs.push_back(run);
        line.height = 20.0f;
        kept.push_back(std::move(line));
    }
    const std::vector<linegutter::Mark> same =
        linegutter::MarksForSourceLines(source, kept);
    ASSERT_EQ(same.size(), static_cast<std::size_t>(3));
    for (std::size_t i = 0; i < same.size(); ++i) {
        EXPECT_EQ(same[i].line, expected[i]);
    }
}

// The numbers drawn are the marks the viewer handed in, in order: a
// filtered or folded document keeps the source lines it had, and never
// renumbers what survives.
TEST(LineGutter, TheNumbersAreTheSourceLinesNotDisplayIndices) {
    fake::FakeTextEngine engine;
    const linegutter::Metrics gutter =
        linegutter::Measure(120, BaseMetrics(), &engine, 1.0f);
    ASSERT_TRUE(gutter.width > 0.0f);

    std::vector<linegutter::Mark> marks;
    marks.push_back(linegutter::Mark{5, 0.0f, 20.0f});
    marks.push_back(linegutter::Mark{9, 20.0f, 20.0f});
    marks.push_back(linegutter::Mark{120, 40.0f, 20.0f});

    display::DisplayList list;
    linegutter::Append(gutter, marks, BaseMetrics(), BasePalette(), &engine,
                       &list);
    ASSERT_EQ(list.items.size(), static_cast<std::size_t>(3));
    const char* expected[] = {"5", "9", "120"};
    for (std::size_t i = 0; i < list.items.size(); ++i) {
        const display::Text* text = std::get_if<display::Text>(&list.items[i]);
        ASSERT_TRUE(text != nullptr);
        ASSERT_TRUE(!text->line.runs.empty());
        EXPECT_EQ(text->line.runs.front().text, std::string(expected[i]));
        // Display only: a number has no source byte to select, copy or
        // find, and it sits inside the column.
        EXPECT_EQ(text->srcLength, 0u);
        EXPECT_EQ(text->srcOffset, 0u);
        EXPECT_GE(text->x, 0.0f);
        EXPECT_LE(text->x + text->line.width, gutter.width + 0.01f);
        // Right aligned: every number ends at the same edge.
        EXPECT_NEAR(text->x + text->line.width, gutter.width - gutter.pad,
                    0.01f);
    }
}
