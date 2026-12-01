#include "csvdocument.h"

#include <algorithm>
#include <cstdint>

#include "documentfile.h"

namespace csvdoc {
namespace {

// UTF-8 to the UTF-32 the node list holds. A broken sequence becomes U+FFFD
// rather than vanishing, so a file with one bad byte still shows its shape.
std::u32string ToUtf32(const std::string& utf8) {
    std::u32string out;
    out.reserve(utf8.size());
    std::size_t i = 0;
    while (i < utf8.size()) {
        const unsigned char b = static_cast<unsigned char>(utf8[i]);
        uint32_t code = 0;
        std::size_t extra = 0;
        if (b < 0x80) {
            code = b;
        } else if ((b & 0xE0) == 0xC0) {
            code = b & 0x1Fu;
            extra = 1;
        } else if ((b & 0xF0) == 0xE0) {
            code = b & 0x0Fu;
            extra = 2;
        } else if ((b & 0xF8) == 0xF0) {
            code = b & 0x07u;
            extra = 3;
        } else {
            out.push_back(0xFFFD);
            ++i;
            continue;
        }
        std::size_t taken = 0;
        while (taken < extra && i + 1 + taken < utf8.size() &&
               (static_cast<unsigned char>(utf8[i + 1 + taken]) & 0xC0) == 0x80) {
            code = (code << 6) |
                   (static_cast<unsigned char>(utf8[i + 1 + taken]) & 0x3Fu);
            ++taken;
        }
        if (taken < extra) {
            out.push_back(0xFFFD);
            ++i;
            continue;
        }
        out.push_back(static_cast<char32_t>(code));
        i += 1 + extra;
    }
    return out;
}

// 20000 becomes "20,000", so the notice reads like a person wrote it.
std::string Thousands(std::size_t value) {
    std::string digits = std::to_string(value);
    std::string out;
    int since = 0;
    for (std::size_t i = digits.size(); i > 0; --i) {
        out.push_back(digits[i - 1]);
        if (++since == 3 && i > 1) {
            out.push_back(',');
            since = 0;
        }
    }
    std::reverse(out.begin(), out.end());
    return out;
}

// A notice the reader is shown about the file, not text the file holds.
// Its bytes come from the bridge, so it is parked at the end of the
// buffer with no source length: Find, the caret and a click must never
// map it onto bytes a table cell owns. Before this, the notice's text
// mapped onto the first bytes of the file, which made a hidden row's
// text look drawn and put a caret for the notice inside the table.
Node ParagraphOf(const std::string& utf8, std::size_t at) {
    Node node;
    node.block = BlockKind::Paragraph;
    InlineBlock text;
    text.kind = InlineKind::Text;
    text.text = ToUtf32(utf8);
    text.srcOffset = static_cast<uint32_t>(at);
    text.srcLength = 0;
    node.children.push_back(std::move(text));
    node.srcOffset = static_cast<uint32_t>(at);
    node.srcLength = 0;
    node.contentOffset = static_cast<uint32_t>(at);
    node.contentLength = 0;
    return node;
}

// The column count of the widest stored row.
std::size_t ColumnCount(const csv::Table& table) {
    std::size_t columns = 0;
    for (const std::vector<std::string>& row : table.rows) {
        columns = (std::max)(columns, row.size());
    }
    return columns;
}

}  // namespace

bool IsCsvPath(const std::string& pathUtf8) {
    return PathHasExtension(pathUtf8, ".csv") ||
           PathHasExtension(pathUtf8, ".tsv") ||
           PathHasExtension(pathUtf8, ".tab");
}

char DelimiterHintForPath(const std::string& pathUtf8) {
    if (PathHasExtension(pathUtf8, ".tsv") ||
        PathHasExtension(pathUtf8, ".tab")) {
        return '\t';
    }
    return 0;  // a .csv file is comma or semicolon, so it is sniffed
}

char DelimiterOf(const std::string& utf8Text, const std::string& pathUtf8) {
    const char hint = DelimiterHintForPath(pathUtf8);
    if (hint != 0) return hint;
    return csv::SniffDelimiter(utf8Text);
}

std::string NoticeText(const csv::Table& table) {
    if (table.unsupportedEncoding) {
        return "This file is not UTF-8. MarkDownIt cannot read a CSV file in "
               "that encoding yet; save it as UTF-8 to see the table.";
    }
    std::string text;
    if (table.rowsTruncated) {
        text += "Showing the first " + Thousands(csv::kMaxRows) + " of " +
                Thousands(table.sourceRows) + " rows.";
    }
    if (table.columnsTruncated) {
        if (!text.empty()) text += " ";
        text += "Showing the first " + Thousands(csv::kMaxColumns) +
                " columns of each row.";
    }
    if (table.cellsTruncated) {
        if (!text.empty()) text += " ";
        text += "Some cells are longer than one megabyte and are cut short.";
    }
    return text;
}

bool CaretInPaddedCell(const Document& doc, std::uint32_t offset) {
    for (const Node& node : doc.nodes) {
        if (node.block != BlockKind::Table) continue;
        for (const TableRow& row : node.rows) {
            // The padding is always the tail of a row, and it shares its
            // position with the end of the row's last real field. Asking the
            // last cell that covers the offset is therefore the honest
            // answer: at that boundary the reader is closer to the padding.
            const TableCell* covering = nullptr;
            for (const TableCell& cell : row.cells) {
                if (offset >= cell.srcOffset && offset <= cell.srcEnd) {
                    covering = &cell;
                }
            }
            if (covering != nullptr) return covering->padded;
        }
    }
    return false;
}

std::string FilterNotice(const csv::Table& table, std::size_t shownRows,
                         const csvfilter::State& filters) {
    if (!filters.Any()) return std::string();
    const std::size_t total =
        table.hasHeader ? (table.rows.empty() ? 0 : table.rows.size() - 1)
                        : table.rows.size();
    const std::size_t shown =
        table.hasHeader && shownRows > 0 ? shownRows - 1 : shownRows;
    std::string text = "Showing " + Thousands(shown) + " of " +
                       Thousands(total) + " rows";
    // A typed filter names itself, so the reader can see what narrowed the
    // table without opening the menu again.
    std::string typed;
    for (const csvfilter::Filter& filter : filters.filters) {
        if (filter.exact) continue;
        if (!typed.empty()) {
            typed.clear();
            break;
        }
        typed = filter.query;
    }
    if (!typed.empty()) {
        text += ", matching \"" + typed + "\"";
    }
    text += ".";
    if (shown == 0) {
        text += " No row matches every filter; clear one from its column "
                "header to see the table again.";
    }
    return text;
}

Document BuildDocument(const std::string& utf8Text,
                       const std::string& pathUtf8,
                       const csvfilter::State& filters,
                       char delimiter) {
    Document doc;
    const char hint = delimiter != 0 ? delimiter : DelimiterHintForPath(pathUtf8);
    csv::Table table = csv::Parse(utf8Text, hint);
    if (filters.headerOverride) {
        table.hasHeader = filters.hasHeader;
    }

    if (table.unsupportedEncoding) {
        doc.nodes.push_back(ParagraphOf(NoticeText(table), utf8Text.size()));
        return doc;
    }
    if (table.rows.empty()) {
        doc.nodes.push_back(
            ParagraphOf("This file holds no rows.", utf8Text.size()));
        return doc;
    }

    const std::vector<std::size_t> visible =
        csvfilter::VisibleRows(table, filters);

    // The line numbers of a data file are always on, so the document's
    // column is measured once from the file's last line. A file holding a
    // newline inside a quoted field still counts every source line, which
    // is why the count is the buffer's, not the rows'.
    doc.lineNumbers = true;
    std::uint32_t lines = 1;
    for (const char c : utf8Text) {
        if (c == '\n') ++lines;
    }
    doc.sourceMaxLine = lines;

    Node node;
    node.block = BlockKind::Table;
    // A file of data is read in a fixed font, so a column of figures lines up
    // whatever the glyphs above it are. This is the one place it is asked for.
    node.tableMonospace = true;
    node.srcOffset = 0;
    node.srcLength = static_cast<uint32_t>(utf8Text.size());
    node.contentOffset = 0;
    node.contentLength = static_cast<uint32_t>(utf8Text.size());

    const std::size_t columns = ColumnCount(table);
    node.aligns.assign(columns, ColumnAlign::Left);
    // One filter button per column, on the header row's cells. A column the
    // reader has filtered says so, and the header draws its button filled.
    node.tableFilterActive.assign(columns, false);
    for (std::size_t c = 0; c < columns; ++c) {
        node.tableFilterActive[c] = filters.Active(c);
    }

    // The line counter of the rows, advanced once through the buffer as
    // the visible rows walk forward: a data set of twenty thousand rows
    // costs one pass, not one pass per row.
    std::size_t lineScan = 0;
    std::uint32_t lineNo = 1;
    for (const std::size_t r : visible) {
        TableRow row;
        const bool header = table.hasHeader && r == 0;
        // The row's line comes from the range the reader recorded for its
        // first field, so a quoted field holding a newline still shows the
        // line the row starts on rather than the one it ends on.
        if (r < table.sources.size() && !table.sources[r].empty()) {
            const std::uint32_t start = table.sources[r][0].start;
            for (std::size_t i = lineScan;
                 i < start && i < utf8Text.size(); ++i) {
                if (utf8Text[i] == '\n') ++lineNo;
            }
            if (start > lineScan) lineScan = start;
            row.sourceLine = lineNo;
        }
        row.cells.reserve(table.rows[r].size());
        // A record shorter than the widest row is padded to the grid; the
        // padding has no bytes in the file, so it is marked and its position
        // is the end of the row's own last field. The edit path refuses a
        // caret in it rather than guessing a field.
        std::uint32_t lastEnd = 0;
        for (const csv::CellSource& source : table.sources[r]) {
            if (source.present) lastEnd = source.end;
        }
        for (std::size_t c = 0; c < table.rows[r].size(); ++c) {
            const std::string& text = table.rows[r][c];
            TableCell cell;
            cell.text = ToUtf32(text);
            cell.isHeader = header;
            const bool present =
                c < table.sources[r].size() && table.sources[r][c].present;
            if (!present) {
                cell.padded = true;
                cell.srcOffset = lastEnd;
                cell.srcEnd = lastEnd;
                row.cells.push_back(std::move(cell));
                continue;
            }
            // The bytes behind this cell, so Find, the caret and a click
            // reach the cell the reader sees instead of byte zero.
            if (r < table.sources.size() && c < table.sources[r].size()) {
                const csv::CellSource& source = table.sources[r][c];
                cell.srcOffset = source.start;
                cell.srcEnd = source.end;
                if (source.mapCount > 0 &&
                    source.mapFirst + source.mapCount <=
                        table.gapEnds.size()) {
                    // The text is not one contiguous run, so the per code
                    // unit map says where each drawn byte came from: the
                    // index AppendCellMapping and the caret read.
                    std::uint32_t byte = 0;
                    for (char32_t cp : cell.text) {
                        if (byte >= source.mapCount) break;
                        const std::uint32_t unitStart =
                            byte == 0 ? source.start
                                      : table.gapEnds[source.mapFirst + byte - 1];
                        const std::uint32_t unitEnd =
                            table.gapEnds[source.mapFirst + byte];
                        const std::uint32_t units = cp > 0xFFFF ? 2u : 1u;
                        for (std::uint32_t k = 0; k < units; ++k) {
                            cell.u16ToSrc.push_back(unitStart);
                            cell.u16ToSrcEnd.push_back(unitEnd);
                        }
                        byte += cp <= 0x7F ? 1u
                              : cp <= 0x7FF ? 2u
                              : cp <= 0xFFFF ? 3u : 4u;
                    }
                }
            }
            row.cells.push_back(std::move(cell));
        }
        node.rows.push_back(std::move(row));
    }

    // A column of numbers is read with its last digit in line, the way every
    // spreadsheet and data table aligns one: four rows in five is enough to
    // call it numeric, so a stray "n/a" does not turn the column back to text.
    for (std::size_t c = 0; c < columns; ++c) {
        std::size_t filled = 0;
        std::size_t numeric = 0;
        const std::size_t first = table.hasHeader ? 1 : 0;
        for (std::size_t r = first; r < table.rows.size(); ++r) {
            const std::string& cell = table.rows[r][c];
            if (cell.empty()) continue;
            ++filled;
            if (csv::LooksNumeric(cell)) ++numeric;
        }
        if (filled > 0 && numeric * 5 >= filled * 4) {
            node.aligns[c] = ColumnAlign::Right;
        }
    }

    doc.nodes.push_back(std::move(node));

    // Two lines can follow the table: what the caps left out of the file, and
    // what the filters left out of the table. They are one paragraph.
    std::string notice = NoticeText(table);
    const std::string filtered = FilterNotice(table, visible.size(), filters);
    if (!filtered.empty()) {
        if (!notice.empty()) notice += " ";
        notice += filtered;
    }
    if (!notice.empty())
        doc.nodes.push_back(ParagraphOf(notice, utf8Text.size()));
    return doc;
}

Document BuildDocument(const std::string& utf8Text,
                       const std::string& pathUtf8) {
    return BuildDocument(utf8Text, pathUtf8, csvfilter::State{});
}

std::vector<csvfilter::Value> ColumnValues(const std::string& utf8Text,
                                           const std::string& pathUtf8,
                                           std::size_t column,
                                           std::size_t limit) {
    const csv::Table table = csv::Parse(utf8Text, DelimiterHintForPath(pathUtf8));
    return csvfilter::Values(table, column, limit);
}

std::vector<FilterMenuItem> FilterMenu(const std::string& utf8Text,
                                       const std::string& pathUtf8,
                                       std::size_t column,
                                       const csvfilter::State& filters,
                                       std::size_t limit) {
    std::vector<FilterMenuItem> menu;
    FilterMenuItem clear;
    clear.clear = true;
    clear.label = "Show all rows in this column";
    clear.checked = !filters.Active(column);
    menu.push_back(clear);

    const csvfilter::Filter* filter = filters.For(column);
    // A value has to be equal to the cell, and the list stops at `limit`.
    // This row is the way past both: it asks for a piece of text and keeps
    // the rows that contain it, the way a spreadsheet's search box does.
    FilterMenuItem typed;
    typed.prompt = true;
    typed.exact = false;
    typed.checked = filter != nullptr && !filter->exact;
    typed.query = typed.checked ? filter->query : std::string();
    typed.label = typed.checked
                      ? "Filtered by text: \"" + filter->query + "\""
                      : std::string("Filter by text...");
    menu.push_back(typed);
    const std::string foldedQuery =
        filter ? csvfilter::Fold(filter->query) : std::string();
    const std::vector<csvfilter::Value> values =
        ColumnValues(utf8Text, pathUtf8, column, limit);
    for (std::size_t v = 0; v < values.size(); ++v) {
        const csvfilter::Value& value = values[v];
        FilterMenuItem item;
        // A long value is cut for the menu only; the filter uses all of it.
        std::string label = value.text;
        if (label.size() > 48) {
            label.resize(45);
            label += "...";
        }
        if (value.count > 1) label += " (" + std::to_string(value.count) + ")";
        item.label = label;
        item.query = value.text;
        item.exact = true;
        item.checked = filter && filter->exact &&
                       csvfilter::Fold(value.text) == foldedQuery;
        // A divider above the first value, counted from the values and not
        // from the menu, so the prompt row cannot push it away.
        item.separator = v == 0;
        menu.push_back(item);
    }
    return menu;
}

}  // namespace csvdoc
