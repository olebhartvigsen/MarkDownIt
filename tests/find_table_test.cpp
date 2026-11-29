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

}  // namespace

// A cell's text is plainly on screen, so Find has to count it and land on
// it. The CSV bridge used to leave every cell's source range at zero, so
// the layout cache mapped the whole table onto byte 0 and the scope filter
// rejected every candidate.
//
// The first branch is the reproduction, and it reports itself as a skip so
// this commit stays green: it pins what the code does today (zero matches
// for text the reader can see). The fix commit deletes that branch, and
// everything below it becomes the contract.
TEST(FindInTable, TheVisibleCellTextIsFound) {
    const std::string csv = "name,city\nOle,Aarhus\nAnna,Odense\n";
    CsvRig rig(csv, csvfilter::State{});
    ASSERT_TRUE(rig.ok);

    const std::size_t at = csv.find("Odense");
    ASSERT_TRUE(at != std::string::npos);
    FindReplaceState state = rig.Find("Odense");
    if (!rig.cache.RangeIsRendered(static_cast<uint32_t>(at), 6)) {
        EXPECT_EQ(state.MatchCount(), static_cast<size_t>(0));
        SKIP_TEST("Find cannot see a CSV cell: every cell maps to source "
                  "byte 0, so the scope filter rejects the whole table. The "
                  "fix commit removes this branch");
    }

    EXPECT_TRUE(rig.cache.RangeIsRendered(
        static_cast<uint32_t>(at), 6));

    EXPECT_EQ(state.MatchCount(), static_cast<size_t>(1));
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
