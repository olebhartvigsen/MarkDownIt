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

#include <cstddef>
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
    // A key is a rename token: the caret inside its quotes names it, and the
    // planned edit is the same token replacement a scalar gets (slice 6).
    ASSERT_TRUE(jsonedit::ValueTokenAt(text, At(text, "\"a\"") + 1, &token));
    EXPECT_TRUE(token.kind == json::TokenKind::Key);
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

// ---------------------------------------------------------------------------
// Slice 6: members, elements and keys. Every case states the bytes the splice
// produces, and the "every planned splice" case re-scans what each operation
// writes, so a plan that would stop the document parsing cannot pass.
// ---------------------------------------------------------------------------

TEST(JsonEdit, ContainerAtFindsTheInnermostContainerHoldingTheCaret) {
    const std::string text =
        "```json\n"
        "{\n"
        "  \"a\": 1,\n"
        "  \"o\": {\n"
        "    \"xs\": [\n"
        "      1,\n"
        "      2\n"
        "    ]\n"
        "  }\n"
        "}\n"
        "```\n";
    jsonedit::Container container;
    // A root member's value: the root object, which holds two members.
    ASSERT_TRUE(jsonedit::ContainerAt(text, At(text, "1,"), &container));
    EXPECT_TRUE(container.isObject);
    EXPECT_EQ(container.depth, 0);
    EXPECT_EQ(container.children.size(), 2u);
    EXPECT_EQ(container.open, At(text, "{\n"));
    // The array inside the nested object is the innermost container there,
    // because the walk parses children before their parent.
    ASSERT_TRUE(jsonedit::ContainerAt(text, At(text, "      2\n"), &container));
    EXPECT_FALSE(container.isObject);
    EXPECT_EQ(container.depth, 2);
    EXPECT_EQ(container.children.size(), 2u);
    // The fence is outside every container.
    EXPECT_FALSE(jsonedit::ContainerAt(text, 0, &container));
}

TEST(JsonEdit, AddMemberAppendsAfterTheLastMemberWithTheCaretInTheKey) {
    const std::string text = "```json\n{\n  \"a\": 1\n}\n```\n";
    jsonedit::Splice splice;
    ASSERT_TRUE(jsonedit::AddMember(text, At(text, "\"a\""), &splice));
    // One splice, nothing removed: a comma, a line, and a null member whose
    // key is empty so the reader types the name in one run.
    EXPECT_EQ(splice.length, 0u);
    const std::string added = Apply(text, splice);
    EXPECT_EQ(added, std::string("```json\n{\n  \"a\": 1,\n  \"\": null\n}\n```\n"));
    // The caret is between the new key's quotes: one keystroke names it.
    EXPECT_EQ(added[splice.caret], '"');
    jsonedit::Splice typed;
    ASSERT_TRUE(jsonedit::Insert(added, splice.caret, "n", &typed));
    EXPECT_EQ(Apply(added, typed),
              std::string("```json\n{\n  \"a\": 1,\n  \"n\": null\n}\n```\n"));
}

TEST(JsonEdit, AddMemberTurnsAnEmptyObjectIntoTwoLines) {
    const std::string text = "```json\n{}\n```\n";
    jsonedit::Splice splice;
    const std::uint32_t inside = At(text, "{}") + 1;
    ASSERT_TRUE(jsonedit::AddMember(text, inside, &splice));
    // The empty container is replaced as a whole, so the object keeps the one
    // value per line shape the scanner needs.
    const std::string added = Apply(text, splice);
    EXPECT_EQ(added, std::string("```json\n{\n  \"\": null\n}\n```\n"));
    EXPECT_EQ(added[splice.caret], '"');
}

TEST(JsonEdit, AddElementAppendsToTheLastElementAndPutsTheCaretOnTheValue) {
    const std::string text = "```json\n[\n  1,\n  2\n]\n```\n";
    jsonedit::Splice splice;
    ASSERT_TRUE(jsonedit::AddElement(text, At(text, "2\n"), &splice));
    const std::string added = Apply(text, splice);
    EXPECT_EQ(added, std::string("```json\n[\n  1,\n  2,\n  null\n]\n```\n"));
    // The caret is on the new value's first byte, so one digit or keyword
    // names it.
    EXPECT_EQ(added.substr(splice.caret, 4), std::string("null"));
    jsonedit::Splice typed;
    ASSERT_TRUE(jsonedit::Insert(added, splice.caret, "7", &typed));
    EXPECT_EQ(Apply(added, typed),
              std::string("```json\n[\n  1,\n  2,\n  7\n]\n```\n"));
}

TEST(JsonEdit, AddingRefusesTheOtherContainerKind) {
    const std::string object = "```json\n{\n  \"a\": 1\n}\n```\n";
    const std::string array = "```json\n[\n  1\n]\n```\n";
    jsonedit::Splice splice;
    EXPECT_FALSE(jsonedit::AddElement(object, At(object, "\"a\""), &splice));
    EXPECT_FALSE(jsonedit::AddMember(array, At(array, "1\n"), &splice));
    // An empty container is still the kind it is: `[]` takes elements only.
    const std::string emptyArray = "```json\n[]\n```\n";
    EXPECT_FALSE(jsonedit::AddMember(emptyArray, At(emptyArray, "[]") + 1,
                                     &splice));
    EXPECT_TRUE(jsonedit::AddElement(emptyArray, At(emptyArray, "[]") + 1,
                                     &splice));
}

TEST(JsonEdit, RemoveMemberTakesTheCommaThatKeepsTheListValid) {
    const std::string three =
        "```json\n{\n  \"a\": 1,\n  \"b\": 2,\n  \"c\": 3\n}\n```\n";
    jsonedit::Splice splice;
    // The first of three: its line and the comma after it go.
    ASSERT_TRUE(jsonedit::RemoveMember(three, At(three, "\"a\""), &splice));
    EXPECT_EQ(Apply(three, splice),
              std::string("```json\n{\n  \"b\": 2,\n  \"c\": 3\n}\n```\n"));
    // The last of three: the comma before it goes with it.
    ASSERT_TRUE(jsonedit::RemoveMember(three, At(three, "\"c\""), &splice));
    EXPECT_EQ(Apply(three, splice),
              std::string("```json\n{\n  \"a\": 1,\n  \"b\": 2\n}\n```\n"));
    // The first of two: what is left is the last member, so no comma remains.
    const std::string two = "```json\n{\n  \"a\": 1,\n  \"b\": 2\n}\n```\n";
    ASSERT_TRUE(jsonedit::RemoveMember(two, At(two, "\"a\""), &splice));
    EXPECT_EQ(Apply(two, splice),
              std::string("```json\n{\n  \"b\": 2\n}\n```\n"));
}

TEST(JsonEdit, TheOnlyChildLeavesAnEmptyContainerOnOneLine) {
    const std::string object = "```json\n{\n  \"a\": 1\n}\n```\n";
    const std::string array = "```json\n[\n  1\n]\n```\n";
    jsonedit::Splice splice;
    ASSERT_TRUE(jsonedit::RemoveMember(object, At(object, "\"a\""), &splice));
    EXPECT_EQ(Apply(object, splice), std::string("```json\n{}\n```\n"));
    ASSERT_TRUE(jsonedit::RemoveElement(array, At(array, "1"), &splice));
    EXPECT_EQ(Apply(array, splice), std::string("```json\n[]\n```\n"));
}

TEST(JsonEdit, RemoveElementShapesMatchRemoveMember) {
    const std::string array = "```json\n[\n  \"x\",\n  \"y\",\n  \"z\"\n]\n```\n";
    jsonedit::Splice splice;
    ASSERT_TRUE(jsonedit::RemoveElement(array, At(array, "\"y\""), &splice));
    EXPECT_EQ(Apply(array, splice),
              std::string("```json\n[\n  \"x\",\n  \"z\"\n]\n```\n"));
    ASSERT_TRUE(jsonedit::RemoveElement(array, At(array, "\"z\""), &splice));
    EXPECT_EQ(Apply(array, splice),
              std::string("```json\n[\n  \"x\",\n  \"y\"\n]\n```\n"));
    // A caret on the container's own bracket names no element.
    EXPECT_FALSE(jsonedit::RemoveElement(array, At(array, "[") , &splice));
}

TEST(JsonEdit, EveryPlannedSpliceReparsesAndScans) {
    // Each structural operation writes bytes that must both parse as JSON and
    // keep the one-value-per-line shape the tree draws, so the page can never
    // fall back to the raw fence after a command.
    struct Case {
        const char* label;
        std::string text;
        std::uint32_t at;
        bool member;
        bool add;
        std::size_t rows;
        const char* lastPath;
    };
    const std::string object = "```json\n{\n  \"a\": 1\n}\n```\n";
    const std::string two = "```json\n{\n  \"a\": 1,\n  \"b\": 2\n}\n```\n";
    const std::string nested =
        "```json\n{\n  \"o\": {\n    \"k\": 1\n  }\n}\n```\n";
    const std::string array = "```json\n[\n  1,\n  2\n]\n```\n";
    const std::string emptyObject = "```json\n{}\n```\n";
    const Case cases[] = {
        {"add member", object, At(object, "\"a\""), true, true, 3, "/"},
        {"add member, empty object", emptyObject,
         At(emptyObject, "{}") + 1, true, true, 2, "/"},
        {"add member, nested object", nested, At(nested, "\"k\""), true, true,
         4, "/o/"},
        {"add element", array, At(array, "2\n"), false, true, 4, "[2]"},
        {"remove member, last", two, At(two, "\"b\""), true, false, 2, "/a"},
        {"remove member, only", object, At(object, "\"a\""), true, false, 1,
         ""},
        {"remove element, first", array, At(array, "1,"), false, false, 2,
         "[0]"},
    };
    for (const Case& item : cases) {
        jsonedit::Splice splice;
        const bool planned =
            item.member ? (item.add ? jsonedit::AddMember(item.text, item.at, &splice)
                                    : jsonedit::RemoveMember(item.text, item.at, &splice))
                        : (item.add ? jsonedit::AddElement(item.text, item.at, &splice)
                                    : jsonedit::RemoveElement(item.text, item.at, &splice));
        ASSERT_TRUE(planned);
        const std::string edited = Apply(item.text, splice);
        std::string error;
        EXPECT_TRUE(jsonedit::Validate(edited, &error));
        const jsontree::Tree tree = jsontree::Scan(edited);
        EXPECT_TRUE(tree.ok);
        EXPECT_EQ(tree.rows.size(), item.rows);
        if (!tree.rows.empty()) {
            EXPECT_EQ(tree.rows.back().path, std::string(item.lastPath));
        }
    }
}

TEST(JsonEdit, ACRLFFileKeepsItsOwnLineEnding) {
    const std::string text =
        "```json\r\n{\r\n  \"a\": 1,\r\n  \"b\": 2\r\n}\r\n```\r\n";
    jsonedit::Splice splice;
    ASSERT_TRUE(jsonedit::RemoveMember(text, At(text, "\"b\""), &splice));
    EXPECT_EQ(Apply(text, splice),
              std::string("```json\r\n{\r\n  \"a\": 1\r\n}\r\n```\r\n"));
    const std::string one = "```json\r\n{\r\n  \"a\": 1\r\n}\r\n```\r\n";
    ASSERT_TRUE(jsonedit::AddMember(one, At(one, "\"a\""), &splice));
    EXPECT_EQ(Apply(one, splice),
              std::string(
                  "```json\r\n{\r\n  \"a\": 1,\r\n  \"\": null\r\n}\r\n```\r\n"));
}

TEST(JsonEdit, MemberKeyFindsTheKeyOfTheMemberTheCaretIsIn) {
    const std::string text =
        "```json\n{\n  \"a\": 1,\n  \"b\": \"x\"\n}\n```\n";
    json::Token key;
    // A caret in the value names the key of that member.
    ASSERT_TRUE(jsonedit::MemberKey(text, At(text, "1,"), &key));
    EXPECT_TRUE(key.kind == json::TokenKind::Key);
    EXPECT_EQ(key.offset, At(text, "\"a\""));
    ASSERT_TRUE(jsonedit::MemberKey(text, At(text, "\"x\""), &key));
    EXPECT_EQ(key.offset, At(text, "\"b\""));
    // An array's element has no key, and neither does the object's bracket.
    const std::string array = "```json\n[\n  1\n]\n```\n";
    EXPECT_FALSE(jsonedit::MemberKey(array, At(array, "1"), &key));
    EXPECT_FALSE(jsonedit::MemberKey(text, At(text, "{\n"), &key));
}

TEST(JsonEdit, TheControllerAddsAMemberInOneUndoStepWithTheSavedBytes) {
    DocumentController controller;
    controller.LoadFile("{\"a\": 1}", "sample.json");
    controller.SetEditing(true);
    controller.document() = Document{};
    ASSERT_TRUE(ParseDocument(controller.buffer().Text(), "sample.json",
                              csvfilter::State{}, jsontree::ViewState{},
                              controller.document(), 0));
    const std::uint32_t caret = At(controller.buffer().Text(), "\"a\"");
    controller.selection().Collapse(CaretPos{caret});
    ASSERT_TRUE(controller.AddJsonMember());
    EXPECT_EQ(controller.buffer().Text(),
              std::string("```json\n{\n  \"a\": 1,\n  \"\": null\n}\n```\n"));
    // The caret is in the new key's text, and the saved bytes are the pretty
    // body with the fence off.
    const std::string keyCaret =
        controller.buffer().Text().substr(controller.selection().active.offset,
                                          6);
    EXPECT_EQ(keyCaret, std::string("\": nul"));
    EXPECT_EQ(controller.BytesForSaving(),
              std::string("{\n  \"a\": 1,\n  \"\": null\n}\n"));
    EXPECT_TRUE(controller.undo().CanUndo());

    UndoEntry entry{};
    ASSERT_TRUE(controller.editor().Undo(&entry));
    EXPECT_EQ(controller.buffer().Text(),
              std::string("```json\n{\n  \"a\": 1\n}\n```\n"));
    // One operation, one entry.
    EXPECT_FALSE(controller.undo().CanUndo());
}

TEST(JsonEdit, TheControllerRemovesAMemberAndPrunesItsFold) {
    DocumentController controller;
    controller.LoadFile("{\"a\": {\"k\": 1}, \"b\": 2}", "sample.json");
    controller.SetEditing(true);
    // Fold the member that is about to go.
    controller.SetJsonNodeCollapsed("/a", true);
    EXPECT_TRUE(controller.jsonView().Collapsed("/a"));
    const std::uint32_t caret = At(controller.buffer().Text(), "\"a\"");
    controller.selection().Collapse(CaretPos{caret});
    ASSERT_TRUE(controller.RemoveJsonMember());
    EXPECT_EQ(controller.buffer().Text(),
              std::string("```json\n{\n  \"b\": 2\n}\n```\n"));
    // The path is gone from the tree, so it is gone from the fold set.
    EXPECT_FALSE(controller.jsonView().Collapsed("/a"));
    EXPECT_EQ(controller.BytesForSaving(), std::string("{\n  \"b\": 2\n}\n"));
}

TEST(JsonEdit, AFoldSurvivesAScalarEditAndARenameDropsTheOldPath) {
    DocumentController controller;
    controller.LoadFile("{\"a\": 1, \"b\": {\"k\": 2}}", "sample.json");
    controller.SetEditing(true);
    controller.SetJsonNodeCollapsed("/a", true);
    controller.SetJsonNodeCollapsed("/b", true);

    // A scalar edit keeps every fold: the paths still name the same values.
    controller.selection().Collapse(
        CaretPos{At(controller.buffer().Text(), "1,")});
    ASSERT_TRUE(controller.InsertJsonValueText("7"));
    EXPECT_TRUE(controller.jsonView().Collapsed("/a"));
    EXPECT_TRUE(controller.jsonView().Collapsed("/b"));

    // A rename changes the path: the old one dies and the new one starts
    // open, which is what the prune rule gives. The untouched fold stays.
    controller.selection().Collapse(
        CaretPos{At(controller.buffer().Text(), "7")});
    ASSERT_TRUE(controller.BeginJsonRename());
    // The key is emptied in one splice, with the caret between its quotes,
    // so the new name is typed in one run.
    EXPECT_TRUE(controller.buffer().Text().find("\"\": 7") != std::string::npos);
    EXPECT_EQ(controller.buffer().Text()[controller.selection().active.offset],
              '"');
    ASSERT_TRUE(controller.InsertJsonValueText("x"));
    EXPECT_TRUE(controller.buffer().Text().find("\"x\": 7") !=
                std::string::npos);
    EXPECT_FALSE(controller.jsonView().Collapsed("/a"));
    EXPECT_FALSE(controller.jsonView().Collapsed("/x"));
    EXPECT_TRUE(controller.jsonView().Collapsed("/b"));
}

TEST(JsonEdit, TheControllerRefusesTheWrongContainerAndReadMode) {
    DocumentController controller;
    controller.LoadFile("{\"a\": 1}", "sample.json");
    const std::uint32_t caret = At(controller.buffer().Text(), "\"a\"");
    controller.selection().Collapse(CaretPos{caret});
    // Read mode is a no-op for every structural body.
    EXPECT_FALSE(controller.AddJsonMember());
    EXPECT_FALSE(controller.RemoveJsonMember());
    EXPECT_FALSE(controller.AddJsonElement());
    EXPECT_FALSE(controller.RemoveJsonElement());
    EXPECT_FALSE(controller.BeginJsonRename());

    controller.SetEditing(true);
    // An object takes a member and refuses an element.
    EXPECT_TRUE(controller.AddJsonMember());
    EXPECT_FALSE(controller.AddJsonElement());
}

// ---------------------------------------------------------------------------
// Owner requirements: a rename is a first class edit, and a real file with
// bare keys opens as a tree.
// ---------------------------------------------------------------------------

TEST(JsonEdit, TheControllerRenamesAKeyWithOneUndoEntryAndASavedFile) {
    DocumentController controller;
    controller.LoadFile("{\"a\": 1, \"b\": 2}", "sample.json");
    controller.SetEditing(true);
    // A caret inside the key's text, one typed character, one undo entry.
    const std::uint32_t caret = At(controller.buffer().Text(), "\"a\"") + 1;
    controller.selection().Collapse(CaretPos{caret});
    ASSERT_TRUE(controller.InsertJsonValueText("c"));
    EXPECT_EQ(controller.buffer().Text(),
              std::string("```json\n{\n  \"ca\": 1,\n  \"b\": 2\n}\n```\n"));
    EXPECT_EQ(controller.BytesForSaving(),
              std::string("{\n  \"ca\": 1,\n  \"b\": 2\n}\n"));

    UndoEntry entry{};
    ASSERT_TRUE(controller.editor().Undo(&entry));
    EXPECT_EQ(controller.buffer().Text(),
              std::string("```json\n{\n  \"a\": 1,\n  \"b\": 2\n}\n```\n"));
    EXPECT_FALSE(controller.undo().CanUndo());
}

TEST(JsonEdit, ABackspaceInAKeyIsOneCharacterAndOneUndoEntry) {
    DocumentController controller;
    controller.LoadFile("{\"ab\": 1}", "sample.json");
    controller.SetEditing(true);
    const std::uint32_t caret = At(controller.buffer().Text(), "\"ab\"") + 3;
    controller.selection().Collapse(CaretPos{caret});
    ASSERT_TRUE(controller.DeleteJsonValueText(false));
    EXPECT_EQ(controller.buffer().Text(),
              std::string("```json\n{\n  \"a\": 1\n}\n```\n"));
    EXPECT_EQ(controller.BytesForSaving(), std::string("{\n  \"a\": 1\n}\n"));
    UndoEntry entry{};
    ASSERT_TRUE(controller.editor().Undo(&entry));
    EXPECT_EQ(controller.buffer().Text(),
              std::string("```json\n{\n  \"ab\": 1\n}\n```\n"));
    EXPECT_FALSE(controller.undo().CanUndo());
}

TEST(JsonEdit, ARenameThatWouldDuplicateASiblingKeyIsRefused) {
    // `{"a": 1, "": 2}`: the empty key typed as `a` would make two members
    // share a name, so the keystroke never reaches the buffer.
    const std::string text = "```json\n{\n  \"a\": 1,\n  \"\": 2\n}\n```\n";
    const std::uint32_t caret = At(text, "\"\": 2") + 1;
    jsonedit::Splice splice;
    EXPECT_FALSE(jsonedit::Insert(text, caret, "a", &splice));
    // A name no sibling has still goes in.
    ASSERT_TRUE(jsonedit::Insert(text, caret, "c", &splice));
    EXPECT_EQ(Apply(text, splice),
              std::string("```json\n{\n  \"a\": 1,\n  \"c\": 2\n}\n```\n"));

    // The controller refuses the same edit and records nothing.
    DocumentController controller;
    controller.LoadFile("{\"a\": 1, \"\": 2}", "sample.json");
    controller.SetEditing(true);
    controller.selection().Collapse(
        CaretPos{At(controller.buffer().Text(), "\"\": 2") + 1});
    EXPECT_FALSE(controller.InsertJsonValueText("a"));
    EXPECT_FALSE(controller.undo().CanUndo());
}

TEST(JsonEdit, AKeyEditThatWouldBreakTheDocumentIsRefused) {
    // The re-parse guard is what makes a key edit safe: a body that does not
    // parse stays exactly as it was, so no keystroke can leave an
    // unterminated string or a dangling token behind.
    const std::string broken = "```json\n{\n  \"a\": 1\n} trailing\n```\n";
    const std::uint32_t caret = At(broken, "\"a\"") + 1;
    jsonedit::Splice splice;
    EXPECT_FALSE(jsonedit::Insert(broken, caret, "b", &splice));
    EXPECT_FALSE(jsonedit::DeleteBefore(broken, caret + 1, &splice));
    std::string error;
    EXPECT_FALSE(jsonedit::Validate(broken, &error));
    EXPECT_NE(error.find("line"), std::string::npos);
}

TEST(JsonEdit, ABareKeyFileOpensAsATreeAndSavesWithQuotedKeys) {
    const std::string file =
        "[\n\t{\n\t\tcolor: \"red\",\n\t\tvalue: \"#f00\"\n\t},\n"
        "\t{\n\t\tcolor: \"green\",\n\t\tvalue: \"#0f0\"\n\t},\n"
        "\t{\n\t\tcolor: \"blue\",\n\t\tvalue: \"#00f\"\n\t},\n"
        "\t{\n\t\tcolor: \"black\",\n\t\tvalue: \"#000\"\n\t},\n"
        "\t{\n\t\tcolor: \"white\",\n\t\tvalue: \"#fff\"\n\t},\n"
        "\t{\n\t\tcolor: \"grey\",\n\t\tvalue: \"#888\"\n\t},\n"
        "\t{\n\t\tcolor: \"yellow\",\n\t\tvalue: \"#ff0\"\n\t}\n]\n";
    DocumentController controller;
    controller.LoadFile(file, "sample3.json");
    ASSERT_TRUE(controller.InJsonDocument());
    // The buffer holds the one canonical spelling: quoted keys.
    EXPECT_NE(controller.buffer().Text().find("\"color\": \"red\""),
              std::string::npos);

    // The document is a tree, not the raw fence: one row per value, seven
    // elements at the root.
    controller.document() = Document{};
    ASSERT_TRUE(ParseDocument(controller.buffer().Text(), "sample3.json",
                              csvfilter::State{}, controller.jsonView(),
                              controller.document(), 0));
    std::size_t rows = 0;
    bool sawKeySpan = false;
    for (const Node& node : controller.document().nodes) {
        if (node.block != BlockKind::JsonRow) continue;
        ++rows;
        for (const JsonSpan& span : node.jsonSpans) {
            if (span.ink == JsonInk::Key && span.text == "\"color\"") {
                sawKeySpan = true;
            }
        }
    }
    EXPECT_TRUE(rows >= 22u);
    EXPECT_TRUE(sawKeySpan);
    // A save writes valid JSON with quoted keys, never the bare form.
    const std::string saved = controller.BytesForSaving();
    EXPECT_NE(saved.find("{\"color\":\"red\""), std::string::npos);
    EXPECT_EQ(saved.find("color:"), std::string::npos);
}
