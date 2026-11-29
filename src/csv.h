// Reading a CSV file into rows (plan: .hermes/plans/2026-11-15_160657-csv-support.md).
//
// RFC 4180 quoting, the line ends and byte order marks files actually carry,
// and delimiter sniffing. No file API, no window and no platform header, so
// the parser runs in the portable tests and in both ports unchanged.
//
// A cap is a product decision and every one of them is reported: a reader who
// is shown 20,000 of 120,000 rows is told so, and nothing is dropped in
// silence.

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace csv {

// 20,000 rows of 64 columns still lays out inside a second in the current
// engine, which measures every cell of a table block up front.
constexpr std::size_t kMaxRows = 20000;
constexpr std::size_t kMaxColumns = 64;
constexpr std::size_t kMaxCellBytes = 1024 * 1024;

// Where a cell's drawn text came from in the file.
//
// The table view maps what it draws back to the bytes on disk through
// these, which is what lets Find, the caret and a click work in a file of
// data the way they work in prose. `start` is the first source byte of the
// text, `end` the byte just past it. A cell whose text is not one
// contiguous run (a doubled quote inside quotes is two source bytes drawn
// as one) names its slice of `Table::gapEnds`, one entry per drawn byte:
// byte i ends at gapEnds[mapFirst + i], and its start is the cell's start
// for the first byte or the end of the byte before it. mapCount 0 means
// the text is contiguous.
struct CellSource {
    std::uint32_t start = 0;
    std::uint32_t end = 0;
    std::uint32_t mapFirst = 0;
    std::uint32_t mapCount = 0;
    // A field the file really has. A row shorter than the widest is padded to
    // the grid, and the padding carries this false: it is a grid position, not
    // a field, and the edit path refuses it.
    bool present = false;
};

// One field as the reader sees it, quotes and all. The edit path needs the
// whole field, not just its text: a typed character that needs quotes rewrites
// the field's bytes from its first quote to its last, and the file's own
// quoting choice is read from `quoted`.
struct FieldRange {
    std::uint32_t start = 0;      // first byte of the field, an opening quote included
    std::uint32_t end = 0;        // byte just past the field, a closing quote included
    std::uint32_t textStart = 0;  // first byte of the field's text
    std::uint32_t textEnd = 0;    // byte just past the field's text
    bool quoted = false;
};

// The field that holds `at`, a byte offset in the same frame Parse answers
// in (the caller's text, BOM included). A caret at the field's end belongs to
// that field, and a caret at a delimiter belongs to the field before it, the
// way the reader counts a field as written. False when `at` is not in a field.
bool FieldAt(const std::string& utf8Text, char delimiter, std::uint32_t at,
             FieldRange* out);

// One record as the file wrote it, so a row command rewrites its bytes and
// nothing else. `start` is its first byte and `end` is just past its line
// ending; `lineEnd` is where that ending begins, equal to `end` when the
// record has none (the last record of a file that does not end in a break).
struct RecordSpan {
    std::uint32_t start = 0;
    std::uint32_t end = 0;
    std::uint32_t lineEnd = 0;
    bool hasLineEnd = false;
};

struct Table {
    // UTF-8 cell text, every row padded to the widest row.
    std::vector<std::vector<std::string>> rows;
    // The source range of each cell's text, the same shape and padded the
    // same way. Only the rows the caps keep carry one.
    std::vector<std::vector<CellSource>> sources;
    // The per byte end map of the cells whose text is not contiguous, in
    // the order they were read.
    std::vector<std::uint32_t> gapEnds;
    char delimiter = ',';
    bool hasHeader = false;
    // How many records the file held, which can be more than rows.size().
    std::size_t sourceRows = 0;
    bool rowsTruncated = false;
    bool columnsTruncated = false;
    bool cellsTruncated = false;
    // The file starts with a UTF-16 or UTF-32 mark: rows is empty and the
    // window says the encoding is not readable yet, rather than showing noise.
    bool unsupportedEncoding = false;
    // The byte range of each kept row's record, in the caller's frame. A
    // record whose field holds a line break still answers one span, which is
    // what makes removing the row leave no empty line behind. It sits last so
    // every field the readers already use keeps its place.
    std::vector<RecordSpan> records;
};

// One record with every field the reader found in it, quotes and all. A
// column rewrite needs the field boundaries on every record, which the table
// does not carry: it keeps one padded cell per grid position, and a padded
// cell has no bytes. `span` is the record's own byte range, the same one
// Table::records holds.
struct Record {
    RecordSpan span;
    std::vector<FieldRange> fields;
};

// Every record of the text with its fields, in file order. The leading blank
// lines Parse skips are skipped here too, so a record list and the table it
// feeds agree on what row zero is. An unsupported encoding answers an empty
// list.
std::vector<Record> ReadRecords(const std::string& utf8Text, char delimiter);

// The delimiter the first records use: comma, semicolon, tab or bar, taken by
// how consistent a field count it produces. Comma wins a tie.
char SniffDelimiter(const std::string& utf8Text);

// Whether a cell holds a plain number: an optional sign, digits, at most one
// decimal point, an optional exponent. A thousands separator or a currency
// mark makes it text, which is honest and can be taught later.
bool LooksNumeric(const std::string& cell);

// Whether the first row names the columns: every cell non-empty, none of them
// a number, and no name repeated. A guess, and the page lets it be flipped.
bool LooksLikeHeader(const std::vector<std::vector<std::string>>& rows);

// Parse the text of a file. hint is 0 to sniff the delimiter, or the
// delimiter to force (a .tsv file passes the tab).
Table Parse(const std::string& utf8Text, char hint = 0);

}  // namespace csv
