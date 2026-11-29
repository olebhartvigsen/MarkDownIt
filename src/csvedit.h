// Editing one field of a CSV file as text (plan:
// .hermes/plans/completed/2026-11-29_170614-editable-csv-and-json.md, slice 1).
//
// The buffer of a .csv document holds the file's own bytes, so an edit is a
// splice into those bytes and nothing else. This module answers the one
// question the typing path has: given the text, the file's delimiter and the
// caret, what splice puts the typed bytes in the cell the caret is in, and
// where does the caret go after it.
//
// It is pure text in, splice out. No TextBuffer, no Document, no window, so
// the decisions are testable and both ports get the same answer.
//
// The quoting rule is the file's own. A field the file quoted stays quoted; a
// field the file left bare stays bare until its text needs quotes. Untouched
// fields keep their bytes, which is what makes a save a small diff and not a
// rewrite of every line.

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace csvedit {

// One splice the caller applies: replace [offset, offset + length) with text,
// then put the caret at `caret`.
struct Splice {
    std::uint32_t offset = 0;
    std::uint32_t length = 0;
    std::string text;
    std::uint32_t caret = 0;
};

// Whether a field's text has to be quoted to stay one field: it holds the
// delimiter, a quote or a line break. A leading or trailing space does not
// count, because the reader keeps every byte and quoting it would rewrite
// bytes nobody edited.
bool NeedsQuotes(const std::string& text, char delimiter);

// The bytes of one field. `forceQuoted` keeps a field the file quoted quoted.
std::string QuoteField(const std::string& text, char delimiter,
                       bool forceQuoted = false);

// A typed string at a caret inside a field. False when the caret is not in a
// field of a record, or when there is nothing to insert.
bool Insert(const std::string& utf8Text, char delimiter, std::uint32_t caret,
            const std::string& typed, Splice* out);

// The character or doubled quote before / after the caret, removed. The
// field's quoting is kept as it was, so a field may stay quoted with no need.
bool DeleteBefore(const std::string& utf8Text, char delimiter,
                  std::uint32_t caret, Splice* out);
bool DeleteAfter(const std::string& utf8Text, char delimiter,
                 std::uint32_t caret, Splice* out);

// A whole record, for the row commands (plan slice 3). The new record has
// `columns` empty fields, so it is a real record of the grid's width, and it
// carries the file's own line ending: the one the record it follows (or
// precedes) uses, else the previous record's, else LF. `before` puts it above
// the record that holds `at` instead of below it.
//
// A last record with no line ending gets one only because a record now
// follows it; a save never appends a break the file did not have.
bool InsertRecord(const std::string& utf8Text, char delimiter,
                  std::uint32_t at, std::size_t columns, bool before,
                  Splice* out);

// The record that holds `at`, its bytes from its first field through its line
// ending, including a line break inside a quoted field. The caret lands where
// the record stood.
bool RemoveRecord(const std::string& utf8Text, char delimiter,
                  std::uint32_t at, Splice* out);

// A column, for the column commands (plan slice 4). One field is added to
// every record, or one is removed from every record that has it, as one
// splice over the whole table span: one undo entry rewrites the table or
// nothing. The column is the one the caret's field is in; `left` puts the new
// field before it, otherwise after it.
//
// A record shorter than the grid grows by one field at its own end and never
// by padding, so a ragged file stays ragged by the same amount and a save adds
// no delimiter to a short record. A removal leaves a short record alone when
// it does not have the column. Removing a column from a one-field first
// record is refused: the record's line would become empty, and a blank line at
// the head of a file is not a record at all.
bool AddColumn(const std::string& utf8Text, char delimiter, std::uint32_t at,
               bool left, Splice* out);
bool RemoveColumn(const std::string& utf8Text, char delimiter,
                  std::uint32_t at, Splice* out);

// A selection's bytes deleted inside one field (plan slice 5). False when the
// selection crosses a field boundary, splits a doubled quote or is empty: a
// delete never touches a delimiter or a quote the reader did not select.
bool DeleteRange(const std::string& utf8Text, char delimiter,
                 std::uint32_t start, std::uint32_t end, Splice* out);

// Pasted text, one record per line, into the field the caret is in (plan
// slice 5). The first line replaces that field, and each later line becomes a
// record below the caret's record with the text in the same column, so a block
// copied from a spreadsheet pastes as records rather than as one long cell.
// Every field is written through QuoteField, so a line holding the delimiter
// or a quote stays one field. One splice, one undo entry.
bool PasteLines(const std::string& utf8Text, char delimiter, std::uint32_t at,
                const std::string& pasted, Splice* out);

}  // namespace csvedit
