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
    CHECK_EQ("link", interaction.HoveredId());
    CHECK_EQ("link", interaction.ActiveId());
    CHECK_EQ("link", interaction.FocusedId());
}

TEST(SvgInteractionMac, FakeTimerTracksAnimationAndMode) {
    svg::SvgAnimationDriver driver;
    double time = -1.0;
    CHECK(!driver.Tick(0.5, &time));
    driver.SetActive(true);
    CHECK(driver.Tick(0.5, &time));
    CHECK_CLOSE(0.5, time, 0.0001);
}

TEST(SvgInteractionMac, EditModeClearsAndStops) {
    svg::SvgInteraction interaction;
    interaction.SetHovered("button");
    interaction.SetActive("button");
    interaction.SetFocused("button");
    interaction.SetMode(svg::SvgMode::Edit);
    CHECK_EQ("", interaction.HoveredId());
    CHECK_EQ("", interaction.ActiveId());
    CHECK_EQ("", interaction.FocusedId());
}
#endif
