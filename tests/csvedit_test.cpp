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

TEST(CsvEdit, AColumnIsOneFieldPerRecordInOneSplice) {
    // Every record gains a field, and the splice covers the table's whole
    // span: one undo entry per column, however many records there are.
    const std::string text = "a,b\n1,2\n";
    csvedit::Splice right;
    ASSERT_TRUE(csvedit::AddColumn(text, ',', 6, false, &right));
    EXPECT_EQ(Apply(text, right), std::string("a,b,\n1,2,\n"));
    // The caret lands in the new empty field of the caret's record, which is
    // the bytes between its delimiter and the line ending.
    EXPECT_EQ(right.caret, 9u);

    csvedit::Splice left;
    ASSERT_TRUE(csvedit::AddColumn(text, ',', 6, true, &left));
    EXPECT_EQ(Apply(text, left), std::string("a,,b\n1,,2\n"));
    EXPECT_EQ(left.caret, 7u);

    // The whole table is one splice, so the file's bytes before the first
    // record and after the last one are copied, not rebuilt.
    EXPECT_EQ(right.offset, 0u);
    EXPECT_EQ(right.length, text.size());
}

TEST(CsvEdit, AddingAColumnLeavesARaggedRecordShort) {
    // A three-field header and a two-field record: the new column is a real
    // field on the header and one more at the short record's own end, never
    // padding it out to the grid.
    const std::string text = "a,b,c\n1,2\n";
    csvedit::Splice right;
    ASSERT_TRUE(csvedit::AddColumn(text, ',', 4, false, &right));
    EXPECT_EQ(Apply(text, right), std::string("a,b,c,\n1,2,\n"));
    const csv::Table table = csv::Parse(Apply(text, right), ',');
    ASSERT_EQ(table.rows.size(), 2u);
    // The grid is four wide, and the short record holds three real fields:
    // the fourth cell is padding, not bytes the edit invented.
    EXPECT_EQ(table.rows[0].size(), 4u);
    ASSERT_EQ(table.sources[1].size(), 4u);
    EXPECT_TRUE(table.sources[1][2].present);
    EXPECT_FALSE(table.sources[1][3].present);
}

TEST(CsvEdit, RemovingAColumnTakesItsFieldAndOneDelimiter) {
    const std::string text = "a,b,c\n1,2,3\n";
    csvedit::Splice middle;
    ASSERT_TRUE(csvedit::RemoveColumn(text, ',', 2, &middle));
    EXPECT_EQ(Apply(text, middle), std::string("a,c\n1,3\n"));
    EXPECT_EQ(middle.caret, 1u);

    // The first column takes the delimiter after it.
    csvedit::Splice first;
    ASSERT_TRUE(csvedit::RemoveColumn(text, ',', 0, &first));
    EXPECT_EQ(Apply(text, first), std::string("b,c\n2,3\n"));
    EXPECT_EQ(first.caret, 0u);

    // A record that does not have the column is left alone rather than
    // padded: the short record keeps its bytes and its width.
    const std::string ragged = "a,b,c\n1,2\n";
    csvedit::Splice tail;
    ASSERT_TRUE(csvedit::RemoveColumn(ragged, ',', 4, &tail));
    EXPECT_EQ(Apply(ragged, tail), std::string("a,b\n1,2\n"));
}

TEST(CsvEdit, AColumnOperationRefusesWhatWouldCorruptTheTable) {
    csvedit::Splice splice;
    // The last remaining column is the table itself.
    EXPECT_FALSE(csvedit::RemoveColumn("a\nb\n", ',', 0, &splice));
    // A one-field first record would lose its line, and a blank first line
    // is not a record: the file would lose a row rather than a field.
    EXPECT_FALSE(csvedit::RemoveColumn("a\nb,c\n", ',', 0, &splice));
    // A caret that is not in a record has no column.
    EXPECT_FALSE(csvedit::AddColumn("", ',', 0, false, &splice));
}

TEST(CsvEdit, TheControllerAddsAndRemovesAColumnAsOneStepEach) {
    DocumentController controller;
    controller.LoadFile("a,b\n1,2\n", "sample.csv");
    controller.SetEditing(true);
    // The caret in the second field of the second record.
    controller.selection().Collapse(CaretPos{6});
    ASSERT_TRUE(controller.AddCsvColumn(true));
    EXPECT_EQ(controller.buffer().Text(), std::string("a,b,\n1,2,\n"));
    UndoEntry entry{};
    ASSERT_TRUE(controller.editor().Undo(&entry));
    EXPECT_EQ(controller.buffer().Text(), std::string("a,b\n1,2\n"));
    EXPECT_FALSE(controller.undo().CanUndo());

    // Remove the column the caret is in: the delimiter before it goes too.
    controller.selection().Collapse(CaretPos{2});
    ASSERT_TRUE(controller.RemoveCsvColumn());
    EXPECT_EQ(controller.buffer().Text(), std::string("a\n1\n"));
    EXPECT_EQ(controller.BytesForSaving(), std::string("a\n1\n"));

    // Read mode is a no-op for both.
    controller.SetEditing(false);
    EXPECT_FALSE(controller.AddCsvColumn(true));
    EXPECT_FALSE(controller.RemoveCsvColumn());
}

TEST(CsvEdit, ASelectionDeletesInsideOneFieldOnly) {
    // One field's text goes as one splice, and the quotes around it stay.
    const std::string text = "a,b\n1,2\n";
    csvedit::Splice splice;
    ASSERT_TRUE(csvedit::DeleteRange(text, ',', 4, 5, &splice));
    EXPECT_EQ(Apply(text, splice), std::string("a,b\n,2\n"));
    EXPECT_EQ(splice.caret, 4u);

    // A selection that crosses a delimiter is refused, never deleted across
    // cells.
    EXPECT_FALSE(csvedit::DeleteRange(text, ',', 2, 5, &splice));
    // And so is a cut through a doubled quote, which is two bytes drawn as
    // one character.
    const std::string quoted = "a,\"x\"\"y\"\n";
    EXPECT_FALSE(csvedit::DeleteRange(quoted, ',', 4, 5, &splice));
    ASSERT_TRUE(csvedit::DeleteRange(quoted, ',', 3, 4, &splice));
    EXPECT_EQ(Apply(quoted, splice), std::string("a,\"\"\"y\"\n"));
}

TEST(CsvEdit, APastedBlockBecomesOneRecordPerLine) {
    // A block pasted into one cell is records, not one cell with a break in
    // it: the first line replaces the field, each later line is a record with
    // the text in the same column and the rest of the width empty.
    const std::string text = "a,b\n1,2\n";
    csvedit::Splice paste;
    ASSERT_TRUE(csvedit::PasteLines(text, ',', 4, "x\ny", &paste));
    EXPECT_EQ(Apply(text, paste), std::string("a,b\nx,2\ny,\n"));
    EXPECT_EQ(paste.caret, 9u);
    // One splice, one undo entry.
    EXPECT_EQ(paste.offset, 4u);
    EXPECT_EQ(paste.length, 4u);

    // A line holding the delimiter stays one field, quoted per the file's
    // rule.
    csvedit::Splice quoted;
    ASSERT_TRUE(csvedit::PasteLines(text, ',', 4, "a,b", &quoted));
    EXPECT_EQ(Apply(text, quoted), std::string("a,b\n\"a,b\",2\n"));

    // The clipboard's own line ends are read, and the file's own are written.
    const std::string crlf = "a,b\r\n1,2\r\n";
    csvedit::Splice breaks;
    ASSERT_TRUE(csvedit::PasteLines(crlf, ',', 6, "x\r\ny\r\n", &breaks));
    EXPECT_EQ(Apply(crlf, breaks), std::string("a,b\r\nx,2\r\ny,\r\n"));

    // A caret that is not in a field has nothing to paste into.
    csvedit::Splice nowhere;
    EXPECT_FALSE(csvedit::PasteLines(text, ',', 100, "x", &nowhere));
}

TEST(CsvEdit, TheControllerDeletesAndPastesInOneStepEach) {
    DocumentController controller;
    controller.LoadFile("a,b\n1,2\n", "sample.csv");
    controller.SetEditing(true);
    // The selection is the "2" in the second record.
    controller.selection().anchor = CaretPos{6};
    controller.selection().active = CaretPos{7};
    ASSERT_TRUE(controller.DeleteCsvSelection());
    EXPECT_EQ(controller.buffer().Text(), std::string("a,b\n1,\n"));
    UndoEntry entry{};
    ASSERT_TRUE(controller.editor().Undo(&entry));
    EXPECT_EQ(controller.buffer().Text(), std::string("a,b\n1,2\n"));
    EXPECT_FALSE(controller.undo().CanUndo());

    // A paste of two lines writes two records, as one undo step.
    controller.selection().Collapse(CaretPos{6});
    ASSERT_TRUE(controller.PasteCsvText("x\ny\n"));
    EXPECT_EQ(controller.buffer().Text(), std::string("a,b\n1,x\n,y\n"));
    ASSERT_TRUE(controller.editor().Undo(&entry));
    EXPECT_EQ(controller.buffer().Text(), std::string("a,b\n1,2\n"));

    // A selection that crosses a delimiter is refused, and read mode with it.
    controller.selection().anchor = CaretPos{2};
    controller.selection().active = CaretPos{4};
    EXPECT_FALSE(controller.DeleteCsvSelection());
    EXPECT_EQ(controller.buffer().Text(), std::string("a,b\n1,2\n"));
    controller.selection().Collapse(CaretPos{6});
    controller.SetEditing(false);
    EXPECT_FALSE(controller.DeleteCsvSelection());
    EXPECT_FALSE(controller.PasteCsvText("x"));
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

// ---------------------------------------------------------------------------
// Slice 7: the filters go when edit mode is entered (D5), and a file that is
// not UTF-8 is refused at the save.
// ---------------------------------------------------------------------------

TEST(CsvEdit, ReturnIsRefusedInACellAndAQuotedBreakStaysReadable) {
    // Decision D7 (plan 2026-11-29): Return in a CSV cell is refused. A
    // quoted field holding a line break is still read as one cell, so such
    // a file opens and reads correctly; it just cannot be typed, and the
    // key is a no-op rather than a paragraph break inside a record.
    DocumentController controller;
    const std::string bytes = "a,b\n\"x\ny\",2\n";
    controller.LoadFile(bytes, "sample.csv");
    ASSERT_TRUE(controller.InTableDocument());
    controller.document() = Document{};
    ASSERT_TRUE(ParseDocument(controller.buffer().Text(), "sample.csv",
                              csvfilter::State{}, jsontree::ViewState{},
                              controller.document(), ','));
    const Node* table = nullptr;
    for (const Node& node : controller.document().nodes) {
        if (node.block == BlockKind::Table) {
            table = &node;
            break;
        }
    }
    ASSERT_TRUE(table != nullptr);
    ASSERT_TRUE(table->rows.size() >= 2);
    ASSERT_TRUE(table->rows[1].cells.size() >= 1);
    // The multi line quoted cell is readable: one cell, one field, the break
    // inside its text.
    EXPECT_EQ(table->rows[1].cells[0].text, std::u32string(U"x\ny"));
    EXPECT_FALSE(table->rows[1].cells[0].padded);

    controller.SetEditing(true);
    const uint32_t inside = table->rows[1].cells[0].srcOffset + 1;
    controller.selection().Collapse(CaretPos{inside});
    EXPECT_FALSE(controller.InsertReturn(/*sourceView=*/false,
                                         /*softBreak=*/false));
    EXPECT_FALSE(controller.InsertReturn(/*sourceView=*/false,
                                         /*softBreak=*/true));
    EXPECT_EQ(controller.buffer().Text(), bytes);
    EXPECT_FALSE(controller.undo().CanUndo());

    // The source view is the escape hatch: there the reader edits the file's
    // bytes, and the byte goes in.
    EXPECT_TRUE(controller.InsertReturn(/*sourceView=*/true,
                                        /*softBreak=*/false));
    EXPECT_NE(controller.buffer().Text(), bytes);
    EXPECT_TRUE(controller.undo().CanUndo());
}

TEST(CsvEdit, EnteringEditModeClearsTheColumnFilters) {
    DocumentController controller;
    controller.LoadFile("a,b\n1,2\n3,4\n", "sample.csv");
    ASSERT_TRUE(controller.InTableDocument());
    controller.SetTableFilter(0, "1");
    EXPECT_TRUE(controller.tableFilters().Any());

    // A filter chooses which rows exist; an edit chooses bytes, so the rows
    // come back before the caret can land in one (decision D5).
    controller.SetEditing(true);
    EXPECT_FALSE(controller.tableFilters().Any());

    // Leaving and re-entering changes nothing, and a filter set again while
    // already in edit mode stays until the next entry.
    controller.SetTableFilter(1, "4");
    controller.SetEditing(false);
    EXPECT_TRUE(controller.tableFilters().Any());
    controller.SetEditing(true);
    EXPECT_FALSE(controller.tableFilters().Any());
}

TEST(CsvEdit, ASaveOfAFileThatIsNotValidUtf8IsRefused) {
    DocumentController controller;
    // A Latin-1 byte (0xE9 for e-acute) is not UTF-8: reading substitutes a
    // replacement character, and writing UTF-8 back would change the meaning
    // of every byte around it.
    controller.LoadFile("a,b\n1,caf\xE9\n", "latin1.csv");
    ASSERT_TRUE(controller.InTableDocument());
    std::string reason;
    EXPECT_FALSE(controller.CanSave(&reason));
    EXPECT_NE(reason.find("UTF-8"), std::string::npos);
    // The window keeps the edit intact: the buffer still holds the bytes.
    EXPECT_FALSE(controller.buffer().Text().empty());

    // A UTF-8 table, and every non-table kind, saves as before.
    DocumentController ok;
    ok.LoadFile("a,b\n1,caf\xC3\xA9\n", "utf8.csv");
    EXPECT_TRUE(ok.CanSave(&reason));
    EXPECT_TRUE(reason.empty());
    DocumentController markdown;
    markdown.LoadFile("# caf\xE9\n", "notes.md");
    EXPECT_TRUE(markdown.CanSave(&reason));
}
