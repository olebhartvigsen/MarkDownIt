#include "clipboard.h"
#include "dom.h"
#include "layout/text_runs.h"
#include <vector>
#include <algorithm>
#include <climits>
#include <cstdio>
#include <cstring>

const char* kMarkdownFormatName = "MarkDownIt Markdown";

std::string FormattedClipboardPlainText(const std::string& visibleText,
                                        const std::string& markdown) {
    return markdown.empty() ? visibleText : markdown;
}

// --- Escape markdown metacharacters ---
std::string EscapeMarkdown(const std::string& text) {
    std::string out;
    out.reserve(text.size() * 2);
    for (size_t i = 0; i < text.size(); i++) {
        char c = text[i];
        // Markdown permits escaping all ASCII punctuation. Escape it so
        // lists, HTML, entities and automatic links also remain literal.
        const unsigned char byte = static_cast<unsigned char>(c);
        if ((byte >= 0x21 && byte <= 0x2F) ||
            (byte >= 0x3A && byte <= 0x40) ||
            (byte >= 0x5B && byte <= 0x60) ||
            (byte >= 0x7B && byte <= 0x7E)) {
            out += '\\';
        }
        out += c;
    }
    return out;
}

// --- HTML to Markdown converter ---
// A deliberately small tag scanner. No full HTML parser; handles the
// tags a browser actually puts on the clipboard for rich text.

struct HtmlTag {
    std::string name;       // lowercase tag name, e.g. "b", "h1", "a"
    bool closing;           // true for </tag>
    std::string attrs;       // attribute string (for links)
    bool selfClosing;       // <br/>, <hr/>
};

static HtmlTag parseTag(const char* &p, const char* end) {
    HtmlTag tag{};
    p++; // skip <
    if (p < end && *p == '/') { tag.closing = true; p++; }
    while (p < end && *p != ' ' && *p != '>' && *p != '/') {
        tag.name += static_cast<char>(tolower(*p));
        p++;
    }
    // Read attributes until > or />
    while (p < end && *p != '>') {
        if (*p == '/' && p + 1 < end && *(p + 1) == '>') {
            tag.selfClosing = true;
            p += 2;
            return tag;
        }
        tag.attrs += *p;
        p++;
    }
    if (p < end && *p == '>') p++;
    return tag;
}

std::string HtmlToMarkdown(const std::string& html) {
    std::string out;
    const char* p = html.c_str();
    const char* end = p + html.size();

    // Track open formatting tags
    bool inBold = false, inItalic = false, inCode = false;
    bool inPre = false;
    int headingLevel = 0;
    bool atLineStart = true;
    // Stack of hrefs for nested <a> elements; each </a> closes with the
    // href pushed by its opener.
    std::vector<std::string> hrefStack;

    while (p < end) {
        if (*p == '<') {
            HtmlTag tag = parseTag(p, end);

            if (tag.name == "b" || tag.name == "strong") {
                if (tag.closing) { out += "**"; inBold = false; }
                else { out += "**"; inBold = true; }
            } else if (tag.name == "i" || tag.name == "em") {
                if (tag.closing) { out += "*"; inItalic = false; }
                else { out += "*"; inItalic = true; }
            } else if (tag.name == "code") {
                if (tag.closing) { out += "`"; inCode = false; }
                else { out += "`"; inCode = true; }
            } else if (tag.name == "pre") {
                if (tag.closing) { out += "\n```\n"; inPre = false; }
                else { out += "```\n"; inPre = true; }
            } else if (tag.name == "br") {
                out += "\n";
                atLineStart = true;
            } else if (tag.name == "hr") {
                out += "\n---\n";
                atLineStart = true;
            } else if (tag.name.size() == 2 && tag.name[0] == 'h' &&
                       tag.name[1] >= '1' && tag.name[1] <= '6') {
                if (tag.closing) {
                    out += "\n\n";
                    headingLevel = 0;
                } else {
                    headingLevel = tag.name[1] - '0';
                    for (int i = 0; i < headingLevel; i++) out += "#";
                    out += " ";
                }
                atLineStart = false;
            } else if (tag.name == "a") {
                if (tag.closing) {
                    // Close with ](href): pop the href pushed by the opener.
                    std::string href =
                        hrefStack.empty() ? "" : hrefStack.back();
                    if (!hrefStack.empty()) hrefStack.pop_back();
                    out += "](" + href + ")";
                } else {
                    // Extract href from attrs and push it for the closer.
                    std::string href;
                    size_t hpos = tag.attrs.find("href=\"");
                    if (hpos != std::string::npos) {
                        hpos += 6;
                        while (hpos < tag.attrs.size() && tag.attrs[hpos] != '"') {
                            href += tag.attrs[hpos];
                            hpos++;
                        }
                    }
                    hrefStack.push_back(href);
                    out += "[";
                }
            } else if (tag.name == "ul" || tag.name == "ol") {
                if (!tag.closing) out += "\n";
            } else if (tag.name == "li") {
                if (!tag.closing) {
                    if (atLineStart) out += "- ";
                    else out += "\n- ";
                    atLineStart = false;
                } else {
                    out += "\n";
                    atLineStart = true;
                }
            } else if (tag.name == "blockquote") {
                if (!tag.closing) out += "\n> ";
                else out += "\n";
            } else if (tag.name == "p") {
                if (!tag.closing && !out.empty() && out.back() != '\n')
                    out += "\n\n";
                else if (tag.closing)
                    out += "\n\n";
                atLineStart = true;
            } else if (tag.name == "del" || tag.name == "s" || tag.name == "strike") {
                if (tag.closing) out += "~~"; else out += "~~";
            } else if (tag.name == "span" || tag.name == "div") {
                // Ignore: just pass through text
            } else {
                // Unknown tag: skip
            }
            continue;
        }

        // Regular text content
        if (*p == '&') {
            // HTML entity
            if (strncmp(p, "&amp;", 5) == 0) { out += '&'; p += 5; continue; }
            if (strncmp(p, "&lt;", 4) == 0) { out += '<'; p += 4; continue; }
            if (strncmp(p, "&gt;", 4) == 0) { out += '>'; p += 4; continue; }
            if (strncmp(p, "&quot;", 6) == 0) { out += '"'; p += 6; continue; }
            if (strncmp(p, "&nbsp;", 6) == 0) { out += ' '; p += 6; continue; }
            if (strncmp(p, "&#39;", 5) == 0) { out += '\''; p += 5; continue; }
        }

        out += *p;
        if (*p == '\n') atLineStart = true;
        else atLineStart = false;
        p++;
    }

    return out;
}

// --- Markdown selection to HTML ---

static void AppendHtmlEscaped(std::string& out, const std::string& text) {
    for (char c : text) {
        switch (c) {
            case '&': out += "&amp;"; break;
            case '<': out += "&lt;"; break;
            case '>': out += "&gt;"; break;
            case '"': out += "&quot;"; break;
            default: out += c; break;
        }
    }
}

static void AppendInlineHtml(std::string& out, const InlineBlock& child,
                             uint32_t start, uint32_t end) {
    const uint32_t childStart = child.srcOffset;
    const uint32_t childEnd = childStart + child.srcLength;
    if (childEnd <= start || childStart >= end) return;

    const std::string text = layout::Utf32ToUtf8(child.text);
    const size_t from = static_cast<size_t>(
        std::max<uint32_t>(start, childStart) - childStart);
    const size_t until = static_cast<size_t>(
        std::min<uint32_t>(end, childEnd) - childStart);
    std::string selected = (from < text.size())
        ? text.substr(from, std::min(text.size(), until) - from) : std::string();
    if (selected.empty() && child.kind != InlineKind::LineBreak) return;

    if (child.kind == InlineKind::LineBreak) {
        out += "<br>";
        return;
    }
    const bool link = child.kind == InlineKind::Link && !child.url.empty();
    if (link) {
        out += "<a href=\"";
        AppendHtmlEscaped(out, child.url);
        out += "\">";
    }
    if (child.strong) out += "<strong>";
    if (child.em) out += "<em>";
    if (child.strike) out += "<del>";
    if (child.code) out += "<code>";
    AppendHtmlEscaped(out, selected);
    if (child.code) out += "</code>";
    if (child.strike) out += "</del>";
    if (child.em) out += "</em>";
    if (child.strong) out += "</strong>";
    if (link) out += "</a>";
}

std::string MarkdownSelectionToHtml(const Document& document,
                                    uint32_t start, uint32_t end) {
    if (start >= end) return {};
    std::string out;
    for (const Node& node : document.nodes) {
        const uint32_t nodeStart = node.srcOffset;
        const uint32_t nodeEnd = nodeStart + node.srcLength;
        if (nodeEnd <= start || nodeStart >= end) continue;

        if (node.block == BlockKind::Table) {
            out += "<table>";
            for (const TableRow& row : node.rows) {
                out += "<tr>";
                for (const TableCell& cell : row.cells) {
                    out += cell.isHeader ? "<th>" : "<td>";
                    AppendHtmlEscaped(out, layout::Utf32ToUtf8(cell.text));
                    out += cell.isHeader ? "</th>" : "</td>";
                }
                out += "</tr>";
            }
            out += "</table>";
            continue;
        }
        if (node.block == BlockKind::CodeBlock ||
            node.block == BlockKind::MermaidFlowchart ||
            node.block == BlockKind::MermaidPie ||
            node.block == BlockKind::MermaidSequence ||
            node.block == BlockKind::MermaidGantt ||
            node.block == BlockKind::MermaidState) {
            out += "<pre><code>";
            AppendHtmlEscaped(out, layout::Utf32ToUtf8(node.raw));
            out += "</code></pre>";
            continue;
        }

        const char* open = "<p>";
        const char* close = "</p>";
        if (node.block == BlockKind::Heading) {
            static const char* opens[] = {
                "<h1>", "<h2>", "<h3>", "<h4>", "<h5>", "<h6>"
            };
            static const char* closes[] = {
                "</h1>", "</h2>", "</h3>", "</h4>", "</h5>", "</h6>"
            };
            const int index = std::clamp(node.level, 1, 6) - 1;
            open = opens[index];
            close = closes[index];
        } else if (node.block == BlockKind::List) {
            open = node.ordered ? "<ol><li>" : "<ul><li>";
            close = node.ordered ? "</li></ol>" : "</li></ul>";
        } else if (node.block == BlockKind::BlockQuote) {
            open = "<blockquote><p>";
            close = "</p></blockquote>";
        } else if (node.block == BlockKind::ThematicBreak) {
            out += "<hr>";
            continue;
        }

        std::string body;
        for (const InlineBlock& child : node.children)
            AppendInlineHtml(body, child, start, end);
        if (body.empty()) continue;
        out += open;
        out += body;
        out += close;
    }
    return out;
}

std::string HtmlClipboardPayload(const std::string& fragment) {
    const std::string startMarker = "<!--StartFragment-->";
    const std::string endMarker = "<!--EndFragment-->";
    const std::string shell =
        "<html><body><div>" + startMarker + fragment + endMarker +
        "</div></body></html>";

    auto withOffsets = [&](size_t value, char (&buffer)[64]) {
        std::snprintf(buffer, sizeof(buffer), "%s%010zu", "", value);
        return std::string(buffer);
    };
    char startHtml[64]{};
    char endHtml[64]{};
    char startFragment[64]{};
    char endFragment[64]{};
    const size_t headerProbe = std::string(
        "Version:1.0\r\nStartHTML:0000000000\r\nEndHTML:0000000000\r\n"
        "StartFragment:0000000000\r\nEndFragment:0000000000\r\n").size();
    const size_t startHtmlValue =  headerProbe;
    const size_t endHtmlValue = startHtmlValue + shell.size();
    const size_t fragmentStart = headerProbe +
        shell.find(startMarker) + startMarker.size();
    const size_t fragmentEnd = headerProbe + shell.find(endMarker);
    return "Version:1.0\r\nStartHTML:" + withOffsets(startHtmlValue, startHtml) +
        "\r\nEndHTML:" + withOffsets(endHtmlValue, endHtml) +
        "\r\nStartFragment:" + withOffsets(fragmentStart, startFragment) +
        "\r\nEndFragment:" + withOffsets(fragmentEnd, endFragment) +
        "\r\n" + shell;
}

// --- Clipboard text filtering ---

std::string FilterClipboardControlChars(const std::string& text,
                                        bool keepNewlines) {
    std::string out;
    out.reserve(text.size());
    for (char c : text) {
        const unsigned char byte = static_cast<unsigned char>(c);
        if (byte < 0x20 && c != '\t' && !(keepNewlines && c == '\n')) continue;
        out += c;
    }
    return out;
}

// --- Line ending normalizers, shared by every platform store ---

std::string NormalizeToCrlf(const std::string& text) {
    std::string out;
    out.reserve(text.size() + text.size() / 16);
    for (size_t i = 0; i < text.size(); ++i) {
        unsigned char c = static_cast<unsigned char>(text[i]);
        if (c == 0x0D) {
            out.push_back(static_cast<char>(0x0D));
            if (i + 1 >= text.size() ||
                static_cast<unsigned char>(text[i + 1]) != 0x0A) {
                out.push_back(static_cast<char>(0x0A));
            }
        } else if (c == 0x0A) {
            out.push_back(static_cast<char>(0x0D));
            out.push_back(static_cast<char>(0x0A));
        } else {
            out.push_back(text[i]);
        }
    }
    return out;
}

std::string NormalizeToLf(const std::string& text) {
    std::string out;
    out.reserve(text.size());
    for (size_t i = 0; i < text.size(); ++i) {
        unsigned char c = static_cast<unsigned char>(text[i]);
        if (c == 0x0D) {
            if (i + 1 < text.size() &&
                static_cast<unsigned char>(text[i + 1]) == 0x0A) {
                ++i;
            }
            out.push_back(static_cast<char>(0x0A));
        } else {
            out.push_back(text[i]);
        }
    }
    return out;
}
