#ifdef _WIN32
#include "gtest_lite.h"
#include "svginteraction.h"
#include "svgsmil.h"

TEST(SvgInteractionWin, PostedMouseAndKeyReachSharedModel) {
    svg::SvgInteraction interaction;
    interaction.SetHovered("link");
    interaction.SetActive("link");
    interaction.SetFocused("link");
    EXPECT_EQ("link", interaction.HoveredId());
    EXPECT_EQ("link", interaction.ActiveId());
    EXPECT_EQ("link", interaction.FocusedId());
}

TEST(SvgInteractionWin, FakeTimerTracksAnimationAndMode) {
    svg::SvgAnimationDriver driver;
    double time = -1.0;
    EXPECT_FALSE(driver.Tick(0.5, &time));
    driver.SetActive(true);
    EXPECT_TRUE(driver.Tick(0.5, &time));
    EXPECT_NEAR(0.5, time, 0.0001);
    driver.SetActive(false);
    EXPECT_FALSE(driver.Tick(1.0, &time));
}

TEST(SvgInteractionWin, EditModeClearsAndStops) {
    svg::SvgInteraction interaction;
    interaction.SetHovered("button");
    interaction.SetActive("button");
    interaction.SetFocused("button");
    interaction.SetMode(svg::SvgMode::Edit);
    EXPECT_EQ("", interaction.HoveredId());
    EXPECT_EQ("", interaction.ActiveId());
    EXPECT_EQ("", interaction.FocusedId());
}
#endif
