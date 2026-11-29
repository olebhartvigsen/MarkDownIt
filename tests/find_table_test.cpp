// Find over the documents that are not Markdown: a CSV table today, and
// the JSON view when it grows a tree of its own.
//
// The search state lives in document byte offsets (findstate.h), and the
// caller decides which bytes take part through the scope filter. For the
// rendered page the filter asks the layout cache whether every byte of a
// candidate is text the reader can see, so a table document is only
// searchable when its cells carry a map back to the file's bytes.
//
// These cases drive the real path: the CSV bridge builds the document,
// the shared document renderer lays it out with a fixed text engine, and
// the find state counts matches through the same filter the two shells
// pass (`RangeIsRendered` over the caret records).

#include "gtest_lite.h"

#include "csvdocument.h"
#include "document_renderer.h"
#include "documentfile.h"
#include "jsondocument.h"
#include "fake_text_engine.h"
#include "findstate.h"
#include "layoutcache.h"

#include <cmath>
#include <string>
#include <vector>

namespace {

using platform::DocumentRenderer;
using platform::Rect;

// Records the fills, so a match's wash can be found without a screen.
class RecordingTarget : public platform::RenderTarget {
public:
    struct Fill {
        Rect rect;
        platform::Color color;
    };
    std::vector<Fill> fills;

    void FillRect(const Rect& rect, const platform::Color& color) override {
        fills.push_back(Fill{rect, color});
    }
    void FillRects(const std::vector<Rect>& batch,
                   const platform::Color& color) override {
        for (const Rect& rect : batch) fills.push_back(Fill{rect, color});
    }
    void FillRoundedRect(const Rect&, float,
                         const platform::Color&) override {}
    void StrokeRect(const Rect&, const platform::Color&, float) override {}
    void StrokeRoundedRect(const Rect&, float, const platform::Color&,
                           float) override {}
    void StrokeLine(float, float, float, float, const platform::Color&,
                    float) override {}
    void DrawText(const std::string&, const platform::FontSpec&, float, float,
                  const platform::Color&) override {}
    void DrawBitmap(platform::BitmapHandle, const Rect&) override {}
    void FillEllipse(const Rect&, const platform::Color&) override {}
    void StrokeEllipse(const Rect&, const platform::Color&, float) override {}
    void FillPolygon(const std::vector<platform::Point>&,
                     const platform::Color&) override {}
    void StrokePolygon(const std::vector<platform::Point>&,
                       const platform::Color&, float, bool) override {}
    void FillPieSlice(const Rect&, float, float,
                      const platform::Color&) override {}
    void PushClip(const Rect&) override {}
    void PopClip() override {}
};

bool SameColor(const platform::Color& a, const ThemeColor& b) {
    const float d = std::fabs(a.r - b.r) + std::fabs(a.g - b.g) +
                    std::fabs(a.b - b.b);
    return d < 1e-5f;
}

// The rendered-text rule both shells pass to the find state: a candidate
// takes part only when every byte of it is text the page draws.
bool RenderedScope(uint32_t start, uint32_t length, void* context) {
    const LayoutCache* cache = static_cast<const LayoutCache*>(context);
    return cache != nullptr && cache->RangeIsRendered(start, length);
}

// A CSV document laid out the way the app lays it out: the bridge's node
// list, the shared renderer's frame, and the caret records the app's
// layout cache is filled from.
struct CsvRig {
    std::string text;
    Document doc;
    fake::FakeTextEngine engine;
    DocumentRenderer renderer;
    RecordingTarget target;
    LayoutCache cache;
    bool ok = false;

    CsvRig(const std::string& fileText, const csvfilter::State& filters)
        : text(fileText) {
        doc = csvdoc::BuildDocument(text, "data.csv", filters);
        renderer.SetTextEngine(&engine);
        renderer.SetRenderTarget(&target);
        renderer.SetTheme(BaseMetrics(), BasePalette());
        renderer.SetEditing(false);
        renderer.Measure(doc, 900.0f);
        cache.SetSourceText(&text);
        for (const BlockLayout& bl : renderer.CaretBlocks()) cache.Add(bl);
        ok = !renderer.CaretBlocks().empty();
    }

    // Count the matches of a query through the scope filter, the way
    // FindReplaceState does on every keystroke.
    FindReplaceState Find(const std::string& query) {
        FindReplaceState state;
        state.SetSearchText(query);
        state.Refresh(text, &RenderedScope, &cache);
        return state;
    }
};


// The same rig for a .json document: the buffer the app holds (the
// pretty-printed body inside its synthetic fence), the tree the bridge
// builds from it under a fold state, and the shared renderer's caret
// records. Folding a node is a state change plus a rebuild, exactly what
// a press on a disclosure mark does in both shells.
struct JsonRig {
    std::string text;
    jsontree::ViewState view;
    Document doc;
    fake::FakeTextEngine engine;
    DocumentRenderer renderer;
    RecordingTarget target;
    LayoutCache cache;
    bool ok = false;

    JsonRig(const std::string& fileText, const jsontree::ViewState& state)
        : view(state) {
        text = DecodeFileText(fileText, "data.json", nullptr);
        Rebuild();
    }

    void Rebuild() {
        doc = Document{};
        if (!jsondoc::BuildDocument(text, view, &doc)) {
            ok = false;
            return;
        }
        renderer.SetTextEngine(&engine);
        renderer.SetRenderTarget(&target);
        renderer.SetTheme(BaseMetrics(), BasePalette());
        renderer.SetEditing(false);
        renderer.SetSourceText(&text);
        renderer.Measure(doc, 900.0f);
        cache.Clear();
        cache.SetSourceText(&text);
        for (const BlockLayout& bl : renderer.CaretBlocks()) cache.Add(bl);
        ok = !renderer.CaretBlocks().empty();
    }

    FindReplaceState Find(const std::string& query) {
        FindReplaceState state;
        state.SetSearchText(query);
        state.Refresh(text, &RenderedScope, &cache);
        return state;
    }
};

}  // namespace

// A cell's text is plainly on screen, so Find has to count it and land on
// it. It used to count zero: the CSV bridge left every cell's source
// range at zero, so the layout cache mapped the whole table onto byte 0
// and the scope filter rejected every candidate.
TEST(FindInTable, TheVisibleCellTextIsFound) {
    const std::string csv = "name,city\nOle,Aarhus\nAnna,Odense\n";
    CsvRig rig(csv, csvfilter::State{});
    ASSERT_TRUE(rig.ok);

    const std::size_t at = csv.find("Odense");
    ASSERT_TRUE(at != std::string::npos);
    FindReplaceState state = rig.Find("Odense");
    EXPECT_TRUE(rig.cache.RangeIsRendered(
        static_cast<uint32_t>(at), 6));

    EXPECT_EQ(state.MatchCount(), static_cast<size_t>(1));
    // Navigation from the top of the document lands on the match, the way
    // Find Next moves through a page.
    EXPECT_TRUE(state.MoveNext(0));
    ASSERT_TRUE(state.HasCurrentMatch());
    TextMatch match{};
    ASSERT_TRUE(state.CurrentMatch(&match));
    EXPECT_EQ(match.start, static_cast<uint32_t>(at));

    // Navigation lands on the cell, not at the top of the file.
    float x = 0.0f, y = 0.0f, h = 0.0f;
    EXPECT_TRUE(rig.cache.OffsetToCaretRect(match.start, &x, &y, &h));
    ASSERT_TRUE(!rig.renderer.blocks().empty());
    const auto& table = rig.renderer.blocks()[0];
    EXPECT_EQ(table.kind, BlockKind::Table);
    EXPECT_GE(y, table.y);
    EXPECT_LE(y, table.y + table.height);

    // The match is painted where the words are.
    std::vector<TextMatch> matches = state.Matches();
    rig.renderer.SetSearchMatches(&matches, state.CurrentIndex());
    rig.renderer.Render(rig.doc, 0.0f);
    int washes = 0;
    for (const RecordingTarget::Fill& fill : rig.target.fills) {
        if (!SameColor(fill.color, BasePalette().findCurrentMatchBg) &&
            !SameColor(fill.color, BasePalette().findMatchBg)) {
            continue;
        }
        if (fill.rect.y < table.y || fill.rect.y > table.y + table.height) {
            continue;
        }
        if (fill.rect.width <= 0.0f) continue;
        ++washes;
    }
    EXPECT_GT(washes, 0);
}

// A row a column filter has hidden is not displayed, so Find does not
// search it: its text is still in the file, but the reader cannot see it,
// and the count would name a match no one can check (owner decision,
// 2026-11-29). Filtering happens in the node list, so the row has no cells
// and its bytes are not drawn text.
TEST(FindInTable, AFilteredRowIsNotSearched) {
    const std::string csv = "name,city\nOle,Aarhus\nAnna,Odense\n";
    csvfilter::State filters;
    filters.Set(1, "Aarhus");
    CsvRig rig(csv, filters);
    ASSERT_TRUE(rig.ok);

    const std::size_t hidden = csv.find("Odense");
    ASSERT_TRUE(hidden != std::string::npos);
    EXPECT_FALSE(rig.cache.RangeIsRendered(
        static_cast<uint32_t>(hidden), 6));

    FindReplaceState state = rig.Find("Odense");
    EXPECT_EQ(state.MatchCount(), static_cast<size_t>(0));
    // Navigation cannot land on the hidden row either.
    EXPECT_TRUE(!state.MoveNext(0));
    EXPECT_TRUE(!state.HasCurrentMatch());

    // The row that is still displayed is searchable, so the rule is about
    // the row, not about the table.
    FindReplaceState visible = rig.Find("Aarhus");
    EXPECT_EQ(visible.MatchCount(), static_cast<size_t>(1));
}

// A cell whose text is not one contiguous source run: a doubled quote in
// a quoted field is two source bytes drawn as one. The offsets after the
// gap must stay exact, or Find marks the wrong bytes.
TEST(FindInTable, ADoubledQuoteKeepsTheOffsetsAfterIt) {
    const std::string csv = "name,note\nOle,\"say \"\"hi\"\" now\"\n";
    CsvRig rig(csv, csvfilter::State{});
    ASSERT_TRUE(rig.ok);

    const std::size_t hi = csv.find("hi");
    const std::size_t now = csv.find("now");
    ASSERT_TRUE(hi != std::string::npos);
    ASSERT_TRUE(now != std::string::npos);

    FindReplaceState afterGap = rig.Find("now");
    EXPECT_EQ(afterGap.MatchCount(), static_cast<size_t>(1));
    ASSERT_TRUE(afterGap.MoveNext(0));
    TextMatch match{};
    ASSERT_TRUE(afterGap.CurrentMatch(&match));
    EXPECT_EQ(match.start, static_cast<uint32_t>(now));

    FindReplaceState nearGap = rig.Find("hi");
    EXPECT_EQ(nearGap.MatchCount(), static_cast<size_t>(1));
    ASSERT_TRUE(nearGap.MoveNext(0));
    ASSERT_TRUE(nearGap.CurrentMatch(&match));
    EXPECT_EQ(match.start, static_cast<uint32_t>(hi));

    float x = 0.0f, y = 0.0f, h = 0.0f;
    EXPECT_TRUE(rig.cache.OffsetToCaretRect(match.start, &x, &y, &h));
}

// A file that starts with a byte order mark: the mark is not text, but the
// offsets Find reports are offsets into the buffer the app holds, so the
// shift the reader applies must not leak into them.
TEST(FindInTable, AByteOrderMarkDoesNotShiftTheOffsets) {
    const std::string csv = "\xEF\xBB\xBFname,city\nOle,Aarhus\nAnna,Odense\n";
    CsvRig rig(csv, csvfilter::State{});
    ASSERT_TRUE(rig.ok);

    const std::size_t at = csv.find("Odense");
    ASSERT_TRUE(at != std::string::npos);
    FindReplaceState state = rig.Find("Odense");
    EXPECT_EQ(state.MatchCount(), static_cast<size_t>(1));
    ASSERT_TRUE(state.MoveNext(0));
    TextMatch match{};
    ASSERT_TRUE(state.CurrentMatch(&match));
    EXPECT_EQ(match.start, static_cast<uint32_t>(at));
}

// A cell with a multibyte character: the cell text is a byte run of the
// source, so a match after the two byte character has to keep its offset.
TEST(FindInTable, AMultibyteCellKeepsTheOffsetsAfterIt) {
    const std::string csv = "name,city\nOle,K\xC3\xB8""benhavn\n";
    CsvRig rig(csv, csvfilter::State{});
    ASSERT_TRUE(rig.ok);

    const std::size_t at = csv.find("benhavn");
    ASSERT_TRUE(at != std::string::npos);
    FindReplaceState state = rig.Find("benhavn");
    EXPECT_EQ(state.MatchCount(), static_cast<size_t>(1));
    ASSERT_TRUE(state.MoveNext(0));
    TextMatch match{};
    ASSERT_TRUE(state.CurrentMatch(&match));
    EXPECT_EQ(match.start, static_cast<uint32_t>(at));
}

// A .json value the page draws is found, and navigation lands in its own
// row: the tree rows carry the file's bytes, so a match inside a value
// keeps its exact offsets.
TEST(FindInJsonTree, AnExpandedValueIsFound) {
    JsonRig rig("{\"city\":\"Odense\",\"zip\":\"5000\"}", jsontree::ViewState{});
    ASSERT_TRUE(rig.ok);
    const std::size_t at = rig.text.find("Odense");
    ASSERT_TRUE(at != std::string::npos);
    FindReplaceState state = rig.Find("Odense");
    EXPECT_EQ(state.MatchCount(), static_cast<size_t>(1));
    ASSERT_TRUE(state.MoveNext(0));
    TextMatch match{};
    ASSERT_TRUE(state.CurrentMatch(&match));
    EXPECT_EQ(match.start, static_cast<uint32_t>(at));
    float x = 0.0f, y = 0.0f, h = 0.0f;
    EXPECT_TRUE(rig.cache.OffsetToCaretRect(match.start, &x, &y, &h));
}

// A folded node is not displayed, so Find does not search it: it is not
// in the node list, not in the caret records, and not in the count, and
// Find Next cannot land on it (owner decision, 2026-11-29, applied to the
// tree the same way it applies to a filtered CSV row).
TEST(FindInJsonTree, ACollapsedNodeIsNotSearched) {
    jsontree::ViewState folded;
    folded.Toggle("/address");
    JsonRig rig(
        "{\"name\":\"Odense\",\"address\":{\"city\":\"Aarhus\"}}",
        folded);
    ASSERT_TRUE(rig.ok);

    const std::size_t hidden = rig.text.find("Aarhus");
    ASSERT_TRUE(hidden != std::string::npos);
    EXPECT_FALSE(rig.cache.RangeIsRendered(
        static_cast<uint32_t>(hidden), 6));

    FindReplaceState state = rig.Find("Aarhus");
    EXPECT_EQ(state.MatchCount(), static_cast<size_t>(0));
    EXPECT_TRUE(!state.MoveNext(0));
    EXPECT_TRUE(!state.HasCurrentMatch());

    // The folded row itself is still on screen, and the values outside it
    // are still searchable, so the rule is about the subtree.
    FindReplaceState outside = rig.Find("Odense");
    EXPECT_EQ(outside.MatchCount(), static_cast<size_t>(1));

    // Opening the node puts its text back in the count.
    rig.view.Toggle("/address");
    rig.Rebuild();
    ASSERT_TRUE(rig.ok);
    FindReplaceState opened = rig.Find("Aarhus");
    EXPECT_EQ(opened.MatchCount(), static_cast<size_t>(1));
}

// The fence markers and the indentation are not drawn data: the word a
// fence names and the spaces a depth adds must not be searchable text.
TEST(FindInJsonTree, TheFenceAndTheIndentAreNotSearched) {
    JsonRig rig("{\"a\":{\"b\":1}}", jsontree::ViewState{});
    ASSERT_TRUE(rig.ok);
    EXPECT_EQ(rig.Find("json").MatchCount(), static_cast<size_t>(0));
    EXPECT_EQ(rig.Find("```").MatchCount(), static_cast<size_t>(0));
}
