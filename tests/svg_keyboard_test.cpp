#include "gtest_lite.h"
#include "svginteraction.h"

TEST(SvgKeyboard, TabAndShiftTabMoveThroughFocusableElements) {
    svg::SvgInteraction interaction;
    interaction.ClearFocusables();
    interaction.AddFocusable("link-a", 0, 0, "Link A", "", true);
    interaction.AddFocusable("shape-b", 0, 1, "Shape B", "", false);

    EXPECT_EQ("link-a", interaction.FocusNext());
    EXPECT_EQ("shape-b", interaction.FocusNext());
    EXPECT_EQ("link-a", interaction.FocusNext());
    EXPECT_EQ("shape-b", interaction.FocusPrevious());
}

TEST(SvgKeyboard, EnterActivatesLinkAndSpaceActivatesNonLink) {
    svg::SvgInteraction interaction;
    interaction.ClearFocusables();
    interaction.AddFocusable("link-a", 0, 0, "Link A", "", true);
    interaction.AddFocusable("shape-b", 0, 1, "Shape B", "", false);

    interaction.SetFocused("link-a");
    std::string activated;
    EXPECT_TRUE(interaction.ActivateFocused(true, &activated));
    EXPECT_EQ("link-a", activated);

    interaction.SetFocused("shape-b");
    activated.clear();
    EXPECT_TRUE(interaction.ActivateFocused(false, &activated));
    EXPECT_EQ("shape-b", activated);
}
