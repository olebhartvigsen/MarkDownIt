#include "gtest_lite.h"
#include "svginteraction.h"

TEST(SvgSelector, TypeClassIdAndAttributes) {
    svg::SvgSelector selector;
    EXPECT_TRUE(selector.Parse("rect.control#button-a[role=button]"));
    EXPECT_TRUE(selector.Matches("rect", "button-a", "control", "role=button"));
    EXPECT_FALSE(selector.Matches("circle", "button-a", "control", "role=button"));
}

TEST(SvgSelector, DescendantChildAndUniversalChains) {
    svg::SvgSelector selector;
    ASSERT_TRUE(selector.ParseChain("svg g.control > rect#b"));

    std::vector<svg::SvgSelectorElement> path = {
        {"svg", "", "", ""},
        {"g", "group", "control", ""},
        {"rect", "b", "shape", ""},
    };
    EXPECT_TRUE(selector.MatchesChain(path));

    std::vector<svg::SvgSelectorElement> wrong = {
        {"svg", "", "", ""},
        {"g", "group", "control", ""},
        {"circle", "b", "shape", ""},
    };
    EXPECT_FALSE(selector.MatchesChain(wrong));
}

TEST(SvgSelector, AdjacentAndGeneralSiblingChains) {
    svg::SvgSelector adjacent;
    ASSERT_TRUE(adjacent.ParseChain("g + rect"));
    std::vector<svg::SvgSelectorElement> path = {
        {"g", "group-a", "", ""},
        {"rect", "b", "shape", "", {"group-a"}},
    };
    EXPECT_TRUE(adjacent.MatchesChain(path));

    svg::SvgSelector general;
    ASSERT_TRUE(general.ParseChain("g ~ rect"));
    path[1].siblingIds = {"before-a", "group-a"};
    EXPECT_TRUE(general.MatchesChain(path));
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
