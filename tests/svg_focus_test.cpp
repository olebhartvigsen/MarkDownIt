#include "gtest_lite.h"
#include "svginteraction.h"

TEST(SvgFocus, PositiveTabIndexThenDocumentOrder) {
    svg::SvgInteraction interaction;
    interaction.ClearFocusables();
    interaction.AddFocusable("auto", 0, 0, "Auto", "Auto description");
    interaction.AddFocusable("pos-two", 2, 2, "Two", "Second");
    interaction.AddFocusable("negative", -1, 3, "Negative", "Skip");
    interaction.AddFocusable("pos-one", 1, 1, "One", "First");

    const std::vector<std::string> order = interaction.FocusableIds();
    ASSERT_EQ(3u, order.size());
    EXPECT_EQ("pos-one", order[0]);
    EXPECT_EQ("pos-two", order[1]);
    EXPECT_EQ("auto", order[2]);
}

TEST(SvgFocus, HiddenFocusableSkippedAndTooltipFallback) {
    svg::SvgInteraction interaction;
    interaction.ClearFocusables();
    interaction.AddFocusable("hidden", 0, 0, "", "Hidden description");
    interaction.AddFocusable("link", 0, 1, "Link title", "");
    interaction.SetHidden("hidden");

    const std::vector<std::string> order = interaction.FocusableIds();
    ASSERT_EQ(1u, order.size());
    EXPECT_EQ("link", order[0]);
    EXPECT_EQ("Link title", interaction.Tooltip("link"));
    EXPECT_EQ("Hidden description", interaction.Tooltip("hidden"));
}
