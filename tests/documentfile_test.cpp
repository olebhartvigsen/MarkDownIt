// Family 6: what a file on disk becomes in the editor and back. Both
// ports decode and encode through DocumentController::LoadFile and
// BytesForSaving, so these tests are the one oracle for the BOM, the
// line ends and the standalone .mmd and .svg fence (the mac side knew
// neither the BOM nor the .mmd fence before this family moved).

#include "documentcontroller.h"
#include "documentfile.h"
#include "gtest_lite.h"

#include <string>

namespace {
const std::string kBom = "\xEF\xBB\xBF";

std::string RoundTrip(const std::string& raw, const std::string& path) {
    DocumentController c;
    c.LoadFile(raw, path);
    return c.BytesForSaving();
}
// A CSV or TSV file keeps its bytes: the table view reads them, and no
// fence is wrapped around them the way a diagram source gets one.
TEST(DocumentFile, ATableFileIsMarkedAndLeftAlone) {
    FileFormat format;
    const std::string raw = "name,price\nOle,12.5\n";
    EXPECT_EQ(DecodeFileText(raw, "data.csv", &format), raw);
    EXPECT_TRUE(format.isTable);
    EXPECT_FALSE(format.isMmd || format.isSvg);

    FileFormat tsv;
    EXPECT_TRUE(DecodeFileText("a\tb\n", "DATA.TSV", &tsv) == "a\tb\n");
    EXPECT_TRUE(tsv.isTable);
    FileFormat tab;
    DecodeFileText("a\tb\n", "x.tab", &tab);
    EXPECT_TRUE(tab.isTable);

    FileFormat md;
    DecodeFileText("# hi\n", "notes.md", &md);
    EXPECT_FALSE(md.isTable);
}

}  // namespace

TEST(DocumentFile, BomIsStrippedOnLoadAndPutBackOnSave) {
    DocumentController c;
    c.LoadFile(kBom + "# Title\n", "a.md");
    EXPECT_EQ(c.buffer().Text(), std::string("# Title\n"));
    EXPECT_TRUE(c.fileFormat().hasBom);
    EXPECT_EQ(c.BytesForSaving(), kBom + "# Title\n");
}

TEST(DocumentFile, FileWithoutBomStaysWithoutOne) {
    EXPECT_EQ(RoundTrip("plain\n", "a.md"), std::string("plain\n"));
}

TEST(DocumentFile, CrlfFileKeepsItsLineEnds) {
    const std::string raw = "one\r\ntwo\r\n";
    DocumentController c;
    c.LoadFile(raw, "a.md");
    EXPECT_TRUE(c.fileFormat().crlf);
    EXPECT_EQ(c.BytesForSaving(), raw);
}

TEST(DocumentFile, LineEndTypedInALfFileStaysLf) {
    EXPECT_EQ(RoundTrip("one\ntwo\n", "a.md"), std::string("one\ntwo\n"));
}

TEST(DocumentFile, MixedEndsInACrlfFileAreSavedAsCrlf) {
    DocumentController c;
    c.LoadFile("one\r\ntwo\r\n", "a.md");
    c.buffer().SetText("one\r\ntwo\nthree\n");
    EXPECT_EQ(c.BytesForSaving(), std::string("one\r\ntwo\r\nthree\r\n"));
}

TEST(DocumentFile, MmdFileIsShownInsideAMermaidFence) {
    DocumentController c;
    c.LoadFile("graph TD\nA-->B\n", "flow.mmd");
    EXPECT_EQ(c.buffer().Text(),
              std::string("```mermaid\ngraph TD\nA-->B\n```\n"));
    EXPECT_TRUE(c.fileFormat().mmdWrapped);
    EXPECT_EQ(c.BytesForSaving(), std::string("graph TD\nA-->B\n"));
}

TEST(DocumentFile, MermaidFileWithTheLongerExtensionIsTheSame) {
    // .mermaid is the extension the editor plugins write, .mmd the one
    // the CLI writes. Both hold bare mermaid source, so both open as a
    // diagram and save back as the source the file had.
    DocumentController c;
    c.LoadFile("graph TD\nA-->B\n", "flow.mermaid");
    EXPECT_TRUE(c.fileFormat().isMmd);
    EXPECT_EQ(c.buffer().Text(),
              std::string("```mermaid\ngraph TD\nA-->B\n```\n"));
    EXPECT_EQ(c.BytesForSaving(), std::string("graph TD\nA-->B\n"));
}

TEST(DocumentFile, ExtensionIsComparedInLowerCase) {
    DocumentController c;
    c.LoadFile("<svg/>\n", "DIAGRAM.SVG");
    EXPECT_TRUE(c.fileFormat().isSvg);
    EXPECT_TRUE(c.fileFormat().svgWrapped);
    EXPECT_EQ(c.BytesForSaving(), std::string("<svg/>\n"));
}

TEST(DocumentFile, UserFencedMmdFileKeepsItsFence) {
    const std::string raw = "```mermaid\ngraph TD\n```\n";
    DocumentController c;
    c.LoadFile(raw, "flow.mmd");
    EXPECT_FALSE(c.fileFormat().mmdWrapped);
    EXPECT_EQ(c.buffer().Text(), raw);
    EXPECT_EQ(c.BytesForSaving(), raw);
}

TEST(DocumentFile, SvgFenceInAMarkdownFileIsCodeNotAPicture) {
    const std::string raw = "```svg\n<svg/>\n```\n";
    DocumentController c;
    c.LoadFile(raw, "notes.md");
    EXPECT_FALSE(c.fileFormat().isSvg);
    EXPECT_EQ(c.buffer().Text(), raw);
    EXPECT_EQ(c.BytesForSaving(), raw);
}

TEST(DocumentFile, JsonFileIsPrettyPrintedInsideAJsonFence) {
    DocumentController c;
    c.LoadFile("{\"a\":1,\"b\":[2,3]}", "data.json");
    EXPECT_TRUE(c.fileFormat().isJson);
    EXPECT_TRUE(c.fileFormat().jsonWrapped);
    EXPECT_EQ(c.buffer().Text(),
              std::string("```json\n{\n  \"a\": 1,\n  \"b\": [\n    2,\n"
                           "    3\n  ]\n}\n```\n"));
    EXPECT_EQ(c.BytesForSaving(), std::string("{\"a\":1,\"b\":[2,3]}"));
}

TEST(DocumentFile, MalformedJsonFallsBackToRawBytesInTheFence) {
    DocumentController c;
    const std::string raw = "{\"a\":}";
    c.LoadFile(raw, "broken.json");
    EXPECT_TRUE(c.fileFormat().isJson);
    EXPECT_EQ(c.buffer().Text(), std::string("```json\n") + raw + "\n```\n");
}

TEST(DocumentFile, JsonEditorPayloadIsThePrettyBodyWithoutTheFence) {
    DocumentController c;
    c.LoadFile("{\"a\":1,\"b\":[2,3]}", "data.json");
    EXPECT_EQ(c.JsonEditorPayload(),
              std::string("{\n  \"a\": 1,\n  \"b\": [\n    2,\n    3\n  ]\n}\n"));

    DocumentController md;
    md.LoadFile("# hi\n", "notes.md");
    EXPECT_EQ(md.JsonEditorPayload(), std::string());
}

TEST(DocumentFile, UserFencedJsonFileKeepsItsFence) {
    const std::string raw = "```json\n{\"a\":1}\n```\n";
    DocumentController c;
    c.LoadFile(raw, "data.json");
    EXPECT_FALSE(c.fileFormat().jsonWrapped);
    EXPECT_EQ(c.buffer().Text(), raw);
    EXPECT_EQ(c.BytesForSaving(), raw);
}

TEST(DocumentFile, AnEditedJsonSavesItsPrettyBodyAndAnUntouchedOneItsOwnBytes) {
    DocumentController c;
    c.LoadFile("{\"a\":1,\"b\":[2,3]}", "data.json");
    // An open-and-save of a file nobody touched round-trips its compact bytes.
    EXPECT_EQ(c.BytesForSaving(), std::string("{\"a\":1,\"b\":[2,3]}"));

    // One value changed: the pretty body is the document from then on
    // (decision D3), so no other line of the file moves.
    c.SetEditing(true);
    const std::uint32_t at = static_cast<std::uint32_t>(
        c.buffer().Text().find("\"a\": 1") + 5);
    c.selection().Collapse(CaretPos{at});
    ASSERT_TRUE(c.InsertJsonValueText("9"));
    EXPECT_EQ(c.BytesForSaving(),
              std::string("{\n  \"a\": 9,\n  \"b\": [\n    2,\n    3\n  ]\n}\n"));
}

TEST(DocumentFile, ImportedTextWithNoPathIsNeverFenced) {
    DocumentController c;
    c.LoadFile("graph TD\n", "");
    EXPECT_EQ(c.buffer().Text(), std::string("graph TD\n"));
    EXPECT_FALSE(c.fileFormat().isMmd);
}

TEST(DocumentFile, LoadClearsUndoAndPutsTheCaretAtTheTop) {
    DocumentController c;
    c.LoadFile("abc\n", "a.md");
    c.selection().Collapse(CaretPos{2});
    c.LoadFile("def\n", "b.md");
    EXPECT_EQ(c.selection().active.offset, 0u);
    EXPECT_FALSE(c.undo().CanUndo());
}

TEST(DocumentFile, ForgetFileDropsTheFormatOfTheOldFile) {
    DocumentController c;
    c.LoadFile(kBom + "a\r\nb\r\n", "a.md");
    c.ForgetFile();
    EXPECT_FALSE(c.fileFormat().hasBom);
    EXPECT_FALSE(c.fileFormat().crlf);
}
