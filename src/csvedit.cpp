#include "csvedit.h"

#include <cstddef>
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

}  // namespace csvedit
