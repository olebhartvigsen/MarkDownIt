// The JSON page in both directions: the tree while reading, the source view
// while editing (plan 2026-11-29, owner decision 2026-11-30).
//
// The view flag itself belongs to each shell, so the rule that connects it to
// the mode is the controller's: DocumentController::SourceViewForMode. These
// cases model a shell's flag with a bool, the way AppWindow and the mac
// delegate hold one, and ask the same three questions the shells ask on a mode
// change and on a load. The frame half is measured through the shared renderer
// with the fixed-width engine, so both runners print the same bytes.

#include "commandstate.h"
#include "document_renderer.h"
#include "documentcontroller.h"
#include "documentfile.h"
#include "documentparse.h"
#include "fake_text_engine.h"
#include "gtest_lite.h"
#include "jsondocument.h"
#include "jsontree.h"

#include <cstddef>
#include <string>

namespace {

const char kJson[] = "{\"a\":{\"b\":[1,2]},\"c\":true}";
const char kJsonPath[] = "json-view-test.json";
const char kMarkdownPath[] = "json-view-test.md";

// The fold marks the page draws: one per container that holds children, the
// gutter affordance the reader presses.
std::size_t FoldMarks(const platform::DocumentRenderer& renderer) {
    std::size_t marks = 0;
    for (const auto& block : renderer.blocks()) {
        if (block.jsonToggle) ++marks;
    }
    return marks;
}

// The tree rows the page draws. A source-view page draws none of them: its
// one block is the buffer's bytes, so a count of zero is the proof that the
// tree is not on screen.
std::size_t TreeRows(const platform::DocumentRenderer& renderer) {
    std::size_t rows = 0;
    for (const auto& block : renderer.blocks()) {
        if (block.kind == BlockKind::JsonRow) ++rows;
    }
    return rows;
}

// The document the shells parse after a load, from the buffer the controller
// holds: the same one ParseDocument runs for a .json on both ports.
void ParseLoaded(DocumentController& controller, Document* doc) {
    *doc = Document{};
    ParseDocument(controller.buffer().Text(), std::string(kJsonPath),
                  controller.tableFilters(), controller.jsonView(), *doc,
                  controller.fileFormat().tableDelimiter);
}

struct Measured {
    platform::DocumentRenderer renderer;
    fake::FakeTextEngine engine;
    const std::string& source;

    explicit Measured(const std::string& text) : source(text) {
        renderer.SetTextEngine(&engine);
        renderer.SetTheme(BaseMetrics(), BasePalette());
        renderer.SetSourceText(&source);
    }

    // The document page, measured the way both shells measure it.
    void MeasureTree(const Document& doc) {
        renderer.SetEditing(false);
        renderer.Measure(doc, 800.0f);
    }

    // The source page: the buffer's bytes as one monospace block.
    void MeasureSource() { renderer.MeasureSourceView(source, 800.0f); }
};

}  // namespace

// A .json opened for reading is the tree: every node is a JsonRow, each
// container that holds children carries a fold mark, and the shell's view flag
// stays off. This is the state the regression lost.
TEST(JsonView, ReadModeIsTheTreeWithItsFoldMarks) {
    DocumentController controller;
    controller.LoadFile(kJson, kJsonPath);
    EXPECT_FALSE(controller.IsEditing());
    EXPECT_TRUE(controller.InJsonDocument());
    EXPECT_FALSE(controller.SourceViewForMode(false));

    Document doc;
    ParseLoaded(controller, &doc);
    ASSERT_TRUE(doc.nodes.size() > 0);
    for (const Node& node : doc.nodes) {
        EXPECT_TRUE(node.block == BlockKind::JsonRow);
    }

    Measured page(controller.buffer().Text());
    page.MeasureTree(doc);
    EXPECT_EQ(TreeRows(page.renderer), doc.nodes.size());
    // The root, /a and /a/b hold children; the two numbers and /c do not.
    EXPECT_EQ(FoldMarks(page.renderer), static_cast<std::size_t>(3));
}

// The same document with edit mode on is the source view: the shell's flag
// turns on, and the page that flag draws holds the buffer's bytes with no tree
// row and no fold mark to press.
TEST(JsonView, EditModeIsTheSourceViewAndDrawsNoFoldMarks) {
    DocumentController controller;
    controller.LoadFile(kJson, kJsonPath);
    controller.SetEditing(true);
    EXPECT_TRUE(controller.IsEditing());
    // The flag a shell must hold once the mode is on, whatever it held
    // before: entering edit mode is entering the bytes.
    EXPECT_TRUE(controller.SourceViewForMode(false));
    EXPECT_TRUE(controller.SourceViewForMode(true));

    Document doc;
    ParseLoaded(controller, &doc);

    Measured page(controller.buffer().Text());
    page.MeasureSource();
    EXPECT_EQ(TreeRows(page.renderer), static_cast<std::size_t>(0));
    EXPECT_EQ(FoldMarks(page.renderer), static_cast<std::size_t>(0));
}

// Leaving edit mode returns the tree. The shell takes the flag from the
// controller again, as both shells do on a mode change, and the flag the
// controller answers is the reading one.
TEST(JsonView, LeavingEditModeReturnsTheTree) {
    DocumentController controller;
    controller.LoadFile(kJson, kJsonPath);

    bool source = controller.SourceViewForMode(false);
    EXPECT_FALSE(source);
    controller.SetEditing(true);
    source = controller.SourceViewForMode(source);
    EXPECT_TRUE(source);
    controller.SetEditing(false);
    source = controller.SourceViewForMode(source);
    EXPECT_FALSE(source);

    Document doc;
    ParseLoaded(controller, &doc);
    Measured page(controller.buffer().Text());
    page.MeasureTree(doc);
    EXPECT_EQ(TreeRows(page.renderer), doc.nodes.size());
    EXPECT_EQ(FoldMarks(page.renderer), static_cast<std::size_t>(3));
}

// A .json opened while a shell still holds the source view from an earlier
// markdown document opens as its tree, because the load asks the same rule.
TEST(JsonView, AJsonOpenedOverASourceViewStartsAtTheTree) {
    DocumentController controller;
    controller.LoadFile("# Title\n\nText.\n", kMarkdownPath);
    controller.SetEditing(false);
    EXPECT_FALSE(controller.EditsInSourceView());
    // The reader turned Source View on and left it on; the next document is
    // still opened the way the owner says a .json opens.
    bool source = true;
    controller.LoadFile(kJson, kJsonPath);
    source = controller.SourceViewForMode(source);
    EXPECT_FALSE(source);
}

// A press on a fold mark is a view act. With edit mode on the page is the
// source view, which draws no mark and answers no hit, and the shell's own
// gate keeps the press away from the tree before it is even asked.
TEST(JsonView, AFoldPressInEditModeChangesNothing) {
    DocumentController controller;
    controller.LoadFile(kJson, kJsonPath);
    controller.SetEditing(true);

    Measured page(controller.buffer().Text());
    page.MeasureSource();
    // No mark is drawn, so no point on the page resolves to one.
    std::string hit;
    for (float y = 0.0f; y < 400.0f; y += 4.0f) {
        EXPECT_FALSE(page.renderer.JsonToggleAt(20.0f, y, &hit));
    }
    EXPECT_TRUE(hit.empty());

    // The shell asks this before JsonToggleAt, and while the source is the
    // page it answers no.
    EXPECT_FALSE(commands::DocumentHitTargetsLive(false,
                                                 /*sourceView=*/true));
    // Nothing about the mode reaches the fold state: the node is still
    // open, so a press the tree did answer would have folded it.
    EXPECT_FALSE(controller.jsonView().Collapsed("/a"));
}
