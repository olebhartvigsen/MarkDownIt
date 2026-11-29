// Editing one CSV field as text (plan 2026-11-29, slice 1).
//
// The quoting decisions and the splices are pure text work, so they are tested
// without a buffer or a document. The last case runs the whole chain through
// the shared controller: load, edit, undo, and the bytes a save would write.

#include "csvedit.h"
#include "csv.h"
#include "csvdocument.h"
#include "documentcontroller.h"
#include "documentparse.h"
#include "gtest_lite.h"

#include <string>

namespace {

// Apply a splice the way the controller does, so an expected answer can be
// written as the resulting file text.
std::string Apply(const std::string& text, const csvedit::Splice& splice) {
    std::string out = text;
    out.replace(splice.offset, splice.length, splice.text);
    return out;
}

}  // namespace

TEST(CsvEdit, AFieldNeedsQuotesOnlyForItsDelimiterAQuoteOrABreak) {
    EXPECT_FALSE(csvedit::NeedsQuotes("Odense", ','));
    EXPECT_FALSE(csvedit::NeedsQuotes("a;b", ','));
    EXPECT_TRUE(csvedit::NeedsQuotes("a,b", ','));
    EXPECT_FALSE(csvedit::NeedsQuotes("a,b", ';'));
    EXPECT_TRUE(csvedit::NeedsQuotes("a;b", ';'));
    EXPECT_TRUE(csvedit::NeedsQuotes("say \"hi\"", ','));
    EXPECT_TRUE(csvedit::NeedsQuotes("two\nlines", ','));
    // A leading space stays bare: the reader keeps every byte, so quoting it
    // would rewrite bytes nobody edited.
    EXPECT_FALSE(csvedit::NeedsQuotes(" leading", ','));
}

TEST(CsvEdit, QuoteFieldDoublesTheQuotesItWraps) {
    EXPECT_EQ(csvedit::QuoteField("Odense", ','), std::string("Odense"));
    EXPECT_EQ(csvedit::QuoteField("Ole, obh", ','), std::string("\"Ole, obh\""));
    EXPECT_EQ(csvedit::QuoteField("say \"hi\"", ','),
              std::string("\"say \"\"hi\"\"\""));
    // A field the file quoted stays quoted even when the text needs no quotes.
    EXPECT_EQ(csvedit::QuoteField("Odense", ',', true),
              std::string("\"Odense\""));
}

TEST(CsvEdit, FieldAtFindsTheFieldAFieldTheDelimiterAndTheLineEnd) {
    const std::string text = "a,b\n1,2\n";
    csv::FieldRange field;
    ASSERT_TRUE(csv::FieldAt(text, ',', 0, &field));
    EXPECT_EQ(field.start, 0u);
    EXPECT_EQ(field.end, 1u);
    EXPECT_FALSE(field.quoted);
    // The delimiter belongs to the field before it.
    ASSERT_TRUE(csv::FieldAt(text, ',', 1, &field));
    EXPECT_EQ(field.start, 0u);
    ASSERT_TRUE(csv::FieldAt(text, ',', 2, &field));
    EXPECT_EQ(field.start, 2u);
    EXPECT_EQ(field.end, 3u);
}

TEST(CsvEdit, FieldAtReadsAQuotedFieldAndItsSpans) {
    const std::string text = "\"Ole, obh\",42\n";
    csv::FieldRange field;
    ASSERT_TRUE(csv::FieldAt(text, ',', 3, &field));
    EXPECT_TRUE(field.quoted);
    EXPECT_EQ(field.start, 0u);
    EXPECT_EQ(field.end, 10u);   // the closing quote is part of the field
    EXPECT_EQ(field.textStart, 1u);
    EXPECT_EQ(field.textEnd, 9u);
}

TEST(CsvEdit, ATypedByteInABareFieldIsAPlainInsertion) {
    const std::string text = "a,b\n";
    csvedit::Splice splice;
    ASSERT_TRUE(csvedit::Insert(text, ',', 1, "1", &splice));
    EXPECT_EQ(splice.offset, 1u);
    EXPECT_EQ(splice.length, 0u);
    EXPECT_EQ(splice.text, std::string("1"));
    EXPECT_EQ(splice.caret, 2u);
    EXPECT_EQ(Apply(text, splice), std::string("a1,b\n"));
}

TEST(CsvEdit, ADelimiterTypedInABareFieldQuotesTheWholeField) {
    const std::string text = "a,b\n";
    csvedit::Splice splice;
    ASSERT_TRUE(csvedit::Insert(text, ',', 1, ",", &splice));
    EXPECT_EQ(splice.offset, 0u);
    EXPECT_EQ(splice.length, 1u);
    EXPECT_EQ(splice.text, std::string("\"a,\""));
    // The caret sits after the inserted comma, inside the quotes.
    EXPECT_EQ(splice.caret, 3u);
    EXPECT_EQ(Apply(text, splice), std::string("\"a,\",b\n"));
}

TEST(CsvEdit, AQuoteTypedInAQuotedFieldDoubles) {
    const std::string text = "\"a\",b\n";
    csvedit::Splice splice;
    ASSERT_TRUE(csvedit::Insert(text, ',', 2, "\"", &splice));
    EXPECT_EQ(splice.text, std::string("\"a\"\"\""));
    EXPECT_EQ(Apply(text, splice), std::string("\"a\"\"\",b\n"));
}

TEST(CsvEdit, ADelimiterTypedInAQuotedFieldIsData) {
    const std::string text = "\"ab\",c\n";
    csvedit::Splice splice;
    ASSERT_TRUE(csvedit::Insert(text, ',', 2, ",", &splice));
    // A positional insertion: a quoted field may hold the delimiter.
    EXPECT_EQ(splice.offset, 2u);
    EXPECT_EQ(splice.length, 0u);
    EXPECT_EQ(Apply(text, splice), std::string("\"a,b\",c\n"));
}

TEST(CsvEdit, TheCaretBetweenADelimiterAndAQuoteSnapsIntoTheText) {
    const std::string text = "a,\"b\"\n";
    csvedit::Splice splice;
    // Offset 2 is the opening quote; the field's text starts at 3.
    ASSERT_TRUE(csvedit::Insert(text, ',', 2, "x", &splice));
    EXPECT_EQ(splice.offset, 3u);
    EXPECT_EQ(Apply(text, splice), std::string("a,\"xb\"\n"));
}

TEST(CsvEdit, DeleteBeforeRemovesOneFieldByteAndTheCaretFollows) {
    const std::string text = "ab,c\n";
    csvedit::Splice splice;
    ASSERT_TRUE(csvedit::DeleteBefore(text, ',', 2, &splice));
    EXPECT_EQ(splice.offset, 1u);
    EXPECT_EQ(splice.length, 1u);
    EXPECT_EQ(splice.caret, 1u);
    EXPECT_EQ(Apply(text, splice), std::string("a,c\n"));
    // At the field's own start there is nothing to take: the delimiter is
    // never consumed.
    EXPECT_FALSE(csvedit::DeleteBefore(text, ',', 0, &splice));
}

TEST(CsvEdit, ADoubledQuoteIsRemovedAsTheTwoBytesItIs) {
    // The drawn text is a"b; the source holds the pair as two bytes.
    const std::string text = "\"a\"\"b\",c\n";
    csvedit::Splice splice;
    ASSERT_TRUE(csvedit::DeleteBefore(text, ',', 4, &splice));
    EXPECT_EQ(splice.offset, 2u);
    EXPECT_EQ(splice.length, 2u);
    EXPECT_EQ(Apply(text, splice), std::string("\"ab\",c\n"));

    csvedit::Splice forward;
    ASSERT_TRUE(csvedit::DeleteAfter(text, ',', 2, &forward));
    EXPECT_EQ(forward.offset, 2u);
    EXPECT_EQ(forward.length, 2u);
}

TEST(CsvEdit, DeletesNeverLeaveOneFieldOrCrossIntoTheNext) {
    const std::string text = "\"a\",b\n";
    csvedit::Splice splice;
    // Backspace at the field's content start does nothing.
    EXPECT_FALSE(csvedit::DeleteBefore(text, ',', 1, &splice));
    // Delete at the field's content end does nothing.
    EXPECT_FALSE(csvedit::DeleteAfter(text, ',', 2, &splice));
    // Deleting the only byte leaves an empty quoted field, still one field.
    ASSERT_TRUE(csvedit::DeleteBefore(text, ',', 2, &splice));
    EXPECT_EQ(Apply(text, splice), std::string("\"\",b\n"));
    const csv::Table table = csv::Parse(Apply(text, splice));
    ASSERT_EQ(table.rows.size(), 1u);
    EXPECT_EQ(table.rows[0].size(), 2u);
}

TEST(CsvEdit, ATabSeparatedFileUsesItsOwnDelimiter) {
    const std::string text = "a\tb\n";
    csvedit::Splice splice;
    ASSERT_TRUE(csvedit::Insert(text, '\t', 1, "\t", &splice));
    EXPECT_EQ(splice.text, std::string("\"a\t\""));
    EXPECT_EQ(Apply(text, splice), std::string("\"a\t\"\tb\n"));
}

TEST(CsvEdit, ACarriageReturnFileKeepsItsLineEnd) {
    const std::string text = "a,b\r\n1,2\r\n";
    csvedit::Splice splice;
    ASSERT_TRUE(csvedit::Insert(text, ',', 8, "x", &splice));
    EXPECT_EQ(Apply(text, splice), std::string("a,b\r\n1,2x\r\n"));
}

TEST(CsvEdit, AShortRecordIsPaddedAndItsPaddingIsRefused) {
    // Three columns in the header, two in the only record.
    const std::string text = "a,b,c\n1,2\n";
    Document doc;
    ASSERT_TRUE(ParseDocument(text, "sample.csv", csvfilter::State{},
                              jsontree::ViewState{}, doc, ','));
    ASSERT_EQ(doc.nodes.size(), 1u);
    ASSERT_EQ(doc.nodes[0].rows.size(), 2u);
    const TableRow& row = doc.nodes[0].rows[1];
    ASSERT_EQ(row.cells.size(), 3u);
    EXPECT_FALSE(row.cells[1].padded);
    EXPECT_TRUE(row.cells[2].padded);
    // The end of the record's last field is where the padding sits, so the
    // caret there is refused rather than landing in the field beside it.
    EXPECT_TRUE(csvdoc::CaretInPaddedCell(doc, row.cells[1].srcEnd));
    EXPECT_FALSE(csvdoc::CaretInPaddedCell(doc, row.cells[0].srcOffset));
}

TEST(CsvEdit, ARecordIsAppendedAfterTheRecordTheCaretIsIn) {
    const std::string text = "a,b\n1,2\n";
    csvedit::Splice splice;
    // The caret is in the second record; the new record follows it with the
    // grid's width and the file's own (LF) ending.
    ASSERT_TRUE(csvedit::InsertRecord(text, ',', 5, 2, false, &splice));
    EXPECT_EQ(splice.offset, 8u);
    EXPECT_EQ(splice.text, std::string(",\n"));
    EXPECT_EQ(splice.caret, 8u);
    EXPECT_EQ(Apply(text, splice), std::string("a,b\n1,2\n,\n"));
}

TEST(CsvEdit, ALastRecordWithoutANewlineKeepsItThat) {
    const std::string text = "a,b\n1,2";
    csvedit::Splice splice;
    ASSERT_TRUE(csvedit::InsertRecord(text, ',', 6, 2, false, &splice));
    EXPECT_EQ(Apply(text, splice), std::string("a,b\n1,2\n,"));
    // The new record's first field is where the caret lands, just past the
    // break the insertion brought.
    EXPECT_EQ(splice.caret, 8u);
}

TEST(CsvEdit, ARecordAboveGoesBeforeTheRecordAndItsFieldsAreEmpty) {
    const std::string text = "a,b\n1,2\n";
    csvedit::Splice splice;
    ASSERT_TRUE(csvedit::InsertRecord(text, ',', 5, 2, true, &splice));
    EXPECT_EQ(splice.offset, 4u);
    EXPECT_EQ(Apply(text, splice), std::string("a,b\n,\n1,2\n"));

    // Three columns: two delimiters, so the record is three empty fields.
    csvedit::Splice wide;
    ASSERT_TRUE(csvedit::InsertRecord("a,b,c\n", ',', 0, 3, true, &wide));
    EXPECT_EQ(wide.text, std::string(",,\n"));
    EXPECT_EQ(Apply("a,b,c\n", wide), std::string(",,\na,b,c\n"));
}

TEST(CsvEdit, ARecordCopiesTheFilesCarriageReturnEnding) {
    const std::string text = "a,b\r\n1,2\r\n";
    csvedit::Splice splice;
    ASSERT_TRUE(csvedit::InsertRecord(text, ',', 6, 2, false, &splice));
    EXPECT_EQ(Apply(text, splice), std::string("a,b\r\n1,2\r\n,\r\n"));
}

TEST(CsvEdit, RemovingARecordTakesItsLineEndingAndAQuotedBreak) {
    const std::string text = "a,b\n\"x\ny\",2\n";
    csvedit::Splice splice;
    // The caret is in the quoted cell that holds a line break: the whole
    // record goes, break included, so no empty line is left behind.
    ASSERT_TRUE(csvedit::RemoveRecord(text, ',', 5, &splice));
    EXPECT_EQ(Apply(text, splice), std::string("a,b\n"));

    // A middle record leaves its neighbours whole.
    csvedit::Splice middle;
    ASSERT_TRUE(csvedit::RemoveRecord("a\nb\nc\n", ',', 2, &middle));
    EXPECT_EQ(Apply("a\nb\nc\n", middle), std::string("a\nc\n"));

    // The only record: the file becomes empty, with no break added.
    csvedit::Splice only;
    ASSERT_TRUE(csvedit::RemoveRecord("a,b\n", ',', 0, &only));
    EXPECT_EQ(Apply("a,b\n", only), std::string());
    EXPECT_EQ(only.caret, 0u);
}

TEST(CsvEdit, TheControllerAddsAndRemovesARecordAsOneStepEach) {
    DocumentController controller;
    controller.LoadFile("a,b\n1,2\n", "sample.csv");
    controller.SetEditing(true);
    // The caret in the second record.
    controller.selection().Collapse(CaretPos{5});
    ASSERT_TRUE(controller.InsertCsvRecord(false));
    EXPECT_EQ(controller.buffer().Text(), std::string("a,b\n1,2\n,\n"));
    UndoEntry entry{};
    ASSERT_TRUE(controller.editor().Undo(&entry));
    EXPECT_EQ(controller.buffer().Text(), std::string("a,b\n1,2\n"));
    EXPECT_FALSE(controller.undo().CanUndo());

    // Remove the first record: its bytes and its ending go.
    controller.selection().Collapse(CaretPos{1});
    ASSERT_TRUE(controller.RemoveCsvRecord());
    EXPECT_EQ(controller.buffer().Text(), std::string("1,2\n"));
    EXPECT_EQ(controller.BytesForSaving(), std::string("1,2\n"));

    // Read mode is a no-op.
    controller.SetEditing(false);
    EXPECT_FALSE(controller.InsertCsvRecord(false));
    EXPECT_FALSE(controller.RemoveCsvRecord());
}

TEST(CsvEdit, TheControllerEditsOneCellAndUndoTakesItBack) {
    DocumentController controller;
    controller.LoadFile("a,b\n1,2\n", "sample.csv");
    ASSERT_TRUE(controller.InTableDocument());
    EXPECT_EQ(controller.fileFormat().tableDelimiter, ',');
    controller.SetEditing(true);
    controller.document() = Document{};
    ASSERT_TRUE(ParseDocument(controller.buffer().Text(), "sample.csv",
                              csvfilter::State{}, jsontree::ViewState{},
                              controller.document(), ','));
    // The caret after the "1" in the first field of the second record.
    controller.selection().Collapse(CaretPos{5});
    ASSERT_TRUE(controller.InsertTableCellText("23"));
    EXPECT_EQ(controller.buffer().Text(), std::string("a,b\n123,2\n"));
    EXPECT_EQ(controller.selection().active.offset, 7u);
    EXPECT_TRUE(controller.undo().CanUndo());
    // The bytes a save would write are the buffer's own bytes: no fence, no
    // conversion, nothing but the edit.
    EXPECT_EQ(controller.BytesForSaving(), std::string("a,b\n123,2\n"));

    UndoEntry entry{};
    ASSERT_TRUE(controller.editor().Undo(&entry));
    EXPECT_EQ(controller.buffer().Text(), std::string("a,b\n1,2\n"));
    EXPECT_EQ(controller.selection().active.offset, 5u);
}

TEST(CsvEdit, TheControllerRefusesATypedByteInReadMode) {
    DocumentController controller;
    controller.LoadFile("a,b\n1,2\n", "sample.csv");
    controller.document() = Document{};
    ASSERT_TRUE(ParseDocument(controller.buffer().Text(), "sample.csv",
                              csvfilter::State{}, jsontree::ViewState{},
                              controller.document(), ','));
    controller.selection().Collapse(CaretPos{2});
    // Read mode is a no-op, never a mode switch.
    EXPECT_FALSE(controller.InsertTableCellText("x"));
    EXPECT_EQ(controller.buffer().Text(), std::string("a,b\n1,2\n"));
    EXPECT_FALSE(controller.undo().CanUndo());

    // An empty keystroke writes nothing anywhere.
    controller.SetEditing(true);
    EXPECT_FALSE(controller.InsertTableCellText(""));
    EXPECT_EQ(controller.buffer().Text(), std::string("a,b\n1,2\n"));
}
