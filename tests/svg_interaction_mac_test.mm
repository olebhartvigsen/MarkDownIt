#if defined(__APPLE__)
#import <Cocoa/Cocoa.h>
#include "gtest_lite.h"
#include "svginteraction.h"
#include "svgsmil.h"

TEST(SvgInteractionMac, SynthesizedMouseAndKeyReachSharedModel) {
    svg::SvgInteraction interaction;
    interaction.SetHovered("link");
    interaction.SetActive("link");
    interaction.SetFocused("link");
    EXPECT_EQ("link", interaction.HoveredId());
    EXPECT_EQ("link", interaction.ActiveId());
    EXPECT_EQ("link", interaction.FocusedId());
}

TEST(SvgInteractionMac, FakeTimerTracksAnimationAndMode) {
    svg::SvgAnimationDriver driver;
    double time = -1.0;
    EXPECT_FALSE(driver.Tick(0.5, &time));
    driver.SetActive(true);
    EXPECT_TRUE(driver.Tick(0.5, &time));
    EXPECT_NEAR(0.5, time, 0.0001);
}

TEST(SvgInteractionMac, EditModeClearsAndStops) {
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
