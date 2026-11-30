// The source view as an editable document, on the shared model (decision D6,
// plan .hermes/plans/completed/2026-11-29_170614-editable-csv-and-json.md).
//
// The owner's answer was that the source view must be editable on both
// platforms, on one shared editing model, with one implementation and both
// shells. So the question "what does this keystroke do in this view" is not a
// shell's: DocumentController::RouteForTextInput answers it, and the two
// bodies that the source view needs (a plain byte insert and a plain byte
// delete) live in the controller as well. These cases run on both runners,
// which is what "both shells, one implementation" means in a test.

#include "documentcontroller.h"
#include "documentparse.h"
#include "gtest_lite.h"

#include <string>

namespace {

// A controller on a file of the given kind, in edit mode, with the caret at
// `caret` and the document parsed, so the commands that read it behave as they
// do in a window.
void LoadAt(DocumentController* controller, const std::string& bytes,
            const std::string& name, uint32_t caret) {
    controller->LoadFile(bytes, name);
    controller->SetEditing(true);
    controller->document() = Document{};
    ParseDocument(controller->buffer().Text(), name, csvfilter::State{},
                  jsontree::ViewState{}, controller->document(), 0);
    controller->selection().Collapse(CaretPos{caret});
}

}  // namespace

TEST(SourceViewTyping, TheRouteIsOneAnswerForEveryDocumentKindAndView) {
    DocumentController markdown;
    markdown.LoadFile("# a\n", "notes.md");
    EXPECT_TRUE(markdown.RouteForTextInput(false) ==
                DocumentController::TextRoute::kMarkdown);
    EXPECT_TRUE(markdown.RouteForTextInput(true) ==
                DocumentController::TextRoute::kSource);

    DocumentController table;
    table.LoadFile("a,b\n1,2\n", "sample.csv");
    EXPECT_TRUE(table.RouteForTextInput(false) ==
                DocumentController::TextRoute::kCell);
    // The source view of a table is bytes, not fields: that is the escape
    // hatch a damaged record is repaired in.
    EXPECT_TRUE(table.RouteForTextInput(true) ==
                DocumentController::TextRoute::kSource);

    DocumentController json;
    json.LoadFile("{\n  \"a\": 1\n}\n", "sample.json");
    // The rendered tree is a view (owner decision, 2026-11-30): it has no
    // text body at all, and the source view is where a .json is edited.
    EXPECT_TRUE(json.RouteForTextInput(false) ==
                DocumentController::TextRoute::kNone);
    EXPECT_TRUE(json.RouteForTextInput(true) ==
                DocumentController::TextRoute::kSource);
}

TEST(SourceViewTyping, TheSourceViewInsertsTheBytesAsTyped) {
    // A CSV record: the byte goes in where the caret is, with no quoting and
    // no field rewrite, which is the whole point of the view for a repair.
    DocumentController table;
    LoadAt(&table, "a,b\n1,2\n", "sample.csv", 8);
    ASSERT_TRUE(table.InsertSourceText(","));
    EXPECT_EQ(table.buffer().Text(), std::string("a,b\n1,2\n,"));
    EXPECT_EQ(table.selection().active.offset, 9u);
    // One step, and the dirty state a save asks about.
    EXPECT_TRUE(table.undo().CanUndo());
    UndoEntry entry{};
    ASSERT_TRUE(table.editor().Undo(&entry));
    EXPECT_EQ(table.buffer().Text(), std::string("a,b\n1,2\n"));

    // A JSON body: a brace typed at the end is a byte, not a token edit, so
    // the body is allowed to stop parsing. The view falls back to the fence
    // and the save gate refuses it, which is the honest state for a half
    // written file.
    DocumentController json;
    json.LoadFile("{\n  \"a\": 1\n}\n", "sample.json");
    json.SetEditing(true);
    // A .json buffer carries the pretty body inside its fence, so the caret
    // goes just past the root object's closing brace by search, not by a
    // written down offset.
    const std::string before = json.buffer().Text();
    const std::size_t close = before.rfind("}\n");
    ASSERT_TRUE(close != std::string::npos);
    json.selection().Collapse(CaretPos{static_cast<uint32_t>(close + 2)});
    ASSERT_TRUE(json.InsertSourceText("{"));
    std::string expectedBytes = before;
    expectedBytes.insert(close + 2, "{");
    EXPECT_EQ(json.buffer().Text(), expectedBytes);
    std::string reason;
    EXPECT_FALSE(json.CanSave(&reason));

    // Markdown: the controller never escapes. `*` is a metacharacter in the
    // rendered view, where the shell escapes it, and a byte here, where the
    // reader sees the file.
    DocumentController markdown;
    LoadAt(&markdown, "plain\n", "notes.md", 0);
    ASSERT_TRUE(markdown.InsertSourceText("*"));
    EXPECT_EQ(markdown.buffer().Text(), std::string("*plain\n"));
}

TEST(SourceViewTyping, TheSourceViewDeletesOneByteEachWay) {
    DocumentController controller;
    LoadAt(&controller, "abcdef\n", "notes.md", 3);
    ASSERT_TRUE(controller.DeleteSourceText(false));
    EXPECT_EQ(controller.buffer().Text(), std::string("abdef\n"));
    EXPECT_EQ(controller.selection().active.offset, 2u);
    ASSERT_TRUE(controller.DeleteSourceText(true));
    EXPECT_EQ(controller.buffer().Text(), std::string("abef\n"));
    EXPECT_EQ(controller.selection().active.offset, 2u);

    // At the start and at the end there is nothing to take, and a refused
    // delete is not a change.
    controller.selection().Collapse(CaretPos{0});
    EXPECT_FALSE(controller.DeleteSourceText(false));
    controller.selection().Collapse(CaretPos{5});
    EXPECT_FALSE(controller.DeleteSourceText(true));
    EXPECT_EQ(controller.buffer().Text(), std::string("abef\n"));

    // A selection goes as one delete, as it does in any editor.
    controller.selection().Collapse(CaretPos{0});
    controller.selection().active = CaretPos{2};
    ASSERT_TRUE(controller.DeleteSourceText(false));
    EXPECT_EQ(controller.buffer().Text(), std::string("ef\n"));
}

TEST(SourceViewTyping, TheByteBodiesRefuseInReadMode) {
    DocumentController controller;
    controller.LoadFile("a,b\n1,2\n", "sample.csv");
    controller.selection().Collapse(CaretPos{2});
    EXPECT_FALSE(controller.InsertSourceText("x"));
    EXPECT_FALSE(controller.DeleteSourceText(false));
    EXPECT_FALSE(controller.DeleteSourceText(true));
    EXPECT_EQ(controller.buffer().Text(), std::string("a,b\n1,2\n"));
    // An empty keystroke writes nothing even in edit mode.
    controller.SetEditing(true);
    EXPECT_FALSE(controller.InsertSourceText(""));
    EXPECT_EQ(controller.buffer().Text(), std::string("a,b\n1,2\n"));
}
