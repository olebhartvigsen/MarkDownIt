#include "gtest_lite.h"
#include "svginteraction.h"

TEST(SvgHit, FilledEllipseAndPointerEvents) {
    svg::SvgInteraction interaction;
    interaction.AddHitEllipse("circle", 50.0f, 50.0f, 30.0f, 20.0f,
                              true, false, svg::SvgPointerEvents::VisiblePainted);

    svg::SvgHit hit;
    EXPECT_TRUE(interaction.HitTest(50.0f, 50.0f, &hit));
    EXPECT_EQ("circle", hit.id);
    EXPECT_FALSE(interaction.HitTest(80.1f, 50.0f, &hit));
}

TEST(SvgHit, NonePassesThroughAndStrokeOnlyMatchesStroke) {
    svg::SvgInteraction interaction;
    interaction.AddHitRect("none", 0.0f, 0.0f, 100.0f, 100.0f,
                           true, false, svg::SvgPointerEvents::None);
    interaction.AddHitLine("stroke", 10.0f, 10.0f, 90.0f, 10.0f,
                           false, true, 4.0f);

    svg::SvgHit hit;
    EXPECT_FALSE(interaction.HitTest(50.0f, 50.0f, &hit));
    EXPECT_TRUE(interaction.HitTest(50.0f, 10.0f, &hit));
    EXPECT_EQ("stroke", hit.id);
}

TEST(SvgHit, PolygonFillAndTopmostWins) {
    svg::SvgInteraction interaction;
    interaction.AddHitPolygon("back", {0.0f, 0.0f, 100.0f, 0.0f,
                                       100.0f, 100.0f, 0.0f, 100.0f},
                              true, false, true);
    interaction.AddHitPolygon("front", {20.0f, 20.0f, 80.0f, 20.0f,
                                        50.0f, 80.0f},
                              true, false, true);

    svg::SvgHit hit;
    EXPECT_TRUE(interaction.HitTest(50.0f, 50.0f, &hit));
    EXPECT_EQ("front", hit.id);
}
