#include "gtest_lite.h"
#include "svginteraction.h"

TEST(SvgVisibility, ResetClearsPointerFocusAndTarget) {
    svg::SvgInteraction interaction;
    interaction.SetHovered("button-a");
    interaction.SetActive("button-a");
    interaction.SetFocused("button-a");
    interaction.SetTarget("cat-a");

    interaction.ResetVisibility();

    EXPECT_EQ("", interaction.HoveredId());
    EXPECT_EQ("", interaction.ActiveId());
    EXPECT_EQ("", interaction.FocusedId());
    EXPECT_EQ("", interaction.TargetId());
}

TEST(SvgVisibility, HiddenElementLeavesNoPointerOrFocusState) {
    svg::SvgInteraction interaction;
    interaction.SetHovered("item-a");
    interaction.SetFocused("item-a");

    interaction.SetHidden("item-a");

    EXPECT_EQ("", interaction.HoveredId());
    EXPECT_EQ("", interaction.ActiveId());
    EXPECT_EQ("", interaction.FocusedId());
    svg::SvgHit hit;
    interaction.AddHitRect("item-a", 0.0f, 0.0f, 20.0f, 20.0f);
    EXPECT_FALSE(interaction.HitTest(10.0f, 10.0f, &hit));
}

TEST(SvgVisibility, ToggleRapidlyReturnsToBase) {
    svg::SvgInteraction interaction;
    interaction.Toggle("item-a");
    EXPECT_FALSE(interaction.IsVisible("item-a"));
    interaction.Toggle("item-a");
    EXPECT_TRUE(interaction.IsVisible("item-a"));
    interaction.SetHidden("item-b");
    interaction.ResetVisibility();
    EXPECT_TRUE(interaction.IsVisible("item-b"));
}

TEST(SvgVisibility, EditAndViewResetVisibilityAndPointerState) {
    svg::SvgInteraction interaction;
    interaction.SetHidden("item-a");
    interaction.SetHovered("item-b");
    interaction.SetMode(svg::SvgMode::Edit);
    EXPECT_TRUE(interaction.IsVisible("item-a"));
    EXPECT_EQ("", interaction.HoveredId());
    interaction.SetMode(svg::SvgMode::View);
    EXPECT_TRUE(interaction.IsVisible("item-a"));
}

TEST(SvgVisibility, RecompactStoryCardsMovesVisibleCardsToTop) {
    svg::SvgInteraction interaction;
    interaction.AddHitRect("story-a", 60.0f, 321.0f, 220.0f, 72.0f);
    interaction.AddHitRect("story-b", 60.0f, 401.0f, 220.0f, 72.0f);
    interaction.AddHitRect("story-c", 60.0f, 481.0f, 220.0f, 72.0f);

    interaction.SetHidden("story-a");
    interaction.RecompactStoryCards(8.0f);

    svg::SvgHit hit;
    interaction.HitTest(100.0f, 330.0f, &hit);
    EXPECT_FALSE(hit.id == "story-a");

    interaction.ResetVisibility();
    interaction.RecompactStoryCards(8.0f);
}

TEST(SvgVisibility, FilterWorkCountTouchesOnlyChangedSiblings) {
    svg::SvgInteraction interaction;
    std::vector<std::string> siblings;
    siblings.reserve(1000);
    for (int i = 0; i < 1000; ++i) {
        siblings.push_back("item-" + std::to_string(i));
    }

    interaction.ResetFilterWorkCount();
    interaction.ApplyTargetFilter("item-0", siblings);
    EXPECT_EQ(999u, interaction.FilterWorkCount());

    interaction.ResetFilterWorkCount();
    interaction.ApplyTargetFilter("item-1", siblings);
    EXPECT_EQ(999u, interaction.FilterWorkCount());
}

TEST(SvgVisibility, FilterTargetsAThenBThenAll) {
    svg::SvgInteraction interaction;
    const std::vector<std::string> siblings = {"item-a", "item-b", "item-c"};

    interaction.ApplyTargetFilter("item-a", siblings);
    EXPECT_TRUE(interaction.IsVisible("item-a"));
    EXPECT_FALSE(interaction.IsVisible("item-b"));
    EXPECT_FALSE(interaction.IsVisible("item-c"));

    interaction.ApplyTargetFilter("item-b", siblings);
    EXPECT_FALSE(interaction.IsVisible("item-a"));
    EXPECT_TRUE(interaction.IsVisible("item-b"));
    EXPECT_FALSE(interaction.IsVisible("item-c"));

    interaction.ApplyTargetFilter("", siblings);
    EXPECT_TRUE(interaction.IsVisible("item-a"));
    EXPECT_TRUE(interaction.IsVisible("item-b"));
    EXPECT_TRUE(interaction.IsVisible("item-c"));
}
