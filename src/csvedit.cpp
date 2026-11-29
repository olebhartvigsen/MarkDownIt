#include "csvedit.h"

#include <algorithm>
#include <cstddef>
#include <utility>
#include <vector>

#include "csv.h"

namespace csvedit {
namespace {

// One field's text, with the source span each of its bytes came from, so a
// caret in the file maps to a position in the text and a deletion maps back to
// bytes. A doubled quote is two source bytes drawn as one.
struct Decoded {
    std::string text;
    std::vector<std::uint32_t> start;
    std::vector<std::uint32_t> end;
};

Decoded DecodeField(const std::string& text, const csv::FieldRange& field) {
    Decoded out;
    for (std::uint32_t i = field.textStart; i < field.textEnd;) {
        const char c = text[i];
        if (c == '"' && i + 1 < field.textEnd && text[i + 1] == '"') {
            out.text.push_back('"');
            out.start.push_back(i);
            out.end.push_back(i + 2);
            i += 2;
            continue;
        }
        out.text.push_back(c);
        out.start.push_back(i);
        out.end.push_back(i + 1);
        ++i;
    }
    return out;
}

// A field's text as the inside of a quoted field: every quote doubled.
std::string EscapeFieldText(const std::string& text) {
    std::string out;
    out.reserve(text.size());
    for (char c : text) {
        if (c == '"') out.push_back('"');
        out.push_back(c);
    }
    return out;
}

}  // namespace

bool NeedsQuotes(const std::string& text, char delimiter) {
    for (char c : text) {
        if (c == '"' || c == '\r' || c == '\n') return true;
        if (c == delimiter) return true;
    }
    return false;
}

std::string QuoteField(const std::string& text, char delimiter,
                       bool forceQuoted) {
    if (!forceQuoted && !NeedsQuotes(text, delimiter)) return text;
    return "\"" + EscapeFieldText(text) + "\"";
}

bool Insert(const std::string& utf8Text, char delimiter, std::uint32_t caret,
            const std::string& typed, Splice* out) {
    if (!out || typed.empty()) return false;
    csv::FieldRange field;
    if (!csv::FieldAt(utf8Text, delimiter, caret, &field)) return false;
    // A caret between a delimiter and a quote is not in the field's text, so
    // it snaps to the text's own edge instead of writing outside it.
    if (caret < field.textStart) caret = field.textStart;
    if (caret > field.textEnd) caret = field.textEnd;

    const Decoded decoded = DecodeField(utf8Text, field);
    std::size_t at = 0;
    while (at < decoded.text.size() && decoded.end[at] <= caret) ++at;
    // Inside a doubled quote there is no byte boundary to type at, so the
    // field is rewritten rather than spliced between the two quotes.
    const bool insidePair = at < decoded.text.size() && decoded.start[at] < caret;
    const std::string before = decoded.text.substr(0, at);
    const std::string after = decoded.text.substr(at);
    const std::string newText = before + typed + after;

    // The common keystroke: a positional insertion that keeps the field valid
    // with no re-quoting. It coalesces in the undo stack like any typing.
    const bool quotedStaysValid =
        field.quoted && typed.find('"') == std::string::npos;
    if (!insidePair &&
        (quotedStaysValid || (!field.quoted && !NeedsQuotes(newText, delimiter)))) {
        out->offset = caret;
        out->length = 0;
        out->text = typed;
        out->caret = caret + static_cast<std::uint32_t>(typed.size());
        return true;
    }

    // The typed bytes change what the field needs, so the whole field is
    // rewritten from its first quote to its last.
    const bool quoted = field.quoted || NeedsQuotes(newText, delimiter);
    out->offset = field.start;
    out->length = field.end - field.start;
    out->text = QuoteField(newText, delimiter, field.quoted);
    const std::uint32_t prefix =
        static_cast<std::uint32_t>(EscapeFieldText(before + typed).size());
    out->caret = field.start + (quoted ? 1u : 0u) + prefix;
    return true;
}

bool DeleteBefore(const std::string& utf8Text, char delimiter,
                  std::uint32_t caret, Splice* out) {
    if (!out) return false;
    csv::FieldRange field;
    if (!csv::FieldAt(utf8Text, delimiter, caret, &field)) return false;
    if (caret <= field.textStart) return false;
    const Decoded decoded = DecodeField(utf8Text, field);
    std::size_t victim = decoded.start.size();
    for (std::size_t i = 0; i < decoded.start.size(); ++i) {
        if (decoded.start[i] >= caret) break;
        victim = i;
    }
    if (victim == decoded.start.size()) return false;
    out->offset = decoded.start[victim];
    out->length = decoded.end[victim] - decoded.start[victim];
    out->text.clear();
    out->caret = out->offset;
    return true;
}

bool DeleteAfter(const std::string& utf8Text, char delimiter,
                 std::uint32_t caret, Splice* out) {
    if (!out) return false;
    csv::FieldRange field;
    if (!csv::FieldAt(utf8Text, delimiter, caret, &field)) return false;
    if (caret >= field.textEnd) return false;
    const Decoded decoded = DecodeField(utf8Text, field);
    for (std::size_t i = 0; i < decoded.start.size(); ++i) {
        if (decoded.end[i] <= caret) continue;
        out->offset = decoded.start[i];
        out->length = decoded.end[i] - decoded.start[i];
        out->text.clear();
        out->caret = out->offset;
        return true;
    }
    return false;
}

namespace {

// The record that holds `at`: the first whose span contains it, or the last
// record when the caret sits past every ending (the end of the file). -1 when
// there is no record to act on.
int RecordAt(const csv::Table& table, std::uint32_t at) {
    for (std::size_t i = 0; i < table.records.size(); ++i) {
        const csv::RecordSpan& record = table.records[i];
        if (at >= record.start && at < record.end) return static_cast<int>(i);
    }
    if (!table.records.empty() && at >= table.records.back().start) {
        return static_cast<int>(table.records.size() - 1);
    }
    return -1;
}

}  // namespace

bool InsertRecord(const std::string& utf8Text, char delimiter,
                  std::uint32_t at, std::size_t columns, bool before,
                  Splice* out) {
    if (!out || columns == 0) return false;
    const csv::Table table = csv::Parse(utf8Text, delimiter);
    if (table.unsupportedEncoding || table.records.empty()) return false;
    const int index = RecordAt(table, at);
    if (index < 0) return false;
    const csv::RecordSpan& record = table.records[static_cast<std::size_t>(index)];

    // The record's own ending, else the one before it, else LF. The bytes are
    // copied, so a CRLF file stays CRLF and an LF file stays LF.
    std::string ending = "\n";
    if (record.hasLineEnd && record.lineEnd < record.end) {
        ending = utf8Text.substr(record.lineEnd, record.end - record.lineEnd);
    } else {
        for (std::size_t i = table.records.size(); i-- > 0;) {
            const csv::RecordSpan& other = table.records[i];
            if (other.hasLineEnd && other.lineEnd < other.end) {
                ending = utf8Text.substr(other.lineEnd,
                                         other.end - other.lineEnd);
                break;
            }
        }
    }

    const std::string fields(columns > 1 ? columns - 1 : 0, delimiter);
    if (before) {
        out->offset = record.start;
        out->length = 0;
        out->text = fields + ending;
        out->caret = record.start;
        return true;
    }
    if (record.hasLineEnd) {
        out->offset = record.end;
        out->length = 0;
        out->text = fields + ending;
        out->caret = record.end;
        return true;
    }
    // The last record has no break: the new record brings one with it, so
    // the file gains no trailing newline it did not have.
    out->offset = record.end;
    out->length = 0;
    out->text = ending + fields;
    out->caret = record.end + static_cast<std::uint32_t>(ending.size());
    return true;
}

bool RemoveRecord(const std::string& utf8Text, char delimiter,
                  std::uint32_t at, Splice* out) {
    if (!out) return false;
    const csv::Table table = csv::Parse(utf8Text, delimiter);
    if (table.unsupportedEncoding || table.records.empty()) return false;
    const int index = RecordAt(table, at);
    if (index < 0) return false;
    const csv::RecordSpan& record = table.records[static_cast<std::size_t>(index)];
    if (record.end <= record.start) return false;
    out->offset = record.start;
    out->length = record.end - record.start;
    out->text.clear();
    out->caret = record.start;
    return true;
}

namespace {

// The record that holds `at`, from a reader's own list: the first whose span
// contains it, or the last when the caret sits past every ending. -1 when
// there is no record.
int RecordHolding(const std::vector<csv::Record>& records, std::uint32_t at) {
    for (std::size_t i = 0; i < records.size(); ++i) {
        const csv::RecordSpan& span = records[i].span;
        if (at >= span.start && at < span.end) return static_cast<int>(i);
    }
    if (!records.empty() && at >= records.back().span.start) {
        return static_cast<int>(records.size() - 1);
    }
    return -1;
}

// The field that holds `at` inside one record. A caret at a field's end, or
// just before the line ending, still means that field, which is also what
// csv::FieldAt answers for the typing path.
int FieldHolding(const std::vector<csv::FieldRange>& fields, std::uint32_t at) {
    for (std::size_t i = 0; i < fields.size(); ++i) {
        if (at >= fields[i].start && at <= fields[i].end) {
            return static_cast<int>(i);
        }
    }
    if (fields.empty()) return -1;
    if (at >= fields.back().end) return static_cast<int>(fields.size() - 1);
    if (at < fields.front().start) return 0;
    return -1;
}

}  // namespace

bool AddColumn(const std::string& utf8Text, char delimiter, std::uint32_t at,
               bool left, Splice* out) {
    if (!out) return false;
    const std::vector<csv::Record> records =
        csv::ReadRecords(utf8Text, delimiter);
    if (records.empty()) return false;
    for (const csv::Record& record : records) {
        if (record.fields.empty()) return false;
    }
    const int index = RecordHolding(records, at);
    if (index < 0) return false;
    const int column =
        FieldHolding(records[static_cast<std::size_t>(index)].fields, at);
    if (column < 0) return false;

    const std::uint32_t spanStart = records.front().span.start;
    std::string rebuilt;
    std::uint32_t caret = spanStart;
    std::uint32_t cursor = spanStart;
    for (std::size_t i = 0; i < records.size(); ++i) {
        const csv::Record& record = records[i];
        // A short record gains its field at its own end, so no delimiter is
        // ever added for a column the record never had.
        std::uint32_t pos = record.fields.back().end;
        if (static_cast<std::size_t>(column) < record.fields.size()) {
            pos = left ? record.fields[static_cast<std::size_t>(column)].start
                       : record.fields[static_cast<std::size_t>(column)].end;
        }
        rebuilt.append(utf8Text, cursor, pos - cursor);
        cursor = pos;
        const std::uint32_t here =
            spanStart + static_cast<std::uint32_t>(rebuilt.size());
        if (i == static_cast<std::size_t>(index)) {
            // The new field is the bytes between this delimiter and the one
            // that follows it: a caret there is in the empty field.
            caret = left ? here : here + 1;
        }
        rebuilt.push_back(delimiter);
    }
    if (cursor < utf8Text.size()) {
        rebuilt.append(utf8Text, cursor, utf8Text.size() - cursor);
    }
    out->offset = spanStart;
    out->length = static_cast<std::uint32_t>(utf8Text.size()) - spanStart;
    out->text = std::move(rebuilt);
    out->caret = caret;
    return true;
}

bool RemoveColumn(const std::string& utf8Text, char delimiter,
                  std::uint32_t at, Splice* out) {
    if (!out) return false;
    const std::vector<csv::Record> records =
        csv::ReadRecords(utf8Text, delimiter);
    if (records.empty()) return false;
    const int index = RecordHolding(records, at);
    if (index < 0) return false;
    const int column =
        FieldHolding(records[static_cast<std::size_t>(index)].fields, at);
    if (column < 0) return false;

    std::size_t widest = 0;
    for (const csv::Record& record : records) {
        widest = (std::max)(widest, record.fields.size());
    }
    if (widest <= 1) return false;
    // A one-field first record would lose its line, and Parse skips a blank
    // first line: the record would vanish rather than empty out.
    if (column == 0 && records.front().fields.size() == 1) return false;

    const std::uint32_t spanStart = records.front().span.start;
    std::string rebuilt;
    std::uint32_t caret = spanStart;
    bool caretSet = false;
    std::uint32_t cursor = spanStart;
    for (std::size_t i = 0; i < records.size(); ++i) {
        const csv::Record& record = records[i];
        if (record.fields.empty()) return false;
        bool remove = false;
        std::uint32_t delStart = 0;
        std::uint32_t delEnd = 0;
        if (static_cast<std::size_t>(column) < record.fields.size()) {
            remove = true;
            if (column > 0) {
                // The delimiter before the field goes with it.
                delStart = record.fields[static_cast<std::size_t>(column) - 1].end;
                delEnd = record.fields[static_cast<std::size_t>(column)].end;
            } else {
                // The first field takes the delimiter after it; a record with
                // one field has none, so only its bytes go.
                delStart = record.fields[0].start;
                delEnd = record.fields.size() > 1 ? record.fields[1].start
                                                  : record.fields[0].end;
            }
        }
        const std::uint32_t stop = remove ? delStart : record.span.end;
        rebuilt.append(utf8Text, cursor, stop - cursor);
        const std::uint32_t here =
            spanStart + static_cast<std::uint32_t>(rebuilt.size());
        if (i == static_cast<std::size_t>(index) && !caretSet) {
            // The field after the removed one now begins where it began, and
            // a short record's caret keeps its place in its own bytes.
            caret = remove ? here : here + (at - cursor);
            caretSet = true;
        }
        cursor = remove ? delEnd : record.span.end;
    }
    if (cursor < utf8Text.size()) {
        rebuilt.append(utf8Text, cursor, utf8Text.size() - cursor);
    }
    if (caret > spanStart + static_cast<std::uint32_t>(rebuilt.size())) {
        caret = spanStart + static_cast<std::uint32_t>(rebuilt.size());
    }
    out->offset = spanStart;
    out->length = static_cast<std::uint32_t>(utf8Text.size()) - spanStart;
    out->text = std::move(rebuilt);
    out->caret = caret;
    return true;
}

namespace {

// A record's own line ending, else the one before it, else LF. The bytes are
// copied, so a CRLF file stays CRLF and an LF file stays LF.
std::string RecordEnding(const std::string& utf8Text,
                         const std::vector<csv::Record>& records,
                         std::size_t index) {
    const csv::RecordSpan& span = records[index].span;
    if (span.hasLineEnd && span.lineEnd < span.end) {
        return utf8Text.substr(span.lineEnd, span.end - span.lineEnd);
    }
    for (std::size_t i = records.size(); i-- > 0;) {
        const csv::RecordSpan& other = records[i].span;
        if (other.hasLineEnd && other.lineEnd < other.end) {
            return utf8Text.substr(other.lineEnd, other.end - other.lineEnd);
        }
    }
    return "\n";
}

}  // namespace

bool DeleteRange(const std::string& utf8Text, char delimiter,
                 std::uint32_t start, std::uint32_t end, Splice* out) {
    if (!out || end <= start) return false;
    csv::FieldRange first;
    csv::FieldRange last;
    if (!csv::FieldAt(utf8Text, delimiter, start, &first)) return false;
    if (!csv::FieldAt(utf8Text, delimiter, end, &last)) return false;
    // One field only: a selection that crosses a delimiter is refused.
    if (first.start != last.start || first.end != last.end) return false;
    if (start < first.textStart || end > first.textEnd) return false;
    // A doubled quote is two source bytes drawn as one character; a cut
    // through the middle of it would leave a quote nobody typed.
    const Decoded decoded = DecodeField(utf8Text, first);
    const auto boundary = [&](std::uint32_t at) {
        if (at == first.textStart) return true;
        for (std::size_t i = 0; i < decoded.start.size(); ++i) {
            if (decoded.start[i] == at || decoded.end[i] == at) return true;
        }
        return false;
    };
    if (!boundary(start) || !boundary(end)) return false;
    out->offset = start;
    out->length = end - start;
    out->text.clear();
    out->caret = start;
    return true;
}

bool PasteLines(const std::string& utf8Text, char delimiter, std::uint32_t at,
                const std::string& pasted, Splice* out) {
    if (!out || pasted.empty()) return false;
    // The clipboard's line ends become the file's own, and a final break
    // does not add an empty record.
    std::vector<std::string> lines;
    std::string line;
    for (std::size_t i = 0; i < pasted.size(); ++i) {
        const char c = pasted[i];
        if (c == '\r') {
            if (i + 1 < pasted.size() && pasted[i + 1] == '\n') ++i;
            lines.push_back(line);
            line.clear();
            continue;
        }
        if (c == '\n') {
            lines.push_back(line);
            line.clear();
            continue;
        }
        line.push_back(c);
    }
    lines.push_back(line);
    if (lines.size() > 1 && lines.back().empty()) lines.pop_back();

    csv::FieldRange field;
    if (!csv::FieldAt(utf8Text, delimiter, at, &field)) return false;
    const std::vector<csv::Record> records =
        csv::ReadRecords(utf8Text, delimiter);
    const int index = RecordHolding(records, field.start);
    if (index < 0) return false;
    const csv::Record& record = records[static_cast<std::size_t>(index)];
    int column = -1;
    for (std::size_t i = 0; i < record.fields.size(); ++i) {
        if (record.fields[i].start == field.start) {
            column = static_cast<int>(i);
            break;
        }
    }
    if (column < 0) return false;
    std::size_t width = 0;
    for (const csv::Record& other : records) {
        width = (std::max)(width, other.fields.size());
    }

    // The caret's field is the first line, quoted the way the file writes it.
    const std::string first = QuoteField(lines[0], delimiter, field.quoted);
    std::string rebuilt = first;
    std::uint32_t caret =
        field.start + static_cast<std::uint32_t>(first.size());
    // Whatever the record holds after the field, up to its line ending, stays,
    // so a column in the middle of a record keeps its neighbours.
    if (record.span.lineEnd > field.end) {
        rebuilt.append(utf8Text, field.end, record.span.lineEnd - field.end);
    }
    // The record's own line ending, kept bit for bit so the paste does not
    // normalise the file's breaks. A last record with no ending keeps none.
    std::string recordEnding;
    if (record.span.hasLineEnd) {
        recordEnding = utf8Text.substr(record.span.lineEnd,
                                       record.span.end - record.span.lineEnd);
    }
    if (lines.size() > 1) {
        const std::string ending =
            recordEnding.empty()
                ? RecordEnding(utf8Text, records,
                               static_cast<std::size_t>(index))
                : recordEnding;
        for (std::size_t i = 1; i < lines.size(); ++i) {
            rebuilt += ending;
            for (int c = 0; c < column; ++c) rebuilt.push_back(delimiter);
            rebuilt += QuoteField(lines[i], delimiter, false);
            // The caret sits at the end of the field just written, so typing
            // carries on in the same cell.
            caret = field.start + static_cast<std::uint32_t>(rebuilt.size());
            for (std::size_t c = static_cast<std::size_t>(column) + 1; c < width;
                 ++c) {
                rebuilt.push_back(delimiter);
            }
        }
    }
    rebuilt += recordEnding;
    out->offset = field.start;
    out->length = record.span.end - field.start;
    out->text = std::move(rebuilt);
    out->caret = caret;
    return true;
}

}  // namespace csvedit
