#include "gtest_lite.h"
#include "svglink.h"

static const char* kFragmentXml =
    "<svg xmlns='http://www.w3.org/2000/svg'>"
    "<g id='region-a'/><view id='zoom' viewBox='10 20 300 200'/></svg>";

TEST(SvgLinkPolicy, FragmentIdAndViewResolve) {
    svg::SvgFragment id = svg::ResolveSvgFragment(kFragmentXml, "#region-a");
    EXPECT_TRUE(id.valid);
    EXPECT_EQ("Id", id.kind);
    EXPECT_EQ("region-a", id.id);

    svg::SvgFragment view = svg::ResolveSvgFragment(kFragmentXml, "#zoom");
    EXPECT_TRUE(view.valid);
    EXPECT_EQ("View", view.kind);
    EXPECT_EQ("zoom", view.id);
    EXPECT_NEAR(10.0f, view.viewBoxX, 0.001f);
    EXPECT_NEAR(20.0f, view.viewBoxY, 0.001f);
    EXPECT_NEAR(300.0f, view.viewBoxWidth, 0.001f);
    EXPECT_NEAR(200.0f, view.viewBoxHeight, 0.001f);
}

TEST(SvgLinkPolicy, MissingAndSvgViewFragments) {
    EXPECT_FALSE(svg::ResolveSvgFragment(kFragmentXml, "#missing").valid);
    EXPECT_FALSE(svg::ResolveSvgFragment(kFragmentXml, "").valid);

    svg::SvgFragment view = svg::ResolveSvgFragment(
        kFragmentXml, "#svgView(5,6,70,80)");
    EXPECT_TRUE(view.valid);
    EXPECT_EQ("SvgView", view.kind);
    EXPECT_NEAR(5.0f, view.viewBoxX, 0.001f);
    EXPECT_NEAR(6.0f, view.viewBoxY, 0.001f);
    EXPECT_NEAR(70.0f, view.viewBoxWidth, 0.001f);
    EXPECT_NEAR(80.0f, view.viewBoxHeight, 0.001f);
}
