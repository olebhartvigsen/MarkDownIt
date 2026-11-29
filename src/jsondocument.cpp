#include "jsondocument.h"

#include <algorithm>
#include <cstdint>

#include "documentfile.h"

namespace jsondoc {
namespace {

// A notice the reader is shown about the file, not text the file holds.
// Its bytes come from the bridge, so it is parked past the end of the
// buffer with no source length: Find, the caret and a click must never
// map it onto a row's bytes (the rule csvdoc's notices follow).
Node NoticeOf(const std::string& utf8, std::size_t at) {
    Node node;
    node.block = BlockKind::Paragraph;
    InlineBlock text;
    text.kind = InlineKind::Text;
    // UTF-8 to the UTF-32 the node list holds; a broken byte shows as
    // U+FFFD rather than vanishing.
    std::size_t i = 0;
    while (i < utf8.size()) {
        const unsigned char b = static_cast<unsigned char>(utf8[i]);
        std::size_t extra = 0;
        uint32_t code = 0;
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
            text.text.push_back(0xFFFD);
            ++i;
            continue;
        }
        std::size_t taken = 0;
        while (taken < extra && i + 1 + taken < utf8.size() &&
               (static_cast<unsigned char>(utf8[i + 1 + taken]) & 0xC0) ==
                   0x80) {
            code = (code << 6) |
                   (static_cast<unsigned char>(utf8[i + 1 + taken]) & 0x3Fu);
            ++taken;
        }
        if (taken < extra) {
            text.text.push_back(0xFFFD);
            ++i;
            continue;
        }
        text.text.push_back(static_cast<char32_t>(code));
        i += 1 + extra;
    }
    text.srcOffset = static_cast<uint32_t>(at);
    text.srcLength = 0;
    node.children.push_back(std::move(text));
    node.srcOffset = static_cast<uint32_t>(at);
    node.srcLength = 0;
    node.contentOffset = static_cast<uint32_t>(at);
    node.contentLength = 0;
    return node;
}

JsonInk InkOf(json::TokenKind kind) {
    switch (kind) {
        case json::TokenKind::Key: return JsonInk::Key;
        case json::TokenKind::String: return JsonInk::String;
        case json::TokenKind::Number: return JsonInk::Number;
        case json::TokenKind::Literal: return JsonInk::Literal;
        case json::TokenKind::Punct: break;
    }
    return JsonInk::Punct;
}

}  // namespace

bool IsJsonPath(const std::string& pathUtf8) {
    return PathHasExtension(pathUtf8, ".json");
}

bool BuildDocument(const std::string& utf8Text,
                   const jsontree::ViewState& view, Document* out) {
    if (!out) return false;
    const jsontree::Tree tree = jsontree::Scan(utf8Text);
    if (!tree.ok) return false;
    const std::vector<jsontree::Row> rows =
        jsontree::VisibleRows(tree, view.collapsed);

    Document doc;
    doc.sourceSize = static_cast<uint32_t>(utf8Text.size());

    // The tokens are in buffer order and the rows are too, so one walk
    // over the tokens serves every row: no row re-scans the file.
    std::size_t token = 0;
    std::size_t drawn = 0;
    // One walk over the buffer answers the source line of every row start,
    // so a row's number is the line it begins on and nothing renumbers.
    std::size_t line = 1;
    std::size_t lineCursor = 0;
    for (const jsontree::Row& row : rows) {
        if (drawn >= kMaxRows) break;
        if (row.end <= row.start) continue;
        while (token < tree.tokens.size() &&
               tree.tokens[token].offset + tree.tokens[token].length <=
                   row.start) {
            ++token;
        }
        Node node;
        node.block = BlockKind::JsonRow;
        node.jsonPath = row.path;
        node.jsonDepth = row.depth;
        node.jsonCanCollapse = row.canCollapse;
        node.jsonCollapsed = view.Collapsed(row.path);
        for (; lineCursor < row.start; ++lineCursor) {
            if (utf8Text[lineCursor] == '\n') ++line;
        }
        node.sourceLine = static_cast<uint32_t>(line);
        node.srcOffset = row.start;
        node.srcLength = row.end - row.start;
        node.contentOffset = row.start;
        node.contentLength = row.end - row.start;
        for (std::size_t i = token;
             i < tree.tokens.size() && tree.tokens[i].offset < row.end; ++i) {
            const json::Token& tok = tree.tokens[i];
            const uint32_t start =
                (std::max)(static_cast<uint32_t>(tok.offset), row.start);
            const uint32_t end = (std::min)(
                static_cast<uint32_t>(tok.offset + tok.length), row.end);
            if (end <= start) continue;
            JsonSpan span;
            span.text = utf8Text.substr(start, end - start);
            span.srcOffset = start;
            span.srcLength = end - start;
            span.ink = InkOf(tok.kind);
            node.jsonSpans.push_back(std::move(span));
        }
        if (node.jsonSpans.empty()) continue;
        doc.nodes.push_back(std::move(node));
        ++drawn;
    }
    if (doc.nodes.empty()) return false;
    doc.lineNumbers = true;
    doc.sourceMaxLine = static_cast<uint32_t>(
        1 + std::count(utf8Text.begin(), utf8Text.end(), '\n'));
    if (rows.size() > kMaxRows) {
        doc.nodes.push_back(NoticeOf(
            "This file holds more values than the viewer draws at once; "
            "showing the first " + std::to_string(kMaxRows) +
                " rows. Fold a node to reach the rest.",
            utf8Text.size()));
    }
    *out = std::move(doc);
    return true;
}

}  // namespace jsondoc
