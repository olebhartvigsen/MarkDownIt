#include "jsonedit.h"

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <cstdio>
#include <vector>

#include "jsontree.h"

namespace jsonedit {
namespace {

// The fence body of a .json buffer, the bytes the tree is scanned from.
std::string BodyText(const std::string& utf8Text, std::uint32_t* start) {
    std::uint32_t bodyStart = 0;
    std::uint32_t bodyEnd = 0;
    if (!jsontree::FenceBody(utf8Text, &bodyStart, &bodyEnd)) return std::string();
    if (start) *start = bodyStart;
    if (bodyEnd <= bodyStart) return std::string();
    return utf8Text.substr(bodyStart, bodyEnd - bodyStart);
}

std::string ApplySplice(const std::string& text, const Splice& splice) {
    std::string out = text;
    if (splice.offset > out.size()) return out;
    const std::size_t length =
        (std::min)(static_cast<std::size_t>(splice.length),
                   out.size() - splice.offset);
    out.replace(splice.offset, length, splice.text);
    return out;
}

bool BodyParses(const std::string& utf8Text);

// Decodes the inner bytes of a key token so two spellings of one name
// compare equal: `\u00e9` and the UTF-8 bytes are the same key.
std::string DecodeKeyText(const std::string& inner) {
    std::string out;
    for (std::size_t i = 0; i < inner.size();) {
        if (inner[i] != '\\' || i + 1 >= inner.size()) {
            out += inner[i++];
            continue;
        }
        const char e = inner[i + 1];
        i += 2;
        switch (e) {
            case '"': out += '"'; break;
            case '\\': out += '\\'; break;
            case '/': out += '/'; break;
            case 'b': out += '\b'; break;
            case 'f': out += '\f'; break;
            case 'n': out += '\n'; break;
            case 'r': out += '\r'; break;
            case 't': out += '\t'; break;
            case 'u': {
                if (i + 4 <= inner.size()) {
                    unsigned int v = 0;
                    for (int k = 0; k < 4; ++k) {
                        const char h = inner[i + k];
                        v <<= 4;
                        if (h >= '0' && h <= '9') v |= static_cast<unsigned int>(h - '0');
                        else if (h >= 'a' && h <= 'f') v |= static_cast<unsigned int>(h - 'a' + 10);
                        else if (h >= 'A' && h <= 'F') v |= static_cast<unsigned int>(h - 'A' + 10);
                    }
                    i += 4;
                    if (v <= 0x7F) out += static_cast<char>(v);
                    else if (v <= 0x7FF) {
                        out += static_cast<char>(0xC0 | (v >> 6));
                        out += static_cast<char>(0x80 | (v & 0x3F));
                    } else {
                        out += static_cast<char>(0xE0 | (v >> 12));
                        out += static_cast<char>(0x80 | ((v >> 6) & 0x3F));
                        out += static_cast<char>(0x80 | (v & 0x3F));
                    }
                }
                break;
            }
            default: out += e; break;
        }
    }
    return out;
}

// Whether every direct member of the object has a distinct name. A rename
// that would make two members share a name is refused: the tree would draw
// two rows with one path, and the second value could never be reached
// (owner requirement, plan 2026-11-29).
bool KeysAreUnique(const std::string& utf8Text, const Container& container) {
    if (!container.isObject || container.children.size() < 2) return true;
    std::uint32_t bodyStart = 0;
    const std::string body = BodyText(utf8Text, &bodyStart);
    if (body.empty()) return true;
    std::vector<json::Token> tokens = json::Tokenize(body);
    for (json::Token& token : tokens) token.offset += bodyStart;
    std::vector<std::string> keys;
    for (const auto& child : container.children) {
        for (const json::Token& token : tokens) {
            if (token.kind != json::TokenKind::Key ||
                token.offset != child.first) {
                continue;
            }
            const std::string inner = utf8Text.substr(
                token.offset + 1, token.length > 2 ? token.length - 2 : 0);
            keys.push_back(DecodeKeyText(inner));
            break;
        }
    }
    for (std::size_t i = 0; i < keys.size(); ++i) {
        for (std::size_t j = i + 1; j < keys.size(); ++j) {
            if (keys[i] == keys[j]) return false;
        }
    }
    return true;
}

// The rule that makes a key edit as safe as a scalar one: the edited body
// must still parse, and the object it names must still have distinct keys.
bool KeyEditIsLegal(const std::string& utf8Text, const Splice& splice,
                    std::uint32_t caret) {
    const std::string edited = ApplySplice(utf8Text, splice);
    if (!BodyParses(edited)) return false;
    Container container;
    if (ContainerAt(edited, caret, &container) && container.isObject) {
        if (!KeysAreUnique(edited, container)) return false;
    }
    return true;
}

bool BodyParses(const std::string& utf8Text) {
    return json::Parse(BodyText(utf8Text, nullptr)).ok;
}

bool IsDigit(char c) {
    return c >= '0' && c <= '9';
}

// A complete RFC 8259 number, which is also what json::Parse accepts, so a
// token that is one number before the splice is one number after it.
bool IsNumber(const std::string& s) {
    std::size_t i = 0;
    const std::size_t n = s.size();
    if (i < n && s[i] == '-') ++i;
    if (i >= n) return false;
    if (s[i] == '0') {
        ++i;
    } else if (s[i] >= '1' && s[i] <= '9') {
        while (i < n && IsDigit(s[i])) ++i;
    } else {
        return false;
    }
    if (i < n && s[i] == '.') {
        ++i;
        if (i >= n || !IsDigit(s[i])) return false;
        while (i < n && IsDigit(s[i])) ++i;
    }
    if (i < n && (s[i] == 'e' || s[i] == 'E')) {
        ++i;
        if (i < n && (s[i] == '+' || s[i] == '-')) ++i;
        if (i >= n || !IsDigit(s[i])) return false;
        while (i < n && IsDigit(s[i])) ++i;
    }
    return i == n;
}

bool IsLiteralText(const std::string& s) {
    return s == "true" || s == "false" || s == "null";
}

// The byte after the character unit that starts at `at` inside a string's
// inner text: an escape sequence is two bytes (six for \uXXXX), anything
// else is one UTF-8 code point.
std::uint32_t UnitEnd(const std::string& text, std::uint32_t at,
                      std::uint32_t end) {
    if (at >= end) return end;
    if (text[at] == '\\' && at + 1 < end) {
        if (text[at + 1] == 'u' && at + 6 <= end) return at + 6;
        return at + 2;
    }
    const unsigned char c = static_cast<unsigned char>(text[at]);
    std::uint32_t width = 1;
    if ((c & 0xE0) == 0xC0) width = 2;
    else if ((c & 0xF0) == 0xE0) width = 3;
    else if ((c & 0xF8) == 0xF0) width = 4;
    if (at + width > end) width = 1;
    return at + width;
}

// Whether the caret sits between two character units of the string's inner
// text, so a typed byte can go in without splitting an escape or a code
// point.
bool IsUnitBoundary(const std::string& text, std::uint32_t begin,
                    std::uint32_t end, std::uint32_t at) {
    for (std::uint32_t i = begin; i < end;) {
        const std::uint32_t next = UnitEnd(text, i, end);
        if (at > i && at < next) return false;
        i = next;
    }
    return true;
}

// The character unit that ends at `at`, as a [start, end) pair. False when
// no unit ends there.
bool UnitEndingAt(const std::string& text, std::uint32_t begin,
                  std::uint32_t end, std::uint32_t at,
                  std::uint32_t* start) {
    for (std::uint32_t i = begin; i < end;) {
        const std::uint32_t next = UnitEnd(text, i, end);
        if (next == at) {
            if (start) *start = i;
            return true;
        }
        if (i >= at) break;
        i = next;
    }
    return false;
}

}  // namespace

bool ValueTokenAt(const std::string& utf8Text, std::uint32_t at,
                  json::Token* out) {
    if (!out) return false;
    std::uint32_t bodyStart = 0;
    const std::string body = BodyText(utf8Text, &bodyStart);
    if (body.empty()) return false;
    std::vector<json::Token> tokens = json::Tokenize(body);
    for (json::Token& token : tokens) token.offset += bodyStart;
    for (const json::Token& token : tokens) {
        if (token.kind == json::TokenKind::Punct) continue;
        const std::uint32_t first = token.offset;
        const std::uint32_t last = token.offset + token.length;
        if (token.kind == json::TokenKind::String ||
            token.kind == json::TokenKind::Key) {
            // A string and a key own the bytes between their quotes: a caret
            // on a quote is outside the text the reader can change.
            if (at <= first || at >= last) continue;
        } else if (at < first || at > last) {
            continue;
        }
        *out = token;
        return true;
    }
    return false;
}

std::string EscapeFragment(const std::string& typed) {
    std::string out;
    out.reserve(typed.size());
    for (char raw : typed) {
        const unsigned char c = static_cast<unsigned char>(raw);
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", c);
                    out += buf;
                } else {
                    out.push_back(raw);
                }
                break;
        }
    }
    return out;
}

bool Insert(const std::string& utf8Text, std::uint32_t caret,
            const std::string& typed, Splice* out) {
    if (!out || typed.empty()) return false;
    json::Token token;
    if (!ValueTokenAt(utf8Text, caret, &token)) return false;

    Splice splice;
    switch (token.kind) {
        case json::TokenKind::String:
        case json::TokenKind::Key: {
            const std::uint32_t begin = token.offset + 1;
            const std::uint32_t end = token.offset + token.length - 1;
            if (!IsUnitBoundary(utf8Text, begin, end, caret)) return false;
            splice.offset = caret;
            splice.length = 0;
            splice.text = EscapeFragment(typed);
            splice.caret = caret + static_cast<std::uint32_t>(splice.text.size());
            break;
        }
        case json::TokenKind::Number: {
            const std::string value = utf8Text.substr(
                token.offset, caret - token.offset);
            const std::string rest = utf8Text.substr(
                caret, token.offset + token.length - caret);
            // A caret at the value's first byte retypes the value, which is
            // what a reader means by clicking a number and typing another
            // one; it is one splice and one undo step.
            if (caret == token.offset && IsNumber(typed)) {
                splice.offset = token.offset;
                splice.length = token.length;
                splice.text = typed;
                splice.caret =
                    token.offset + static_cast<std::uint32_t>(typed.size());
                break;
            }
            if (!IsNumber(value + typed + rest)) return false;
            splice.offset = caret;
            splice.length = 0;
            splice.text = typed;
            splice.caret = caret + static_cast<std::uint32_t>(typed.size());
            break;
        }
        case json::TokenKind::Literal: {
            // The same retype rule a number follows: a complete literal
            // typed at the token's first byte is the new value.
            if (caret == token.offset && IsLiteralText(typed)) {
                splice.offset = token.offset;
                splice.length = token.length;
                splice.text = typed;
                splice.caret =
                    token.offset + static_cast<std::uint32_t>(typed.size());
                break;
            }
            // A complete number at the token's first byte names a number,
            // which is how a value the reader just added as `null` becomes
            // one: the literal has no intermediate spelling either, so the
            // choice retypes the whole token (plan slice 6, the add path).
            if (caret == token.offset && IsNumber(typed)) {
                splice.offset = token.offset;
                splice.length = token.length;
                splice.text = typed;
                splice.caret =
                    token.offset + static_cast<std::uint32_t>(typed.size());
                break;
            }
            const std::string value = utf8Text.substr(
                token.offset, caret - token.offset);
            const std::string rest = utf8Text.substr(
                caret, token.offset + token.length - caret);
            if (IsLiteralText(value + typed + rest)) {
                splice.offset = caret;
                splice.length = 0;
                splice.text = typed;
                splice.caret = caret + static_cast<std::uint32_t>(typed.size());
                break;
            }
            // No literal has a valid intermediate spelling, so one keystroke
            // picks it: t, f and n name exactly one keyword each.
            std::string chosen;
            if (typed.size() == 1 && typed[0] == 't') chosen = "true";
            else if (typed.size() == 1 && typed[0] == 'f') chosen = "false";
            else if (typed.size() == 1 && typed[0] == 'n') chosen = "null";
            else return false;
            splice.offset = token.offset;
            splice.length = token.length;
            splice.text = chosen;
            splice.caret =
                token.offset + static_cast<std::uint32_t>(chosen.size());
            break;
        }
        default:
            return false;
    }

    // The last word: the body must still parse, so a splice can never make
    // the document unreadable. A key edit additionally must not leave two
    // members with one name.
    const bool legal = token.kind == json::TokenKind::Key
                           ? KeyEditIsLegal(utf8Text, splice, splice.caret)
                           : BodyParses(ApplySplice(utf8Text, splice));
    if (!legal) return false;
    *out = splice;
    return true;
}

bool DeleteBefore(const std::string& utf8Text, std::uint32_t caret,
                  Splice* out) {
    if (!out) return false;
    json::Token token;
    if (!ValueTokenAt(utf8Text, caret, &token)) return false;

    Splice splice;
    if (token.kind == json::TokenKind::String ||
        token.kind == json::TokenKind::Key) {
        const std::uint32_t begin = token.offset + 1;
        const std::uint32_t end = token.offset + token.length - 1;
        if (caret <= begin || caret > end) return false;
        std::uint32_t start = 0;
        if (!UnitEndingAt(utf8Text, begin, end, caret, &start)) return false;
        splice.offset = start;
        splice.length = caret - start;
        splice.caret = start;
    } else if (token.kind == json::TokenKind::Number) {
        if (caret <= token.offset) return false;
        const std::string value = utf8Text.substr(
            token.offset, caret - token.offset - 1);
        const std::string rest = utf8Text.substr(
            caret, token.offset + token.length - caret);
        if (!IsNumber(value + rest)) return false;
        splice.offset = caret - 1;
        splice.length = 1;
        splice.caret = caret - 1;
    } else {
        // A shorter literal is not a literal; the first-letter rule above is
        // how one becomes another.
        return false;
    }
    const bool legal = token.kind == json::TokenKind::Key
                           ? KeyEditIsLegal(utf8Text, splice, splice.caret)
                           : BodyParses(ApplySplice(utf8Text, splice));
    if (!legal) return false;
    *out = splice;
    return true;
}

bool DeleteAfter(const std::string& utf8Text, std::uint32_t caret,
                 Splice* out) {
    if (!out) return false;
    json::Token token;
    if (!ValueTokenAt(utf8Text, caret, &token)) return false;

    Splice splice;
    if (token.kind == json::TokenKind::String ||
        token.kind == json::TokenKind::Key) {
        const std::uint32_t begin = token.offset + 1;
        const std::uint32_t end = token.offset + token.length - 1;
        if (caret < begin || caret >= end) return false;
        const std::uint32_t next = UnitEnd(utf8Text, caret, end);
        splice.offset = caret;
        splice.length = next - caret;
        splice.caret = caret;
    } else if (token.kind == json::TokenKind::Number) {
        if (caret >= token.offset + token.length) return false;
        const std::string value = utf8Text.substr(
            token.offset, caret - token.offset);
        const std::string rest = utf8Text.substr(
            caret + 1, token.offset + token.length - caret - 1);
        if (!IsNumber(value + rest)) return false;
        splice.offset = caret;
        splice.length = 1;
        splice.caret = caret;
    } else {
        return false;
    }
    const bool legal = token.kind == json::TokenKind::Key
                           ? KeyEditIsLegal(utf8Text, splice, splice.caret)
                           : BodyParses(ApplySplice(utf8Text, splice));
    if (!legal) return false;
    *out = splice;
    return true;
}

bool Validate(const std::string& utf8Text, std::string* error) {
    if (error) error->clear();
    const json::ParseResult parsed = json::Parse(BodyText(utf8Text, nullptr));
    if (!parsed.ok) {
        if (error) *error = parsed.error;
        return false;
    }
    return true;
}

namespace {

bool IsSpaceToken(const std::string& text, const json::Token& token) {
    for (std::size_t i = 0; i < token.length; ++i) {
        const char c = text[token.offset + i];
        if (c != ' ' && c != '\t' && c != '\r' && c != '\n') return false;
    }
    return true;
}

bool IsPunct(const std::string& text, const json::Token& token, char c) {
    return token.length == 1 && text[token.offset] == c;
}

// Walks the token list and records the innermost container that holds the
// caret. Children are parsed before their parent, so the first match is the
// deepest one.
class ContainerWalk {
public:
    ContainerWalk(const std::string& text, const std::vector<json::Token>& tokens,
                  std::uint32_t at, Container* best, bool* found)
        : text_(text), tokens_(tokens), at_(at), best_(best), found_(found) {}

    bool Run() {
        std::size_t i = 0;
        std::uint32_t start = 0;
        std::uint32_t end = 0;
        if (!Value(i, 0, &start, &end)) return false;
        return *found_;
    }

private:
    void SkipSpace(std::size_t* i) const {
        while (*i < tokens_.size() && IsSpaceToken(text_, tokens_[*i])) ++*i;
    }

    // One value at tokens_[i]; start and end are the first and the last byte.
    bool Value(std::size_t& i, int depth, std::uint32_t* start,
               std::uint32_t* end) {
        SkipSpace(&i);
        if (i >= tokens_.size()) return false;
        const json::Token token = tokens_[i];
        if (IsPunct(text_, token, '{') || IsPunct(text_, token, '[')) {
            Container container;
            container.isObject = IsPunct(text_, token, '{');
            container.open = static_cast<std::uint32_t>(token.offset);
            container.depth = depth;
            ++i;
            SkipSpace(&i);
            if (i >= tokens_.size()) return false;
            const char closer = container.isObject ? '}' : ']';
            if (IsPunct(text_, tokens_[i], closer)) {
                container.close = static_cast<std::uint32_t>(tokens_[i].offset);
                ++i;
            } else {
                while (true) {
                    SkipSpace(&i);
                    if (i >= tokens_.size()) return false;
                    std::uint32_t childStart = 0;
                    if (container.isObject) {
                        if (tokens_[i].kind != json::TokenKind::Key) return false;
                        childStart = static_cast<std::uint32_t>(tokens_[i].offset);
                        ++i;
                        SkipSpace(&i);
                        if (i >= tokens_.size() || !IsPunct(text_, tokens_[i], ':')) {
                            return false;
                        }
                        ++i;
                    }
                    std::uint32_t valueStart = 0;
                    std::uint32_t valueEnd = 0;
                    if (!Value(i, depth + 1, &valueStart, &valueEnd)) return false;
                    container.children.push_back(
                        std::make_pair(container.isObject ? childStart : valueStart,
                                       valueEnd));
                    SkipSpace(&i);
                    if (i >= tokens_.size()) return false;
                    if (IsPunct(text_, tokens_[i], ',')) {
                        ++i;
                        continue;
                    }
                    if (IsPunct(text_, tokens_[i], closer)) {
                        container.close = static_cast<std::uint32_t>(tokens_[i].offset);
                        ++i;
                        break;
                    }
                    return false;
                }
            }
            if (!*found_ && at_ >= container.open && at_ <= container.close) {
                *best_ = container;
                *found_ = true;
            }
            *start = container.open;
            *end = container.close;
            return true;
        }
        if (token.kind == json::TokenKind::Punct) return false;
        *start = static_cast<std::uint32_t>(token.offset);
        *end = static_cast<std::uint32_t>(token.offset + token.length - 1);
        ++i;
        return true;
    }

    const std::string& text_;
    const std::vector<json::Token>& tokens_;
    std::uint32_t at_;
    Container* best_;
    bool* found_;
};

std::string LineEndingOf(const std::string& text) {
    return text.find("\r\n") != std::string::npos ? "\r\n" : "\n";
}

std::uint32_t LineStartOf(const std::string& text, std::uint32_t at) {
    std::uint32_t i = at;
    while (i > 0 && text[i - 1] != '\n') --i;
    return i;
}

// The byte just past the line break that ends the line holding `at`.
std::uint32_t LineBreakEnd(const std::string& text, std::uint32_t at) {
    const std::size_t found = text.find('\n', at);
    if (found == std::string::npos) return 0;
    return static_cast<std::uint32_t>(found + 1);
}

bool AddToList(const std::string& utf8Text, std::uint32_t at, bool member,
               Splice* out) {
    if (!out) return false;
    Container container;
    if (!ContainerAt(utf8Text, at, &container)) return false;
    if (container.isObject != member) return false;
    const std::string ending = LineEndingOf(utf8Text);
    const std::uint32_t lineStart = LineStartOf(utf8Text, container.open);
    std::uint32_t indentEnd = lineStart;
    while (indentEnd < utf8Text.size() && utf8Text[indentEnd] == ' ') ++indentEnd;
    const std::string outer(indentEnd - lineStart, ' ');
    const std::string childIndent = outer + "  ";
    // A new member starts with an empty key and a null value, so the caret
    // lands between the key's quotes and the reader types the name in one
    // run. Every intermediate body parses, which is what lets one splice be
    // the whole operation.
    const std::string item = member ? "\"\"" + std::string(": null") : "null";
    const std::string opener = container.isObject ? "{" : "[";
    const std::string closer = container.isObject ? "}" : "]";

    Splice splice;
    if (container.children.empty()) {
        // An empty container on one line becomes a two line one, so the
        // scanner keeps its one value per line shape.
        splice.offset = container.open;
        splice.length = container.close - container.open + 1;
        splice.text = opener + ending + childIndent + item + ending + outer +
                      closer;
        splice.caret = container.open + 1 +
                       static_cast<std::uint32_t>(ending.size() +
                                                  childIndent.size()) +
                       (member ? 1u : 0u);
    } else {
        // After the last member's bytes, before its line ending.
        const std::uint32_t pos = container.children.back().second + 1;
        splice.offset = pos;
        splice.length = 0;
        splice.text = "," + ending + childIndent + item;
        splice.caret = pos + 1 +
                       static_cast<std::uint32_t>(ending.size() +
                                                  childIndent.size()) +
                       (member ? 1u : 0u);
    }
    if (!BodyParses(ApplySplice(utf8Text, splice))) return false;
    *out = splice;
    return true;
}

bool RemoveFromList(const std::string& utf8Text, std::uint32_t at, bool member,
                    Splice* out) {
    if (!out) return false;
    Container container;
    if (!ContainerAt(utf8Text, at, &container)) return false;
    if (container.isObject != member) return false;
    if (container.children.empty()) return false;
    int index = -1;
    for (std::size_t i = 0; i < container.children.size(); ++i) {
        // The caret one byte past a value is where typing leaves it, and
        // that byte still belongs to the member's own line.
        if (at >= container.children[i].first &&
            at <= container.children[i].second + 1) {
            index = static_cast<int>(i);
        }
    }
    if (index < 0) return false;

    Splice splice;
    if (container.children.size() == 1) {
        // The only child: the container keeps its line, empty.
        splice.offset = container.open;
        splice.length = container.close - container.open + 1;
        splice.text = container.isObject ? "{}" : "[]";
        splice.caret = container.open + 1;
    } else if (static_cast<std::size_t>(index) + 1 ==
               container.children.size()) {
        // The last child: the comma before it goes with it, so the member
        // before becomes the last one.
        const std::uint32_t from = container.children[static_cast<std::size_t>(index) - 1].second + 1;
        const std::uint32_t to = LineBreakEnd(
            utf8Text, container.children[static_cast<std::size_t>(index)].second);
        if (to == 0 || to <= from || to < 2) return false;
        // The comma goes, the child's line goes, and one line break stays so
        // the container's closing line keeps its own line.
        const std::string ending =
            (utf8Text[to - 1] == '\n' && utf8Text[to - 2] == '\r') ? "\r\n"
                                                                    : "\n";
        splice.offset = from;
        splice.length = to - from;
        splice.text = ending;
        splice.caret = from;
    } else {
        // A middle child: its line goes, indentation and comma included, and
        // the line after it moves up.
        const std::uint32_t from = LineStartOf(
            utf8Text, container.children[static_cast<std::size_t>(index)].first);
        const std::uint32_t to = LineStartOf(
            utf8Text, container.children[static_cast<std::size_t>(index) + 1].first);
        if (to <= from) return false;
        splice.offset = from;
        splice.length = to - from;
        splice.text.clear();
        splice.caret = from;
    }
    if (!BodyParses(ApplySplice(utf8Text, splice))) return false;
    *out = splice;
    return true;
}

}  // namespace

bool ContainerAt(const std::string& utf8Text, std::uint32_t at,
                 Container* out) {
    if (!out) return false;
    std::uint32_t bodyStart = 0;
    const std::string body = BodyText(utf8Text, &bodyStart);
    if (body.empty()) return false;
    std::vector<json::Token> tokens = json::Tokenize(body);
    for (json::Token& token : tokens) token.offset += bodyStart;
    Container best;
    bool found = false;
    ContainerWalk walk(utf8Text, tokens, at, &best, &found);
    if (!walk.Run() || !found) return false;
    *out = best;
    return true;
}

bool AddMember(const std::string& utf8Text, std::uint32_t at, Splice* out) {
    return AddToList(utf8Text, at, true, out);
}

bool AddElement(const std::string& utf8Text, std::uint32_t at, Splice* out) {
    return AddToList(utf8Text, at, false, out);
}

bool RemoveMember(const std::string& utf8Text, std::uint32_t at, Splice* out) {
    return RemoveFromList(utf8Text, at, true, out);
}

bool RemoveElement(const std::string& utf8Text, std::uint32_t at, Splice* out) {
    return RemoveFromList(utf8Text, at, false, out);
}

bool MemberKey(const std::string& utf8Text, std::uint32_t at,
               json::Token* out) {
    if (!out) return false;
    Container container;
    if (!ContainerAt(utf8Text, at, &container)) return false;
    if (!container.isObject || container.children.empty()) return false;
    std::uint32_t keyAt = 0;
    bool found = false;
    for (const auto& child : container.children) {
        // One byte past the value counts too: that is where typing leaves
        // the caret, and it is still the member's own line.
        if (at >= child.first && at <= child.second + 1) {
            keyAt = child.first;
            found = true;
        }
    }
    if (!found) return false;
    std::uint32_t bodyStart = 0;
    const std::string body = BodyText(utf8Text, &bodyStart);
    if (body.empty()) return false;
    for (const json::Token& token : json::Tokenize(body)) {
        if (token.kind == json::TokenKind::Key &&
            token.offset + bodyStart == keyAt) {
            *out = token;
            out->offset += bodyStart;
            return true;
        }
    }
    return false;
}

}  // namespace jsonedit
