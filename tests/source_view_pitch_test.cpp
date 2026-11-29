// The source view's pitch, held to one number by two engines.
//
// The source view draws the raw buffer in the code role. The role's size
// is the shell's, because the shell is what built it, and the line box is
// the theme's multiplier times that em. An engine's natural line box is a
// different number, and the two ports' engines disagree about it
// (DirectWrite answers 1.5 of the size, Core Text about 1.28), so a frame
// that derived the box from the natural line split the ports: 45 px on
// one and 35 on the other in the capture that failed.
//
// This suite is the portable half of the proof: two engines that answer
// the natural box differently must give the same pitch, and it must be
// the multiplier times the size the shell handed in. It runs on both
// runners, so the rule is checked twice with different engines behind it.

#include "gtest_lite.h"

#include "document_renderer.h"
#include "../src/parser.h"

#include <string>
#include <vector>

using platform::DocumentRenderer;
using platform::FontSpec;
using platform::GlyphRun;
using platform::LaidOutBlock;
using platform::TextEngine;
using platform::TextLine;

namespace {

// A text engine with a fixed natural line box: a line's ascent is the
// configured fraction of the em, and its natural box is another. One
// engine stands in for DirectWrite, the other for Core Text.
class BoxEngine : public TextEngine {
public:
    BoxEngine(float naturalEm, float ascentEm)
        : naturalEm_(naturalEm), ascentEm_(ascentEm) {}

    std::vector<TextLine> MeasureWrapped(const std::vector<GlyphRun>& runs,
                                          float maxWidth,
                                          float lineSpacing) override {
        (void)maxWidth;
        (void)lineSpacing;
        std::vector<TextLine> lines;
        TextLine line;
        const float size = runs.empty() ? 0.0f : runs.front().font.size;
        line.height = size;
        line.ascent = size * ascentEm_;
        size_t offset = 0;
        for (const GlyphRun& run : runs) {
            size_t from = 0;
            while (true) {
                const size_t nl = run.text.find('\n', from);
                GlyphRun piece = run;
                if (nl == std::string::npos) {
                    piece.text = run.text.substr(from);
                    piece.x = static_cast<float>(offset) * 8.0f;
                    line.runs.push_back(piece);
                    break;
                }
                piece.text = run.text.substr(from, nl + 1 - from);
                piece.x = static_cast<float>(offset) * 8.0f;
                line.runs.push_back(piece);
                lines.push_back(line);
                line = TextLine{};
                line.height = size;
                line.ascent = size * ascentEm_;
                offset += piece.text.size();
                from = nl + 1;
            }
        }
        if (!line.runs.empty()) lines.push_back(line);
        return lines;
    }

    uint32_t HitTestOffset(const TextLine& line, float x,
                            bool* outTrailing) const override {
        if (outTrailing) *outTrailing = false;
        (void)line;
        return x <= 0.0f ? 0u : static_cast<uint32_t>(x / 8.0f);
    }

    platform::Rect OffsetToRect(const TextLine& line,
                                uint32_t offset) const override {
        platform::Rect rect;
        rect.x = static_cast<float>(offset) * 8.0f;
        rect.width = 8.0f;
        rect.height = line.height;
        return rect;
    }

    float LineHeight(const FontSpec& font) const override {
        return font.size * naturalEm_;
    }

private:
    float naturalEm_;
    float ascentEm_;
};

// The source view's pitch for one engine and one shell-supplied size.
float PitchFor(TextEngine* engine, float shellSize,
               const std::string& source, const LayoutMetrics& metrics) {
    DocumentRenderer renderer;
    renderer.SetTextEngine(engine);
    renderer.SetTheme(metrics, BasePalette());
    renderer.SetSourceText(&source);
    renderer.SetSourceMode(true);
    if (shellSize > 0.0f) renderer.SetCodeRoleSize(shellSize);
    static const Document kEmpty;
    renderer.Measure(kEmpty, 600.0f);
    if (renderer.blocks().size() != 1u) return -1.0f;
    const LaidOutBlock& block = renderer.blocks()[0];
    if (block.lines.empty()) return -1.0f;
    return block.lines[0].height;
}

}  // namespace

TEST(SourceViewPitch, TwoEnginesGiveOnePitchForTheShellsCodeRoleSize) {
    const std::string source = "one\ntwo\nthree\nfour\n";
    const LayoutMetrics metrics = BaseMetrics();
    const float kShellSize = 16.5f;

    BoxEngine directWrite(1.5f, 1.2f);
    BoxEngine coreText(1.28f, 1.0f);
    const float writePitch = PitchFor(&directWrite, kShellSize, source, metrics);
    const float textPitch = PitchFor(&coreText, kShellSize, source, metrics);

    // The em itself is the shell's number, on both.
    EXPECT_NEAR(writePitch, textPitch, 0.0001f);
    EXPECT_NEAR(writePitch, metrics.codeLineHeight * kShellSize, 0.001f);
    // 16.5 DIP at the base theme's 1.45 code line.
    EXPECT_NEAR(writePitch, 23.925f, 0.001f);
}

TEST(SourceViewPitch, AShellThatHandsNothingGetsTheBaseMetricAtTheZoom) {
    const std::string source = "one\ntwo\nthree\nfour\n";
    const LayoutMetrics metrics = BaseMetrics();

    BoxEngine directWrite(1.5f, 1.2f);
    BoxEngine coreText(1.28f, 1.0f);
    const float writePitch = PitchFor(&directWrite, 0.0f, source, metrics);
    const float textPitch = PitchFor(&coreText, 0.0f, source, metrics);

    // The mac view's own rule, which its captures already show: the code
    // size in points through 96/72, times the code line multiplier.
    const float expected =
        metrics.codeLineHeight * metrics.codeFontSize * 96.0f / 72.0f;
    EXPECT_NEAR(writePitch, textPitch, 0.0001f);
    EXPECT_NEAR(writePitch, expected, 0.001f);
    // The base theme: 1.45 times 10.2 pt at 96/72.
    EXPECT_NEAR(writePitch, 19.72f, 0.001f);
}

TEST(SourceViewPitch, TheZoomScalesTheShellsNumberOnlyOnce) {
    const std::string source = "one\ntwo\nthree\nfour\n";
    const LayoutMetrics metrics = BaseMetrics();

    BoxEngine directWrite(1.5f, 1.2f);
    DocumentRenderer renderer;
    renderer.SetTextEngine(&directWrite);
    renderer.SetTheme(metrics, BasePalette());
    renderer.SetSourceText(&source);
    renderer.SetSourceMode(true);
    // A shell hands the size its own role was built at, zoom included, so
    // the frame must not apply the zoom again.
    renderer.SetZoom(2.0f);
    renderer.SetCodeRoleSize(metrics.codeFontSize * 96.0f / 72.0f * 2.0f);
    static const Document kEmpty;
    renderer.Measure(kEmpty, 600.0f);
    ASSERT_EQ(renderer.blocks().size(), 1u);
    ASSERT_TRUE(!renderer.blocks()[0].lines.empty());
    EXPECT_NEAR(renderer.blocks()[0].lines[0].height,
                metrics.codeLineHeight * metrics.codeFontSize * 96.0f / 72.0f *
                    2.0f,
                0.001f);
}
namespace {

// An engine that answers a whole buffer as one run of text with its
// newlines still inside, the fallback the Windows engine takes when its
// byte account of the layout fails. The target would then break those
// newlines itself, in its own line spacing, which is the pitch split the
// capture caught.
class NoBreakEngine : public TextEngine {
public:
    std::vector<TextLine> MeasureWrapped(const std::vector<GlyphRun>& runs,
                                          float maxWidth,
                                          float lineSpacing) override {
        (void)maxWidth;
        (void)lineSpacing;
        TextLine line;
        float x = 0.0f;
        for (const GlyphRun& run : runs) {
            GlyphRun piece = run;
            piece.x = x;
            x += static_cast<float>(run.text.size()) * 8.0f;
            line.height = run.font.size;
            line.ascent = run.font.size;
            line.runs.push_back(std::move(piece));
        }
        line.width = x;
        return {line};
    }

    uint32_t HitTestOffset(const TextLine& line, float x,
                            bool* outTrailing) const override {
        if (outTrailing) *outTrailing = false;
        (void)line;
        return x <= 0.0f ? 0u : static_cast<uint32_t>(x / 8.0f);
    }

    platform::Rect OffsetToRect(const TextLine& line,
                                uint32_t offset) const override {
        platform::Rect rect;
        rect.x = static_cast<float>(offset) * 8.0f;
        rect.width = 8.0f;
        rect.height = line.height;
        return rect;
    }

    float LineHeight(const FontSpec& font) const override {
        return font.size * 1.5f;
    }
};

}  // namespace

TEST(SourceViewPitch, TheClassBreaksABufferTheEngineLeftUnsplit) {
    // The engine fails the seam's wrap rule and hands back the whole
    // buffer as one run. The class breaks it at its own newlines, and the
    // pitch is still the code role's em box, not the target's own line
    // spacing. Every byte stays in the block in order.
    const std::string source = "one\ntwo\nthree\nfour\n";
    const LayoutMetrics metrics = BaseMetrics();

    NoBreakEngine engine;
    DocumentRenderer renderer;
    renderer.SetTextEngine(&engine);
    renderer.SetTheme(metrics, BasePalette());
    renderer.SetSourceText(&source);
    renderer.SetSourceMode(true);
    const float kShellSize = 16.5f;
    renderer.SetCodeRoleSize(kShellSize);
    static const Document kEmpty;
    renderer.Measure(kEmpty, 600.0f);

    ASSERT_EQ(renderer.blocks().size(), 1u);
    const LaidOutBlock& block = renderer.blocks()[0];
    // One line per source break, the last one closed by the buffer's own
    // trailing newline.
    EXPECT_EQ(block.lines.size(), 4u);
    size_t bytes = 0;
    for (const TextLine& line : block.lines) {
        EXPECT_NEAR(line.height, metrics.codeLineHeight * kShellSize, 0.001f);
        for (const GlyphRun& run : line.runs) bytes += run.text.size();
    }
    // Every byte of the buffer is in exactly one drawn piece.
    EXPECT_EQ(bytes, source.size());
    // The block's map to the source is still the identity.
    EXPECT_EQ(block.visToSrc.size(), source.size() + 1);
    // And the caret still lands on every byte.
    for (uint32_t at = 0; at <= source.size(); ++at) {
        EXPECT_EQ(renderer.NormalizeToRenderedCaret(at), at);
    }
}

TEST(SourceViewPitch, AnEmptySourceLineKeepsItsLineBox) {
    // The blank line between two paragraphs is a line of the buffer. The
    // class breaks the buffer itself, so the lone break must still get a
    // line box: dropping it would close the gap the reader sees between
    // paragraphs, and the two ports would stop agreeing on the pitch.
    const std::string source = "one\n\ntwo\n";
    const LayoutMetrics metrics = BaseMetrics();

    NoBreakEngine engine;
    DocumentRenderer renderer;
    renderer.SetTextEngine(&engine);
    renderer.SetTheme(metrics, BasePalette());
    renderer.SetSourceText(&source);
    renderer.SetSourceMode(true);
    const float kShellSize = 16.5f;
    renderer.SetCodeRoleSize(kShellSize);
    static const Document kEmpty;
    renderer.Measure(kEmpty, 600.0f);

    ASSERT_EQ(renderer.blocks().size(), 1u);
    const LaidOutBlock& block = renderer.blocks()[0];
    ASSERT_EQ(block.lines.size(), 3u);
    // The middle line carries the break byte and no other, so it draws no
    // ink but keeps its box.
    std::string middle;
    for (const GlyphRun& run : block.lines[1].runs) middle += run.text;
    EXPECT_EQ(middle.find_first_not_of('\n'), std::string::npos);
    for (const TextLine& line : block.lines) {
        EXPECT_NEAR(line.height, metrics.codeLineHeight * kShellSize, 0.001f);
    }
    size_t bytes = 0;
    for (const TextLine& line : block.lines) {
        for (const GlyphRun& run : line.runs) bytes += run.text.size();
    }
    EXPECT_EQ(bytes, source.size());
}
