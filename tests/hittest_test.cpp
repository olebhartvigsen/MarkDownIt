#include "gtest_lite.h"
#include "fake_text_engine.h"
#include "layoutcache.h"
#include "caretrecords.h"
#include "navigation.h"
#include "parser.h"
#include "editcontroller.h"
#include <string>

// ASCII: each byte is one UTF-8 char and one UTF-16 unit.
// The cache asks the block itself for the caret's geometry, so a block on
// the seam's portable layout places a caret and answers a click with no
// platform text object behind it. This is the path every renderer that
// builds a block through the seam takes, on either platform.
TEST(HitTest, SeamBlockAnswersTheCaretFromItsLineRecords) {
    fake::FakeTextEngine engine;
    std::vector<platform::GlyphRun> runs;
    platform::GlyphRun run;
    run.text = "hello";
    run.font.size = 14.0f;
    runs.push_back(run);
    const platform::TextLayoutHandle block =
        engine.BuildLayout(runs, 0.0f, platform::TextAlign::Left);
    ASSERT_TRUE(block != nullptr);
    if (!block) return;

    const std::string source = "hello";
    LayoutCache cache;
    cache.SetSourceText(&source);
    BlockLayout bl;
    bl.layout = block;
    bl.x = 10.0f;
    bl.y = 20.0f;
    bl.width = 40.0f;
    bl.height = block->Height();
    bl.srcOffset = 0;
    bl.srcLength = 5;
    bl.textStartOffset = 0;
    bl.u16ToSrc = {0, 1, 2, 3, 4};
    bl.u16ToSrcEnd = {1, 2, 3, 4, 5};
    cache.Add(bl);

    float x = 0.0f;
    float y = 0.0f;
    float h = 0.0f;
    ASSERT_TRUE(cache.OffsetToCaretRect(0, &x, &y, &h));
    EXPECT_NEAR(x, 10.0f, 0.01f);
    EXPECT_NEAR(y, 20.0f, 0.01f);
    EXPECT_GT(h, 0.0f);

    // A click at the start of the third glyph answers its offset.
    EXPECT_EQ(cache.PointToOffset(
                  10.0f + 2.5f * fake::FakeTextEngine::kGlyphWidth,
                  20.0f + h * 0.5f),
              2u);

    // The block's only line covers the whole source text.
    uint32_t start = 9;
    uint32_t end = 0;
    ASSERT_TRUE(cache.GetLineRangeAtY(0, 20.0f + h * 0.5f, &start, &end));
    EXPECT_EQ(start, 0u);
    EXPECT_EQ(end, 5u);
}

TEST(Utf8Utf16, AsciiRoundTrip) {
    std::string s = "Hello, World!";
    EXPECT_EQ(Utf8OffsetToUtf16(s, 0), 0u);
    EXPECT_EQ(Utf8OffsetToUtf16(s, 5), 5u);
    EXPECT_EQ(Utf8OffsetToUtf16(s, 13), 13u);
    EXPECT_EQ(Utf16OffsetToUtf8(s, 0), 0u);
    EXPECT_EQ(Utf16OffsetToUtf8(s, 5), 5u);
    EXPECT_EQ(Utf16OffsetToUtf8(s, 13), 13u);
}

// Danish characters: ae (0xC3 0xA6), o-stroke (0xC3 0xB8), a-ring (0xC3 0xA5).
// Each is 2 UTF-8 bytes -> 1 UTF-16 code unit.
TEST(Utf8Utf16, DanishChars) {
    // "ae" in UTF-8: 0xC3 0xA6 (2 bytes, 1 UTF-16 unit)
    std::string s = "\xc3\xa6";  // ae
    EXPECT_EQ(Utf8OffsetToUtf16(s, 0), 0u);
    EXPECT_EQ(Utf8OffsetToUtf16(s, 2), 1u);
    EXPECT_EQ(Utf16OffsetToUtf8(s, 0), 0u);
    EXPECT_EQ(Utf16OffsetToUtf8(s, 1), 2u);
}

// Mixed ASCII and Danish: "Hej" + a-ring = "Hej\xC3\xA5"
TEST(Utf8Utf16, MixedAsciiDanish) {
    std::string s = "Hej\xc3\xa5";  // "Hej" + a-ring, 5 bytes, 4 UTF-16 units
    EXPECT_EQ(Utf8OffsetToUtf16(s, 0), 0u);
    EXPECT_EQ(Utf8OffsetToUtf16(s, 3), 3u);   // after "Hej"
    EXPECT_EQ(Utf8OffsetToUtf16(s, 5), 4u);   // after a-ring
    EXPECT_EQ(Utf16OffsetToUtf8(s, 0), 0u);
    EXPECT_EQ(Utf16OffsetToUtf8(s, 3), 3u);   // "Hej"
    EXPECT_EQ(Utf16OffsetToUtf8(s, 4), 5u);   // full string
}

TEST(HitTest, CaretBetweenRepeatedMCharacters) {
    fake::FakeTextEngine engine;
    platform::GlyphRun run;
    run.text = "mmmm";
    run.font.size = 14.0f;
    const platform::TextLayoutHandle block =
        engine.BuildLayout({run}, 100.0f, platform::TextAlign::Left);
    ASSERT_TRUE(block != nullptr);

    float prev = block->CaretAtOffset(0).x;
    for (uint32_t offset = 1; offset <= 4; ++offset) {
        const float caret = block->CaretAtOffset(offset).x;
        EXPECT_GT(caret, prev);
        // It is a glyph boundary, never the half-way point of an m.
        EXPECT_NE(caret, prev + fake::FakeTextEngine::kGlyphWidth * 0.5f);
        prev = caret;
    }
    for (const std::string text : {std::string("m") , std::string("mmmm")}) {
        platform::GlyphRun run;
        run.text = text;
        run.font.size = 14.0f;
        const platform::TextLayoutHandle layout =
            engine.BuildLayout({run}, 100.0f, platform::TextAlign::Left);
        ASSERT_TRUE(layout != nullptr);

        LayoutCache cache;
        cache.SetSourceText(&text);
        BlockLayout bl;
        bl.layout = layout;
        bl.x = 10.0f;
        bl.y = 20.0f;
        bl.width = 100.0f;
        bl.height = layout->Height();
        bl.srcOffset = 0;
        bl.srcLength = static_cast<uint32_t>(text.size());
        bl.textStartOffset = 0;
        for (uint32_t i = 0; i < text.size(); ++i) {
            bl.u16ToSrc.push_back(i);
            bl.u16ToSrcEnd.push_back(i + 1);
        }
        cache.Add(bl);

        float previous = layout->CaretAtOffset(0).x;
        for (uint32_t offset = 0; offset <= text.size(); ++offset) {
            float x = 0.0f, y = 0.0f, h = 0.0f;
            ASSERT_TRUE(cache.OffsetToCaretRect(offset, &x, &y, &h));
            EXPECT_NEAR(x, bl.x + layout->CaretAtOffset(offset).x, 0.01f);
            if (offset > 0) {
                const float glyphWidth = (layout->CaretAtOffset(static_cast<uint32_t>(text.size())).x - layout->CaretAtOffset(0).x) /
                                         static_cast<float>(text.size());
                EXPECT_NE(x, bl.x + previous + glyphWidth * 0.5f);
            }
            previous = x - bl.x;
        }
    }
}

TEST(HitTest, CaretBetweenRepeatedMCharactersKeepsGutterInvariant) {
    LayoutCache cache;
    cache.SetSourceText(nullptr);
    BlockLayout block;
    block.x = 40.0f;
    block.y = 10.0f;
    block.width = 100.0f;
    block.height = 20.0f;
    block.textStartOffset = 4;
    block.srcOffset = 4;
    block.srcLength = 4;
    block.u16ToSrc = {4, 5, 6, 7};
    block.u16ToSrcEnd = {5, 6, 7, 8};
    cache.Add(block);

    EXPECT_EQ(cache.PointToOffset(block.x - 8.0f, 20.0f), UINT32_MAX);
}

TEST(HitTest, SurrogateAndSourceBoundaryUsesUtf16AdvanceGap) {
    fake::FakeTextEngine engine;
    platform::GlyphRun run;
    run.text = std::string("A") + std::string("\xF0\x9F\x98\x80", 4) + "B";
    run.font.size = 14.0f;
    const platform::TextLayoutHandle block =
        engine.BuildLayout({run}, 100.0f, platform::TextAlign::Left);
    ASSERT_TRUE(block != nullptr);

    const std::string source = run.text;
    LayoutCache cache;
    cache.SetSourceText(&source);
    BlockLayout bl;
    bl.layout = block;
    bl.x = 10.0f;
    bl.y = 20.0f;
    bl.width = 40.0f;
    bl.height = block->Height();
    bl.srcOffset = 0;
    bl.srcLength = static_cast<uint32_t>(source.size());
    bl.textStartOffset = 0;
    // A + emoji surrogate pair + B: UTF-16 positions 0,1,3,4.
    bl.u16ToSrc = {0, 1, 1, 5};
    bl.u16ToSrcEnd = {1, 5, 5, 6};
    cache.Add(bl);

    float x = 0.0f, y = 0.0f, h = 0.0f;
    const float at1 = bl.layout->CaretAtOffset(1).x;
    ASSERT_TRUE(cache.OffsetToCaretRect(1, &x, &y, &h));
    EXPECT_NEAR(x, bl.x + at1, 0.01f);

    // A continuation byte inside the emoji is not a caret boundary.
    ASSERT_TRUE(cache.OffsetToCaretRect(2, &x, &y, &h));
    EXPECT_NEAR(x, bl.x + at1, 0.01f);

    const float atEnd = bl.layout->CaretAtOffset(3).x;
    ASSERT_TRUE(cache.OffsetToCaretRect(5, &x, &y, &h));
    EXPECT_NEAR(x, bl.x + atEnd, 0.01f);
}

TEST(Utf8Utf16, EmojiSurrogatePair) {
    // U+1F600 in UTF-8: F0 9F 98 80 (4 bytes)
    std::string s = "A\xf0\x9f\x98\x80";  // "A" + emoji, 5 bytes, 3 UTF-16 units
    EXPECT_EQ(Utf8OffsetToUtf16(s, 0), 0u);
    EXPECT_EQ(Utf8OffsetToUtf16(s, 1), 1u);  // after "A"
    EXPECT_EQ(Utf8OffsetToUtf16(s, 5), 3u);  // after emoji (1 + 2 = 3)
    EXPECT_EQ(Utf16OffsetToUtf8(s, 0), 0u);
    EXPECT_EQ(Utf16OffsetToUtf8(s, 1), 1u);  // "A"
    EXPECT_EQ(Utf16OffsetToUtf8(s, 3), 5u);  // full string (A + surrogate pair)
}

// Round-trip: UTF-8 -> UTF-16 -> UTF-8 should be identity.
TEST(Utf8Utf16, RoundTrip) {
    std::string s = "Hello \xc3\xa6\xc3\xb8\xc3\xa5 \xf0\x9f\x98\x80";
    for (uint32_t i = 0; i <= s.size(); ) {
        uint32_t u16 = Utf8OffsetToUtf16(s, i);
        uint32_t back = Utf16OffsetToUtf8(s, u16);
        EXPECT_EQ(back, i);
        // Advance by one UTF-8 character.
        unsigned char b = static_cast<unsigned char>(s[i]);
        if (i < s.size()) {
            if (b < 0x80) i += 1;
            else if ((b & 0xE0) == 0xC0) i += 2;
            else if ((b & 0xF0) == 0xE0) i += 3;
            else i += 4;
        } else {
            break;
        }
    }
}

// Offset past the end clamps to the string length.
TEST(Utf8Utf16, ClampPastEnd) {
    std::string s = "abc";
    EXPECT_EQ(Utf8OffsetToUtf16(s, 100), 3u);
    EXPECT_EQ(Utf16OffsetToUtf8(s, 100), 3u);
}


TEST(HitTest, RightSideWhitespaceUsesOwningBlock) {
    LayoutCache cache;
    BlockLayout block;
    block.x = 20.0f;
    block.y = 10.0f;
    block.width = 40.0f;
    block.height = 20.0f;
    block.textStartOffset = 7;
    cache.Add(block);

    EXPECT_EQ(cache.PointToOffset(100.0f, 15.0f), UINT32_MAX);
    EXPECT_EQ(cache.PointToOffsetAtOrAfterBlock(100.0f, 15.0f), 7u);
    EXPECT_EQ(cache.PointToOffsetAtOrAfterBlock(10.0f, 15.0f), UINT32_MAX);
    EXPECT_EQ(cache.PointToOffsetAtOrAfterBlock(100.0f, 35.0f), UINT32_MAX);
}


// A soft break is a newline in the source, so the space the layout draws
// in its place maps back to that byte. A run md4c builds itself used to
// arrive with offset zero, which put a hole in the rendered-to-source map
// and sent a caret that stepped onto the break to the top of the document.
TEST(HitTest, SoftBreakMapsToItsNewline) {
    const std::string source = "one\ntwo\n";
    Document doc;
    ASSERT_TRUE(ParseMarkdown(source, doc));
    ASSERT_EQ(doc.nodes.size(), 1u);
    const Node& node = doc.nodes[0];
    ASSERT_EQ(node.children.size(), 3u);
    EXPECT_EQ(node.children[1].srcOffset, 3u);
    EXPECT_EQ(node.children[1].srcLength, 1u);
    EXPECT_EQ(node.children[2].srcOffset, 4u);
}

TEST(HitTest, NormalizeParagraphEndPastInlineSyntax) {
    std::string source = "**bold** [go](https://example.com/a_(b))";
    LayoutCache cache;
    cache.SetSourceText(&source);
    BlockLayout block;
    block.srcOffset = 0;
    block.srcLength = static_cast<uint32_t>(source.size());
    block.u16ToSrc = {2, 3, 4, 5, 10, 11};
    block.u16ToSrcEnd = {3, 4, 5, 6, 11, 12};
    cache.Add(block);

    EXPECT_EQ(cache.NormalizeToRenderedCaret(6), 8u);
    EXPECT_EQ(cache.NormalizeToRenderedCaret(12),
              static_cast<uint32_t>(source.size()));
}

// Regression (empty-cell click): an empty table cell renders no text, so
// normalizing to the nearest rendered span used to pull the caret into a
// DIFFERENT cell (typically the non-empty neighbour above). A click must
// activate the clicked cell itself: the caret parks at the cell's own
// content start (table guideline 7: klik i tom celle).
TEST(HitTest, EmptyTableCellClickKeepsCaretInClickedCell) {
    // "| a | b |\n|---|---|\n|    |    |"
    // Header cells at bytes 2 and 6; empty body cells at 24 and 29
    // (between the pipes of the last line).
    const std::string source = "| a | b |\n|---|---|\n|    |    |";
    LayoutCache cache;
    cache.SetSourceText(&source);

    // Header cell "a": rendered text at bytes 2-3.
    {
        BlockLayout header;
        header.isTableCell = true;
        header.srcOffset = 2;
        header.srcLength = 1;
        header.srcCellStart = 2;
        header.srcCellEnd = 3;
        header.textStartOffset = 2;
        header.u16ToSrc = {2};
        header.u16ToSrcEnd = {3};
        cache.Add(header);
    }
    // Empty body cell: content span [24, 24), no rendered text at all.
    {
        BlockLayout empty;
        empty.isTableCell = true;
        empty.srcOffset = 24;
        empty.srcLength = 0;
        empty.srcCellStart = 24;
        empty.srcCellEnd = 24;
        empty.textStartOffset = 24;
        cache.Add(empty);
    }

    // A click resolving to the empty cell's own offset must stay there,
    // not snap to the header cell's rendered bytes 2-3. (Padding clicks
    // resolve to textStartOffset first, so they also arrive as 24.)
    const uint32_t clicked = 24;
    EXPECT_EQ(cache.NormalizeToRenderedCaret(clicked), 24u);
}

// A non-empty cell keeps its marker-aware normalization but never lets
// the snapped offset cross into another cell (guideline 5-7).
TEST(HitTest, NonEmptyCellClickDoesNotCrossCellBoundary) {
    // "| a  b |\n|------|\n| c    |"
    // Byte map: 0-8 header line, 9-17 dashes line, 18 pipe, 19-24 row,
    // 'c' at 20, closing pipe at 25.
    const std::string source = "| a  b |\n|------|\n| c    |";
    LayoutCache cache;
    cache.SetSourceText(&source);

    // Header cell "a  b": content bytes 2..5; md4c renders it as "a b"
    // (collapsed gap), so u16 0 -> src 2 and u16 2 -> src 5 model the
    // mapping. The middle source bytes 3-4 are NOT rendered.
    BlockLayout cellAb;
    cellAb.isTableCell = true;
    cellAb.srcOffset = 2;
    cellAb.srcLength = 4;
    cellAb.srcCellStart = 2;
    cellAb.srcCellEnd = 6;
    cellAb.textStartOffset = 2;
    cellAb.u16ToSrc = {2, 5};
    cellAb.u16ToSrcEnd = {3, 6};
    cache.Add(cellAb);

    // Body cell "c": byte 20, one rendered span.
    BlockLayout cellC;
    cellC.isTableCell = true;
    cellC.srcOffset = 20;
    cellC.srcLength = 1;
    cellC.srcCellStart = 20;
    cellC.srcCellEnd = 21;
    cellC.textStartOffset = 20;
    cellC.u16ToSrc = {20};
    cellC.u16ToSrcEnd = {21};
    cache.Add(cellC);

    // Rendered positions keep their exact offsets.
    EXPECT_EQ(cache.NormalizeToRenderedCaret(20u), 20u);
    // An offset inside the collapsed gap (byte 4) still resolves by
    // nearest rendered text, and that result stays inside cellAb.
    const uint32_t gap = cache.NormalizeToRenderedCaret(4u);
    EXPECT_GE(gap, 2u);
    EXPECT_LE(gap, 6u);
}

// AC-03: selecting item 3's text must not consume its structural newline.
TEST(ListSelection, DeleteThirdItemTextKeepsFiveItemsAndTheirDepths) {
    for (const std::string newline : {"\n", "\r\n"}) {
        for (const std::string body : {"three", "**three**", "[three](https://example.org)"}) {
            for (const std::string prefix : {"- ", "* ", "+ "}) {
                TextBuffer buffer;
                const std::string source = prefix + "one" + newline +
                    prefix + "two" + newline + prefix + body + newline +
                    prefix + "four" + newline + prefix + "five";
                buffer.SetText(source);
                Document doc;
                ASSERT_TRUE(ParseMarkdown(source, doc));
                ASSERT_EQ(doc.nodes.size(), 5u);
                LayoutCache cache;
                cache.SetSourceText(&source);
                const Node& node = doc.nodes[2];
                BlockLayout block;
                block.nodeIndex = 2;
                for (const auto& child : node.children) {
                    for (uint32_t i = 0; i < child.srcLength; ++i) {
                        block.u16ToSrc.push_back(child.srcOffset + i);
                        block.u16ToSrcEnd.push_back(child.srcOffset + i + 1);
                    }
                }
                cache.Add(block);
                uint32_t start = 0, end = 0;
                ASSERT_TRUE(GetBlockSelectionRange(&doc, cache, 0, &start, &end));
                const uint32_t expectedStart = node.srcOffset + static_cast<uint32_t>(prefix.size());
                EXPECT_EQ(start, expectedStart);
                EXPECT_EQ(end, expectedStart + body.size());
                if (body == "three") {
                    uint32_t oldStart = 0, oldEnd = 0;
                    ASSERT_TRUE(cache.GetRenderedBlockRange(0, &oldStart, &oldEnd));
                    EXPECT_EQ(oldEnd, end + newline.size());
                    std::string broken = source;
                    broken.erase(oldStart, oldEnd - oldStart);
                    Document oldResult;
                    ASSERT_TRUE(ParseMarkdown(broken, oldResult));
                    ASSERT_EQ(oldResult.nodes.size(), 5u);
                    EXPECT_EQ(oldResult.nodes[3].depth, 1);
                }
                Selection selection;
                selection.anchor = {start};
                selection.active = {end};
                UndoStack undo;
                EditController editor(&buffer, &selection);
                editor.SetUndoStack(&undo);
                ASSERT_TRUE(editor.DeleteBackward(&doc));
                const std::string expected = prefix + "one" + newline +
                    prefix + "two" + newline + prefix + newline +
                    prefix + "four" + newline + prefix + "five";
                EXPECT_EQ(buffer.Text(), expected);
                EXPECT_EQ(selection.active.offset, start);
                EXPECT_TRUE(selection.Empty());
                Document after;
                ASSERT_TRUE(ParseMarkdown(buffer.Text(), after));
                ASSERT_EQ(after.nodes.size(), 5u);
                for (size_t i = 0; i < 5; ++i) {
                    EXPECT_EQ(static_cast<int>(after.nodes[i].block), static_cast<int>(BlockKind::List));
                    EXPECT_EQ(after.nodes[i].depth, doc.nodes[i].depth);
                }
                EXPECT_TRUE(after.nodes[2].children.empty());
                EXPECT_EQ(after.nodes[3].children[0].text, U"four");
                EXPECT_EQ(after.nodes[4].children[0].text, U"five");
                ASSERT_TRUE(editor.Undo());
                EXPECT_EQ(buffer.Text(), source);
                EXPECT_EQ(selection.anchor.offset, start);
                EXPECT_EQ(selection.active.offset, end);
                EXPECT_FALSE(undo.CanUndo());
                ASSERT_TRUE(editor.Redo());
                EXPECT_EQ(buffer.Text(), expected);
            }
        }
    }
}

TEST(ListSelection, OrdinaryParagraphAndSourceViewKeepTheirNewlineRule) {
    const std::string source = "abc\ndef";
    Document doc;
    Node node;
    node.block = BlockKind::Paragraph;
    doc.nodes.push_back(node);
    LayoutCache cache;
    cache.SetSourceText(&source);
    BlockLayout block;
    block.u16ToSrc = {0, 1, 2};
    block.u16ToSrcEnd = {1, 2, 3};
    cache.Add(block);
    uint32_t start = 0, end = 0;
    ASSERT_TRUE(GetBlockSelectionRange(&doc, cache, 0, &start, &end));
    EXPECT_EQ(start, 0u);
    EXPECT_EQ(end, 4u);
    doc.nodes[0].block = BlockKind::List;
    ASSERT_TRUE(GetBlockSelectionRange(nullptr, cache, 0, &start, &end));
    EXPECT_EQ(end, 4u);
}

// A blockquoted list item must keep its bullet: the selection skips the
// quote markers, not just the first non-space byte.
TEST(ListSelection, BlockquotedItemKeepsBulletAndQuoteMarkers) {
    const std::string source = "> - quoted item";
    TextBuffer buffer;
    buffer.SetText(source);
    Document doc;
    ASSERT_TRUE(ParseMarkdown(source, doc));
    ASSERT_GE(doc.nodes.size(), 2u);
    const Node* node = nullptr;
    size_t nodeIndex = 0;
    for (const Node& n : doc.nodes)
        if (n.block == BlockKind::List) { node = &n; break; }
        else ++nodeIndex;
    ASSERT_TRUE(node != nullptr);
    EXPECT_EQ(node->srcLength, 15u); // spans "> - quoted item" only
    LayoutCache cache;
    cache.SetSourceText(&source);
    BlockLayout block;
    block.nodeIndex = static_cast<int>(nodeIndex);
    for (const auto& child : node->children) {
        for (uint32_t i = 0; i < child.srcLength; ++i) {
            block.u16ToSrc.push_back(child.srcOffset + i);
            block.u16ToSrcEnd.push_back(child.srcOffset + i + 1);
        }
    }
    cache.Add(block);
    uint32_t start = 0, end = 0;
    ASSERT_TRUE(GetBlockSelectionRange(&doc, cache, 0, &start, &end));
    // Selection begins at 'q' of "quoted", past "> - ".
    EXPECT_EQ(start, 4u);
    EXPECT_EQ(end, 15u);
    TextBuffer buf;
    buf.SetText(source);
    Selection selection;
    selection.anchor = {start};
    selection.active = {end};
    EditController editor(&buf, &selection);
    ASSERT_TRUE(editor.DeleteBackward(&doc));
    // Quote marker AND bullet survive; only the content was deleted.
    EXPECT_EQ(buf.Text(), "> - ");
}

// The list item's own text starts past the marker and keeps the inline
// syntax that follows it. The selection rule of highlighting spec 5.1
// hangs on this start.
TEST(ListItemContentStart, SkipsTheMarkerAndKeepsInlineSyntax) {
    Node node;
    node.block = BlockKind::List;
    node.srcOffset = 0;

    const std::string bullet = "- **bold** text";
    node.contentOffset = 2;      // the '**' is part of the item
    EXPECT_EQ(ListItemContentStart(node, bullet), 2u);

    const std::string quoted = "> - quoted";
    node.contentOffset = 4;
    EXPECT_EQ(ListItemContentStart(node, quoted), 4u);

    const std::string ordered = "10. tenth";
    node.ordered = true;
    node.contentOffset = 4;
    EXPECT_EQ(ListItemContentStart(node, ordered), 4u);

    const std::string nested = "  - nested";
    node.ordered = false;
    node.contentOffset = 4;
    EXPECT_EQ(ListItemContentStart(node, nested), 4u);
}

// The caret answers from the layout the painter drew with. A caret record
// rebuilt from the seam's portable lines spreads a run's advance evenly over
// its characters, so in a word that mixes narrow and wide glyphs ("mi", "ok")
// it lands inside a glyph instead of in the gap before it. The engine that
// measured the block owns the real advances, so the record must ask it for
// the layout rather than reconstruct one.
namespace {

class FixedCaretLayout final : public platform::TextLayout {
public:
    float Width() const override { return 200.0f; }
    float Height() const override { return 20.0f; }
    platform::TextHit CaretAtOffset(uint32_t pos) const override {
        platform::TextHit hit;
        hit.textPosition = pos;
        // A deliberately non-uniform answer: 100 points per position, which
        // no even split of "mi" at 8 points per glyph can produce.
        hit.x = static_cast<float>(pos) * 100.0f;
        hit.height = 20.0f;
        hit.inside = true;
        return hit;
    }
};

class FixedCaretEngine final : public platform::TextEngine {
public:
    std::vector<platform::TextLine> MeasureWrapped(
        const std::vector<platform::GlyphRun>&, float, float) override {
        return {};
    }
    uint32_t HitTestOffset(const platform::TextLine&, float, bool*) const override {
        return 0;
    }
    platform::Rect OffsetToRect(const platform::TextLine&, uint32_t) const override {
        return platform::Rect{};
    }
    float LineHeight(const platform::FontSpec&) const override { return 20.0f; }
    platform::TextLayoutHandle BuildLayout(
        const std::vector<platform::GlyphRun>&, float,
        platform::TextAlign) override {
        return std::make_shared<FixedCaretLayout>();
    }
};

}  // namespace

TEST(HitTest, CaretRecordAnswersFromTheEnginesNativeLayout) {
    fake::FakeTextEngine measurer;
    std::vector<platform::GlyphRun> runs;
    platform::GlyphRun run;
    run.text = "mi";
    run.font.size = 14.0f;
    runs.push_back(run);
    const std::vector<platform::TextLine> lines =
        measurer.MeasureWrapped(runs, 200.0f, 0.0f);

    FixedCaretEngine engine;
    const std::vector<uint32_t> visToSrc = {0, 1, 2};
    const std::vector<uint32_t> visToSrcEnd = {1, 2, 3};
    const BlockLayout block = caret::Record(
        lines, 0.0f, 0.0f, 200.0f, 20.0f, 0, 2, 0, 2, false,
        ColumnAlign::Default, 0.0f, 0, 0.0f, visToSrc, visToSrcEnd, &engine);

    ASSERT_TRUE(block.layout != nullptr);
    // Offset 1 is the gap between m and i. The native layout answers 100;
    // the portable even split would answer 8 and put the caret in the m.
    EXPECT_EQ(block.layout->CaretAtOffset(1).x, 100.0f);

    // The line box still comes from the record's own lines, which is what
    // the painter and the table rows measured. Only the advance is native.
    const BlockLayout portable = caret::Record(
        lines, 0.0f, 0.0f, 200.0f, 20.0f, 0, 2, 0, 2, false,
        ColumnAlign::Default, 0.0f, 0, 0.0f, visToSrc, visToSrcEnd, nullptr);
    EXPECT_EQ(block.layout->CaretAtOffset(1).y,
              portable.layout->CaretAtOffset(1).y);
    EXPECT_EQ(block.layout->CaretAtOffset(1).height,
              portable.layout->CaretAtOffset(1).height);
}
