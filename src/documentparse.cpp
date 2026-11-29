#include "documentparse.h"

#include "csvdocument.h"
#include "jsondocument.h"
#include "parser.h"

bool ParseDocument(const std::string& utf8, const std::string& pathUtf8,
                   const csvfilter::State& tableFilters,
                   const jsontree::ViewState& jsonView, Document& out,
                   char tableDelimiter) {
    if (csvdoc::IsCsvPath(pathUtf8)) {
        out = csvdoc::BuildDocument(utf8, pathUtf8, tableFilters, tableDelimiter);
        return true;
    }
    if (jsondoc::IsJsonPath(pathUtf8)) {
        // A readable body becomes the tree; a malformed file falls back
        // to the markdown parse, which draws the raw bytes in the fence
        // the file was wrapped in, so the syntax error is still shown.
        if (jsondoc::BuildDocument(utf8, jsonView, &out)) return true;
    }
    return ParseMarkdown(utf8, out);
}

bool ParseDocument(const std::string& utf8, const std::string& pathUtf8,
                   Document& out) {
    return ParseDocument(utf8, pathUtf8, csvfilter::State{},
                         jsontree::ViewState{}, out);
}

bool ReparseDocument(const std::string& utf8, const std::string& pathUtf8,
                     const csvfilter::State& tableFilters,
                     const jsontree::ViewState& jsonView, Document& doc,
                     const ReparseRange& range, char tableDelimiter) {
    // A CSV table is generated from its columns as a whole, a .json tree
    // from its fold state, and a buffer with no recorded splice has
    // nothing to stand on: all three take the full parse.
    if (!range.valid || csvdoc::IsCsvPath(pathUtf8) ||
        jsondoc::IsJsonPath(pathUtf8)) {
        doc = Document{};
        return ParseDocument(utf8, pathUtf8, tableFilters, jsonView, doc,
                             tableDelimiter);
    }
    if (ParseMarkdownIncremental(utf8, doc, range)) return true;
    // The incremental path declined, or ran out of memory part way through and
    // left an unknown document behind. The full parse starts from an empty
    // document, so either way what remains is the parse's own answer.
    doc = Document{};
    return ParseDocument(utf8, pathUtf8, tableFilters, jsonView, doc,
                         tableDelimiter);
}
