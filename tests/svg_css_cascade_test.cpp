#include "gtest_lite.h"
#include "svginteraction.h"

TEST(SvgCssCascade, InlineAuthorAndPresentationPrecedence) {
    svg::SvgCssCascade cascade;
    cascade.SetPresentation("fill", "blue");
    cascade.AddAuthorRule("rect.control:hover", "fill", "red", 21u);

    svg::SvgCssContext context;
    context.tag = "rect";
    context.id = "button-a";
    context.classes = "control";
    context.state = "hover";

    EXPECT_EQ("red", cascade.Resolve("fill", context, ""));
    EXPECT_EQ("green", cascade.Resolve("fill", context, "green"));
}

TEST(SvgCssCascade, HigherSpecificityAndLaterOrderWin) {
    svg::SvgCssCascade cascade;
    cascade.SetPresentation("stroke", "black");
    cascade.AddAuthorRule(".control", "stroke", "gray", 10u);
    cascade.AddAuthorRule("rect#button-a", "stroke", "red", 101u);

    svg::SvgCssContext context;
    context.tag = "rect";
    context.id = "button-a";
    context.classes = "control";

    EXPECT_EQ("red", cascade.Resolve("stroke", context, ""));
}
