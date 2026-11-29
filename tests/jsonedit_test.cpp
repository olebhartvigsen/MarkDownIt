// Editing one JSON scalar as text (plan 2026-11-29, slice 2).
//
// The token decisions and the splices are pure text work, so they are tested
// without a buffer or a document. The last cases run the whole chain through
// the shared controller: load, edit, undo, the save refusal, and the bytes a
// save would write.

#include "jsonedit.h"

#include "documentcontroller.h"
#include "documentfile.h"
#include "documentparse.h"
#include "gtest_lite.h"
#include "jsontree.h"

#include <string>

namespace {

// Apply a splice the way the controller does, so an expected answer can be
// written as the resulting file text.
std::string Apply(const std::string& text, const jsonedit::Splice& splice) {
    std::string out = text;
    out.replace(splice.offset, splice.length, splice.text);
    return out;
}

// The buffer offset of a byte sequence, the first occurrence, plus an extra
// step into it.
std::uint32_t At(const std::string& text, const std::string& needle,
                 std::size_t plus = 0) {
    const std::size_t at = text.find(needle);
    return static_cast<std::uint32_t>(at + plus);
}

}  // namespace

TEST(JsonEdit, ValueTokenAtFindsTheScalarTheCaretIsIn) {
    const std::string text =
        "```json\n{\n  \"a\": 1,\n  \"s\": \"hi\",\n  \"b\": true\n}\n```\n";
    json::Token token;

    ASSERT_TRUE(jsonedit::ValueTokenAt(text, At(text, "1,"), &token));
    EXPECT_TRUE(token.kind == json::TokenKind::Number);
    EXPECT_EQ(token.offset, At(text, "1,"));
    EXPECT_EQ(token.length, 1u);

    // Inside the quotes of the string value.
    ASSERT_TRUE(jsonedit::ValueTokenAt(text, At(text, "hi") + 1, &token));
    EXPECT_TRUE(token.kind == json::TokenKind::String);

    // A literal owns its last byte, so a caret there appends to it.
    ASSERT_TRUE(jsonedit::ValueTokenAt(text, At(text, "true") + 4, &token));
    EXPECT_TRUE(token.kind == json::TokenKind::Literal);

    // A caret before the opening quote or after the closing one is outside
    // the text a string can change; the bytes between them are its own.
    EXPECT_FALSE(jsonedit::ValueTokenAt(text, At(text, "hi") - 1, &token));
    EXPECT_FALSE(jsonedit::ValueTokenAt(text, At(text, "hi") + 3, &token));
    // A key belongs to a rename, not to a scalar edit.
    EXPECT_FALSE(jsonedit::ValueTokenAt(text, At(text, "\"a\"") + 1, &token));
    // Punctuation is not a value.
    EXPECT_FALSE(jsonedit::ValueTokenAt(text, At(text, "{\n"), &token));
}

TEST(JsonEdit, EscapeFragmentEscapesOnlyWhatAStringCannotHold) {
    EXPECT_EQ(jsonedit::EscapeFragment("Odense"), std::string("Odense"));
    EXPECT_EQ(jsonedit::EscapeFragment("say \"hi\""),
              std::string("say \\\"hi\\\""));
    EXPECT_EQ(jsonedit::EscapeFragment("a\\b"), std::string("a\\\\b"));
    EXPECT_EQ(jsonedit::EscapeFragment("a\nb"), std::string("a\\nb"));
    EXPECT_EQ(jsonedit::EscapeFragment("\t"), std::string("\\t"));
    // UTF-8 passes through unchanged: it is already the file's encoding.
    EXPECT_EQ(jsonedit::EscapeFragment("\xC3\xA9"), std::string("\xC3\xA9"));
}

TEST(JsonEdit, ATypedByteInAStringIsAPlainInsertionOfItsEscapedForm) {
    const std::string text = "```json\n{\n  \"s\": \"hi\"\n}\n```\n";
    jsonedit::Splice splice;
    const std::uint32_t caret = At(text, "hi") + 1;
    ASSERT_TRUE(jsonedit::Insert(text, caret, "x", &splice));
    EXPECT_EQ(splice.offset, caret);
    EXPECT_EQ(splice.length, 0u);
    EXPECT_EQ(splice.caret, caret + 1);
    EXPECT_EQ(Apply(text, splice),
              std::string("```json\n{\n  \"s\": \"hxi\"\n}\n```\n"));

    // A quote is data inside a string, so it goes in as its escaped form and
    // the body still parses.
    ASSERT_TRUE(jsonedit::Insert(text, caret, "\"", &splice));
    EXPECT_EQ(splice.text, std::string("\\\""));
    const std::string quoted = Apply(text, splice);
    EXPECT_EQ(quoted, std::string("```json\n{\n  \"s\": \"h\\\"i\"\n}\n```\n"));
    std::string error;
    EXPECT_TRUE(jsonedit::Validate(quoted, &error));
}

TEST(JsonEdit, ATypedByteThatBreaksTheTokenIsRefused) {
    const std::string text = "```json\n{\n  \"n\": 12\n}\n```\n";
    jsonedit::Splice splice;
    // 12a is not a number, so the keystroke never reaches the buffer.
    EXPECT_FALSE(jsonedit::Insert(text, At(text, "12") + 2, "a", &splice));
    // Nor can a decimal be started from a value that is not one: 1. is not
    // JSON, the same honest rule the save gate enforces.
    EXPECT_FALSE(jsonedit::Insert(text, At(text, "12") + 2, ".", &splice));
    // A digit keeps it a number.
    ASSERT_TRUE(jsonedit::Insert(text, At(text, "12") + 2, "3", &splice));
    EXPECT_EQ(Apply(text, splice).find("\"n\": 123") != std::string::npos,
              true);
}

TEST(JsonEdit, ANumberIsRetypedFromItsFirstByteInOneSplice) {
    const std::string text = "```json\n{\n  \"a\": 1\n}\n```\n";
    jsonedit::Splice splice;
    // A reader who clicks a value and types means the new value, so the
    // token is replaced rather than joined: one splice, one undo step.
    ASSERT_TRUE(jsonedit::Insert(text, At(text, "1\n"), "2", &splice));
    EXPECT_EQ(splice.offset, At(text, "1\n"));
    EXPECT_EQ(splice.length, 1u);
    EXPECT_EQ(splice.text, std::string("2"));
    EXPECT_EQ(splice.caret, At(text, "1\n") + 1);
    EXPECT_EQ(Apply(text, splice),
              std::string("```json\n{\n  \"a\": 2\n}\n```\n"));
}

TEST(JsonEdit, ALiteralIsChosenByItsFirstLetter) {
    const std::string text =
        "```json\n{\n  \"b\": true,\n  \"n\": null\n}\n```\n";
    jsonedit::Splice splice;
    ASSERT_TRUE(jsonedit::Insert(text, At(text, "true"), "f", &splice));
    EXPECT_EQ(splice.text, std::string("false"));
    EXPECT_EQ(splice.length, 4u);
    EXPECT_EQ(Apply(text, splice),
              std::string("```json\n{\n  \"b\": false,\n  \"n\": null\n}\n```\n"));

    // n names null from true, and t names true from null.
    ASSERT_TRUE(jsonedit::Insert(text, At(text, "true"), "n", &splice));
    EXPECT_EQ(splice.text, std::string("null"));
    ASSERT_TRUE(jsonedit::Insert(text, At(text, "null"), "t", &splice));
    EXPECT_EQ(splice.text, std::string("true"));
    // A whole word at the token's first byte is the new value, and any other
    // byte is refused: there is no intermediate spelling of a literal.
    ASSERT_TRUE(jsonedit::Insert(text, At(text, "null"), "false", &splice));
    EXPECT_EQ(splice.text, std::string("false"));
    EXPECT_EQ(splice.length, 4u);
    EXPECT_FALSE(jsonedit::Insert(text, At(text, "null"), "x", &splice));
}

TEST(JsonEdit, BackspaceInAStringTakesOneCharacterAndAnEscapeIsOne) {
    const std::string text = "```json\n{\n  \"s\": \"a\\nb\"\n}\n```\n";
    jsonedit::Splice splice;
    // The caret after b: one byte goes.
    ASSERT_TRUE(jsonedit::DeleteBefore(text, At(text, "b\"") + 1, &splice));
    EXPECT_EQ(splice.length, 1u);
    EXPECT_EQ(Apply(text, splice),
              std::string("```json\n{\n  \"s\": \"a\\n\"\n}\n```\n"));

    // The caret after the escape: the whole \n goes, not half of it, so the
    // string stays a string.
    ASSERT_TRUE(jsonedit::DeleteBefore(text, At(text, "b\""), &splice));
    EXPECT_EQ(splice.offset, At(text, "b\"") - 2);
    EXPECT_EQ(splice.length, 2u);
    EXPECT_EQ(splice.caret, splice.offset);
    EXPECT_EQ(Apply(text, splice),
              std::string("```json\n{\n  \"s\": \"ab\"\n}\n```\n"));
}

TEST(JsonEdit, DeleteAfterTakesOneCharacterOfAString) {
    const std::string text = "```json\n{\n  \"s\": \"abc\"\n}\n```\n";
    jsonedit::Splice splice;
    ASSERT_TRUE(jsonedit::DeleteAfter(text, At(text, "abc"), &splice));
    EXPECT_EQ(splice.offset, At(text, "abc"));
    EXPECT_EQ(splice.length, 1u);
    EXPECT_EQ(Apply(text, splice),
              std::string("```json\n{\n  \"s\": \"bc\"\n}\n```\n"));
}

TEST(JsonEdit, DeletesStopAtTheTokenEdges) {
    const std::string text = "```json\n{\n  \"s\": \"a\"\n}\n```\n";
    jsonedit::Splice splice;
    // Backspace right after the opening quote would eat the quote, and
    // Delete before the closing one would eat that quote: both refused, so a
    // string is never unquoted by an edit.
    EXPECT_FALSE(jsonedit::DeleteBefore(text, At(text, "a\"") - 1, &splice));
    EXPECT_FALSE(jsonedit::DeleteAfter(text, At(text, "a\"") + 1, &splice));
    // The last character goes, leaving an empty string, still a string.
    ASSERT_TRUE(jsonedit::DeleteBefore(text, At(text, "a\"") + 1, &splice));
    EXPECT_EQ(Apply(text, splice),
              std::string("```json\n{\n  \"s\": \"\"\n}\n```\n"));
}

TEST(JsonEdit, ValidateNamesTheParserErrorWithLineAndColumn) {
    std::string error;
    EXPECT_TRUE(
        jsonedit::Validate("```json\n{\n  \"a\": 1\n}\n```\n", &error));
    EXPECT_TRUE(error.empty());

    // A trailing comma: the parser's own sentence, and the position.
    EXPECT_FALSE(
        jsonedit::Validate("```json\n{\n  \"a\": 1,\n}\n```\n", &error));
    EXPECT_NE(error.find("line"), std::string::npos);
    EXPECT_NE(error.find("column"), std::string::npos);
}

TEST(JsonEdit, ASaveWritesThePrettyBodyOnlyAfterAnEdit) {
    FileFormat format;
    format.isJson = true;
    format.jsonWrapped = true;
    const std::string buffer = "```json\n{\n  \"a\": 1\n}\n```\n";
    // An untouched buffer still round-trips to the file's own compact bytes.
    EXPECT_EQ(EncodeFileText(buffer, format, false), std::string("{\"a\":1}"));
    // After an edit the pretty body IS the document (decision D3).
    EXPECT_EQ(EncodeFileText(buffer, format, true),
              std::string("{\n  \"a\": 1\n}\n"));
}

TEST(JsonEdit, TheControllerEditsOneScalarAndUndoTakesItBack) {
    DocumentController controller;
    controller.LoadFile("{\"a\": 1}", "sample.json");
    ASSERT_TRUE(controller.InJsonDocument());
    // An untouched file saves as it arrived.
    EXPECT_EQ(controller.BytesForSaving(), std::string("{\"a\":1}"));
    controller.SetEditing(true);
    controller.document() = Document{};
    ASSERT_TRUE(ParseDocument(controller.buffer().Text(), "sample.json",
                              csvfilter::State{}, jsontree::ViewState{},
                              controller.document(), 0));

    const std::uint32_t caret = At(controller.buffer().Text(), "1\n");
    controller.selection().Collapse(CaretPos{caret});
    ASSERT_TRUE(controller.InsertJsonValueText("2"));
    EXPECT_EQ(controller.buffer().Text(),
              std::string("```json\n{\n  \"a\": 2\n}\n```\n"));
    EXPECT_EQ(controller.selection().active.offset, caret + 1);
    EXPECT_TRUE(controller.undo().CanUndo());
    // The saved bytes are the pretty body with the fence taken off: the one
    // byte the reader changed, and no compaction of every other line (D3).
    EXPECT_EQ(controller.BytesForSaving(), std::string("{\n  \"a\": 2\n}\n"));

    UndoEntry entry{};
    ASSERT_TRUE(controller.editor().Undo(&entry));
    EXPECT_EQ(controller.buffer().Text(),
              std::string("```json\n{\n  \"a\": 1\n}\n```\n"));
    EXPECT_EQ(controller.selection().active.offset, caret);
    // One edit, one entry: nothing else is left on the stack.
    EXPECT_FALSE(controller.undo().CanUndo());
}

TEST(JsonEdit, TheControllerRefusesASaveOfABodyThatDoesNotParse) {
    DocumentController controller;
    controller.LoadFile("{\"a\": 1,}", "broken.json");
    std::string reason;
    EXPECT_FALSE(controller.CanSave(&reason));
    EXPECT_NE(reason.find("line"), std::string::npos);
    EXPECT_NE(reason.find("column"), std::string::npos);

    // A file of another kind has nothing to refuse.
    DocumentController markdown;
    markdown.LoadFile("# Title\n", "notes.md");
    EXPECT_TRUE(markdown.CanSave(&reason));
    EXPECT_TRUE(reason.empty());
}

TEST(JsonEdit, TheControllerRefusesATypedByteInReadModeAndOutsideAToken) {
    DocumentController controller;
    controller.LoadFile("{\"a\": 1}", "sample.json");
    controller.document() = Document{};
    ASSERT_TRUE(ParseDocument(controller.buffer().Text(), "sample.json",
                              csvfilter::State{}, jsontree::ViewState{},
                              controller.document(), 0));
    const std::uint32_t caret = At(controller.buffer().Text(), "1\n");
    controller.selection().Collapse(CaretPos{caret});
    // Read mode is a no-op, never a mode switch.
    EXPECT_FALSE(controller.InsertJsonValueText("2"));
    EXPECT_EQ(controller.buffer().Text(),
              std::string("```json\n{\n  \"a\": 1\n}\n```\n"));

    controller.SetEditing(true);
    // Punctuation is not a value, so a keystroke there is refused.
    controller.selection().Collapse(
        CaretPos{At(controller.buffer().Text(), "{")});
    EXPECT_FALSE(controller.InsertJsonValueText("x"));
    EXPECT_FALSE(controller.undo().CanUndo());
}
