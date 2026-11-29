#include "csv.h"

#include <algorithm>
#include <cstdint>
#include <utility>

namespace csv {
namespace {

bool IsDelimiter(char c) {
    return c == ',' || c == ';' || c == '\t' || c == '|';
}

// One field of a record: its decoded text and where that text sits in the
// file, plus the whole field the text came from (quotes included) and whether
// the file quoted it. The end map is kept only when the text is not one
// contiguous run.
struct Field {
    std::string text;
    std::uint32_t start = 0;
    std::uint32_t end = 0;
    std::uint32_t fieldStart = 0;
    std::uint32_t fieldEnd = 0;
    bool quoted = false;
    std::vector<std::uint32_t> gapEnds;
};

// One headerless reader over the whole text: a record ends outside quotes,
// and inside them every byte is data, including the delimiters and the line
// ends. A doubled quote is one quote.
class Reader {
public:
    Reader(const std::string& text, char delimiter)
        : text_(text), delimiter_(delimiter) {}

    // The record just read, as bytes of the same text: its first byte, the
    // byte just past its line ending, and where that ending begins. A record
    // at the end of a file with no final break has no ending, and lineEnd
    // equals end then.
    std::uint32_t RecordStart() const { return recordStart_; }
    std::uint32_t RecordEnd() const { return recordEnd_; }
    std::uint32_t RecordLineEnd() const { return lineEnd_; }
    bool RecordHasLineEnd() const { return hasLineEnd_; }

    // False when the text is used up.
    bool ReadRecord(std::vector<Field>* fields) {
        fields->clear();
        if (at_ >= text_.size()) return false;
        recordStart_ = static_cast<std::uint32_t>(at_);

        std::string field;
        // One entry per drawn byte, the source offset it ends at. Kept for
        // every field while it is read and dropped when it is contiguous,
        // so the table only pays for the cells that have a gap.
        std::vector<std::uint32_t> ends;
        std::uint32_t start = static_cast<std::uint32_t>(at_);
        std::uint32_t end = start;
        // The whole field, quotes included, and the file's own quoting
        // choice. Both travel to FieldRange for the edit path.
        std::uint32_t fieldStart = static_cast<std::uint32_t>(at_);
        bool fieldQuoted = false;
        const auto append = [&](char c, std::uint32_t srcEnd) {
            if (ends.empty()) start = static_cast<std::uint32_t>(at_);
            field.push_back(c);
            ends.push_back(srcEnd);
            end = srcEnd;
        };
        const auto finish = [&](std::vector<Field>* out, std::uint32_t fieldEnd) {
            Field done;
            done.start = start;
            done.end = end;
            done.fieldStart = fieldStart;
            done.fieldEnd = fieldEnd;
            done.quoted = fieldQuoted;
            // Contiguous when the drawn bytes cover the whole source span
            // between the first and the last: a doubled quote leaves a
            // byte unaccounted for and makes the map necessary.
            if (end - start != ends.size()) done.gapEnds = ends;
            done.text = std::move(field);
            out->push_back(std::move(done));
            field.clear();
            ends.clear();
            start = end = static_cast<std::uint32_t>(at_);
            fieldQuoted = false;
        };

        bool quoted = false;
        while (at_ < text_.size()) {
            const char c = text_[at_];
            if (quoted) {
                if (c == '"') {
                    if (at_ + 1 < text_.size() && text_[at_ + 1] == '"') {
                        // A doubled quote: two source bytes, one drawn.
                        append('"', static_cast<std::uint32_t>(at_ + 2));
                        at_ += 2;
                        continue;
                    }
                    quoted = false;
                    ++at_;
                    // An empty quoted field keeps the position just past
                    // its opening quote.
                    if (ends.empty()) start = end = static_cast<std::uint32_t>(at_);
                    continue;
                }
                append(c, static_cast<std::uint32_t>(at_ + 1));
                ++at_;
                continue;
            }
            if (c == '"') {
                quoted = true;
                fieldQuoted = true;
                ++at_;
                if (ends.empty()) start = static_cast<std::uint32_t>(at_);
                continue;
            }
            if (c == delimiter_) {
                const std::uint32_t termAt = static_cast<std::uint32_t>(at_);
                ++at_;
                finish(fields, termAt);
                fieldStart = static_cast<std::uint32_t>(at_);
                continue;
            }
            if (c == '\r' || c == '\n') {
                const std::uint32_t termAt = static_cast<std::uint32_t>(at_);
                ++at_;
                if (c == '\r' && at_ < text_.size() && text_[at_] == '\n') ++at_;
                finish(fields, termAt);
                lineEnd_ = termAt;
                recordEnd_ = static_cast<std::uint32_t>(at_);
                hasLineEnd_ = true;
                return true;
            }
            append(c, static_cast<std::uint32_t>(at_ + 1));
            ++at_;
        }
        finish(fields, static_cast<std::uint32_t>(at_));
        lineEnd_ = static_cast<std::uint32_t>(at_);
        recordEnd_ = static_cast<std::uint32_t>(at_);
        hasLineEnd_ = false;
        return true;
    }

private:
    const std::string& text_;
    char delimiter_;
    std::size_t at_ = 0;
    std::uint32_t recordStart_ = 0;
    std::uint32_t recordEnd_ = 0;
    std::uint32_t lineEnd_ = 0;
    bool hasLineEnd_ = false;
};

// The field count most of the first records agree on, and how many records
// agree on it.
void FieldCountMode(const std::string& text, char delimiter,
                    std::size_t* mode, std::size_t* agreed) {
    Reader reader(text, delimiter);
    std::vector<std::size_t> counts;
    std::vector<Field> fields;
    for (int n = 0; n < 20 && reader.ReadRecord(&fields); ++n) {
        if (fields.size() == 1 && fields[0].text.empty()) continue;
        counts.push_back(fields.size());
    }
    *mode = 0;
    *agreed = 0;
    for (std::size_t count : counts) {
        const std::size_t here =
            static_cast<std::size_t>(std::count(counts.begin(), counts.end(),
                                                count));
        if (here > *agreed) {
            *agreed = here;
            *mode = count;
        }
    }
}

bool StartsWith(const std::string& text, const unsigned char* bytes,
                std::size_t size) {
    if (text.size() < size) return false;
    for (std::size_t i = 0; i < size; ++i) {
        if (static_cast<unsigned char>(text[i]) != bytes[i]) return false;
    }
    return true;
}

}  // namespace

char SniffDelimiter(const std::string& utf8Text) {
    const char candidates[] = {',', ';', '\t', '|'};
    char best = ',';
    std::size_t bestAgreed = 0;
    for (char candidate : candidates) {
        std::size_t mode = 0;
        std::size_t agreed = 0;
        FieldCountMode(utf8Text, candidate, &mode, &agreed);
        // One field everywhere is no table at all: the next candidate may
        // still find a real split.
        if (mode < 2) continue;
        if (agreed > bestAgreed) {
            bestAgreed = agreed;
            best = candidate;
        }
    }
    return best;
}

bool LooksNumeric(const std::string& cell) {
    std::size_t begin = 0;
    std::size_t end = cell.size();
    while (begin < end && (cell[begin] == ' ' || cell[begin] == '\t')) ++begin;
    while (end > begin && (cell[end - 1] == ' ' || cell[end - 1] == '\t')) --end;
    if (begin == end) return false;

    std::size_t i = begin;
    if (cell[i] == '+' || cell[i] == '-') ++i;
    bool digits = false;
    bool point = false;
    for (; i < end; ++i) {
        const char c = cell[i];
        if (c >= '0' && c <= '9') {
            digits = true;
            continue;
        }
        if (c == '.' && !point) {
            point = true;
            continue;
        }
        if ((c == 'e' || c == 'E') && digits) {
            ++i;
            if (i < end && (cell[i] == '+' || cell[i] == '-')) ++i;
            bool exponent = false;
            for (; i < end; ++i) {
                if (cell[i] < '0' || cell[i] > '9') return false;
                exponent = true;
            }
            return exponent;
        }
        return false;
    }
    return digits;
}

bool LooksLikeHeader(const std::vector<std::vector<std::string>>& rows) {
    // A data file almost always names its columns, and a header that is
    // missing costs the reader the name and the filter menu. So the first
    // record is a header unless it cannot be one: fewer than two records,
    // no text in it at all, or every filled cell a number (then it is a
    // record like the rest). The strict guess this replaces asked for
    // unique, filled, non-numeric cells and turned real headers down.
    if (rows.size() < 2) return false;
    for (const std::string& cell : rows[0]) {
        if (cell.empty()) continue;
        if (!LooksNumeric(cell)) return true;
    }
    return false;
}

bool FieldAt(const std::string& utf8Text, char delimiter, std::uint32_t at,
             FieldRange* out) {
    if (!IsDelimiter(delimiter)) return false;
    std::string text = utf8Text;
    static const unsigned char kUtf8Bom[] = {0xEF, 0xBB, 0xBF};
    std::uint32_t bomBytes = 0;
    if (StartsWith(text, kUtf8Bom, sizeof(kUtf8Bom))) {
        text.erase(0, 3);
        bomBytes = 3;
    }
    if (at < bomBytes) return false;
    const std::uint32_t target = at - bomBytes;

    Reader reader(text, delimiter);
    std::vector<Field> fields;
    while (reader.ReadRecord(&fields)) {
        for (const Field& field : fields) {
            if (target >= field.fieldStart && target <= field.fieldEnd) {
                if (out) {
                    out->start = field.fieldStart + bomBytes;
                    out->end = field.fieldEnd + bomBytes;
                    out->textStart = field.start + bomBytes;
                    out->textEnd = field.end + bomBytes;
                    out->quoted = field.quoted;
                }
                return true;
            }
        }
        // The record is behind the caret and held no field for it.
        if (!fields.empty() && fields.back().fieldEnd >= target) return false;
    }
    return false;
}

Table Parse(const std::string& utf8Text, char hint) {
    Table table;

    std::string text = utf8Text;
    static const unsigned char kUtf8Bom[] = {0xEF, 0xBB, 0xBF};
    static const unsigned char kUtf16Le[] = {0xFF, 0xFE};
    static const unsigned char kUtf16Be[] = {0xFE, 0xFF};
    static const unsigned char kUtf32Le[] = {0xFF, 0xFE, 0x00, 0x00};
    static const unsigned char kUtf32Be[] = {0x00, 0x00, 0xFE, 0xFF};
    if (StartsWith(text, kUtf32Le, sizeof(kUtf32Le)) ||
        StartsWith(text, kUtf32Be, sizeof(kUtf32Be)) ||
        StartsWith(text, kUtf16Le, sizeof(kUtf16Le)) ||
        StartsWith(text, kUtf16Be, sizeof(kUtf16Be))) {
        table.unsupportedEncoding = true;
        return table;
    }
    // A byte order mark is not text, so it is cut before the reader sees
    // it. The offsets recorded below are returned in the caller's frame,
    // so this shift is added back to every one of them.
    std::uint32_t bomBytes = 0;
    if (StartsWith(text, kUtf8Bom, sizeof(kUtf8Bom))) {
        text.erase(0, 3);
        bomBytes = 3;
    }

    table.delimiter = IsDelimiter(hint) ? hint : SniffDelimiter(text);

    Reader reader(text, table.delimiter);
    std::vector<Field> fields;
    while (reader.ReadRecord(&fields)) {
        // Blank lines before the first record are formatting, not data.
        if (table.rows.empty() && fields.size() == 1 &&
            fields[0].text.empty()) {
            continue;
        }
        ++table.sourceRows;
        if (table.rows.size() >= kMaxRows) {
            table.rowsTruncated = true;
            continue;  // keep counting, so the notice can name the total
        }

        RecordSpan record;
        record.start = reader.RecordStart() + bomBytes;
        record.end = reader.RecordEnd() + bomBytes;
        record.lineEnd = reader.RecordLineEnd() + bomBytes;
        record.hasLineEnd = reader.RecordHasLineEnd();

        std::vector<std::string> row;
        std::vector<CellSource> sources;
        row.reserve((std::min)(fields.size(), kMaxColumns));
        sources.reserve(fields.size());
        for (const Field& field : fields) {
            if (row.size() >= kMaxColumns) {
                table.columnsTruncated = true;
                break;
            }
            std::string cell = field.text;
            CellSource source;
            source.present = true;
            source.start = field.start + bomBytes;
            source.end = field.end + bomBytes;
            if (!field.gapEnds.empty()) {
                source.mapFirst =
                    static_cast<std::uint32_t>(table.gapEnds.size());
                source.mapCount =
                    static_cast<std::uint32_t>(field.gapEnds.size());
                for (std::uint32_t at : field.gapEnds) {
                    table.gapEnds.push_back(at + bomBytes);
                }
            }
            if (cell.size() > kMaxCellBytes) {
                // The cut keeps the head of the cell, so the head of its
                // map is still exact. The drawn text now ends where the
                // kept prefix ends.
                cell.resize(kMaxCellBytes);
                table.cellsTruncated = true;
                if (source.mapCount > 0) {
                    if (source.mapCount > kMaxCellBytes) {
                        table.gapEnds.resize(source.mapFirst + kMaxCellBytes);
                        source.mapCount = kMaxCellBytes;
                    }
                    source.end = table.gapEnds[source.mapFirst +
                                               source.mapCount - 1];
                } else {
                    source.end = source.start + kMaxCellBytes;
                }
            }
            row.push_back(std::move(cell));
            sources.push_back(source);
        }
        table.rows.push_back(std::move(row));
        table.sources.push_back(std::move(sources));
        table.records.push_back(record);
    }

    std::size_t widest = 0;
    for (const std::vector<std::string>& row : table.rows) {
        widest = (std::max)(widest, row.size());
    }
    for (std::vector<std::string>& row : table.rows) row.resize(widest);
    for (std::vector<CellSource>& row : table.sources) row.resize(widest);

    table.hasHeader = LooksLikeHeader(table.rows);
    return table;
}

std::vector<Record> ReadRecords(const std::string& utf8Text, char delimiter) {
    std::vector<Record> out;

    std::string text = utf8Text;
    static const unsigned char kUtf8Bom[] = {0xEF, 0xBB, 0xBF};
    static const unsigned char kUtf16Le[] = {0xFF, 0xFE};
    static const unsigned char kUtf16Be[] = {0xFE, 0xFF};
    static const unsigned char kUtf32Le[] = {0xFF, 0xFE, 0x00, 0x00};
    static const unsigned char kUtf32Be[] = {0x00, 0x00, 0xFE, 0xFF};
    if (StartsWith(text, kUtf32Le, sizeof(kUtf32Le)) ||
        StartsWith(text, kUtf32Be, sizeof(kUtf32Be)) ||
        StartsWith(text, kUtf16Le, sizeof(kUtf16Le)) ||
        StartsWith(text, kUtf16Be, sizeof(kUtf16Be))) {
        return out;
    }
    std::uint32_t bomBytes = 0;
    if (StartsWith(text, kUtf8Bom, sizeof(kUtf8Bom))) {
        text.erase(0, 3);
        bomBytes = 3;
    }

    const char used = IsDelimiter(delimiter) ? delimiter : SniffDelimiter(text);
    Reader reader(text, used);
    std::vector<Field> fields;
    while (reader.ReadRecord(&fields)) {
        // The same leading blank lines Parse skips, so both agree on row zero.
        if (out.empty() && fields.size() == 1 && fields[0].text.empty()) {
            continue;
        }
        Record record;
        record.span.start = reader.RecordStart() + bomBytes;
        record.span.end = reader.RecordEnd() + bomBytes;
        record.span.lineEnd = reader.RecordLineEnd() + bomBytes;
        record.span.hasLineEnd = reader.RecordHasLineEnd();
        for (const Field& field : fields) {
            FieldRange range;
            range.start = field.fieldStart + bomBytes;
            range.end = field.fieldEnd + bomBytes;
            range.textStart = field.start + bomBytes;
            range.textEnd = field.end + bomBytes;
            range.quoted = field.quoted;
            record.fields.push_back(range);
        }
        out.push_back(std::move(record));
    }
    return out;
}

}  // namespace csv
