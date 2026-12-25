// The shared layout of a fenced code block, plan Batch 3.2 step 5.
// Ported from the two renderers, which held the same rules twice: the
// raw text loses its trailing CR/LF run, every kept character goes out
// run as ONE monospace sequence, optionally split by a lightweight syntax
// lexer, and the theme adds the code pad and rounded card behind it.

#include "layout/document_layout.h"
#include "layout/text_runs.h"
#include "json.h"

#include <algorithm>
#include <cctype>
#include <string>
#include <string_view>
#include <vector>

namespace layout {

namespace {

enum class CodeTokenKind { Plain, Keyword, String, Number, Literal, Comment };

struct CodeToken {
    size_t offset = 0;
    size_t length = 0;
    CodeTokenKind kind = CodeTokenKind::Plain;
};

enum class CodeLanguage { CLike, Python, Shell, PowerShell, Sql };

bool AsciiAlpha(unsigned char c) {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_';
}

bool AsciiDigit(unsigned char c) { return c >= '0' && c <= '9'; }

bool IsIdentifier(unsigned char c) { return AsciiAlpha(c) || AsciiDigit(c); }

bool StartsWith(const std::string& text, size_t at, std::string_view value) {
    return at <= text.size() && text.compare(at, value.size(), value) == 0;
}

std::string LowerLanguage(std::string lang) {
    std::transform(lang.begin(), lang.end(), lang.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return lang;
}

bool RecognizedLanguage(const std::string& original, CodeLanguage* language) {
    const std::string lang = LowerLanguage(original);
    if (lang == "c" || lang == "cpp" || lang == "c++" || lang == "cc" ||
        lang == "cxx" || lang == "h" || lang == "hpp" || lang == "objc" ||
        lang == "objective-c" || lang == "csharp" || lang == "cs" ||
        lang == "java" || lang == "javascript" || lang == "js" ||
        lang == "typescript" || lang == "ts" || lang == "jsx" ||
        lang == "tsx" || lang == "go" || lang == "rust" || lang == "rs" ||
        lang == "swift" || lang == "kotlin" || lang == "kt") {
        *language = CodeLanguage::CLike;
        return true;
    }
    if (lang == "python" || lang == "py") {
        *language = CodeLanguage::Python;
        return true;
    }
    if (lang == "shell" || lang == "sh" || lang == "bash" ||
        lang == "zsh") {
        *language = CodeLanguage::Shell;
        return true;
    }
    if (lang == "powershell" || lang == "ps1" || lang == "pwsh") {
        *language = CodeLanguage::PowerShell;
        return true;
    }
    if (lang == "sql") {
        *language = CodeLanguage::Sql;
        return true;
    }
    return false;
}

bool IsWord(std::string_view value,
            const std::string_view* words, size_t count) {
    return std::find(words, words + count, value) != words + count;
}

bool IsKeyword(std::string_view word, CodeLanguage language) {
    static constexpr std::string_view kCLike[] = {
        "abstract", "as", "async", "auto", "await", "bool", "boolean",
        "break", "byte", "case", "catch", "char", "class", "const",
        "constexpr", "continue", "default", "delete", "do", "double",
        "dynamic", "else", "enum", "explicit", "export", "extends",
        "extern", "final", "finally", "float", "for", "friend", "from",
        "func", "function", "goto", "if", "implements", "import", "in",
        "instanceof", "int", "interface", "internal", "is", "let", "long",
        "namespace", "new", "operator", "override", "package", "private",
        "protected", "public", "readonly", "ref", "return", "sealed",
        "short", "signed", "sizeof", "static", "struct", "super", "switch",
        "synchronized", "template", "this", "throw", "throws", "trait",
        "try", "typedef", "typename", "typeof", "unsigned", "using", "var",
        "virtual", "void", "volatile", "while", "with", "yield"
    };
    static constexpr std::string_view kPython[] = {
        "and", "as", "assert", "async", "await", "break", "class",
        "continue", "def", "del", "elif", "else", "except", "finally",
        "for", "from", "global", "if", "import", "in", "is", "lambda",
        "match", "nonlocal", "not", "or", "pass", "raise", "return",
        "try", "while", "with", "yield"
    };
    static constexpr std::string_view kShell[] = {
        "case", "do", "done", "elif", "else", "esac", "export", "fi",
        "for", "function", "if", "in", "local", "readonly", "select",
        "then", "time", "until", "while", "case", "coproc"
    };
    static constexpr std::string_view kPowerShell[] = {
        "begin", "break", "catch", "class", "continue", "data", "define",
        "do", "dynamicparam", "else", "elseif", "end", "exit", "filter",
        "finally", "for", "foreach", "from", "function", "hidden", "if",
        "in", "param", "process", "return", "static", "switch", "throw",
        "trap", "try", "until", "using", "while", "workflow"
    };
    static constexpr std::string_view kSql[] = {
        "all", "alter", "and", "as", "asc", "begin", "between", "by",
        "case", "commit", "create", "cross", "delete", "desc", "distinct",
        "drop", "else", "end", "exists", "false", "from", "full", "group",
        "having", "in", "inner", "insert", "into", "is", "join", "left",
        "like", "limit", "not", "null", "offset", "on", "or", "order",
        "outer", "right", "rollback", "select", "set", "table", "then",
        "true", "union", "unique", "update", "using", "values", "view",
        "when", "where", "with"
    };

    switch (language) {
        case CodeLanguage::CLike:
            return IsWord(word, kCLike, sizeof(kCLike) / sizeof(kCLike[0]));
        case CodeLanguage::Python:
            return IsWord(word, kPython, sizeof(kPython) / sizeof(kPython[0]));
        case CodeLanguage::Shell:
            return IsWord(word, kShell, sizeof(kShell) / sizeof(kShell[0]));
        case CodeLanguage::PowerShell:
            return IsWord(word, kPowerShell, sizeof(kPowerShell) / sizeof(kPowerShell[0]));
        case CodeLanguage::Sql:
            return IsWord(word, kSql, sizeof(kSql) / sizeof(kSql[0]));
    }
    return false;
}

bool IsLiteral(std::string_view word, CodeLanguage language) {
    static constexpr std::string_view kCommon[] = {
        "true", "false", "null", "nil", "none", "undefined", "nan", "inf"
    };
    static constexpr std::string_view kPowerShell[] = {
        "$true", "$false", "$null"
    };
    return IsWord(word, kCommon, sizeof(kCommon) / sizeof(kCommon[0])) ||
        (language == CodeLanguage::PowerShell &&
         IsWord(word, kPowerShell, sizeof(kPowerShell) / sizeof(kPowerShell[0])));
}

void AppendToken(std::vector<CodeToken>& tokens, size_t start, size_t end,
                 CodeTokenKind kind) {
    if (end <= start) return;
    if (!tokens.empty() && tokens.back().kind == kind &&
        tokens.back().offset + tokens.back().length == start) {
        tokens.back().length += end - start;
        return;
    }
    tokens.push_back({start, end - start, kind});
}

std::vector<CodeToken> TokenizeCode(const std::string& code,
                                    CodeLanguage language) {
    std::vector<CodeToken> tokens;
    tokens.reserve(code.size() / 4u + 1u);
    size_t at = 0;
    size_t plain = 0;
    while (at < code.size()) {
        const char current = code[at];
        if (language == CodeLanguage::CLike && current == '/' &&
            at + 1 < code.size() && code[at + 1] == '/') {
            AppendToken(tokens, plain, at, CodeTokenKind::Plain);
            size_t end = code.find('\n', at + 2);
            if (end == std::string::npos) end = code.size();
            AppendToken(tokens, at, end, CodeTokenKind::Comment);
            at = plain = end;
            continue;
        }
        if (language == CodeLanguage::CLike && StartsWith(code, at, "/*")) {
            AppendToken(tokens, plain, at, CodeTokenKind::Plain);
            size_t end = code.find("*/", at + 2);
            end = end == std::string::npos ? code.size() : end + 2;
            AppendToken(tokens, at, end, CodeTokenKind::Comment);
            at = plain = end;
            continue;
        }
        if ((language == CodeLanguage::Python || language == CodeLanguage::Shell ||
             language == CodeLanguage::PowerShell) && current == '#') {
            AppendToken(tokens, plain, at, CodeTokenKind::Plain);
            size_t end = code.find('\n', at + 1);
            if (end == std::string::npos) end = code.size();
            AppendToken(tokens, at, end, CodeTokenKind::Comment);
            at = plain = end;
            continue;
        }
        if (language == CodeLanguage::Sql && StartsWith(code, at, "--")) {
            AppendToken(tokens, plain, at, CodeTokenKind::Plain);
            size_t end = code.find('\n', at + 2);
            if (end == std::string::npos) end = code.size();
            AppendToken(tokens, at, end, CodeTokenKind::Comment);
            at = plain = end;
            continue;
        }
        if (current == '"' || current == '\'' || current == '`') {
            AppendToken(tokens, plain, at, CodeTokenKind::Plain);
            const char quote = current;
            size_t end = at + 1;
            while (end < code.size()) {
                if (code[end] == '\\' && end + 1 < code.size()) {
                    end += 2;
                    continue;
                }
                if (code[end++] == quote) break;
                if ((language == CodeLanguage::PowerShell ||
                     language == CodeLanguage::CLike) && code[end - 1] == '\n') break;
            }
            AppendToken(tokens, at, end, CodeTokenKind::String);
            at = plain = end;
            continue;
        }

        const bool digit = AsciiDigit(static_cast<unsigned char>(current));
        const bool prefixedNumber = (current == '.') && at + 1 < code.size() &&
            AsciiDigit(static_cast<unsigned char>(code[at + 1]));
        if (digit || prefixedNumber) {
            AppendToken(tokens, plain, at, CodeTokenKind::Plain);
            size_t end = at;
            bool dotted = current == '.';
            ++end;
            while (end < code.size()) {
                const char next = code[end];
                const unsigned char c = static_cast<unsigned char>(next);
                if (IsIdentifier(c) || c == '_') {
                    ++end;
                    continue;
                }
                if (next == '.' && !dotted) {
                    dotted = true;
                    ++end;
                    continue;
                }
                if ((next == '+' || next == '-') && end > at &&
                    (code[end - 1] == 'e' || code[end - 1] == 'E' ||
                     code[end - 1] == 'p' || code[end - 1] == 'P')) {
                    ++end;
                    continue;
                }
                break;
            }
            AppendToken(tokens, at, end, CodeTokenKind::Number);
            at = plain = end;
            continue;
        }

        const bool identifier = AsciiAlpha(static_cast<unsigned char>(current)) ||
            (language == CodeLanguage::PowerShell && current == '$');
        if (identifier) {
            AppendToken(tokens, plain, at, CodeTokenKind::Plain);
            size_t end = at + 1;
            while (end < code.size() &&
                   IsIdentifier(static_cast<unsigned char>(code[end]))) ++end;
            if (current == '$' && end == at + 1 && end < code.size() &&
                code[end] == ':') ++end;
            std::string word = code.substr(at, end - at);
            std::transform(word.begin(), word.end(), word.begin(), [](unsigned char c) {
                return static_cast<char>(std::tolower(c));
            });
            CodeTokenKind kind = CodeTokenKind::Plain;
            if (IsLiteral(word, language)) {
                kind = CodeTokenKind::Literal;
            } else if (IsKeyword(word, language)) {
                kind = CodeTokenKind::Keyword;
            }
            AppendToken(tokens, at, end, kind);
            at = plain = end;
            continue;
        }
        ++at;
    }
    AppendToken(tokens, plain, code.size(), CodeTokenKind::Plain);
    return tokens;
}

platform::Color ColorFor(CodeTokenKind kind, const platform::Color& ink,
                         const platform::Color& comment,
                         const platform::Color& keyword,
                         const platform::Color& string,
                         const platform::Color& number,
                         const platform::Color& literal) {
    switch (kind) {
        case CodeTokenKind::Keyword: return keyword;
        case CodeTokenKind::String: return string;
        case CodeTokenKind::Number: return number;
        case CodeTokenKind::Literal: return literal;
        case CodeTokenKind::Comment: return comment;
        case CodeTokenKind::Plain: break;
    }
    return ink;
}

}  // namespace

std::vector<platform::GlyphRun> CodeBlockRuns(const std::string& code,
                                              const std::string& lang,
                                              const LayoutMetrics& m,
                                              const Palette& pal) {
    // One run of the full trimmed text, normally: the line breaks stay
    // inside it and the engine owns both the breaks at them and the
    // wrap at the card's inner width. A ```json fence splits that one
    // run into several runs instead, one per json::Token, each
    // carrying its own ink colour; every byte is still covered and
    // still in order, so this changes nothing about wrapping or line
    // breaking, only which colour rides each run.
    std::vector<platform::GlyphRun> runs;
    if (code.empty()) return runs;
    const platform::Color ink = ToColor(pal.textPrimary);
    if (lang == "json") {
        const platform::Color keyColor = ToColor(pal.jsonKey);
        const platform::Color stringColor = ToColor(pal.jsonString);
        const platform::Color numberColor = ToColor(pal.jsonNumber);
        const platform::Color literalColor = ToColor(pal.jsonLiteral);
        for (const json::Token& tok : json::Tokenize(code)) {
            platform::GlyphRun run;
            run.text = code.substr(tok.offset, tok.length);
            run.font = fontSpecific(m.codeFontSize, false, false, true,
                                    kCodeFont);
            platform::Color c = ink;
            switch (tok.kind) {
                case json::TokenKind::Key: c = keyColor; break;
                case json::TokenKind::String: c = stringColor; break;
                case json::TokenKind::Number: c = numberColor; break;
                case json::TokenKind::Literal: c = literalColor; break;
                case json::TokenKind::Punct: c = ink; break;
            }
            run.color = c;
            runs.push_back(std::move(run));
        }
    } else {
        CodeLanguage language = CodeLanguage::CLike;
        if (RecognizedLanguage(lang, &language)) {
            const platform::Color commentColor = ToColor(pal.textMuted);
            const platform::Color keywordColor = ToColor(pal.jsonKey);
            const platform::Color stringColor = ToColor(pal.jsonString);
            const platform::Color numberColor = ToColor(pal.jsonNumber);
            const platform::Color literalColor = ToColor(pal.jsonLiteral);
            for (const CodeToken& token : TokenizeCode(code, language)) {
                platform::GlyphRun run;
                run.text = code.substr(token.offset, token.length);
                run.font = fontSpecific(m.codeFontSize, false, false, true,
                                        kCodeFont);
                run.color = ColorFor(token.kind, ink, commentColor,
                                     keywordColor, stringColor, numberColor,
                                     literalColor);
                runs.push_back(std::move(run));
            }
            return runs;
        }
        platform::GlyphRun run;
        run.text = code;
        run.font = fontSpecific(m.codeFontSize, false, false, true,
                                kCodeFont);
        run.color = ink;
        runs.push_back(std::move(run));
    }
    return runs;
}

LaidBlock LayoutCodeBlock(const LayoutCtx& ctx, const Node& node,
                          uint32_t nodeIndex, float* y) {
    const LayoutInput& in = *ctx.in;
    const LayoutMetrics& m = *in.metrics;
    LaidBlock block;
    block.kind = BlockKind::CodeBlock;
    block.nodeIndex = nodeIndex;
    block.x = 0.0f;
    block.width = in.contentWidth;
    block.srcOffset = node.contentOffset;

    // The trailing CR/LF run is trimmed, the trim both renderers apply
    // before measuring, on the UTF-32 raw itself.
    std::u32string raw = node.raw;
    while (!raw.empty() && (raw.back() == U'\n' || raw.back() == U'\r')) {
        raw.pop_back();
    }
    const std::string code = Utf32ToUtf8(raw);
    // The drawn bytes decide the block's source length, so the trailing
    // trim shows up in the caret range instead of node.contentLength.
    block.srcLength = static_cast<uint32_t>(code.size());

    const float wrap = in.contentWidth - 2.0f * m.codePad;
    if (wrap <= 0.0f) {
        // No inner width at all: the Windows measure pass guards the
        // same way and charges nothing for the block.
        block.y = *y;
        return block;
    }

    // One run of the full trimmed text, normally: the line breaks stay
    // inside it and the engine owns both the breaks at them and the
    // wrap at the card's inner width. A ```json fence splits that one
    // run into several runs instead, one per json::Token, each
    // carrying its own ink colour; every byte is still covered and
    // still in order, so this changes nothing about wrapping or line
    // breaking, only which colour rides each run.
    const std::vector<platform::GlyphRun> runs =
        CodeBlockRuns(code, node.lang, m, *in.palette);

    std::vector<platform::TextLine> lines =
        in.engine->MeasureWrapped(runs, wrap, 0.0f);
    ApplyLineSpacing(&lines, m.codeFontSize, m.codeLineHeight, in.zoom,
                     in.engine);

    float blockH = 2.0f * m.codePad;
    for (const platform::TextLine& line : lines) blockH += line.height;

    // The card, first in paint order: the theme's muted surface over
    // the full column width, the corner radius the theme names.
    // A style with a card border paints it first, as a slightly larger
    // card in the border colour, so no port needs a stroke primitive.
    if (m.codeBorderWidth > 0.0f) {
        display::FillRoundedRect edge;
        edge.rect.x = 0.0f;
        edge.rect.y = *y;
        edge.rect.width = in.contentWidth;
        edge.rect.height = blockH;
        edge.radius = m.codeRadius;
        edge.color = ToColor(in.palette->codeBorder);
        ctx.list->items.push_back(edge);
    }
    const float edgeW = m.codeBorderWidth;
    display::FillRoundedRect card;
    card.rect.x = edgeW;
    card.rect.y = *y + edgeW;
    card.rect.width = in.contentWidth - 2.0f * edgeW;
    card.rect.height = blockH - 2.0f * edgeW;
    card.radius = m.codeRadius > edgeW ? m.codeRadius - edgeW : 0.0f;
    card.color = ToColor(in.palette->codeBg);
    ctx.list->items.push_back(card);

    // One code pad in from the card's edge, the lines stacked by the
    // line-box heights. The line's source bytes walk contiguously from
    // the content offset, the code mapping's own rule.
    float lineY = *y + m.codePad;
    uint32_t src = node.contentOffset;
    for (const platform::TextLine& line : lines) {
        display::Text item;
        item.x = m.codePad;
        item.top = lineY;
        item.line = line;
        item.srcOffset = src;
        for (const platform::GlyphRun& run : line.runs) {
            item.srcLength += static_cast<uint32_t>(run.text.size());
        }
        src += item.srcLength;
        ctx.list->items.push_back(item);
        lineY += line.height;
    }

    block.lines = std::move(lines);
    block.height = blockH;
    *y += blockH;
    block.y = *y - blockH;
    return block;
}

}  // namespace layout
