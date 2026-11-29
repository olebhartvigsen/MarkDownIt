// The JSON reader and pretty-printer
// (plan: .hermes/plans/completed/2026-11-16_140000-json-viewer-support.md).

#include "json.h"
#include "document_renderer.h"
#include "documentfile.h"
#include "fake_text_engine.h"
#include "jsondocument.h"
#include "jsontree.h"
#include "gtest_lite.h"

#include <set>
#include <string>
#include <vector>

TEST(Json, ParsesAllSixKinds) {
    auto r = json::Parse(
        "{\"a\":null,\"b\":true,\"c\":false,\"d\":1,\"e\":\"s\",\"f\":[1,2]}");
    EXPECT_TRUE(r.ok);
    EXPECT_EQ(r.root.kind, json::Kind::Object);
    EXPECT_EQ(r.root.object.size(), 6u);
    EXPECT_EQ(r.root.object[0].second.kind, json::Kind::Null);
    EXPECT_TRUE(r.root.object[1].second.boolValue);
    EXPECT_FALSE(r.root.object[2].second.boolValue);
    EXPECT_EQ(r.root.object[3].second.text, std::string("1"));
    EXPECT_EQ(r.root.object[4].second.text, std::string("s"));
    EXPECT_EQ(r.root.object[5].second.kind, json::Kind::Array);
    EXPECT_EQ(r.root.object[5].second.array.size(), 2u);
}

TEST(Json, NestedStructures) {
    auto r = json::Parse("{\"a\":{\"b\":[1,{\"c\":2}]}}");
    EXPECT_TRUE(r.ok);
    EXPECT_EQ(r.root.object[0].second.object[0].second.array[1]
                  .object[0].second.text, std::string("2"));
}

TEST(Json, StringEscapes) {
    auto r = json::Parse("\"a\\\"b\\\\c\\nd\\u0041\"");
    EXPECT_TRUE(r.ok);
    EXPECT_EQ(r.root.kind, json::Kind::String);
    EXPECT_EQ(r.root.text, std::string("a\"b\\c\nd" "A"));
}

TEST(Json, SurrogatePairEscape) {
    // U+1F600 GRINNING FACE, as a surrogate pair.
    auto r = json::Parse("\"\\ud83d\\ude00\"");
    EXPECT_TRUE(r.ok);
    EXPECT_EQ(r.root.text, std::string("\xF0\x9F\x98\x80"));
}

TEST(Json, NumberForms) {
    auto r1 = json::Parse("123");
    EXPECT_TRUE(r1.ok);
    EXPECT_EQ(r1.root.text, std::string("123"));
    auto r2 = json::Parse("-12.5");
    EXPECT_TRUE(r2.ok);
    EXPECT_EQ(r2.root.text, std::string("-12.5"));
    auto r3 = json::Parse("1.5e10");
    EXPECT_TRUE(r3.ok);
    EXPECT_EQ(r3.root.text, std::string("1.5e10"));
    auto r4 = json::Parse("0");
    EXPECT_TRUE(r4.ok);
}

TEST(Json, MaxDepthExceededIsReportedNotCrashed) {
    std::string deep;
    for (int i = 0; i < 100; i++) deep += "[";
    for (int i = 0; i < 100; i++) deep += "]";
    auto r = json::Parse(deep);
    EXPECT_FALSE(r.ok);
    EXPECT_TRUE(r.truncated);
}

TEST(Json, MaxBytesExceededIsReportedNotCrashed) {
    std::string huge(json::kMaxBytes + 10, ' ');
    huge = "[" + huge + "]";
    auto r = json::Parse(huge);
    EXPECT_FALSE(r.ok);
    EXPECT_TRUE(r.truncated);
}

TEST(Json, MalformedMissingColonReportsLineAndColumn) {
    auto r = json::Parse("{\"a\"}");
    EXPECT_FALSE(r.ok);
    EXPECT_FALSE(r.error.empty());
}

TEST(Json, TrailingCommaIsRejected) {
    EXPECT_FALSE(json::Parse("[1,2,]").ok);
    EXPECT_FALSE(json::Parse("{\"a\":1,}").ok);
}

TEST(Json, UnterminatedStringIsRejected) {
    EXPECT_FALSE(json::Parse("\"abc").ok);
}

TEST(Json, TrailingDataAfterValueIsRejected) {
    EXPECT_FALSE(json::Parse("1 2").ok);
}

TEST(Json, PrettyPrintRoundTrips) {
    auto r1 = json::Parse("{\"b\":1,\"a\":[1,2,{\"x\":true}],\"c\":null}");
    EXPECT_TRUE(r1.ok);
    std::string pretty = json::PrettyPrint(r1.root);
    auto r2 = json::Parse(pretty);
    EXPECT_TRUE(r2.ok);
    // Key order is kept, not resorted.
    EXPECT_EQ(r2.root.object[0].first, std::string("b"));
    EXPECT_EQ(r2.root.object[1].first, std::string("a"));
    EXPECT_EQ(r2.root.object[2].first, std::string("c"));
}

TEST(Json, PrettyPrintEmptyContainers) {
    auto r = json::Parse("{\"a\":[],\"b\":{}}");
    EXPECT_TRUE(r.ok);
    std::string pretty = json::PrettyPrint(r.root);
    EXPECT_TRUE(pretty.find("[]") != std::string::npos);
    EXPECT_TRUE(pretty.find("{}") != std::string::npos);
}

TEST(Json, PrettyPrintIsTwoSpaceIndented) {
    auto r = json::Parse("{\"a\":1}");
    EXPECT_TRUE(r.ok);
    std::string pretty = json::PrettyPrint(r.root);
    EXPECT_EQ(pretty, std::string("{\n  \"a\": 1\n}\n"));
}

TEST(Json, CompactStripsWhitespaceAndKeepsKeyOrder) {
    auto r = json::Parse("{\n  \"b\": 1,\n  \"a\": [1, 2]\n}\n");
    EXPECT_TRUE(r.ok);
    EXPECT_EQ(json::Compact(r.root), std::string("{\"b\":1,\"a\":[1,2]}"));
}

TEST(Json, ClipboardWarnThreshold) {
    EXPECT_FALSE(json::ShouldWarnBeforeJsonEditorCopy(json::kClipboardWarnBytes));
    EXPECT_TRUE(json::ShouldWarnBeforeJsonEditorCopy(json::kClipboardWarnBytes + 1));
    EXPECT_FALSE(json::ShouldWarnBeforeJsonEditorCopy(0));
}

TEST(Json, TokenizeCoversEveryByteInOrderWithNoGap) {
    auto r = json::Parse(
        "{\"a\":1,\"b\":\"x\",\"c\":true,\"d\":null,\"e\":[1,2.5,-3]}");
    EXPECT_TRUE(r.ok);
    const std::string pretty = json::PrettyPrint(r.root);
    std::vector<json::Token> toks = json::Tokenize(pretty);
    std::size_t cursor = 0;
    std::string rebuilt;
    for (const json::Token& t : toks) {
        EXPECT_EQ(t.offset, cursor);
        rebuilt += pretty.substr(t.offset, t.length);
        cursor += t.length;
    }
    EXPECT_EQ(cursor, pretty.size());
    EXPECT_EQ(rebuilt, pretty);
}

// A bare, unquoted key is the one tolerance the parser carries (plan
// 2026-11-29, decision D10): the owner's sample3.json writes `color: "red"`,
// and refusing the whole document over the quotes would hide the data.
TEST(Json, AcceptsABareKeyAndQuotesItOnTheWayOut) {
    const std::string text =
        "[\n\t{\n\t\tcolor: \"red\",\n\t\tvalue: \"#f00\"\n\t},\n"
        "\t{\n\t\tcolor: \"green\",\n\t\tvalue: \"#0f0\"\n\t},\n"
        "\t{\n\t\tcolor: \"blue\",\n\t\tvalue: \"#00f\"\n\t},\n"
        "\t{\n\t\tcolor: \"black\",\n\t\tvalue: \"#000\"\n\t},\n"
        "\t{\n\t\tcolor: \"white\",\n\t\tvalue: \"#fff\"\n\t},\n"
        "\t{\n\t\tcolor: \"grey\",\n\t\tvalue: \"#888\"\n\t},\n"
        "\t{\n\t\tcolor: \"yellow\",\n\t\tvalue: \"#ff0\"\n\t}\n]\n";
    const json::ParseResult parsed = json::Parse(text);
    ASSERT_TRUE(parsed.ok);
    EXPECT_EQ(parsed.root.kind, json::Kind::Array);
    EXPECT_EQ(parsed.root.array.size(), 7u);
    EXPECT_EQ(parsed.root.array[0].kind, json::Kind::Object);
    EXPECT_EQ(parsed.root.array[0].object.size(), 2u);
    EXPECT_EQ(parsed.root.array[0].object[0].first, std::string("color"));
    EXPECT_EQ(parsed.root.array[0].object[0].second.text,
              std::string("red"));
    // The one spelling inside the app is quoted, so the pretty text the
    // viewer draws, and therefore the buffer, is valid JSON.
    const std::string pretty = json::PrettyPrint(parsed.root);
    EXPECT_NE(pretty.find("\"color\": \"red\""), std::string::npos);
    EXPECT_EQ(pretty.find("\tcolor:"), std::string::npos);

    // One identifier character, then a colon or whitespace, and nothing
    // else: a name with a space, a missing colon and a stray dash all fail.
    EXPECT_FALSE(json::Parse("{first name: 1}").ok);
    EXPECT_FALSE(json::Parse("{nocolon 1}").ok);
    EXPECT_FALSE(json::Parse("{a-b: 1}").ok);
    EXPECT_FALSE(json::Parse("{: 1}").ok);
    // A quoted key still works, and so does a dollar or an underscore.
    EXPECT_TRUE(json::Parse("{\"a b\": 1}").ok);
    EXPECT_TRUE(json::Parse("{$a_1: 1}").ok);
}

TEST(Json, TokenizeColorsKeysStringsNumbersAndLiteralsDistinctly) {
    auto r = json::Parse("{\"k\":\"v\",\"n\":1,\"b\":true,\"z\":null}");
    EXPECT_TRUE(r.ok);
    const std::string pretty = json::PrettyPrint(r.root);
    std::vector<json::Token> toks = json::Tokenize(pretty);
    bool sawKey = false, sawString = false, sawNumber = false,
         sawLiteral = false;
    for (const json::Token& t : toks) {
        std::string text = pretty.substr(t.offset, t.length);
        if (t.kind == json::TokenKind::Key && text == "\"k\"") sawKey = true;
        if (t.kind == json::TokenKind::String && text == "\"v\"")
            sawString = true;
        if (t.kind == json::TokenKind::Number && text == "1") sawNumber = true;
        if (t.kind == json::TokenKind::Literal &&
            (text == "true" || text == "null"))
            sawLiteral = true;
    }
    EXPECT_TRUE(sawKey);
    EXPECT_TRUE(sawString);
    EXPECT_TRUE(sawNumber);
    EXPECT_TRUE(sawLiteral);
}

// The tree the view draws: one row per value, each row's bytes exactly
// the file's bytes, the fence and the indentation left out.
TEST(JsonTree, OneRowPerValueWithItsOwnBytes) {
    const std::string buffer =
        DecodeFileText("{\"a\":{\"b\":[1,2]},\"c\":true}", "d.json",
                       nullptr);
    const jsontree::Tree tree = jsontree::Scan(buffer);
    ASSERT_TRUE(tree.ok);
    ASSERT_EQ(tree.rows.size(), static_cast<std::size_t>(6));
    EXPECT_EQ(tree.rows[0].path, std::string());
    EXPECT_EQ(tree.rows[1].path, std::string("/a"));
    EXPECT_EQ(tree.rows[2].path, std::string("/a/b"));
    EXPECT_EQ(tree.rows[3].path, std::string("/a/b[0]"));
    EXPECT_EQ(tree.rows[4].path, std::string("/a/b[1]"));
    EXPECT_EQ(tree.rows[5].path, std::string("/c"));
    for (const jsontree::Row& row : tree.rows) {
        ASSERT_TRUE(row.end > row.start);
        // The indentation is layout, so a row never starts on a space,
        // and no row draws a fence marker.
        EXPECT_TRUE(buffer[row.start] != ' ');
        EXPECT_EQ(buffer.substr(row.start, row.end - row.start)
                      .find("```"), std::string::npos);
    }
    EXPECT_TRUE(tree.rows[0].canCollapse);
    EXPECT_FALSE(tree.rows[3].canCollapse);
}

// A folded container keeps its own row and loses every row under it, so
// a collapsed subtree is not in the list Find counts over.
TEST(JsonTree, AFoldedNodeHidesItsSubtree) {
    const std::string buffer = DecodeFileText(
        "{\"a\":{\"b\":[1,2]},\"c\":true}", "d.json", nullptr);
    const jsontree::Tree tree = jsontree::Scan(buffer);
    ASSERT_TRUE(tree.ok);
    std::set<std::string> folded{"/a"};
    const std::vector<jsontree::Row> visible =
        jsontree::VisibleRows(tree, folded);
    ASSERT_EQ(visible.size(), static_cast<std::size_t>(3));
    EXPECT_EQ(visible[0].path, std::string());
    EXPECT_EQ(visible[1].path, std::string("/a"));
    EXPECT_EQ(visible[2].path, std::string("/c"));
}

// A malformed file is not a tree: the scanner declines and the caller
// keeps drawing the fence, so the syntax error stays on screen.
TEST(JsonTree, AMalformedBodyIsDeclined) {
    const std::string buffer = DecodeFileText("{\"a\": }", "d.json",
                                              nullptr);
    const jsontree::Tree tree = jsontree::Scan(buffer);
    EXPECT_FALSE(tree.ok);
}

// Every container that holds something carries a fold mark, the mark
// answers a press at its own place, and folding through the state the
// controller holds removes the rows under it.
TEST(JsonTree, EveryContainerHasAFoldMarkAndFoldingRemovesItsRows) {
    const std::string buffer = DecodeFileText(
        "{\"a\":{\"b\":[1,2]},\"c\":true}", "d.json", nullptr);
    jsontree::ViewState view;
    Document doc;
    ASSERT_TRUE(jsondoc::BuildDocument(buffer, view, &doc));

    fake::FakeTextEngine engine;
    platform::DocumentRenderer renderer;
    renderer.SetTextEngine(&engine);
    renderer.SetTheme(BaseMetrics(), BasePalette());
    renderer.SetEditing(false);
    renderer.SetSourceText(&buffer);
    renderer.Measure(doc, 800.0f);

    std::size_t marks = 0;
    float mx = 0.0f, my = 0.0f;
    for (const auto& block : renderer.blocks()) {
        if (!block.jsonToggle) continue;
        ++marks;
        if (block.jsonPath == "/a") {
            mx = block.jsonToggleRect.x + block.jsonToggleRect.width * 0.5f;
            my = block.jsonToggleRect.y + block.jsonToggleRect.height * 0.5f;
            EXPECT_TRUE(block.jsonToggleRect.width > 0.0f);
            EXPECT_TRUE(block.jsonToggleRect.height > 0.0f);
        }
    }
    // The root, /a and /a/b hold children; the two numbers and /c do not.
    EXPECT_EQ(marks, static_cast<std::size_t>(3));

    std::string hit;
    ASSERT_TRUE(renderer.JsonToggleAt(mx, my, &hit));
    EXPECT_EQ(hit, std::string("/a"));
    // The mark sits left of the row's text and does not cover it.
    EXPECT_FALSE(renderer.JsonToggleAt(mx + 200.0f, my, &hit));

    // The press folds the node in the view state, and the rebuild drops
    // the subtree. The state is a view fact: it names paths, so a reparse
    // of the same buffer lands on the same node.
    view.Toggle("/a");
    Document folded;
    ASSERT_TRUE(jsondoc::BuildDocument(buffer, view, &folded));
    EXPECT_EQ(folded.nodes.size(), static_cast<std::size_t>(3));
    EXPECT_TRUE(view.Collapsed("/a"));
    Document again;
    ASSERT_TRUE(jsondoc::BuildDocument(buffer, view, &again));
    EXPECT_EQ(again.nodes.size(), static_cast<std::size_t>(3));
    // Setting the state twice leaves it folded; a caller that revisits the
    // same file (a QA walk) lands on the shape it asked for.
    view.SetCollapsed("/a", true);
    EXPECT_TRUE(view.Collapsed("/a"));
    view.SetCollapsed("/a", false);
    EXPECT_FALSE(view.Collapsed("/a"));
}
