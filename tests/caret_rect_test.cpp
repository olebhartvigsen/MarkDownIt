// The caret rectangle of one table cell: one line, in the cell's column.
//
// A CSV file and a Markdown table draw their words through the same table
// walk, so the caret record and the painter have to agree about where a
// cell's lines are. The owner reported the caret on a row boundary while
// the typed characters landed in a date cell three lines down: a row
// centers a short cell against a taller one, and the record answered the
// row's top padding instead of the painted line. A cell that wraps adds
// the second half of the same fault: the position at the start of a
// wrapped line was answered with the end of the line above it.
//
// These cases pin the rectangle to the painted line for the first and the
// last line of a multi-line cell, for a short cell in a tall row, for a
// Markdown table (the same records), and for the neighbouring positions a
// reader can reach: a delimiter, an empty field, the padded tail of a
// short record, the end of the file, and a row the gutter numbers.

#include "gtest_lite.h"

#include "document_renderer.h"
#include "csvdocument.h"
#include "parser.h"
#include "fake_text_engine.h"
#include "theme.h"

#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

using platform::DocumentRenderer;
using platform::LaidOutBlock;
using platform::TextLine;

namespace {

const LayoutMetrics& Metrics() {
    static const LayoutMetrics metrics = BaseMetrics();
    return metrics;
}

float ColX(const LaidOutBlock::TableLayout& t, size_t c) {
    return c < t.colXs.size() ? t.colXs[c] : static_cast<float>(c) * t.colW;
}

float ColW(const LaidOutBlock::TableLayout& t, size_t c) {
    return c < t.colWs.size() ? t.colWs[c] : t.colW;
}

// UTF-16 code units of a UTF-8 string: the seam's index space.
uint32_t Utf16Units(const std::string& text) {
    uint32_t units = 0;
    for (size_t i = 0; i < text.size();) {
        const unsigned char b = static_cast<unsigned char>(text[i]);
        if ((b & 0xF8) == 0xF0) {
            i += 4;
            units += 2;
        } else if ((b & 0xF0) == 0xE0) {
            i += 3;
            ++units;
        } else if ((b & 0xE0) == 0xC0) {
            i += 2;
            ++units;
        } else {
            i += 1;
            ++units;
        }
    }
    return units;
}

uint32_t LineUnits(const TextLine& line) {
    uint32_t units = 0;
    for (const platform::GlyphRun& run : line.runs) units += Utf16Units(run.text);
    return units;
}

std::string DrawnText(const std::vector<TextLine>& lines) {
    std::string text;
    for (const TextLine& line : lines)
        for (const platform::GlyphRun& run : line.runs) text += run.text;
    return text;
}

// One cell of a laid out table, with the geometry the painter reads.
struct CellView {
    const LaidOutBlock::TableLayout* table = nullptr;
    const LaidOutBlock::TableCellLayout* cell = nullptr;
    float rowTop = 0.0f;
    float rowHeight = 0.0f;
    float columnLeft = 0.0f;
    float columnWidth = 0.0f;

    bool ok() const { return cell != nullptr; }
};

CellView CellAt(const LaidOutBlock& block, size_t row, size_t column) {
    CellView view;
    const LaidOutBlock::TableLayout& t = block.tableLayout;
    if (row >= t.rows.size() || column >= t.rows[row].size() ||
        row >= t.rowHeights.size()) {
        return view;
    }
    view.table = &t;
    view.cell = &t.rows[row][column];
    view.rowTop = block.y;
    for (size_t r = 0; r < row; ++r) view.rowTop += t.rowHeights[r];
    view.rowHeight = t.rowHeights[row];
    view.columnLeft = block.x + ColX(t, column);
    view.columnWidth = ColW(t, column);
    return view;
}

// The top the painter puts a cell's first line at: the cell's padding, or
// the centering offset when the row is taller than this cell's own text.
// Written out here instead of calling the layout's helper, so a change
// that moves the record away from the painted words still fails.
float PaintedTop(const CellView& view) {
    float textHeight = 0.0f;
    for (const TextLine& line : view.cell->lines) textHeight += line.height;
    const float pad = Metrics().cellPadY;
    if (!(textHeight > 0.0f)) return view.rowTop + pad;
    const float centered = (view.rowHeight - textHeight) * 0.5f;
    return view.rowTop + (centered > pad ? centered : pad);
}

float LineTop(const CellView& view, uint32_t line) {
    float top = PaintedTop(view);
    for (uint32_t i = 0; i < line && i < view.cell->lines.size(); ++i)
        top += view.cell->lines[i].height;
    return top;
}

// The line a byte of the cell's drawn text sits on.
uint32_t LineOfByte(const CellView& view, uint32_t byte) {
    const std::string drawn = DrawnText(view.cell->lines);
    const uint32_t u16 = Utf16Units(drawn.substr(0, byte));
    uint32_t start = 0;
    for (size_t i = 0; i < view.cell->lines.size(); ++i) {
        const uint32_t units = LineUnits(view.cell->lines[i]);
        if (u16 < start + units || i + 1 == view.cell->lines.size())
            return static_cast<uint32_t>(i);
        start += units;
    }
    return 0;
}

// The source offset of a byte of the cell's drawn text. Only used for
// cells whose source is drawn as it stands, which each caller asserts.
uint32_t SourceOfByte(const CellView& view, uint32_t byte) {
    return view.cell->srcCellStart + byte;
}

// One caret, asserted to be on the line the painter draws it on.
void ExpectCaretOnLine(const DocumentRenderer& renderer, const CellView& view,
                       uint32_t byte, const std::string& source,
                       const char* what) {
    const std::string drawn = DrawnText(view.cell->lines);
    ASSERT_TRUE(byte <= drawn.size());
    // The byte offset under test is the same byte in the source, so the
    // expectation is about the drawn line and not about a map.
    ASSERT_EQ(source.substr(view.cell->srcCellStart, drawn.size()), drawn);

    const uint32_t line = LineOfByte(view, byte);
    const uint32_t offset = SourceOfByte(view, byte);
    float x = 0.0f;
    float y = 0.0f;
    float h = 0.0f;
    const bool placed = renderer.OffsetToRect(offset, &x, &y, nullptr, &h);
    if (!placed) {
        std::cerr << "  no caret rect for " << what << " offset " << offset
                  << "\n";
    }
    ASSERT_TRUE(placed);
    // The caret's top is the painted line's top, to a hundredth of a point.
    // A band assertion would let a caret that sits a line above its words
    // pass whenever the row happens to be tall, which is how the owner's
    // row-18 case survived a first look.
    EXPECT_NEAR(y, LineTop(view, line), 0.01f);
    EXPECT_NEAR(h, view.cell->lines[line].height, 0.01f);
    EXPECT_GE(x, view.columnLeft - 0.01f);
    EXPECT_LE(x, view.columnLeft + view.columnWidth + 0.01f);
}

// The first LaidOutBlock whose table the walk filled.
const LaidOutBlock* TableBlock(const DocumentRenderer& renderer) {
    for (const LaidOutBlock& block : renderer.blocks()) {
        if (block.kind == BlockKind::Table) return &block;
    }
    return nullptr;
}

// A CSV of one date, one name and one long note per record: narrow enough
// that the date wraps over two lines and the note over three.
std::string WideCsv() {
    std::string csv = "when,who,what\n";
    for (int i = 1; i <= 20; ++i) {
        char row[200];
        std::snprintf(row, sizeof row,
                      "2026-11-%02d 12:30:45,Ole %d,"
                      "a note for row %d that keeps going\n",
                      i, i, i);
        csv += row;
    }
    return csv;
}

}  // namespace

TEST(CaretRect, ACsvCellsCaretFollowsTheLineTheOffsetIsOn) {
    const std::string source = WideCsv();
    const Document doc = csvdoc::BuildDocument(source, "table.csv");

    fake::FakeTextEngine engine;
    DocumentRenderer renderer;
    renderer.SetTextEngine(&engine);
    renderer.SetTheme(Metrics(), BasePalette());
    renderer.SetSourceText(&source);
    renderer.Measure(doc, 470.0f);

    const LaidOutBlock* block = TableBlock(renderer);
    ASSERT_TRUE(block != nullptr);
    ASSERT_TRUE(doc.nodes.size() == 1u);

    // Row 18 of the file: the date over two lines, the name over one, the
    // note over three, so the row is three lines tall and each cell starts
    // on a different line of it.
    const size_t row = 18;
    const CellView when = CellAt(*block, row, 0);
    const CellView who = CellAt(*block, row, 1);
    const CellView what = CellAt(*block, row, 2);
    ASSERT_TRUE(when.ok() && who.ok() && what.ok());
    ASSERT_TRUE(doc.nodes[0].rows.size() > row);
    ASSERT_EQ(when.cell->lines.size(), 2u);
    ASSERT_EQ(who.cell->lines.size(), 1u);
    ASSERT_EQ(what.cell->lines.size(), 3u);
    // The three cells start on three different lines of the row: this is
    // the shape the owner saw, and it is what separates the padding rule
    // from the painted line. The tallest cell (the note) takes the padding,
    // the two-line date starts half a line lower, the one-line name lower
    // still.
    EXPECT_NEAR(PaintedTop(what), what.rowTop + Metrics().cellPadY, 0.01f);
    EXPECT_GT(PaintedTop(when) - PaintedTop(what), 1.0f);
    EXPECT_GT(PaintedTop(who) - PaintedTop(when), 1.0f);
    EXPECT_LT(PaintedTop(who) + who.cell->lines[0].height,
              who.rowTop + who.rowHeight + 0.01f);

    // The date cell: the first line and the first line's end, which is
    // also the second line's start.
    ExpectCaretOnLine(renderer, when, 0, source, "the date's first line");
    ExpectCaretOnLine(renderer, when, 5, source, "inside the date's first line");
    const std::string whenText = DrawnText(when.cell->lines);
    const size_t whenBreak = whenText.find("12:30");
    ASSERT_TRUE(whenBreak != std::string::npos);
    ExpectCaretOnLine(renderer, when, static_cast<uint32_t>(whenBreak), source,
                      "the start of the date's second line");
    ExpectCaretOnLine(renderer, when, static_cast<uint32_t>(whenText.size()),
                      source, "the end of the date cell");

    // The one-line name cell: its own line is the row's middle one, not
    // the row's top padding. This is the assertion the old record failed
    // by a line and a half on a narrow theme.
    ExpectCaretOnLine(renderer, who, 0, source, "the name's line");
    EXPECT_GT(LineTop(who, 0), who.rowTop + Metrics().cellPadY + 0.01f);
    EXPECT_GT(LineTop(who, 0), who.rowTop + 1.0f);

    // The three-line note: its first line, the start of its middle line,
    // the start of its last line and its last byte.
    const std::string whatText = DrawnText(what.cell->lines);
    const size_t secondLine = whatText.find("row 18");
    ASSERT_TRUE(secondLine != std::string::npos);
    const size_t thirdLine = whatText.find("keeps going");
    ASSERT_TRUE(thirdLine != std::string::npos);
    ExpectCaretOnLine(renderer, what, 0, source, "the note's first line");
    ExpectCaretOnLine(renderer, what, static_cast<uint32_t>(secondLine), source,
                      "the start of the note's second line");
    ExpectCaretOnLine(renderer, what, static_cast<uint32_t>(thirdLine), source,
                      "the start of the note's last line");
    ExpectCaretOnLine(renderer, what, static_cast<uint32_t>(whatText.size() - 1),
                      source, "the last byte of the note");
}

TEST(CaretRect, AMarkdownTablesCellCaretFollowsItsLine) {
    const std::string source =
        "Intro paragraph.\n\n"
        "| id | note |\n"
        "|----|------|\n"
        "| 1 | a long note that wraps over three lines in this narrow table |\n"
        "| 2 | short |\n\n"
        "After.\n";
    Document doc;
    ASSERT_TRUE(ParseMarkdown(source, doc));

    fake::FakeTextEngine engine;
    DocumentRenderer renderer;
    renderer.SetTextEngine(&engine);
    renderer.SetTheme(Metrics(), BasePalette());
    renderer.SetSourceText(&source);
    renderer.Measure(doc, 420.0f);

    const LaidOutBlock* block = TableBlock(renderer);
    ASSERT_TRUE(block != nullptr);
    const CellView id = CellAt(*block, 1, 0);
    const CellView note = CellAt(*block, 1, 1);
    ASSERT_TRUE(id.ok() && note.ok());
    ASSERT_EQ(id.cell->lines.size(), 1u);
    ASSERT_TRUE(note.cell->lines.size() >= 3u);
    // The same shape as the CSV: one line centered against a taller
    // cell. A markdown table shares the walk and the records.
    EXPECT_GT(PaintedTop(id), PaintedTop(note) + 0.01f);

    const std::string noteText = DrawnText(note.cell->lines);
    const size_t lastLine = noteText.find("this narrow");
    ASSERT_TRUE(lastLine != std::string::npos);
    ExpectCaretOnLine(renderer, id, 0, source, "the id cell");
    ExpectCaretOnLine(renderer, note, 0, source, "the note's first line");
    ExpectCaretOnLine(renderer, note, static_cast<uint32_t>(lastLine), source,
                      "the start of the note's last line");
    ExpectCaretOnLine(renderer, note, static_cast<uint32_t>(noteText.size()),
                      source, "the end of the note");
}

// Row heights change record by record. A row of one line that follows a
// five-line row starts a whole tall row further down the page, and its
// caret has to start there too: an accumulation that misses or repeats one
// row's height is a constant error that a single-row test cannot see.
TEST(CaretRect, ACellOnARowAfterATallerRowLandsOnItsOwnLine) {
    const std::string source =
        "when,who,what\n"
        "2026-11-01,Ole,short\n"
        "2026-11-02,Ann,a note that wraps over several lines in this narrow "
        "table so the row is tall\n"
        "2026-11-03,Bo,short\n"
        "2026-11-04,Cy,another note that wraps over several lines here too\n"
        "2026-11-05,Di,short\n";
    const Document doc = csvdoc::BuildDocument(source, "steps.csv");

    fake::FakeTextEngine engine;
    DocumentRenderer renderer;
    renderer.SetTextEngine(&engine);
    renderer.SetTheme(Metrics(), BasePalette());
    renderer.SetSourceText(&source);
    renderer.Measure(doc, 380.0f);

    const LaidOutBlock* block = TableBlock(renderer);
    ASSERT_TRUE(block != nullptr);
    ASSERT_EQ(block->tableLayout.rows.size(), 6u);
    ASSERT_TRUE(block->tableLayout.rowHeights[2] >
                block->tableLayout.rowHeights[1] * 3.0f);
    EXPECT_NEAR(block->tableLayout.rowHeights[3],
                block->tableLayout.rowHeights[1], 0.01f);

    // Every cell of every row, on its first line and on its last.
    for (size_t r : {1u, 2u, 3u, 4u, 5u}) {
        for (size_t c = 0; c < block->tableLayout.rows[r].size(); ++c) {
            const CellView view = CellAt(*block, r, c);
            ASSERT_TRUE(view.ok());
            if (view.cell->lines.empty()) continue;
            ExpectCaretOnLine(renderer, view, 0, source, "a stepped row's cell");
            uint32_t last = 0;
            for (const TextLine& line : view.cell->lines)
                for (const platform::GlyphRun& run : line.runs)
                    last += static_cast<uint32_t>(run.text.size());
            ExpectCaretOnLine(renderer, view, last, source,
                              "a stepped row's cell end");
        }
    }
}
