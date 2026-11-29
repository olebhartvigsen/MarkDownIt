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
        if (token.kind == json::TokenKind::Punct ||
            token.kind == json::TokenKind::Key) {
            continue;
        }
        const std::uint32_t first = token.offset;
        const std::uint32_t last = token.offset + token.length;
        if (token.kind == json::TokenKind::String) {
            // A string owns the bytes between its quotes: a caret on a quote
            // is outside the text the reader can change.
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
        case json::TokenKind::String: {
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
    // the document unreadable.
    if (!BodyParses(ApplySplice(utf8Text, splice))) return false;
    *out = splice;
    return true;
}

bool DeleteBefore(const std::string& utf8Text, std::uint32_t caret,
                  Splice* out) {
    if (!out) return false;
    json::Token token;
    if (!ValueTokenAt(utf8Text, caret, &token)) return false;

    Splice splice;
    if (token.kind == json::TokenKind::String) {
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
    if (!BodyParses(ApplySplice(utf8Text, splice))) return false;
    *out = splice;
    return true;
}

bool DeleteAfter(const std::string& utf8Text, std::uint32_t caret,
                 Splice* out) {
    if (!out) return false;
    json::Token token;
    if (!ValueTokenAt(utf8Text, caret, &token)) return false;

    Splice splice;
    if (token.kind == json::TokenKind::String) {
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
    if (!BodyParses(ApplySplice(utf8Text, splice))) return false;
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

}  // namespace jsonedit
