#include "gtest_lite.h"
#include "svginteraction.h"

TEST(SvgCssRestyle, InlineWinsAndDirtyRectIsEmitted) {
    svg::SvgCssCascade cascade;
    cascade.SetPresentation("fill", "blue");
    cascade.AddAuthorRule("rect.control:hover", "fill", "red", 21u);

    svg::SvgCssContext context;
    context.tag = "rect";
    context.id = "button-a";
    context.classes = "control";
    context.state = "hover";

    svg::SvgRestyle restyle = cascade.ResolveRestyle(
        "fill", context, "green", "blue", 10.0f, 20.0f, 40.0f, 30.0f);
    EXPECT_TRUE(restyle.changed);
    EXPECT_EQ("fill", restyle.property);
    EXPECT_EQ("green", restyle.value);
    EXPECT_TRUE(restyle.dirty.valid);
    EXPECT_NEAR(10.0f, restyle.dirty.x, 0.001f);
    EXPECT_NEAR(20.0f, restyle.dirty.y, 0.001f);
    EXPECT_NEAR(40.0f, restyle.dirty.width, 0.001f);
    EXPECT_NEAR(30.0f, restyle.dirty.height, 0.001f);
}

TEST(SvgCssRestyle, UnchangedPropertyHasNoDirtyRect) {
    svg::SvgCssCascade cascade;
    cascade.SetPresentation("fill", "blue");

    svg::SvgCssContext context;
    context.tag = "rect";

    svg::SvgRestyle restyle = cascade.ResolveRestyle(
        "fill", context, "", "blue", 0.0f, 0.0f, 10.0f, 10.0f);
    EXPECT_FALSE(restyle.changed);
    EXPECT_FALSE(restyle.dirty.valid);
}
