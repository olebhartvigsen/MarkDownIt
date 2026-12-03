#include "gtest_lite.h"
#include "svginteraction.h"

TEST(SvgSelector, TypeClassIdAndAttributes) {
    svg::SvgSelector selector;
    EXPECT_TRUE(selector.Parse("rect.control#button-a[role=button]"));
    EXPECT_TRUE(selector.Matches("rect", "button-a", "control", "role=button"));
    EXPECT_FALSE(selector.Matches("circle", "button-a", "control", "role=button"));
}

TEST(SvgSelector, HoverActiveFocusAndSpecificity) {
    svg::SvgSelector hover;
    svg::SvgSelector active;
    svg::SvgSelector focus;
    ASSERT_TRUE(hover.Parse("rect.control:hover"));
    ASSERT_TRUE(active.Parse(".control:active"));
    ASSERT_TRUE(focus.Parse("#button-a:focus-visible"));

    EXPECT_TRUE(hover.MatchesState("rect", "button-a", "control", "hover"));
    EXPECT_TRUE(active.MatchesState("rect", "button-a", "control", "active"));
    EXPECT_TRUE(focus.MatchesState("rect", "button-a", "control", "focus-visible"));
    EXPECT_EQ(21u, hover.Specificity());
    EXPECT_EQ(20u, active.Specificity());
    EXPECT_EQ(110u, focus.Specificity());
}
