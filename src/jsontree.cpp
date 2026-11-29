#include "jsontree.h"

#include <algorithm>
#include <cstddef>

namespace jsontree {
namespace {

bool IsSpaceByte(char c) {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

bool AllSpace(const std::string& text, const json::Token& token) {
    for (std::size_t i = 0; i < token.length; ++i) {
        if (!IsSpaceByte(text[token.offset + i])) return false;
    }
    return true;
}

// A JSON Pointer step for an object key: "~" and "/" are the two bytes
// that would otherwise blur into the step syntax.
std::string ChildPath(const std::string& parent, const std::string& key) {
    std::string step = "/";
    for (char c : key) {
        if (c == '~') step += "~0";
        else if (c == '/') step += "~1";
        else step += c;
    }
    return parent + step;
}

std::string IndexPath(const std::string& parent, std::size_t index) {
    return parent + "[" + std::to_string(index) + "]";
}

// The key text of a Key token, without its quotes. Escapes stay as the
// file wrote them: the value is an identity, not something redrawn.
std::string KeyText(const std::string& text, const json::Token& token) {
    if (token.length < 2) return std::string();
    std::size_t first = token.offset + 1;
    std::size_t last = token.offset + token.length;  // past the closing quote
    if (last > first && text[last - 1] == '"') --last;
    return text.substr(first, last - first);
}

class Scanner {
public:
    Scanner(const std::string& text, uint32_t bodyStart, uint32_t bodyEnd,
            Tree* out)
        : text_(text), bodyStart_(bodyStart), bodyEnd_(bodyEnd), out_(out) {}

    bool Run() {
        out_->tokens = json::Tokenize(text_.substr(
            bodyStart_, bodyEnd_ - bodyStart_));
        // The tokens were made over the body alone, so their offsets are
        // relative; one pass shifts them into the buffer's own bytes.
        for (json::Token& token : out_->tokens) {
            token.offset += bodyStart_;
        }
        SkipSpace();
        if (token_ >= out_->tokens.size()) return false;
        if (!Value(0, std::string(), -1)) return false;
        SkipSpace();
        // Trailing whitespace is all a valid document may add.
        while (token_ < out_->tokens.size() &&
               AllSpace(text_, out_->tokens[token_])) {
            ++token_;
        }
        return token_ >= out_->tokens.size();
    }

private:
    void SkipSpace() {
        while (token_ < out_->tokens.size() &&
               AllSpace(text_, out_->tokens[token_])) {
            ++token_;
        }
    }

    bool At(std::size_t at, char c) {
        if (at >= out_->tokens.size()) return false;
        const json::Token& token = out_->tokens[at];
        return token.length == 1 && text_[token.offset] == c;
    }

    uint32_t LineStart(uint32_t at) const {
        uint32_t i = at;
        while (i > bodyStart_ && text_[i - 1] != '\n') --i;
        return i;
    }

    uint32_t LineEnd(uint32_t at) const {
        uint32_t i = at;
        while (i < bodyEnd_ && text_[i] != '\n') ++i;
        if (i > at && i > bodyStart_ && text_[i - 1] == '\r') --i;
        return i;
    }

    // One row: the line that holds `at`, from its first non-space byte
    // through the end of the drawn text. The indentation is layout, so
    // it is not part of the row's drawn bytes.
    int AddRow(const std::string& path, int parent, int depth, uint32_t at,
               bool container) {
        uint32_t start = LineStart(at);
        while (start < bodyEnd_ && text_[start] == ' ') ++start;
        Row row;
        row.path = path;
        row.parent = parent;
        row.depth = depth;
        row.start = start;
        row.end = LineEnd(at);
        row.container = container;
        out_->rows.push_back(row);
        return static_cast<int>(out_->rows.size() - 1);
    }

    bool Value(int depth, const std::string& path, int parent) {
        if (depth > static_cast<int>(json::kMaxDepth)) return false;
        SkipSpace();
        if (token_ >= out_->tokens.size()) return false;
        if (At(token_, '{')) {
            const int row = AddRow(path, parent, depth,
                                   static_cast<uint32_t>(
                                       out_->tokens[token_].offset),
                                   true);
            ++token_;
            int children = 0;
            SkipSpace();
            if (At(token_, '}')) {
                ++token_;
            } else {
                while (true) {
                    SkipSpace();
                    if (token_ >= out_->tokens.size()) return false;
                    if (out_->tokens[token_].kind != json::TokenKind::Key) {
                        return false;
                    }
                    const std::string key =
                        KeyText(text_, out_->tokens[token_]);
                    ++token_;
                    SkipSpace();
                    if (!At(token_, ':')) return false;
                    ++token_;
                    if (!Value(depth + 1, ChildPath(path, key), row)) {
                        return false;
                    }
                    ++children;
                    SkipSpace();
                    if (At(token_, ',')) {
                        ++token_;
                        continue;
                    }
                    if (At(token_, '}')) {
                        ++token_;
                        break;
                    }
                    return false;
                }
            }
            out_->rows[row].canCollapse = children > 0;
            return true;
        }
        if (At(token_, '[')) {
            const int row = AddRow(path, parent, depth,
                                   static_cast<uint32_t>(
                                       out_->tokens[token_].offset),
                                   true);
            ++token_;
            int children = 0;
            SkipSpace();
            if (At(token_, ']')) {
                ++token_;
            } else {
                while (true) {
                    if (!Value(depth + 1, IndexPath(path, children), row)) {
                        return false;
                    }
                    ++children;
                    SkipSpace();
                    if (At(token_, ',')) {
                        ++token_;
                        continue;
                    }
                    if (At(token_, ']')) {
                        ++token_;
                        break;
                    }
                    return false;
                }
            }
            out_->rows[row].canCollapse = children > 0;
            return true;
        }
        // A scalar: one token, on the line the reader sees it.
        const json::Token& token = out_->tokens[token_];
        if (token.kind == json::TokenKind::Punct) return false;
        AddRow(path, parent, depth, static_cast<uint32_t>(token.offset),
               false);
        ++token_;
        return true;
    }

    const std::string& text_;
    uint32_t bodyStart_ = 0;
    uint32_t bodyEnd_ = 0;
    Tree* out_ = nullptr;
    std::size_t token_ = 0;
};

}  // namespace

bool FenceBody(const std::string& text, uint32_t* start, uint32_t* end) {
    // The synthetic opening fence is the first line of the buffer and
    // reads ```json. A file without one is read as its own body.
    uint32_t bodyStart = 0;
    uint32_t bodyEnd = static_cast<uint32_t>(text.size());
    if (text.compare(0, 7, "```json") == 0) {
        const size_t eol = text.find('\n');
        if (eol == std::string::npos) return false;
        bodyStart = static_cast<uint32_t>(eol + 1);
    }
    // The closing fence is the last ``` at a line start.
    size_t closing = text.rfind("\n```");
    if (closing != std::string::npos &&
        closing + 4 >= bodyStart) {
        uint32_t candidate = static_cast<uint32_t>(closing + 1);
        // Only the fence that closes this body counts, and only when
        // nothing but whitespace follows it.
        bool trailing = true;
        for (size_t k = candidate + 3; k < text.size(); ++k) {
            if (!IsSpaceByte(text[k])) {
                trailing = false;
                break;
            }
        }
        if (trailing) bodyEnd = candidate;
    }
    // Trim the newline that ends the last body line.
    while (bodyEnd > bodyStart && IsSpaceByte(text[bodyEnd - 1]) &&
           text[bodyEnd - 1] != ' ') {
        --bodyEnd;
    }
    if (bodyEnd < bodyStart) return false;
    if (start) *start = bodyStart;
    if (end) *end = bodyEnd;
    return true;
}

Tree Scan(const std::string& text) {
    Tree tree;
    uint32_t bodyStart = 0;
    uint32_t bodyEnd = 0;
    if (!FenceBody(text, &bodyStart, &bodyEnd)) return tree;
    if (bodyEnd <= bodyStart) return tree;
    Scanner scanner(text, bodyStart, bodyEnd, &tree);
    tree.ok = scanner.Run() && !tree.rows.empty();
    return tree;
}

std::vector<Row> VisibleRows(const Tree& tree,
                             const std::set<std::string>& collapsed) {
    std::vector<Row> rows;
    if (!tree.ok) return rows;
    // A row's ancestors are its parent chain, so a folded node hides
    // itself and every row under it, with no path prefix guessing.
    std::vector<char> visible(tree.rows.size(), 0);
    for (std::size_t i = 0; i < tree.rows.size(); ++i) {
        const Row& row = tree.rows[i];
        // A row shows when its parent shows and the parent is open. A
        // folded row keeps its own line and hides what is under it.
        bool shown = true;
        if (row.parent >= 0) {
            const std::size_t parent = static_cast<std::size_t>(row.parent);
            shown = visible[parent] &&
                    !collapsed.count(tree.rows[parent].path);
        }
        visible[i] = shown ? 1 : 0;
        if (shown) rows.push_back(row);
    }
    return rows;
}

}  // namespace jsontree
