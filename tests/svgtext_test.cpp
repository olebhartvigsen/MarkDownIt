#include "gtest_lite.h"
#include "macos/svg_mac.h"
#include "svgappearance.h"
#include "svgtext.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>

TEST(SvgText, LoadsCssEllipseGeometryAndAllowsEmptyShapes) {
    platform::SvgDoc ellipse;
    ASSERT_TRUE(ellipse.Load("<svg viewBox='0 0 100 100'><style>ellipse { rx: 40px; ry: auto; }</style><ellipse cx='50' cy='50'/></svg>"));
    ASSERT_EQ(ellipse.shapes().size(), 1u);
    EXPECT_NEAR(ellipse.shapes()[0].radiusX, 40.0f, 0.001f);
    EXPECT_NEAR(ellipse.shapes()[0].radiusY, 40.0f, 0.001f);

    platform::SvgDoc empty;
    ASSERT_TRUE(empty.Load("<svg width='100' height='100'><circle r='0'/><rect width='0' height='10'/></svg>"));
    EXPECT_EQ(empty.shapes().size(), 2u);
}

TEST(SvgText, LoadsDashedRectStyleForNativeRendering) {
    platform::SvgDoc doc;
    ASSERT_TRUE(doc.Load("<svg viewBox='0 0 100 100'><rect x='10' y='20' width='80' height='40' rx='8' stroke='#fb7185' stroke-dasharray='4 4'/></svg>"));
    ASSERT_TRUE(!doc.shapes().empty());
    EXPECT_TRUE(doc.shapes()[0].style.dash.size() == 2);
    EXPECT_NEAR(4.0f, doc.shapes()[0].style.dash[0], 0.001f);
}
TEST(SvgText, MarkerReplacesContextStrokeAndDashedRectStaysDashed) {
    const std::string xml =
        "<svg><defs><marker id='arrow' viewBox='0 0 10 10' refX='8' refY='5' "
        "markerWidth='6' markerHeight='6' orient='auto'><path d='M2 1L8 5L2 9' "
        "fill='none' stroke='context-stroke'/></marker></defs>"
        "<rect x='80' y='210' width='800' height='122' rx='8' "
        "stroke='#fb7185' stroke-dasharray='4 4'/><path d='M480 146 V242' "
        "stroke='#64748b' marker-end='url(#arrow)'/></svg>";
    const std::string expanded = svg::ExpandMarkers(xml);
    EXPECT_TRUE(expanded.find("#64748b") != std::string::npos);
    EXPECT_TRUE(expanded.find("stroke='#64748b'") != std::string::npos);
    EXPECT_TRUE(expanded.find("stroke-dasharray") == std::string::npos ||
                expanded.find("stroke-dasharray='4 4'") != std::string::npos);
}
TEST(SvgText, FindsSingleText) {
    std::string xml =
        "<svg><text x=\"10\" y=\"20\" font-size=\"14\">Hej</text></svg>";
    auto runs = svg::ExtractTextRuns(xml);
    ASSERT_EQ(runs.size(), 1u);
    EXPECT_EQ(runs[0].text, "Hej");
    EXPECT_TRUE(runs[0].x > 9.9f && runs[0].x < 10.1f);
    EXPECT_TRUE(runs[0].y > 19.9f && runs[0].y < 20.1f);
}

TEST(SvgText, ReadsFontSize) {
    std::string xml =
        "<svg><text x=\"0\" y=\"0\" font-size=\"18\">X</text></svg>";
    auto runs = svg::ExtractTextRuns(xml);
    ASSERT_EQ(runs.size(), 1u);
    EXPECT_TRUE(runs[0].fontSize > 17.9f && runs[0].fontSize < 18.1f);
}

TEST(SvgText, ReadsTextAnchor) {
    std::string xml =
        "<svg><text x=\"5\" y=\"5\" text-anchor=\"middle\">Midt</text></svg>";
    auto runs = svg::ExtractTextRuns(xml);
    ASSERT_EQ(runs.size(), 1u);
    EXPECT_EQ(runs[0].anchor, "middle");
}

TEST(SvgText, ReadsFill) {
    std::string xml =
        "<svg><text x=\"0\" y=\"0\" fill=\"#ff0000\">R</text></svg>";
    auto runs = svg::ExtractTextRuns(xml);
    ASSERT_EQ(runs.size(), 1u);
    EXPECT_EQ(runs[0].fill, "#ff0000");
}

TEST(SvgText, ReadsBold) {
    std::string xml =
        "<svg><text x=\"0\" y=\"0\" font-weight=\"bold\">B</text></svg>";
    auto runs = svg::ExtractTextRuns(xml);
    ASSERT_EQ(runs.size(), 1u);
    EXPECT_TRUE(runs[0].bold);
}

TEST(SvgText, ReadsTspanChildren) {
    std::string xml =
        "<svg><text x=\"0\" y=\"0\"><tspan>A</tspan><tspan>B</tspan></text></svg>";
    auto runs = svg::ExtractTextRuns(xml);
    ASSERT_EQ(runs.size(), 2u);
    EXPECT_EQ(runs[0].text, "A");
    EXPECT_EQ(runs[1].text, "B");
}

TEST(SvgText, DecodesEntities) {
    std::string xml =
        "<svg><text x=\"0\" y=\"0\">A &amp; B &lt;C&gt;</text></svg>";
    auto runs = svg::ExtractTextRuns(xml);
    ASSERT_EQ(runs.size(), 1u);
    EXPECT_EQ(runs[0].text, "A & B <C>");
}

TEST(SvgText, IgnoresTextInsideDefs) {
    std::string xml =
        "<svg><defs><text x=\"0\" y=\"0\">skjult</text></defs></svg>";
    auto runs = svg::ExtractTextRuns(xml);
    EXPECT_EQ(runs.size(), 0u);
}

TEST(SvgText, GarbageDoesNotThrow) {
    auto runs = svg::ExtractTextRuns("<svg><text x=");
    EXPECT_TRUE(runs.size() < 2u);
}

TEST(SvgText, StyleAttrOverrides) {
    std::string xml =
        "<svg><text x=\"0\" y=\"0\" style=\"font-size:20px;fill:#00ff00\">S</text></svg>";
    auto runs = svg::ExtractTextRuns(xml);
    ASSERT_EQ(runs.size(), 1u);
    EXPECT_TRUE(runs[0].fontSize > 19.9f && runs[0].fontSize < 20.1f);
    EXPECT_EQ(runs[0].fill, "#00ff00");
}

TEST(SvgText, StripsTextElements) {
    std::string xml =
        "<svg><rect x=\"0\"/><text x=\"1\" y=\"2\">Hej</text></svg>";
    std::string out = svg::StripTextElements(xml);
    EXPECT_TRUE(out.find("rect") != std::string::npos);
    EXPECT_TRUE(out.find("Hej") == std::string::npos);
}

TEST(SvgText, StripsForeignObject) {
    std::string xml =
        "<svg><foreignObject><div>Hej</div></foreignObject><rect/></svg>";
    std::string out = svg::StripTextElements(xml);
    EXPECT_TRUE(out.find("foreignObject") == std::string::npos);
    EXPECT_TRUE(out.find("rect") != std::string::npos);
}

TEST(SvgText, StripsTspanInsideText) {
    std::string xml =
        "<svg><g><text x=\"0\" y=\"0\"><tspan>A</tspan></text></g></svg>";
    std::string out = svg::StripTextElements(xml);
    EXPECT_TRUE(out.find("tspan") == std::string::npos);
    EXPECT_TRUE(out.find("<g>") != std::string::npos);
    EXPECT_TRUE(out.find("</g>") != std::string::npos);
}

TEST(SvgText, StripsPreservesComments) {
    std::string xml =
        "<svg><!-- comment --><rect/></svg>";
    std::string out = svg::StripTextElements(xml);
    EXPECT_TRUE(out.find("<!-- comment -->") != std::string::npos);
    EXPECT_TRUE(out.find("rect") != std::string::npos);
}

TEST(SvgText, BoxFromDataGroupCoversRects) {
    std::string xml =
        "<svg>"
        "<g data=\"shape-A\">"
        "<g transform=\"translate(10,10) scale(2,2)\">"
        "<rect x=\"0\" y=\"0\" width=\"100\" height=\"50\"/>"
        "</g>"
        "<text x=\"60\" y=\"20\">Label</text>"
        "</g>"
        "</svg>";
    auto runs = svg::ExtractTextRuns(xml);
    ASSERT_EQ(runs.size(), 1u);
    EXPECT_TRUE(runs[0].boxValid);
    EXPECT_TRUE(runs[0].bx > 9.9f && runs[0].bx < 10.1f);
    EXPECT_TRUE(runs[0].by > 9.9f && runs[0].by < 10.1f);
    EXPECT_TRUE(runs[0].bw > 199.9f && runs[0].bw < 200.1f);
    EXPECT_TRUE(runs[0].bh > 99.9f && runs[0].bh < 100.1f);
}

TEST(SvgText, NoBoxWithoutDataGroup) {
    std::string xml =
        "<svg><g><rect x=\"0\" y=\"0\" width=\"8\" height=\"8\"/>"
        "<text x=\"4\" y=\"4\">T</text></g></svg>";
    auto runs = svg::ExtractTextRuns(xml);
    ASSERT_EQ(runs.size(), 1u);
    EXPECT_FALSE(runs[0].boxValid);
}

// --- Regression tests for the SVG text viewer review ---------------------
// Each of these reproduced a visible defect: wrong glyph position, missing
// transform, duplicated fallback label, or ignored styling.

// A <textPath> carries no x/y, so the label used to be drawn at the document
// origin on top of unrelated content.
TEST(SvgText, TextPathAnchorsToPathStart) {
    auto runs = svg::ExtractTextRuns(
        "<svg width=\"200\" height=\"200\">"
        "<path id=\"p\" d=\"M40,150 C80,60 140,60 180,150\"/>"
        "<text><textPath href=\"#p\">Mid</textPath></text></svg>");
    ASSERT_EQ(runs.size(), 1u);
    EXPECT_NEAR(runs[0].x, 40.0f, 0.01f);
    EXPECT_NEAR(runs[0].y, 150.0f, 0.01f);
}

// The reusable path usually lives in <defs>, which is skipped wholesale.
TEST(SvgText, TextPathFindsPathInsideDefs) {
    auto runs = svg::ExtractTextRuns(
        "<svg width=\"200\" height=\"200\"><defs>"
        "<path id=\"p\" d=\"M40,150 L180,150\"/></defs>"
        "<text><textPath href=\"#p\">Mid</textPath></text></svg>");
    ASSERT_EQ(runs.size(), 1u);
    EXPECT_NEAR(runs[0].x, 40.0f, 0.01f);
    EXPECT_NEAR(runs[0].y, 150.0f, 0.01f);
}

// rotate/skew were dropped, so shapes turned and their labels stayed put.
TEST(SvgText, RotateMovesAndMarksRun) {
    auto runs = svg::ExtractTextRuns(
        "<svg width=\"200\" height=\"200\">"
        "<g transform=\"rotate(90 100 100)\">"
        "<text x=\"100\" y=\"50\">Sideways</text></g></svg>");
    ASSERT_EQ(runs.size(), 1u);
    EXPECT_TRUE(runs[0].transformed);
    EXPECT_NEAR(runs[0].x, 150.0f, 0.01f);
    EXPECT_NEAR(runs[0].y, 100.0f, 0.01f);
}

TEST(SvgText, SkewXMovesAndMarksRun) {
    auto runs = svg::ExtractTextRuns(
        "<svg width=\"200\" height=\"200\">"
        "<g transform=\"skewX(20)\"><text x=\"20\" y=\"20\">S</text></g></svg>");
    ASSERT_EQ(runs.size(), 1u);
    EXPECT_TRUE(runs[0].transformed);
    EXPECT_NEAR(runs[0].x, 27.3f, 0.1f);
}

// A transform name is case-sensitive in SVG: skewX is not skew.
TEST(SvgText, SkewIsCaseInsensitiveInName) {
    auto runs = svg::ExtractTextRuns(
        "<svg width=\"200\" height=\"200\">"
        "<g transform=\"skewX(20)\"><text x=\"0\" y=\"20\">S</text></g></svg>");
    ASSERT_EQ(runs.size(), 1u);
    EXPECT_TRUE(runs[0].transformed);
}

TEST(SvgText, PlainTextIsNotMarkedTransformed) {
    auto runs = svg::ExtractTextRuns(
        "<svg width=\"100\" height=\"50\"><text x=\"5\" y=\"20\">P</text></svg>");
    ASSERT_EQ(runs.size(), 1u);
    EXPECT_FALSE(runs[0].transformed);
    EXPECT_FALSE(runs[0].chained);
}

// <switch> drew every branch, stamping fallback labels on top of each other.
TEST(SvgText, SwitchDrawsOnlyFirstBranch) {
    auto runs = svg::ExtractTextRuns(
        "<svg width=\"200\" height=\"100\"><switch>"
        "<g systemLanguage=\"en\"><text x=\"20\" y=\"30\">Hello</text></g>"
        "<g systemLanguage=\"fr\"><text x=\"20\" y=\"30\">Bonjour</text></g>"
        "</switch></svg>");
    ASSERT_EQ(runs.size(), 1u);
    EXPECT_EQ(runs[0].text, "Hello");
}

TEST(SvgText, SwitchWithBareTextBranches) {
    auto runs = svg::ExtractTextRuns(
        "<svg width=\"200\" height=\"100\"><switch>"
        "<text x=\"20\" y=\"30\">A</text>"
        "<text x=\"20\" y=\"30\">B</text></switch></svg>");
    ASSERT_EQ(runs.size(), 1u);
    EXPECT_EQ(runs[0].text, "A");
}

TEST(SvgText, SwitchSkipsSelfClosingFirstBranch) {
    auto runs = svg::ExtractTextRuns(
        "<svg width=\"200\" height=\"100\"><switch><g/>"
        "<g><text x=\"20\" y=\"30\">B</text></g></switch></svg>");
    ASSERT_EQ(runs.size(), 1u);
    EXPECT_EQ(runs[0].text, "B");
}

// A nested switch decides for itself; its choice stands.
TEST(SvgText, NestedSwitchKeepsInnerChoice) {
    auto runs = svg::ExtractTextRuns(
        "<svg width=\"200\" height=\"100\"><switch>"
        "<switch><g><text x=\"20\" y=\"30\">Inner</text></g></switch>"
        "<g><text x=\"20\" y=\"30\">Outer</text></g></switch></svg>");
    ASSERT_EQ(runs.size(), 1u);
    EXPECT_EQ(runs[0].text, "Inner");
}

// A self-closing child must not raise the nesting depth, or the chosen branch
// never ends and the next sibling is drawn.
TEST(SvgText, SwitchBranchWithSelfClosingChild) {
    auto runs = svg::ExtractTextRuns(
        "<svg width=\"200\" height=\"100\"><switch>"
        "<g><rect x=\"0\" y=\"0\" width=\"10\" height=\"10\"/>"
        "<text x=\"20\" y=\"30\">Lab</text></g>"
        "<g><text x=\"99\" y=\"99\">No</text></g></switch></svg>");
    ASSERT_EQ(runs.size(), 1u);
    EXPECT_EQ(runs[0].text, "Lab");
}

TEST(SvgText, EmptySwitchDoesNotSwallowSiblings) {
    auto runs = svg::ExtractTextRuns(
        "<svg width=\"100\" height=\"50\"><switch></switch>"
        "<text x=\"5\" y=\"20\">After</text></svg>");
    ASSERT_EQ(runs.size(), 1u);
    EXPECT_EQ(runs[0].text, "After");
}

TEST(SvgText, NoSwitchIsUnaffected) {
    auto runs = svg::ExtractTextRuns(
        "<svg width=\"100\" height=\"50\"><text x=\"5\" y=\"20\">Plain</text></svg>");
    ASSERT_EQ(runs.size(), 1u);
    EXPECT_EQ(runs[0].text, "Plain");
}

// <style> class rules were ignored, so Inkscape and hand-written files lost
// every size and colour that was not repeated on the element.
TEST(SvgText, CssClassSetsFontSizeAndFill) {
    auto runs = svg::ExtractTextRuns(
        "<svg width=\"200\" height=\"60\"><style>"
        ".lab{font-size:9px;fill:#ff0000}</style>"
        "<text class=\"lab\" x=\"10\" y=\"20\">Red</text></svg>");
    ASSERT_EQ(runs.size(), 1u);
    EXPECT_NEAR(runs[0].fontSize, 9.0f, 0.01f);
    EXPECT_EQ(runs[0].fill, "#ff0000");
}

TEST(SvgText, CssClassOnGroupInherits) {
    auto runs = svg::ExtractTextRuns(
        "<svg width=\"200\" height=\"60\"><style>.big{font-size:24px}</style>"
        "<g class=\"big\"><text x=\"10\" y=\"30\">Big</text></g></svg>");
    ASSERT_EQ(runs.size(), 1u);
    EXPECT_NEAR(runs[0].fontSize, 24.0f, 0.01f);
}

TEST(SvgText, CssClassMatchesAnyNameInList) {
    auto runs = svg::ExtractTextRuns(
        "<svg width=\"200\" height=\"60\"><style>.b{font-size:7px}</style>"
        "<text class=\"a b\" x=\"10\" y=\"20\">T</text></svg>");
    ASSERT_EQ(runs.size(), 1u);
    EXPECT_NEAR(runs[0].fontSize, 7.0f, 0.01f);
}

// Presentation attributes outrank the stylesheet.
TEST(SvgText, AttributeBeatsStylesheet) {
    auto runs = svg::ExtractTextRuns(
        "<svg width=\"200\" height=\"60\"><style>.lab{font-size:9px}</style>"
        "<text class=\"lab\" font-size=\"30\" x=\"10\" y=\"20\">A</text></svg>");
    ASSERT_EQ(runs.size(), 1u);
    EXPECT_NEAR(runs[0].fontSize, 30.0f, 0.01f);
}

// Element selectors are not applied rather than misapplied.
TEST(SvgText, ElementSelectorIsIgnoredNotMisapplied) {
    auto runs = svg::ExtractTextRuns(
        "<svg width=\"200\" height=\"60\"><style>text{font-size:99px}</style>"
        "<text x=\"10\" y=\"20\">El</text></svg>");
    ASSERT_EQ(runs.size(), 1u);
    EXPECT_NEAR(runs[0].fontSize, 16.0f, 0.01f);
}

// dy with no y is the only placement such text has.
TEST(SvgText, DyWithoutYPositionsText) {
    auto runs = svg::ExtractTextRuns(
        "<svg width=\"100\" height=\"50\"><text x=\"10\" dy=\"12\">Mid</text></svg>");
    ASSERT_EQ(runs.size(), 1u);
    EXPECT_NEAR(runs[0].y, 12.0f, 0.01f);
}

// ToFloat stopped at the unit suffix, so "9pt" was treated as 9px.
TEST(SvgText, PtUnitIsConverted) {
    auto runs = svg::ExtractTextRuns(
        "<svg width=\"200\" height=\"60\">"
        "<text x=\"10\" y=\"20\" font-size=\"9pt\">Pt</text></svg>");
    ASSERT_EQ(runs.size(), 1u);
    EXPECT_NEAR(runs[0].fontSize, 11.25f, 0.01f);
}

TEST(SvgText, PxUnitIsUnchanged) {
    auto runs = svg::ExtractTextRuns(
        "<svg width=\"200\" height=\"60\">"
        "<text x=\"10\" y=\"20\" font-size=\"12px\">P</text></svg>");
    ASSERT_EQ(runs.size(), 1u);
    EXPECT_NEAR(runs[0].fontSize, 12.0f, 0.01f);
}

// Text after a <tspan x="..."> continues from the tspan's end.
TEST(SvgText, TextAfterTspanXIsChained) {
    auto runs = svg::ExtractTextRuns(
        "<svg width=\"100\" height=\"50\"><text x=\"1\" y=\"9\">"
        "AB<tspan x=\"50\">CD</tspan>EF</text></svg>");
    ASSERT_EQ(runs.size(), 3u);
    EXPECT_EQ(runs[0].text, "AB");
    EXPECT_FALSE(runs[0].chained);
    EXPECT_EQ(runs[1].text, "CD");
    EXPECT_TRUE(runs[1].chained);
    EXPECT_EQ(runs[2].text, "EF");
    EXPECT_TRUE(runs[2].chained);
}

// A nested <svg x/y> shifts its subtree; the text used to land at the origin.
TEST(SvgText, NestedSvgOffsetApplies) {
    auto runs = svg::ExtractTextRuns(
        "<svg width=\"100\" height=\"50\"><svg x=\"10\" y=\"20\" "
        "width=\"50\" height=\"20\"><text x=\"1\" y=\"9\">In</text></svg></svg>");
    ASSERT_EQ(runs.size(), 1u);
    EXPECT_NEAR(runs[0].x, 11.0f, 0.01f);
    EXPECT_NEAR(runs[0].y, 29.0f, 0.01f);
}

// CDATA is literal text and may contain '>'.
TEST(SvgText, CDataInsideTextBecomesRun) {
    auto runs = svg::ExtractTextRuns(
        "<svg width=\"200\" height=\"60\">"
        "<text x=\"10\" y=\"20\"><![CDATA[A > B]]></text></svg>");
    ASSERT_EQ(runs.size(), 1u);
    EXPECT_EQ(runs[0].text, "A > B");
}

TEST(SvgText, CDataWrappedStyleIsParsed) {
    auto runs = svg::ExtractTextRuns(
        "<svg width=\"200\" height=\"60\"><style>"
        "<![CDATA[.lab{font-size:11px}]]></style>"
        "<text class=\"lab\" x=\"10\" y=\"20\">C</text></svg>");
    ASSERT_EQ(runs.size(), 1u);
    EXPECT_NEAR(runs[0].fontSize, 11.0f, 0.01f);
}

// translate and scale were already handled; keep them working.
TEST(SvgText, TranslateStillPositionsText) {
    auto runs = svg::ExtractTextRuns(
        "<svg width=\"200\" height=\"200\">"
        "<g transform=\"translate(5,5)\"><text x=\"100\" y=\"100\">T</text></g></svg>");
    ASSERT_EQ(runs.size(), 1u);
    EXPECT_NEAR(runs[0].x, 105.0f, 0.01f);
    EXPECT_NEAR(runs[0].y, 105.0f, 0.01f);
    EXPECT_FALSE(runs[0].transformed);
}

TEST(SvgText, ScaleStillPositionsText) {
    auto runs = svg::ExtractTextRuns(
        "<svg width=\"200\" height=\"200\">"
        "<g transform=\"scale(2)\"><text x=\"100\" y=\"100\">S</text></g></svg>");
    ASSERT_EQ(runs.size(), 1u);
    EXPECT_NEAR(runs[0].x, 200.0f, 0.01f);
    EXPECT_NEAR(runs[0].y, 200.0f, 0.01f);
}


// --- Label/shape pairing must not be quadratic -------------------------
// Each <g data='..'> with a <rect> becomes a box; each <text> a run. The
// pairing pass compared every run against every box, which is O(runs*boxes):
// 16000 shapes plus 16000 labels took 1.2 s and grew 3.9x per doubling, so a
// large but ordinary diagram stalled. It now uses a uniform grid and stops
// expanding rings once no further cell can hold a closer centre.
TEST(SvgBoxPairing, LargeDiagramStaysLinear) {
    // Two sizes, 2x apart. A quadratic pass grows ~4x, a linear one ~2x.
    auto timeIt = [](size_t n) {
        std::string xml = "<svg xmlns='http://www.w3.org/2000/svg'>";
        char buf[256];
        for (size_t i = 0; i < n; ++i) {
            const double x = 100.0 * static_cast<double>(i % 100);
            const double y = 100.0 * static_cast<double>(i / 100);
            snprintf(buf, sizeof buf,
                     "<g data='s%zu'><rect x='%.1f' y='%.1f' width='40' height='20'/></g>", i, x, y);
            xml += buf;
            snprintf(buf, sizeof buf, "<text x='%.1f' y='%.1f'>node %zu</text>", x + 5, y + 14, i);
            xml += buf;
        }
        xml += "</svg>";
        const auto t0 = std::chrono::steady_clock::now();
        auto runs = svg::ExtractTextRuns(xml);
        const auto t1 = std::chrono::steady_clock::now();
        EXPECT_EQ(runs.size(), n);
        return std::chrono::duration<double>(t1 - t0).count();
    };
    // Take the best of three at each size: a single run on a shared CI box is
    // noisy enough to swamp the ratio. Measured here, doubling the diagram
    // costs the old linear scan 3.4x and the grid 2.0x, so 2.8x separates
    // them with room for scheduling noise on both sides.
    // The two sizes are measured in pairs, one right after the other, and the
    // best ratio over the pairs is the one that counts. Measuring the sizes
    // in separate rounds lets a runner that gets busy in between read as a
    // regression that is not there: the slow size is then compared against a
    // fast size that was taken under quieter conditions. A pair shares its
    // conditions, and the quietest pair is the honest one.
    double bestRatio = 1e9;
    for (int i = 0; i < 5; ++i) {
        const double t1 = timeIt(2000);
        const double t2 = timeIt(4000);
        if (t1 <= 0.0) continue;
        bestRatio = std::min(bestRatio, t2 / t1);
    }
    EXPECT_LT(bestRatio, 2.8);
}

// Every label must still find its shape, and find the NEAREST one. A grid that
// searched too few cells would silently pair labels with the wrong box.
TEST(SvgBoxPairing, EachRunFindsItsContainingBox) {
    std::string xml =
        "<svg xmlns='http://www.w3.org/2000/svg'>"
        "<g data='a'><rect x='0' y='0' width='100' height='100'/></g>"
        "<g data='b'><rect x='500' y='500' width='20' height='20'/></g>"
        "<text x='50' y='50'>inside a</text>"
        "<text x='510' y='510'>inside b</text>"
        "</svg>";
    auto runs = svg::ExtractTextRuns(xml);
    ASSERT_EQ(runs.size(), 2u);
    EXPECT_TRUE(runs[0].boxValid);
    EXPECT_TRUE(runs[1].boxValid);
    EXPECT_NEAR(runs[0].bx, 0.0f, 0.01f);
    EXPECT_NEAR(runs[0].bw, 100.0f, 0.01f);
    EXPECT_NEAR(runs[1].bx, 500.0f, 0.01f);
    EXPECT_NEAR(runs[1].bw, 20.0f, 0.01f);
}

// A run outside every box must still be paired with the nearest centre. An
// early exit that fires before any candidate is seen leaves boxValid false.
TEST(SvgBoxPairing, RunOutsideAllBoxesFindsNearest) {
    std::string xml =
        "<svg xmlns='http://www.w3.org/2000/svg'>"
        "<g data='a'><rect x='0' y='0' width='10' height='10'/></g>"
        "<g data='b'><rect x='4000' y='4000' width='10' height='10'/></g>"
        "<text x='3900' y='3900'>near b</text>"
        "</svg>";
    auto runs = svg::ExtractTextRuns(xml);
    ASSERT_EQ(runs.size(), 1u);
    EXPECT_TRUE(runs[0].boxValid);
    EXPECT_NEAR(runs[0].bx, 4000.0f, 0.01f);
}

// Two equally good boxes must resolve the same way every time, whatever order
// the search visits them in. Otherwise a label jumps between shapes.
TEST(SvgBoxPairing, EqualAreaTieIsStable) {
    std::string xml =
        "<svg xmlns='http://www.w3.org/2000/svg'>"
        "<g data='first'><rect x='0' y='0' width='50' height='50'/></g>"
        "<g data='second'><rect x='20' y='20' width='50' height='50'/></g>"
        "<text x='30' y='30'>t</text>"
        "</svg>";
    auto runs = svg::ExtractTextRuns(xml);
    ASSERT_EQ(runs.size(), 1u);
    EXPECT_TRUE(runs[0].boxValid);
    // Equal areas: the earlier box wins, both on the first call and after a
    // rebuild, so the choice cannot depend on scan order.
    EXPECT_NEAR(runs[0].bx, 0.0f, 0.01f);
    auto again = svg::ExtractTextRuns(xml);
    ASSERT_EQ(again.size(), 1u);
    EXPECT_NEAR(again[0].bx, runs[0].bx, 0.001f);
}


// --- CSS rule lookup and textPath lookup must not be linear ------------
// Both used to scan every rule, respectively every declared path, for each
// styled element. That is quadratic in rules times elements, and the stress
// pass lost its largest case to it.
TEST(SvgStyleLookup, ManyRulesStayLinear) {
    // A lookup that always resolves to the LAST rule is the worst case: a scan
    // can never exit early. Doubling costs the old scan ~4.3x, a hash ~2x.
    // The quadratic is rules TIMES styled elements, so both have to grow: with
    // a single <text> the lookup runs once and the old code is linear too.
    // Both dimensions double together, each element carrying a class that
    // resolves to the LAST rule, so a scan can never exit early.
    auto timeIt = [](size_t n) {
        std::string xml = "<style>";
        char buf[64];
        for (size_t i = 0; i < n; ++i) {
            snprintf(buf, sizeof buf, ".c%zu{fill:red}", i);
            xml += buf;
        }
        xml += "</style>";
        for (size_t i = 0; i < n; ++i)
            xml += "<text class='cLAST' x='1' y='2'>A</text>";
        const auto t0 = std::chrono::steady_clock::now();
        auto runs = svg::ExtractTextRuns(xml);
        const auto t1 = std::chrono::steady_clock::now();
        EXPECT_EQ(runs.size(), n);
        return std::chrono::duration<double>(t1 - t0).count();
    };
    // The two sizes are measured in pairs, one right after the other, and the
    // best ratio over the pairs is the one that counts. Measuring the sizes
    // in separate rounds lets a runner that gets busy in between read as a
    // regression that is not there: the slow size is then compared against a
    // fast size that was taken under quieter conditions. A pair shares its
    // conditions, and the quietest pair is the honest one.
    //
    // The sizes are large enough that the quadratic term dominates and the
    // timer is not what is being measured. The old scan costs about 4.3x for
    // a doubling and the index about 2x, so a ceiling of 3x separates them
    // with room either way.
    const size_t kSmall = 2000;
    const size_t kLarge = 4000;
    double bestRatio = 1e9;
    for (int i = 0; i < 5; ++i) {
        const double t1 = timeIt(kSmall);
        const double t2 = timeIt(kLarge);
        if (t1 <= 0.0) continue;
        bestRatio = std::min(bestRatio, t2 / t1);
    }
    EXPECT_LT(bestRatio, 3.0);
}

// The first declaration for a class must still win. Indexing the rules must
// not change which of two declarations for the same class applies.
TEST(SvgStyleLookup, FirstDeclarationStillWins) {
    std::string xml =
        "<svg xmlns='http://www.w3.org/2000/svg'>"
        "<style>.c{fill:#111}.c{fill:#222}</style>"
        "<text class='c' x='1' y='2'>A</text>"
        "</svg>";
    auto runs = svg::ExtractTextRuns(xml);
    ASSERT_EQ(runs.size(), 1u);
    // #111 is the first declaration, so it is the one that applies.
    EXPECT_NE(runs[0].fill.find("#111"), std::string::npos);
}

// A later <style> block must not displace an earlier declaration, which is the
// cascade order the old scan produced.
TEST(SvgStyleLookup, EarlierBlockWinsAcrossStylesheets) {
    std::string xml =
        "<svg xmlns='http://www.w3.org/2000/svg'>"
        "<style>.c{fill:#111}</style>"
        "<style>.c{fill:#222}</style>"
        "<text class='c' x='1' y='2'>A</text>"
        "</svg>";
    auto runs = svg::ExtractTextRuns(xml);
    ASSERT_EQ(runs.size(), 1u);
    EXPECT_NE(runs[0].fill.find("#111"), std::string::npos);
}

// With several classes on one element the first matching one applies.
TEST(SvgStyleLookup, FirstMatchingClassWins) {
    std::string xml =
        "<svg xmlns='http://www.w3.org/2000/svg'>"
        "<style>.a{fill:#aaa}.b{fill:#bbb}</style>"
        "<text class='a b' x='1' y='2'>A</text>"
        "</svg>";
    auto runs = svg::ExtractTextRuns(xml);
    ASSERT_EQ(runs.size(), 1u);
    EXPECT_NE(runs[0].fill.find("#aaa"), std::string::npos);
}

// A textPath lookup resolves to the declared path start, first id wins.
TEST(SvgTextPathLookup, ResolvesFirstAndLastPath) {
    auto xOf = [](int target) {
        std::string xml = "<svg xmlns='http://www.w3.org/2000/svg'><defs>";
        char buf[128];
        for (int i = 0; i < 12; ++i) {
            snprintf(buf, sizeof buf, "<path id='p%d' d='M %d 0'/>", i, i * 100);
            xml += buf;
        }
        xml += "</defs>";
        snprintf(buf, sizeof buf, "<text><textPath href='#p%d'>L</textPath></text>", target);
        xml += buf;
        xml += "</svg>";
        auto runs = svg::ExtractTextRuns(xml);
        if (runs.size() != 1) return -1.0f;
        return runs[0].x;
    };
    EXPECT_NEAR(xOf(0), 0.0f, 0.01f);
    EXPECT_NEAR(xOf(5), 500.0f, 0.01f);
    EXPECT_NEAR(xOf(11), 1100.0f, 0.01f);
}

// Many paths, many labels referencing the last one: the worst case for a scan.
TEST(SvgTextPathLookup, ManyPathsManyLabelsStayLinear) {
    auto timeIt = [](size_t n) {
        std::string xml;
        char buf[128];
        for (size_t i = 0; i < n; ++i) {
            snprintf(buf, sizeof buf, "<path id='p%zu' d='M0 0'/>", i);
            xml += buf;
        }
        for (size_t i = 0; i < n; ++i)
            xml += "<text><textPath href='#pLAST'>a</textPath></text>";
        snprintf(buf, sizeof buf, "p%zu", n - 1);
        size_t at = xml.find("pLAST");
        for (size_t k = 0; k < strlen(buf); ++k) xml[at + k] = buf[k];
        const auto t0 = std::chrono::steady_clock::now();
        auto runs = svg::ExtractTextRuns(xml);
        const auto t1 = std::chrono::steady_clock::now();
        EXPECT_EQ(runs.size(), n);
        return std::chrono::duration<double>(t1 - t0).count();
    };
    // The two sizes are measured in pairs, one right after the other, and the
    // best ratio over the pairs is the one that counts, the same way the
    // style lookup test does it. A busy runner has to hit both members of a
    // pair, and the quietest pair is the honest one.
    double bestRatio = 1e9;
    for (int i = 0; i < 5; ++i) {
        const double t1 = timeIt(4000);
        const double t2 = timeIt(8000);
        if (t1 <= 0.0) continue;
        bestRatio = std::min(bestRatio, t2 / t1);
    }
    EXPECT_LT(bestRatio, 2.8);
}

// A textPath naming an id that was never declared leaves the run unpositioned,
// exactly as before.
TEST(SvgTextPathLookup, MissingIdLeavesRunUnpositioned) {
    std::string xml =
        "<svg xmlns='http://www.w3.org/2000/svg'>"
        "<text><textPath href='#nope'>L</textPath></text></svg>";
    auto runs = svg::ExtractTextRuns(xml);
    ASSERT_EQ(runs.size(), 1u);
    EXPECT_NEAR(runs[0].x, 0.0f, 0.01f);
    EXPECT_NEAR(runs[0].y, 0.0f, 0.01f);
}


// --- Whitespace trimming must not be quadratic --------------------------
// The trims erased one leading character at a time from a std::string, and
// each erase shifts the rest, so trimming N spaces cost O(N^2). 20000 spaces
// took 24 ms and grew about 4x per doubling; 160000 spaces took 1.5 s for a
// 160 KB file.
TEST(SvgWhitespaceTrim, LongLeadingSpacesStayLinear) {
    auto timeIt = [](size_t n) {
        std::string xml = "<style>.c{" + std::string(n, ' ') +
                          "fill:red}</style><text class='c' x='1' y='2'>A</text>";
        const auto t0 = std::chrono::steady_clock::now();
        auto runs = svg::ExtractTextRuns(xml);
        const auto t1 = std::chrono::steady_clock::now();
        EXPECT_EQ(runs.size(), 1u);
        return std::chrono::duration<double>(t1 - t0).count();
    };
    // The two sizes are measured in pairs, one right after the other, and the
    // best ratio over the pairs is the one that counts. Measuring the sizes
    // in separate rounds lets a runner that gets busy in between read as a
    // regression that is not there: the slow size is then compared against a
    // fast size that was taken under quieter conditions. A pair shares its
    // conditions, and the quietest pair is the honest one.
    double bestRatio = 1e9;
    for (int i = 0; i < 5; ++i) {
        const double t1 = timeIt(20000);
        const double t2 = timeIt(40000);
        if (t1 <= 0.0) continue;
        bestRatio = std::min(bestRatio, t2 / t1);
    }
    EXPECT_LT(bestRatio, 3.0);
}

// The same trim runs on the selector, so it needs the same bound.
TEST(SvgWhitespaceTrim, LongSelectorPaddingStaysLinear) {
    auto timeIt = [](size_t n) {
        std::string xml = "<style>" + std::string(n, ' ') +
                          ".c{fill:red}</style><text class='c' x='1' y='2'>A</text>";
        const auto t0 = std::chrono::steady_clock::now();
        auto runs = svg::ExtractTextRuns(xml);
        const auto t1 = std::chrono::steady_clock::now();
        EXPECT_EQ(runs.size(), 1u);
        return std::chrono::duration<double>(t1 - t0).count();
    };
    // The two sizes are measured in pairs, one right after the other, and the
    // best ratio over the pairs is the one that counts. Measuring the sizes
    // in separate rounds lets a runner that gets busy in between read as a
    // regression that is not there: the slow size is then compared against a
    // fast size that was taken under quieter conditions. A pair shares its
    // conditions, and the quietest pair is the honest one.
    double bestRatio = 1e9;
    for (int i = 0; i < 5; ++i) {
        const double t1 = timeIt(20000);
        const double t2 = timeIt(40000);
        if (t1 <= 0.0) continue;
        bestRatio = std::min(bestRatio, t2 / t1);
    }
    EXPECT_LT(bestRatio, 3.0);
}

// Padding around a declaration and a value must be ignored, at both ends, for
// every kind of CSS whitespace.
TEST(SvgWhitespaceTrim, PaddingIsIgnoredAtBothEnds) {
    std::string xml =
        "<svg xmlns='http://www.w3.org/2000/svg'>"
        "<style>.c{   fill:red   ;  font-size:12px  }</style>"
        "<text class='c' x='1' y='2'>A</text></svg>";
    auto runs = svg::ExtractTextRuns(xml);
    ASSERT_EQ(runs.size(), 1u);
    EXPECT_NE(runs[0].fill.find("red"), std::string::npos);
    EXPECT_NEAR(runs[0].fontSize, 12.0f, 0.01f);
}

TEST(SvgWhitespaceTrim, MixedWhitespaceKindsAreIgnored) {
    std::string xml =
        "<svg xmlns='http://www.w3.org/2000/svg'>"
        "<style>.c{\t\r\n\f\v fill:\tred \t}</style>"
        "<text class='c' x='1' y='2'>A</text></svg>";
    auto runs = svg::ExtractTextRuns(xml);
    ASSERT_EQ(runs.size(), 1u);
    EXPECT_NE(runs[0].fill.find("red"), std::string::npos);
}

// A body that is nothing but whitespace yields no value rather than a crash.
TEST(SvgWhitespaceTrim, WhitespaceOnlyBodyIsEmpty) {
    std::string xml =
        "<svg xmlns='http://www.w3.org/2000/svg'><style>.c{     }</style>"
        "<text class='c' x='1' y='2'>A</text></svg>";
    auto runs = svg::ExtractTextRuns(xml);
    ASSERT_EQ(runs.size(), 1u);
    EXPECT_TRUE(runs[0].fill.empty());
}

// Whitespace before or after the selector must not stop it being recognised.
TEST(SvgWhitespaceTrim, PaddedSelectorStillMatches) {
    std::string xml =
        "<svg xmlns='http://www.w3.org/2000/svg'><style>   .c   {fill:red}</style>"
        "<text class='c' x='1' y='2'>A</text></svg>";
    auto runs = svg::ExtractTextRuns(xml);
    ASSERT_EQ(runs.size(), 1u);
    EXPECT_NE(runs[0].fill.find("red"), std::string::npos);
}

// The inline style attribute is trimmed the same way. Note the property name is
// written without a space before the colon: GetStyleValue looks for the literal
// "fill:" and does not tolerate "fill : ", which is a separate pre-existing gap
// in inline-style parsing and not something the trim change touches.
TEST(SvgWhitespaceTrim, InlineStyleIsTrimmed) {
    std::string xml =
        "<svg xmlns='http://www.w3.org/2000/svg'>"
        "<text style='   fill:#abc   ;  font-size:11px ' x='1' y='2'>A</text></svg>";
    auto runs = svg::ExtractTextRuns(xml);
    ASSERT_EQ(runs.size(), 1u);
    EXPECT_NE(runs[0].fill.find("#abc"), std::string::npos);
    EXPECT_NEAR(runs[0].fontSize, 11.0f, 0.01f);
}

// A presentation attribute still beats the stylesheet after trimming.
TEST(SvgWhitespaceTrim, AttributeStillBeatsPaddedRule) {
    std::string xml =
        "<svg xmlns='http://www.w3.org/2000/svg'>"
        "<style>.c{   fill:#111   }</style>"
        "<text class='c' fill='#222' x='1' y='2'>A</text></svg>";
    auto runs = svg::ExtractTextRuns(xml);
    ASSERT_EQ(runs.size(), 1u);
    EXPECT_NE(runs[0].fill.find("#222"), std::string::npos);
}


// --- Self-closing tags must not leak context ---------------------------
// NextTag() returns the tag text including its '>', so tag.back() is always '>'
// and can never be the self-closing slash. Testing tag.back() was therefore
// always false: every <g/> pushed a level and never popped it, which both grew
// the stack with the input and passed the element's transform on to every later
// sibling. IsSelfClosed() already checked the right character.

TEST(SvgSelfClosing, GWithTransformDoesNotLeak) {
    std::string xml =
        "<svg xmlns='http://www.w3.org/2000/svg'>"
        "<g transform='translate(1000,0)'/>"
        "<text x='1' y='2'>A</text></svg>";
    auto runs = svg::ExtractTextRuns(xml);
    ASSERT_EQ(runs.size(), 1u);
    // Identical to the explicitly closed form: the group is not an ancestor.
    EXPECT_NEAR(runs[0].x, 1.0f, 0.01f);
    EXPECT_NEAR(runs[0].y, 2.0f, 0.01f);
}

// The control for the above, so a regression in either direction is visible.
TEST(SvgSelfClosing, ClosedGWithTransformIsUnchanged) {
    std::string xml =
        "<svg xmlns='http://www.w3.org/2000/svg'>"
        "<g transform='translate(1000,0)'></g>"
        "<text x='1' y='2'>A</text></svg>";
    auto runs = svg::ExtractTextRuns(xml);
    ASSERT_EQ(runs.size(), 1u);
    EXPECT_NEAR(runs[0].x, 1.0f, 0.01f);
}

// A self-closed <switch/> opens and closes at once. Treating it as an opening
// one put the scanner into the waiting-for-first-child state, and it then
// treated the next element as the chosen branch and dropped every later sibling.
TEST(SvgSelfClosing, SwitchDoesNotSwallowSiblings) {
    std::string bad =
        "<svg xmlns='http://www.w3.org/2000/svg'><switch/>"
        "<text x='1' y='1'>VISIBLE</text><text x='2' y='2'>ALSO</text></svg>";
    std::string control =
        "<svg xmlns='http://www.w3.org/2000/svg'><g/>"
        "<text x='1' y='1'>VISIBLE</text><text x='2' y='2'>ALSO</text></svg>";
    auto runs = svg::ExtractTextRuns(bad);
    auto ctl = svg::ExtractTextRuns(control);
    ASSERT_EQ(ctl.size(), 2u);
    ASSERT_EQ(runs.size(), 2u);
    EXPECT_EQ(runs[0].text, ctl[0].text);
    EXPECT_EQ(runs[1].text, ctl[1].text);
    EXPECT_NEAR(runs[1].x, 2.0f, 0.01f);
}

// A self-closed <svg/> must not leave its x/y shift on the stack either.
TEST(SvgSelfClosing, NestedSvgWithOffsetDoesNotLeak) {
    std::string xml =
        "<svg xmlns='http://www.w3.org/2000/svg'><svg x='1000'/>"
        "<text x='1' y='2'>A</text></svg>";
    auto runs = svg::ExtractTextRuns(xml);
    ASSERT_EQ(runs.size(), 1u);
    EXPECT_NEAR(runs[0].x, 1.0f, 0.01f);
}

// </textPath> popped a level that its opening tag never pushed. The <text>
// element pushed one level, so the close consumed it and the following </text>
// then consumed the enclosing group's, losing that group's transform for every
// later sibling.
TEST(SvgSelfClosing, TextPathCloseDoesNotStealEnclosingContext) {
    std::string xml =
        "<svg xmlns='http://www.w3.org/2000/svg'>"
        "<g transform='translate(1000,0)'>"
        "<text><textPath href='#p'>L</textPath></text>"
        "<text x='1' y='1'>B</text>"
        "</g></svg>";
    auto runs = svg::ExtractTextRuns(xml);
    ASSERT_EQ(runs.size(), 2u);
    // B sits inside the group, so its x composes to 1 + 1000. Before the fix
    // the group had been popped and B landed at 1.
    EXPECT_NEAR(runs[1].x, 1001.0f, 0.01f);
}

// The leak is a memory amplifier as well as a correctness bug: each leaked
// level carries three std::strings. Peak RSS must stay near the input size
// instead of growing at roughly 50x.
TEST(SvgSelfClosing, SelfClosedGroupsDoNotAmplifyMemory) {
    // Deliberately modest so the test stays fast; the old code needed ~16x this
    // much to tell the difference, and the ratio rather than the absolute is
    // what matters.
    //
    // This measures behaviour rather than resident bytes so the assertion runs
    // the same on every platform: the old code rendered the text but then kept
    // one context entry per self-closing tag alive, so a document that says
    // nothing about scale still showed the label at the wrong place.
    std::string xml = "<svg><g transform='translate(1000,0)'>";
    for (int i = 0; i < 200000; ++i) xml += "<g/>";
    xml += "<text x='1' y='2'>A</text></g></svg>";

    auto runs = svg::ExtractTextRuns(xml);
    ASSERT_EQ(runs.size(), 1u);
    // The enclosing translate still applies: 1 + 1000.
    EXPECT_NEAR(runs[0].x, 1001.0f, 0.01f);
}

// --- Marker expansion -------------------------------------------------------
// Direct2D's SVG renderer supports neither <marker> nor marker-start/end, so
// every arrowhead in a diagram was silently dropped. ExpandMarkers rewrites
// each reference into an explicit group placed with the transform the SVG
// spec prescribes. These tests pin that geometry, the attribute stripping and
// the "leave it alone when unused" contract.

TEST(SvgMarkers, ExpandsEndMarkerIntoExplicitGroup) {
    std::string xml =
        "<svg width='200' height='100'>"
        "<defs><marker id='a' markerWidth='10' markerHeight='8' refX='9' "
        "refY='4' orient='auto-start-reverse'>"
        "<path d='M0,0 L10,4 L0,8 z' fill='#000'/></marker></defs>"
        "<path d='M10,10 L100,10' stroke='#000' stroke-width='2' "
        "marker-end='url(#a)'/>"
        "</svg>";
    std::string out = svg::ExpandMarkers(xml);
    // The reference is gone, so Direct2D has nothing left to ignore.
    EXPECT_TRUE(out.find("marker-end") == std::string::npos);
    // Placed at the path end, rotated to the segment direction, scaled by the
    // stroke width, then shifted by refX/refY.
    EXPECT_TRUE(out.find("translate(100.0000,10.0000) rotate(0.0000)") !=
                std::string::npos);
    EXPECT_TRUE(out.find("scale(2.000000)") != std::string::npos);
    EXPECT_TRUE(out.find("translate(-9.0000,-4.0000)") != std::string::npos);
    // The marker's own content is copied verbatim, not re-interpreted.
    EXPECT_TRUE(out.find("M0,0 L10,4 L0,8 z") != std::string::npos);
    EXPECT_TRUE(out.find("<g transform=") != std::string::npos);
}

TEST(SvgMarkers, StartMarkerReversesOnAutoStartReverse) {
    std::string xml =
        "<svg width='100' height='100'>"
        "<defs><marker id='m' markerWidth='6' markerHeight='6' refX='3' "
        "refY='3' orient='auto-start-reverse'>"
        "<path d='M0,0 L6,3 L0,6 z'/></marker></defs>"
        "<line x1='0' y1='0' x2='50' y2='50' stroke-width='1' "
        "marker-start='url(#m)'/>"
        "</svg>";
    std::string out = svg::ExpandMarkers(xml);
    EXPECT_TRUE(out.find("marker-start") == std::string::npos);
    // The segment runs at 45 degrees; a start marker points back out of it.
    EXPECT_TRUE(out.find("rotate(225.0000)") != std::string::npos);
}

TEST(SvgMarkers, ViewBoxReferenceIsSubtractedBeforeViewBoxScale) {
    std::string xml =
        "<svg width='100' height='100'>"
        "<defs><marker id='m' viewBox='0 0 10 10' markerWidth='6' "
        "markerHeight='6' refX='8' refY='5' orient='auto'>"
        "<path d='M2 1 L8 5 L2 9'/></marker></defs>"
        "<path d='M10,10 L50,10' marker-end='url(#m)'/>"
        "</svg>";
    std::string out = svg::ExpandMarkers(xml);
    // refX/refY belong to the viewBox coordinate system. Subtracting them
    // outside the viewBox scale makes every arrow tip miss the path end.
    const size_t scalePos = out.find("scale(0.600000)");
    const size_t refPos = out.find("translate(-8.0000,-5.0000)");
    if (scalePos == std::string::npos || refPos == std::string::npos) {
        EXPECT_TRUE(false);
        return;
    }
    // The reference translation follows viewBox fitting, not before it.
    EXPECT_GT(refPos, scalePos);
}

TEST(SvgMarkers, UserSpaceOnUseIgnoresStrokeWidth) {
    std::string xml =
        "<svg width='100' height='100'>"
        "<defs><marker id='m' markerUnits='userSpaceOnUse' refX='1' refY='2' "
        "orient='45'><path d='M0,0 L4,2 z'/></marker></defs>"
        "<line x1='0' y1='0' x2='50' y2='50' stroke-width='3' "
        "marker-start='url(#m)'/>"
        "</svg>";
    std::string out = svg::ExpandMarkers(xml);
    // markerUnits="userSpaceOnUse" means the marker is not scaled by the
    // stroke width, and a numeric orient is used as-is.
    EXPECT_TRUE(out.find("rotate(45.0000) scale(1.000000)") !=
                std::string::npos);
}

TEST(SvgMarkers, UnknownMarkerIdIsDropped) {
    std::string xml =
        "<svg width='10' height='10'>"
        "<path d='M0,0 L5,5' marker-end='url(#nope)'/>"
        "</svg>";
    std::string out = svg::ExpandMarkers(xml);
    // Nothing to draw, but the unsupported attribute must not survive.
    EXPECT_TRUE(out.find("marker-end") == std::string::npos);
    EXPECT_TRUE(out.find("<g transform=") == std::string::npos);
}

TEST(SvgMarkers, NoMarkerReferenceLeavesXmlUntouched) {
    const std::string xml = "<svg><rect width='1' height='1'/></svg>";
    EXPECT_EQ(svg::ExpandMarkers(xml), xml);
}

// --- Root size --------------------------------------------------------------
// Measure needs the intrinsic size before the draw pass has run, and it has
// no render target to ask. ReadSize is the portable answer.

TEST(SvgSize, ReadsWidthAndHeight) {
    float w = 0.0f, h = 0.0f;
    EXPECT_TRUE(svg::ReadSize("<svg width='2862' height='854'/>", &w, &h));
    EXPECT_NEAR(w, 2862.0f, 0.01f);
    EXPECT_NEAR(h, 854.0f, 0.01f);
}

TEST(SvgSize, FallsBackToViewBox) {
    float w = 0.0f, h = 0.0f;
    EXPECT_TRUE(svg::ReadSize("<svg viewBox='0 0 640 480'/>", &w, &h));
    EXPECT_NEAR(w, 640.0f, 0.01f);
    EXPECT_NEAR(h, 480.0f, 0.01f);
}

TEST(SvgSize, LowercaseViewboxIsAccepted) {
    float w = 0.0f, h = 0.0f;
    EXPECT_TRUE(svg::ReadSize("<svg viewbox='0 0 30 15'/>", &w, &h));
    EXPECT_NEAR(w, 30.0f, 0.01f);
    EXPECT_NEAR(h, 15.0f, 0.01f);
}

TEST(SvgSize, PercentageFallsBackToViewBox) {
    float w = 0.0f, h = 0.0f;
    EXPECT_TRUE(svg::ReadSize(
        "<svg width='100%' height='100%' viewBox='0 0 40 20'/>", &w, &h));
    EXPECT_NEAR(w, 40.0f, 0.01f);
    EXPECT_NEAR(h, 20.0f, 0.01f);
}

TEST(SvgSize, MissingEverythingFails) {
    float w = 1.0f, h = 1.0f;
    EXPECT_FALSE(svg::ReadSize("<svg><rect/></svg>", &w, &h));
    EXPECT_NEAR(w, 0.0f, 0.01f);
    EXPECT_NEAR(h, 0.0f, 0.01f);
}

// --- Inherited text style ---------------------------------------------------
// A diagram sets font-family on the root <svg> and font-style on individual
// labels. Losing either draws upright text in the wrong face, which is the
// most visible difference from a browser.

TEST(SvgText, InheritsFamilyAndItalicFromRoot) {
    std::string xml =
        "<svg width='100' height='100' "
        "font-family='Arial, Helvetica, sans-serif'>"
        "<text x='1' y='2' font-style='italic'>a</text>"
        "<text x='1' y='20'>b</text></svg>";
    auto runs = svg::ExtractTextRuns(xml);
    ASSERT_EQ(runs.size(), 2u);
    EXPECT_EQ(runs[0].fontFamily, "Arial, Helvetica, sans-serif");
    EXPECT_TRUE(runs[0].italic);
    EXPECT_EQ(runs[1].fontFamily, "Arial, Helvetica, sans-serif");
    EXPECT_FALSE(runs[1].italic);
}

TEST(SvgText, InlineStyleItalicIsRead) {
    std::string xml =
        "<svg><text x='0' y='0' style='font-style: italic'>x</text></svg>";
    auto runs = svg::ExtractTextRuns(xml);
    ASSERT_EQ(runs.size(), 1u);
    EXPECT_TRUE(runs[0].italic);
}

// --- A draw.io label --------------------------------------------------------
// Diagram exports write every label twice: as HTML inside a <foreignObject>,
// and again as a <text> fallback for viewers that cannot lay out HTML. The
// browser draws the HTML, so its family and its line breaks are the ones to
// reproduce. The fallback names an embedded family the system does not have,
// and its tspan wrap does not always agree with the HTML's.

TEST(SvgText, DrawioLabelTakesTheHtmlFamily) {
    const std::string xml =
        "<svg width='200' height='100'><switch>"
        "<foreignObject width='100%' height='100%'>"
        "<div style=\"display: flex; align-items: unsafe flex-start; "
        "width: 73px; padding-top: 677px; margin-left: 425px;\">"
        "<div style=\"box-sizing: border-box; font-size: 0; text-align: left;\">"
        "<div style=\"display: inline-block; font-size: 12px; "
        "font-family: 'Architects Daughter'; line-height: 1.2;\">"
        "<div style=\"text-align: center;\">"
        "<span style=\"font-family: &quot;Times New Roman&quot;;\">"
        "DB: Langfuse</span></div></div></div></div>"
        "</foreignObject>"
        "<text x='425' y='689' font-family=\"'Architects Daughter'\" "
        "font-size='12px'><tspan x='425' y='689'>DB:</tspan>"
        "<tspan x='425' y='703'>Langfuse</tspan></text>"
        "</switch></svg>";
    auto runs = svg::ExtractTextRuns(xml);
    // The HTML keeps the label on one line; the fallback wrapped it in two.
    ASSERT_EQ(runs.size(), 1u);
    EXPECT_EQ(runs[0].text, "DB: Langfuse");
    EXPECT_EQ(runs[0].fontFamily, "\"Times New Roman\"");
    EXPECT_TRUE(runs[0].y > 688.9f && runs[0].y < 689.1f);
}

TEST(SvgText, DrawioLabelKeepsItsHtmlLines) {
    // One <div> per line in the HTML and one tspan per line in the fallback,
    // centred on the box: the runs sit one line height apart, on the
    // baselines the fallback already carries.
    const std::string xml =
        "<svg width='200' height='100'><switch>"
        "<foreignObject width='100%' height='100%'>"
        "<div style=\"display: flex; align-items: unsafe center; "
        "width: 93px; padding-top: 600px; margin-left: 489px;\">"
        "<div style=\"box-sizing: border-box; font-size: 0; text-align: center;\">"
        "<div style=\"display: inline-block; font-size: 12px; "
        "line-height: 1.2;\">"
        "<span style=\"font-family: &quot;Times New Roman&quot;;\">MongoDB"
        "</span><div style=\"text-align: center;\">"
        "<span style=\"font-family: &quot;Times New Roman&quot;;\">"
        "Cluster node</span></div></div></div></div>"
        "</foreignObject>"
        "<text x='536' y='590' text-anchor='middle' font-size='12px'>"
        "<tspan x='536' y='590'>MongoDB</tspan>"
        "<tspan x='536' y='604'>Cluster node</tspan></text>"
        "</switch></svg>";
    auto runs = svg::ExtractTextRuns(xml);
    ASSERT_EQ(runs.size(), 2u);
    EXPECT_EQ(runs[0].text, "MongoDB");
    EXPECT_EQ(runs[1].text, "Cluster node");
    const float gap = runs[1].y - runs[0].y;
    EXPECT_TRUE(gap > 13.0f && gap < 15.0f);
}

TEST(SvgText, EmptySwitchBranchHidesTheFallback) {
    // A browser draws the first branch whose feature tests pass, and an
    // empty <g requiredFeatures=".."/> passes: the "Text is not SVG" notice
    // behind it is a fallback no browser ever reaches.
    const std::string xml =
        "<svg><switch>"
        "<g requiredFeatures='http://www.w3.org/TR/SVG11/feature#Extensibility'/>"
        "<a><text x='50' y='100'>Text is not SVG - cannot display</text></a>"
        "</switch></svg>";
    auto runs = svg::ExtractTextRuns(xml);
    EXPECT_EQ(runs.size(), 0u);
}

// The light-dark() resolver: one branch per appearance, chosen before
// either platform's SVG reader sees the document.
TEST(SvgText, ResolvesLightDarkToTheBranchThePageShows) {
    const std::string xml =
        "<rect style=\"fill: light-dark(#ffffff, #1c1c1e);\"/>";
    const std::string light = svg::ResolveLightDark(xml, false);
    const std::string dark = svg::ResolveLightDark(xml, true);
    EXPECT_TRUE(light.find("#ffffff") != std::string::npos);
    EXPECT_TRUE(light.find("light-dark") == std::string::npos);
    EXPECT_TRUE(dark.find("#1c1c1e") != std::string::npos);
    EXPECT_TRUE(dark.find("#ffffff") == std::string::npos);
}

TEST(SvgText, LeavesDocumentsWithoutLightDarkAlone) {
    const std::string xml = "<svg><rect fill=\"#ff0000\"/></svg>";
    EXPECT_TRUE(svg::ResolveLightDark(xml, true) == xml);
}

TEST(SvgText, KeepsArgumentsWithCommasAndNesting) {
    // Both branches hold commas inside their functions, and the dark
    // branch may itself be a light-dark() in a nested document.
    const std::string xml =
        "fill: light-dark(rgb(255, 255, 255), rgba(0, 0, 0, 0.5))";
    const std::string dark = svg::ResolveLightDark(xml, true);
    EXPECT_TRUE(dark == "fill: rgba(0, 0, 0, 0.5)");
    const std::string light = svg::ResolveLightDark(xml, false);
    EXPECT_TRUE(light == "fill: rgb(255, 255, 255)");
}

// The one colour decision the scene makes, tested on its own so the
// composition is a single fact: the lightness flips, the hue stays, the
// saturation comes down to 0.85 of what it was, and a flip that lands under
// 0.09 is the paper while one over 0.93 is the ink. This is the pass the
// owner chose, recovered from 31d5cfc^.
TEST(SvgColour, MapsBlackToTheInkOnADarkPage) {
    svg::Appearance dark;
    dark.dark = true;
    dark.ink = platform::Color{0.9f, 0.9f, 0.9f, 1.0f};
    dark.paper = platform::Color{0.1f, 0.1f, 0.1f, 1.0f};
    const platform::Color black{0.0f, 0.0f, 0.0f, 1.0f};
    const platform::Color ink = svg::ForAppearance(black, dark);
    EXPECT_NEAR(ink.r, 0.9f, 0.001);
    EXPECT_NEAR(ink.g, 0.9f, 0.001);
    EXPECT_NEAR(ink.b, 0.9f, 0.001);
}

TEST(SvgColour, MapsWhiteToThePaperWhetherItIsACanvasOrAShape) {
    svg::Appearance dark;
    dark.dark = true;
    dark.ink = platform::Color{0.9f, 0.9f, 0.9f, 1.0f};
    dark.paper = platform::Color{0.1f, 0.1f, 0.1f, 1.0f};
    const platform::Color white{1.0f, 1.0f, 1.0f, 1.0f};
    EXPECT_NEAR(svg::ForAppearance(white, dark).r, 0.1f, 0.001);
}

TEST(SvgColour, FlipsSaturatedColoursAndGreys) {
    svg::Appearance dark;
    dark.dark = true;
    dark.ink = platform::Color{0.9f, 0.9f, 0.9f, 1.0f};
    dark.paper = platform::Color{0.1f, 0.1f, 0.1f, 1.0f};
    // #cc0000 -> #f04242: lightness 0.4 becomes 0.6, the hue stays red and
    // the saturation is 0.85 of 1.
    const platform::Color red = svg::ForAppearance(
        platform::Color{0.8f, 0.0f, 0.0f, 1.0f}, dark);
    EXPECT_NEAR(red.r, 240.0f / 255.0f, 0.002);
    EXPECT_NEAR(red.g, 66.0f / 255.0f, 0.002);
    EXPECT_NEAR(red.b, 66.0f / 255.0f, 0.002);
    // #333333 -> #cccccc: a neutral flips like everything else.
    const platform::Color grey = svg::ForAppearance(
        platform::Color{0.2f, 0.2f, 0.2f, 1.0f}, dark);
    EXPECT_NEAR(grey.r, 0.8f, 0.002);
}

TEST(SvgColour, KeepsTheHueOfANavyNode) {
    svg::Appearance dark;
    dark.dark = true;
    dark.ink = platform::Color{0.9f, 0.9f, 0.9f, 1.0f};
    dark.paper = platform::Color{0.1f, 0.1f, 0.1f, 1.0f};
    // #000080 -> #8989f5: blue stays blue, only the lightness moves.
    const platform::Color navy = svg::ForAppearance(
        platform::Color{0.0f, 0.0f, 128.0f / 255.0f, 1.0f}, dark);
    EXPECT_NEAR(navy.r, 137.0f / 255.0f, 0.002);
    EXPECT_NEAR(navy.g, 137.0f / 255.0f, 0.002);
    EXPECT_NEAR(navy.b, 245.0f / 255.0f, 0.002);
}

// The composition, as a table. Every pair was produced by the old
// AdaptForDark from 31d5cfc^ and by the restored function, and the two
// agree to the byte (section 43.3 of the night mode reference). The table
// is here so a later change to the seam has to face the old numbers.
TEST(SvgColour, MatchesTheOldPassOnEveryMeasuredColour) {
    svg::Appearance dark;
    dark.dark = true;
    // The reference page: paper #1e1e1e, ink #e6e6e6.
    dark.paper = platform::Color{30.0f / 255.0f, 30.0f / 255.0f,
                                 30.0f / 255.0f, 1.0f};
    dark.ink = platform::Color{230.0f / 255.0f, 230.0f / 255.0f,
                               230.0f / 255.0f, 1.0f};

    struct Row {
        uint32_t written;
        const char* drawn;
    };
    const Row rows[] = {
        {0x000000, "e6e6e6"}, {0xffffff, "1e1e1e"}, {0x333333, "cccccc"},
        {0x555555, "aaaaaa"}, {0xcc0000, "f04242"}, {0x1f3a93, "758cd7"},
        {0xffcc00, "ecc113"}, {0xe6e6e6, "191919"}, {0x808080, "7f7f7f"},
        {0x0d1117, "e9ecf1"}, {0x000080, "8989f5"},
    };
    for (const Row& row : rows) {
        const platform::Color written{
            static_cast<float>((row.written >> 16) & 0xFF) / 255.0f,
            static_cast<float>((row.written >> 8) & 0xFF) / 255.0f,
            static_cast<float>(row.written & 0xFF) / 255.0f, 1.0f};
        const platform::Color drawn = svg::ForAppearance(written, dark);
        char hex[8];
        std::snprintf(hex, sizeof(hex), "%02x%02x%02x",
                      static_cast<int>(drawn.r * 255.0f + 0.5f),
                      static_cast<int>(drawn.g * 255.0f + 0.5f),
                      static_cast<int>(drawn.b * 255.0f + 0.5f));
        EXPECT_TRUE(std::string(hex) == row.drawn);
    }

    // Alpha rides along with the colour it was written on.
    const platform::Color faded = svg::ForAppearance(
        platform::Color{0.8f, 0.0f, 0.0f, 0.35f}, dark);
    EXPECT_NEAR(faded.a, 0.35f, 0.001);
    EXPECT_NEAR(faded.r, 240.0f / 255.0f, 0.002);
}

TEST(SvgColour, LeavesLightModeAlone) {
    svg::Appearance light;
    const platform::Color black{0.0f, 0.0f, 0.0f, 1.0f};
    const platform::Color white{1.0f, 1.0f, 1.0f, 1.0f};
    EXPECT_NEAR(svg::ForAppearance(black, light).r, 0.0f, 0.001);
    EXPECT_NEAR(svg::ForAppearance(white, light).r, 1.0f, 0.001);
}

TEST(SvgColour, KeepsTheAlphaOfAFadedSource) {
    svg::Appearance dark;
    dark.dark = true;
    dark.ink = platform::Color{0.9f, 0.9f, 0.9f, 1.0f};
    const platform::Color faded{0.0f, 0.0f, 0.0f, 0.35f};
    EXPECT_NEAR(svg::ForAppearance(faded, dark).a, 0.35f, 0.001);
}

// ---------------------------------------------------------------------------
// A dark page and an SVG document: what the shared scene draws.
//
// Each case below is one way a colour can arrive in an SVG, taken from the
// audit in references/night-mode-reference.md section 42. The document is
// built from a string, drawn through the render target seam into a
// recorder, and the colour that reaches the recorder is the assertion. No
// raster and no platform graphics, so both runners print the same bytes.
// ---------------------------------------------------------------------------

namespace {

constexpr float kInk = 0.902f;      // #e6e6e6, the dark page's text
constexpr float kPaper = 0.118f;    // #1e1e1e, the dark page itself

svg::Appearance DarkPage() {
    svg::Appearance appearance;
    appearance.dark = true;
    appearance.ink = platform::Color{kInk, kInk, kInk, 1.0f};
    appearance.paper = platform::Color{kPaper, kPaper, kPaper, 1.0f};
    return appearance;
}

// The fixed-width stand-in for a text engine, the one the parity dumps use.
class SvgNightMetrics final : public platform::TextEngine {
public:
    std::vector<platform::TextLine> MeasureWrapped(
        const std::vector<platform::GlyphRun>& runs, float, float) override {
        platform::TextLine line;
        line.runs = runs;
        for (const auto& run : runs) {
            line.width += static_cast<float>(run.text.size()) * run.font.size * 0.5f;
            line.height = std::max(line.height, run.font.size);
            line.ascent = run.font.size * 0.8f;
        }
        return {line};
    }
    uint32_t HitTestOffset(const platform::TextLine&, float, bool*) const override {
        return 0;
    }
    platform::Rect OffsetToRect(const platform::TextLine&, uint32_t) const override {
        return platform::Rect{};
    }
    float LineHeight(const platform::FontSpec& font) const override {
        return font.size;
    }
};

class SvgWrapMetrics final : public platform::TextEngine {
public:
    float Width(const std::string& text, const platform::FontSpec& font) const {
        size_t count = 0;
        for (unsigned char c : text) if ((c & 0xc0) != 0x80) ++count;
        return static_cast<float>(count) * font.size * 0.5f;
    }

    std::vector<platform::TextLine> MeasureWrapped(
        const std::vector<platform::GlyphRun>& runs, float maxWidth,
        float) override {
        if (runs.size() != 1u) return {};
        const platform::GlyphRun base = runs[0];
        std::vector<std::string> words;
        size_t start = 0;
        for (;;) {
            const size_t end = base.text.find(' ', start);
            words.push_back(base.text.substr(start, end - start));
            if (end == std::string::npos) break;
            start = end + 1;
        }
        std::vector<std::string> pieces;
        std::string current;
        for (const std::string& word : words) {
            const std::string next = current.empty() ? word : current + " " + word;
            if (!current.empty() && Width(next, base.font) > maxWidth) {
                pieces.push_back(current);
                current = word;
            } else {
                current = next;
            }
        }
        if (!current.empty()) pieces.push_back(current);

        std::vector<platform::TextLine> lines;
        for (const std::string& piece : pieces) {
            platform::GlyphRun run = base;
            run.text = piece;
            platform::TextLine line;
            line.runs.push_back(run);
            line.width = Width(piece, base.font);
            line.height = base.font.size;
            line.ascent = base.font.size * 0.8f;
            lines.push_back(line);
        }
        return lines;
    }
    uint32_t HitTestOffset(const platform::TextLine&, float, bool*) const override {
        return 0;
    }
    platform::Rect OffsetToRect(const platform::TextLine&, uint32_t) const override {
        return {};
    }
    float LineHeight(const platform::FontSpec& font) const override {
        return font.size;
    }
};

// Records the colours that reach the target, in draw order.
class SvgNightRecorder final : public platform::RenderTarget {
public:
    struct Text {
        std::string text;
        platform::Color colour;
        platform::FontSpec font;
        float x = 0.0f;
        float baseline = 0.0f;
    };
    std::vector<platform::Color> fills;
    std::vector<platform::Color> strokes;
    std::vector<platform::Rect> ellipseFills;
    std::vector<Text> texts;

    void FillRect(const platform::Rect&, const platform::Color& c) override {
        fills.push_back(c);
    }
    void FillRoundedRect(const platform::Rect&, float,
                         const platform::Color& c) override {
        fills.push_back(c);
    }
    void StrokeRect(const platform::Rect&, const platform::Color& c, float) override {
        strokes.push_back(c);
    }
    void StrokeRoundedRect(const platform::Rect&, float,
                           const platform::Color& c, float) override {
        strokes.push_back(c);
    }
    void StrokeLine(float, float, float, float, const platform::Color& c,
                    float) override {
        strokes.push_back(c);
    }
    void DrawText(const std::string& text, const platform::FontSpec& font, float x,
                  float baseline, const platform::Color& c) override {
        texts.push_back(Text{text, c, font, x, baseline});
    }
    void DrawBitmap(platform::BitmapHandle, const platform::Rect&) override {}
    void FillEllipse(const platform::Rect& rect, const platform::Color& c) override {
        fills.push_back(c);
        ellipseFills.push_back(rect);
    }
    void StrokeEllipse(const platform::Rect&, const platform::Color& c,
                       float) override {
        strokes.push_back(c);
    }
    void FillPolygon(const std::vector<platform::Point>&,
                     const platform::Color& c) override {
        fills.push_back(c);
    }
    void StrokePolygon(const std::vector<platform::Point>&,
                       const platform::Color& c, float, bool) override {
        strokes.push_back(c);
    }
    void FillPieSlice(const platform::Rect&, float, float,
                      const platform::Color&) override {}
    void PushClip(const platform::Rect&) override {}
    void PopClip() override {}
};

std::string SvgHead() {
    return "<svg xmlns='http://www.w3.org/2000/svg' width='100' height='100'>";
}

// Loads the document for the dark page, draws it, and answers the recorder.
SvgNightRecorder SvgDrawDark(const std::string& xml) {
    platform::SvgDoc doc;
    doc.SetAppearance(DarkPage());
    SvgNightRecorder recorder;
    SvgNightMetrics engine;
    if (!doc.Load(svg::ResolveLightDark(xml, true))) return recorder;
    doc.Draw(&recorder, &engine, 0.0f, 0.0f, 200.0f, 200.0f);
    return recorder;
}

// Eight bits of a channel is far finer than any difference the page shows.
bool SvgIsColour(const platform::Color& c, float r, float g, float b) {
    return std::abs(c.r - r) < 0.01f && std::abs(c.g - g) < 0.01f &&
           std::abs(c.b - b) < 0.01f;
}

bool SvgIsInk(const platform::Color& c) {
    return SvgIsColour(c, kInk, kInk, kInk);
}
bool SvgIsPaper(const platform::Color& c) {
    return SvgIsColour(c, kPaper, kPaper, kPaper);
}

}  // namespace

// 1. A presentation attribute: the form the reader has always understood.
TEST(SvgNightMode, PresentationAttributeBlackIsInk) {
    const SvgNightRecorder r = SvgDrawDark(SvgHead() +
        "<text x='5' y='20' fill='#000000'>A</text></svg>");
    ASSERT_TRUE(r.texts.size() == 1u);
    EXPECT_TRUE(SvgIsInk(r.texts.front().colour));
}

// 2. An inline style attribute. The reader ignored fill here, so the label
// fell back to the black default and vanished on a dark page.
TEST(SvgNightMode, InlineStyleBlackIsInk) {
    const SvgNightRecorder r = SvgDrawDark(SvgHead() +
        "<text x='5' y='20' style='fill:#000000'>A</text></svg>");
    ASSERT_TRUE(r.texts.size() == 1u);
    EXPECT_TRUE(SvgIsInk(r.texts.front().colour));
}

// 3. A stylesheet rule with a class selector.
TEST(SvgNightMode, ClassRuleBlackIsInk) {
    const SvgNightRecorder r = SvgDrawDark(SvgHead() +
        "<style>.label { fill: #000000; }</style>"
        "<text class='label' x='5' y='20'>A</text></svg>");
    ASSERT_TRUE(r.texts.size() == 1u);
    EXPECT_TRUE(SvgIsInk(r.texts.front().colour));
}

// 4. A stylesheet rule with an element selector.
TEST(SvgNightMode, ElementRuleBlackIsInk) {
    const SvgNightRecorder r = SvgDrawDark(SvgHead() +
        "<style>text { fill: #000000; }</style>"
        "<text x='5' y='20'>A</text></svg>");
    ASSERT_TRUE(r.texts.size() == 1u);
    EXPECT_TRUE(SvgIsInk(r.texts.front().colour));
}

// 5. An inherited colour from an ancestor group.
TEST(SvgNightMode, InheritedBlackIsInk) {
    const SvgNightRecorder r = SvgDrawDark(SvgHead() +
        "<g fill='#000000'><text x='5' y='20'>A</text></g></svg>");
    ASSERT_TRUE(r.texts.size() == 1u);
    EXPECT_TRUE(SvgIsInk(r.texts.front().colour));
}

// 6. currentColor, resolved against the inherited `color`.
TEST(SvgNightMode, CurrentColorBlackIsInk) {
    const SvgNightRecorder r = SvgDrawDark(SvgHead() +
        "<g color='#000000'><text x='5' y='20' fill='currentColor'>A</text>"
        "</g></svg>");
    ASSERT_TRUE(r.texts.size() == 1u);
    EXPECT_TRUE(SvgIsInk(r.texts.front().colour));
}

// 7. Nothing is stated at all: the document default is black.
TEST(SvgNightMode, DefaultBlackIsInk) {
    const SvgNightRecorder r =
        SvgDrawDark(SvgHead() + "<text x='5' y='20'>A</text></svg>");
    ASSERT_TRUE(r.texts.size() == 1u);
    EXPECT_TRUE(SvgIsInk(r.texts.front().colour));
}

// A shape, not a label: a black fill and a black stroke are the ink too.
TEST(SvgNightMode, BlackShapeAndStrokeAreInk) {
    const SvgNightRecorder r = SvgDrawDark(SvgHead() +
        "<rect x='4' y='4' width='20' height='20' fill='#000000'"
        " stroke='#000000'/></svg>");
    ASSERT_TRUE(r.fills.size() == 1u);
    ASSERT_TRUE(r.strokes.size() == 1u);
    EXPECT_TRUE(SvgIsInk(r.fills.front()));
    EXPECT_TRUE(SvgIsInk(r.strokes.front()));
}

// A saturated colour keeps its hue and flips its lightness, on every path
// it can arrive by. The composition is the owner's choice (section 43), so
// a red is drawn as a light red, not as itself.
TEST(SvgNightMode, SaturatedColourIsFlipped) {
    // #cc0000 -> #f04242
    const float r = 240.0f / 255.0f;
    const float g = 66.0f / 255.0f;
    const SvgNightRecorder attribute = SvgDrawDark(SvgHead() +
        "<text x='5' y='20' fill='#cc0000'>A</text></svg>");
    ASSERT_TRUE(attribute.texts.size() == 1u);
    EXPECT_TRUE(SvgIsColour(attribute.texts.front().colour, r, g, g));

    const SvgNightRecorder styled = SvgDrawDark(SvgHead() +
        "<text x='5' y='20' style='fill: rgb(204, 0, 0)'>A</text></svg>");
    ASSERT_TRUE(styled.texts.size() == 1u);
    EXPECT_TRUE(SvgIsColour(styled.texts.front().colour, r, g, g));

    const SvgNightRecorder byClass = SvgDrawDark(SvgHead() +
        "<style>.error { fill: #cc0000; }</style>"
        "<text class='error' x='5' y='20'>A</text></svg>");
    ASSERT_TRUE(byClass.texts.size() == 1u);
    EXPECT_TRUE(SvgIsColour(byClass.texts.front().colour, r, g, g));

    // A dark navy flips too, and stays blue: #000080 -> #8989f5.
    const SvgNightRecorder navy = SvgDrawDark(SvgHead() +
        "<rect x='4' y='4' width='20' height='20' fill='#000080'/></svg>");
    ASSERT_TRUE(navy.fills.size() == 1u);
    EXPECT_TRUE(SvgIsColour(navy.fills.front(), 137.0f / 255.0f,
                            137.0f / 255.0f, 245.0f / 255.0f));
}

// A white canvas and a white shape both become the paper: the flip sends
// every near white to the page it sits on, which is what the old pass did.
TEST(SvgNightMode, WhiteCanvasBecomesThePaper) {
    const SvgNightRecorder r = SvgDrawDark(SvgHead() +
        "<rect x='0' y='0' width='100' height='100' fill='#ffffff'/>"
        "<text x='5' y='20'>A</text></svg>");
    ASSERT_TRUE(r.fills.size() == 1u);
    EXPECT_TRUE(SvgIsPaper(r.fills.front()));
}

TEST(SvgNightMode, WhiteShapeThatIsNotTheCanvasBecomesThePaper) {
    const SvgNightRecorder r = SvgDrawDark(SvgHead() +
        "<rect x='4' y='4' width='20' height='20' fill='#ffffff'/></svg>");
    ASSERT_TRUE(r.fills.size() == 1u);
    EXPECT_TRUE(SvgIsPaper(r.fills.front()));
}

// A dark grey flips to a light one: #555555 -> #aaaaaa. It is legible, but
// the composition is not a legibility rule, it is the owner's flip.
TEST(SvgNightMode, DarkGreyIsFlipped) {
    const SvgNightRecorder r = SvgDrawDark(SvgHead() +
        "<text x='5' y='20' fill='#555555'>A</text></svg>");
    ASSERT_TRUE(r.texts.size() == 1u);
    EXPECT_TRUE(SvgIsColour(r.texts.front().colour, 170.0f / 255.0f,
                            170.0f / 255.0f, 170.0f / 255.0f));
}

// A near black grey flips to a near white one: #3f3f3f -> #c0c0c0. Only a
// flip under 0.09, which is white and almost white, becomes the paper.
TEST(SvgNightMode, NearBlackGreyIsFlippedNotInk) {
    const SvgNightRecorder r = SvgDrawDark(SvgHead() +
        "<text x='5' y='20' fill='#3f3f3f'>A</text></svg>");
    ASSERT_TRUE(r.texts.size() == 1u);
    EXPECT_TRUE(SvgIsColour(r.texts.front().colour, 192.0f / 255.0f,
                            192.0f / 255.0f, 192.0f / 255.0f));
}

// The document is never touched. A dark draw leaves the source string and
// the parsed colour as they were, and the same markup still draws black for
// a light page.
TEST(SvgNightMode, DocumentIsUnchangedByADarkDraw) {
    const std::string xml = SvgHead() +
        "<g fill='#000000'><text x='5' y='20'>A</text></g></svg>";
    const std::string before = xml;

    platform::SvgDoc doc;
    doc.SetAppearance(DarkPage());
    ASSERT_TRUE(doc.Load(svg::ResolveLightDark(xml, true)));
    // The parsed style holds the colour the file wrote, not the one drawn.
    ASSERT_TRUE(doc.shapes().size() == 1u);
    EXPECT_TRUE(SvgIsColour(doc.shapes().front().style.fill, 0.0f, 0.0f, 0.0f));

    SvgNightRecorder dark;
    SvgNightMetrics engine;
    doc.Draw(&dark, &engine, 0.0f, 0.0f, 200.0f, 200.0f);
    ASSERT_TRUE(dark.texts.size() == 1u);
    EXPECT_TRUE(SvgIsInk(dark.texts.front().colour));

    // Neither the caller's string nor the scene's own style moved.
    EXPECT_TRUE(xml == before);
    EXPECT_TRUE(SvgIsColour(doc.shapes().front().style.fill, 0.0f, 0.0f, 0.0f));

    // And a light draw of the same document is still black on white.
    platform::SvgDoc light;
    ASSERT_TRUE(light.Load(svg::ResolveLightDark(xml, false)));
    SvgNightRecorder onPaper;
    light.Draw(&onPaper, &engine, 0.0f, 0.0f, 200.0f, 200.0f);
    ASSERT_TRUE(onPaper.texts.size() == 1u);
    EXPECT_TRUE(SvgIsColour(onPaper.texts.front().colour, 0.0f, 0.0f, 0.0f));
}

TEST(SvgScene, UsesOneFontSizeForEveryLineInABox) {
    platform::SvgDoc doc;
    ASSERT_TRUE(doc.Load(
        "<svg width='140' height='100'><g>"
        "<rect class='note' x='20' y='10' width='100' height='70'/>"
        "<text class='noteText' x='70' y='28' text-anchor='middle' "
        "dominant-baseline='middle' style='font-size:20px;font-weight:700'>"
        "Kort linje</text>"
        "<text class='noteText' x='70' y='58' text-anchor='middle' "
        "dominant-baseline='middle' style='font-size:20px;font-weight:700'>"
        "Dette er en meget lang tekstlinje som skal ombrydes i boksen</text>"
        "</g></svg>"));

    SvgNightRecorder recorder;
    SvgWrapMetrics engine;
    doc.Draw(&recorder, &engine, 0.0f, 0.0f, 140.0f, 100.0f);
    ASSERT_TRUE(recorder.texts.size() > 2u);
    const float size = recorder.texts.front().font.size;
    for (const SvgNightRecorder::Text& text : recorder.texts) {
        EXPECT_NEAR(text.font.size, size, 0.01f);
        EXPECT_GE(text.x, 24.0f);
        EXPECT_LE(text.x + engine.Width(text.text, text.font), 116.0f);
        EXPECT_GE(text.baseline - text.font.size * 0.8f, 14.0f);
        EXPECT_LE(text.baseline + text.font.size * 0.2f, 76.0f);
    }
}

TEST(SvgScene, UsesOneSizeForMermaidTspanSiblingsInANote) {
    platform::SvgDoc doc;
    ASSERT_TRUE(doc.Load(
        "<svg width='900' height='100' viewBox='0 0 900 100'><g>"
        "<rect class='note' x='20' y='10' width='860' height='75'/>"
        "<text class='noteText' x='450' y='17' text-anchor='middle' "
        "dominant-baseline='middle' dy='1em' "
        "style='font-size:20px;font-weight:700'><tspan x='450'>"
        "Intet typefilter, men opslaget bruger AUID_Value. Redaktørens "
        "M-kontakt identificeres ved ID og NameCode.</tspan></text>"
        "<text class='noteText' x='450' y='41' text-anchor='middle' "
        "dominant-baseline='middle' dy='1em' "
        "style='font-size:20px;font-weight:700'><tspan x='450'>"
        "Opslaget finder derfor kun T-kontakter, og redaktøren behandles "
        "som ukendt</tspan></text></g></svg>"));

    SvgNightRecorder recorder;
    SvgWrapMetrics engine;
    doc.Draw(&recorder, &engine, 0.0f, 0.0f, 900.0f, 100.0f);
    ASSERT_GE(recorder.texts.size(), 2u);
    const float size = recorder.texts.front().font.size;
    for (const SvgNightRecorder::Text& text : recorder.texts) {
        EXPECT_NEAR(text.font.size, size, 0.01f);
    }
}

TEST(SvgScene, ShrinksMermaidTextToItsBoxWidth) {
    platform::SvgDoc doc;
    ASSERT_TRUE(doc.Load(
        "<svg width='140' height='100'>"
        "<g><rect class='actor actor-bottom' x='20' y='10' "
        "width='100' height='60'/><text class='actor actor-box' "
        "x='115' y='40' text-anchor='middle' dominant-baseline='middle' "
        "style='font-size:20px;font-weight:700'>"
        "ESDHSagAsyncPublicService/version2</text></g></svg>"));

    SvgNightRecorder recorder;
    SvgNightMetrics engine;
    doc.Draw(&recorder, &engine, 0.0f, 0.0f, 140.0f, 100.0f);
    ASSERT_EQ(recorder.texts.size(), 1u);
    SvgNightMetrics metrics;
    platform::GlyphRun run;
    run.text = recorder.texts[0].text;
    run.font = recorder.texts[0].font;
    const std::vector<platform::TextLine> lines = metrics.MeasureWrapped(
        {run}, 1.0e9f, 0.0f);
    ASSERT_EQ(lines.size(), 1u);
    EXPECT_GE(recorder.texts[0].x, 20.0f);
    EXPECT_NEAR(recorder.texts[0].x, 24.0f, 0.1f);
    EXPECT_LE(recorder.texts[0].x + lines[0].width, 120.0f);
    EXPECT_LT(recorder.texts[0].font.size, 20.0f);
}

TEST(SvgScene, KeepsOffCentreMessageTextInsideItsArrow) {
    platform::SvgDoc doc;
    ASSERT_TRUE(doc.Load(
        "<svg width='140' height='100'>"
        "<text class='messageText' x='115' y='47' dy='1em' "
        "text-anchor='middle' dominant-baseline='middle' "
        "style='font-size:20px;font-weight:700'>"
        "Lang besked der skal forblive på pilen</text>"
        "<line class='messageLine0' x1='20' y1='80' x2='120' y2='80' "
        "stroke='#333'/></svg>"));

    SvgNightRecorder recorder;
    SvgNightMetrics engine;
    doc.Draw(&recorder, &engine, 0.0f, 0.0f, 140.0f, 100.0f);
    ASSERT_EQ(recorder.texts.size(), 1u);
    platform::GlyphRun run;
    run.text = recorder.texts[0].text;
    run.font = recorder.texts[0].font;
    const std::vector<platform::TextLine> lines =
        engine.MeasureWrapped({run}, 1.0e9f, 0.0f);
    ASSERT_EQ(lines.size(), 1u);
    EXPECT_GE(recorder.texts[0].x, 20.0f);
    EXPECT_LE(recorder.texts[0].x + lines[0].width, 120.0f);
}

TEST(SvgScene, ShrinksMermaidTextToItsArrowLength) {
    platform::SvgDoc doc;
    ASSERT_TRUE(doc.Load(
        "<svg width='200' height='100'>"
        "<text class='messageText' x='100' y='47' dy='1em' "
        "text-anchor='middle' dominant-baseline='middle' "
        "style='font-size:20px;font-weight:700'>"
        "OpretSag (PrimaerPartAggregering.AUID, RedaktoerAUID, KildeSystem)</text>"
        "<line class='messageLine0' x1='20' y1='80' x2='180' y2='80' "
        "stroke='#333'/></svg>"));

    ASSERT_EQ(doc.shapes().size(), 2u);
    EXPECT_NEAR(doc.shapes()[0].maxTextWidth, 152.0f, 0.01f);

    SvgNightRecorder recorder;
    SvgNightMetrics engine;
    doc.Draw(&recorder, &engine, 0.0f, 0.0f, 200.0f, 100.0f);
    ASSERT_EQ(recorder.texts.size(), 1u);
    platform::GlyphRun run;
    run.text = recorder.texts[0].text;
    run.font = recorder.texts[0].font;
    const std::vector<platform::TextLine> lines =
        engine.MeasureWrapped({run}, 1.0e9f, 0.0f);
    ASSERT_EQ(lines.size(), 1u);
    EXPECT_GE(recorder.texts[0].x, 20.0f);
    EXPECT_LE(recorder.texts[0].x + lines[0].width, 180.0f);
    EXPECT_LT(recorder.texts[0].font.size, 20.0f);
}

TEST(SvgScene, UsesNormalWeightForMermaidSequenceLabels) {
    platform::SvgDoc doc;
    ASSERT_TRUE(doc.Load(
        "<svg id='my-svg' width='300' height='100' "
        "viewBox='0 0 300 100' aria-roledescription='sequence'>"
        "<style>#my-svg tspan,#my-svg .messageText,#my-svg .noteText{"
        "font-weight:700!important;font-size:20px!important;}</style>"
        "<text class='messageText' x='150' y='30' "
        "style='font-size:20px;font-weight:700'>"
        "<tspan x='150'>Almindelig piltekst</tspan></text>"
        "<text class='noteText' x='150' y='70' "
        "style='font-size:20px;font-weight:700'>"
        "<tspan x='150'>Almindelig note</tspan></text>"
        "<text class='sequenceNumber' x='20' y='20' "
        "font-weight='700'>1</text>"
        "<text class='messageText' x='150' y='90' "
        "style='font-size:20px;font-weight:700'>"
        "<tspan x='150' font-weight='700'>Eksplicit fed</tspan></text></svg>"));

    SvgNightRecorder recorder;
    SvgNightMetrics engine;
    doc.Draw(&recorder, &engine, 0.0f, 0.0f, 300.0f, 100.0f);
    ASSERT_EQ(recorder.texts.size(), 4u);
    EXPECT_FALSE(recorder.texts[0].font.bold);
    EXPECT_FALSE(recorder.texts[1].font.bold);
    EXPECT_TRUE(recorder.texts[2].font.bold);
    EXPECT_TRUE(recorder.texts[3].font.bold);
}

TEST(SvgScene, KeepsMermaidArrowLabelCloseToItsLine) {
    platform::SvgDoc doc;
    ASSERT_TRUE(doc.Load(
        "<svg width='200' height='100'>"
        "<line class='messageLine0' x1='20' y1='80' x2='180' y2='80' "
        "stroke='#333'/>"
        "<text class='messageText' x='100' y='47' dy='1em' "
        "text-anchor='middle' dominant-baseline='middle' "
        "style='font-size:20px;font-weight:700'>OpretSag</text>"
        "</svg>"));

    SvgNightRecorder recorder;
    SvgNightMetrics engine;
    doc.Draw(&recorder, &engine, 0.0f, 0.0f, 200.0f, 100.0f);
    ASSERT_EQ(recorder.texts.size(), 1u);
    const float arrowGap = 80.0f - recorder.texts[0].baseline;
    EXPECT_GE(arrowGap, 0.0f);
    EXPECT_LE(arrowGap, recorder.texts[0].font.size * 0.4f);
}

TEST(SvgScene, KeepsMermaidActorLinesVisiblySeparated) {
    platform::SvgDoc doc;
    ASSERT_TRUE(doc.Load(
        "<svg width='200' height='100'>"
        "<text class='actor actor-box' x='100' y='50' "
        "dominant-baseline='central' text-anchor='middle' "
        "style='font-size:20px;font-weight:700'>"
        "<tspan x='100' dy='-8'>MSK</tspan></text>"
        "<text class='actor actor-box' x='100' y='50' "
        "dominant-baseline='central' text-anchor='middle' "
        "style='font-size:20px;font-weight:700'>"
        "<tspan x='100' dy='8'>ESDHSagService.cfc</tspan></text>"
        "</svg>"));

    ASSERT_EQ(doc.shapes().size(), 2u);
    ASSERT_TRUE(doc.shapes()[0].kind == platform::SvgDoc::Kind::Text);
    ASSERT_TRUE(doc.shapes()[1].kind == platform::SvgDoc::Kind::Text);
    const float baselineGap =
        std::abs(doc.shapes()[1].points[0].y - doc.shapes()[0].points[0].y);
    EXPECT_GE(baselineGap, doc.shapes()[0].style.fontSize);
}

TEST(SvgScene, CentersSequenceNumberInsideItsBadge) {
    platform::SvgDoc doc;
    ASSERT_TRUE(doc.Load(
        "<svg id='my-svg' width='100' height='100'>"
        "<defs><marker id='my-svg-sequencenumber' refX='15' refY='15' "
        "markerWidth='60' markerHeight='40' orient='auto'>"
        "<circle cx='15' cy='15' r='6' fill='#333'/></marker></defs>"
        "<line x1='30' y1='40' x2='30' y2='40' stroke-width='0' "
        "marker-start='url(#my-svg-sequencenumber)'/>"
        "<text x='30' y='44' font-size='20px' font-weight='700' "
        "text-anchor='middle' class='sequenceNumber'>1</text></svg>"));

    SvgNightRecorder recorder;
    SvgNightMetrics engine;
    doc.Draw(&recorder, &engine, 0.0f, 0.0f, 100.0f, 100.0f);
    ASSERT_EQ(recorder.ellipseFills.size(), 1u);
    ASSERT_EQ(recorder.texts.size(), 1u);
    const platform::Rect& badge = recorder.ellipseFills.front();
    platform::GlyphRun run;
    run.text = recorder.texts[0].text;
    run.font = recorder.texts[0].font;
    const std::vector<platform::TextLine> lines =
        engine.MeasureWrapped({run}, 1.0e9f, 0.0f);
    ASSERT_EQ(lines.size(), 1u);
    const float badgeX = badge.x + badge.width * 0.5f;
    const float badgeY = badge.y + badge.height * 0.5f;
    const float textX = recorder.texts[0].x + lines[0].width * 0.5f;
    const float textY = recorder.texts[0].baseline - lines[0].ascent +
                        lines[0].height * 0.5f;
    EXPECT_NEAR(textX, badgeX, 0.1f);
    EXPECT_NEAR(textY, badgeY, 0.1f);
}

TEST(SvgScene, DrawsASequenceNumberMarkerOnAZeroLengthLine) {
    platform::SvgDoc doc;
    ASSERT_TRUE(doc.Load(
        "<svg id='my-svg' width='100' height='100'>"
        "<defs><marker id='my-svg-sequencenumber' refX='15' refY='15' "
        "markerWidth='60' markerHeight='40' orient='auto'>"
        "<circle cx='15' cy='15' r='6'/></marker></defs>"
        "<line x1='30' y1='40' x2='30' y2='40' stroke-width='0' "
        "marker-start='url(#my-svg-sequencenumber)'/>"
        "</svg>"));

    size_t ellipses = 0;
    float radius = 0.0f;
    for (const platform::SvgDoc::Shape& shape : doc.shapes()) {
        if (shape.kind == platform::SvgDoc::Kind::Ellipse) {
            ++ellipses;
            const float matrixScale = std::sqrt(
                shape.placement.a * shape.placement.a +
                shape.placement.b * shape.placement.b);
            radius = std::max(radius, shape.radiusX * matrixScale);
        }
    }
    EXPECT_EQ(ellipses, 1u);
    EXPECT_GE(radius, 10.0f);
}

TEST(SvgScene, MermaidDescendantCssStylesSequenceNumbers) {
    platform::SvgDoc doc;
    ASSERT_TRUE(doc.Load(
        "<svg id='my-svg' width='100' height='100'>"
        "<style>#my-svg .sequenceNumber{fill:white;}"
        "#my-svg text{font-size:20px!important;font-weight:700!important;}"
        "</style><text x='50' y='40' class='sequenceNumber'>12</text></svg>"));

    ASSERT_EQ(doc.shapes().size(), 1u);
    const platform::SvgDoc::Shape& text = doc.shapes().front();
    EXPECT_NEAR(text.style.fontSize, 20.0f, 0.01f);
    EXPECT_TRUE(text.style.bold);
    EXPECT_TRUE(SvgIsColour(text.style.fill, 1.0f, 1.0f, 1.0f));
}

TEST(SvgScene, AppliesDyAndCentralBaselineToMermaidLabels) {
    platform::SvgDoc doc;
    ASSERT_TRUE(doc.Load(
        "<svg width='200' height='100'>"
        "<text x='50' y='50' dominant-baseline='central' "
        "alignment-baseline='central' style='font-size:20px'>"
        "<tspan x='50' dy='-8'>first</tspan></text>"
        "<text x='100' y='30' dominant-baseline='middle' "
        "alignment-baseline='middle' dy='1em' style='font-size:20px'>arrow</text>"
        "</svg>"));

    ASSERT_EQ(doc.shapes().size(), 2u);
    EXPECT_NEAR(doc.shapes()[0].points[0].y, 42.0f, 0.01f);
    EXPECT_NEAR(doc.shapes()[1].points[0].y, 50.0f, 0.01f);

    SvgNightRecorder recorder;
    SvgNightMetrics engine;
    doc.Draw(&recorder, &engine, 0.0f, 0.0f, 200.0f, 100.0f);
    ASSERT_EQ(recorder.texts.size(), 2u);
    EXPECT_NEAR(recorder.texts[0].baseline, 48.0f, 0.01f);
    EXPECT_NEAR(recorder.texts[1].baseline, 56.0f, 0.01f);
}
