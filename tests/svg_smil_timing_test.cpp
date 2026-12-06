#include "gtest_lite.h"
#include "svgsmil.h"

TEST(SvgSmilTiming, AnimateMotionTracksAnonymousCircles) {
    svg::SvgSmilTimeline timeline;
    ASSERT_TRUE(timeline.Parse(
        "<svg><circle r='3.5'>"
        "<animateMotion id='j1' dur='1s' begin='0s;a2.end+0.9s' fill='freeze' "
        "path='M480 146 L480 186 L580 186 L580 242'/></circle>"
        "<circle r='3.5'><animateMotion id='j2' dur='0.35s' begin='j1.end+0.25s' "
        "fill='freeze' path='M660 274 L696 274'/></circle>"
        "<circle r='3.5'><animateMotion id='j3' dur='0.6s' begin='j2.end+0.3s' "
        "fill='freeze' path='M800 302 L800 418'/></circle>"
        "<circle r='3.5'><animateMotion id='a1' dur='0.7s' begin='j2.end+0.45s' "
        "fill='freeze' path='M740 302 L740 377 L684 377'/></circle>"
        "<circle r='3.5'><animateMotion id='a2' dur='0.35s' begin='a1.end+0.3s' "
        "fill='freeze' path='M380 388 L380 418'/></circle></svg>"));

    double x = -1.0;
    double y = -1.0;
    EXPECT_TRUE(timeline.EvaluateMotion(static_cast<std::size_t>(0), 0.0, &x, &y));
    EXPECT_NEAR(480.0, x, 0.001);
    EXPECT_NEAR(146.0, y, 0.001);

    EXPECT_TRUE(timeline.EvaluateMotion(static_cast<std::size_t>(0), 1.0, &x, &y));
    EXPECT_NEAR(580.0, x, 0.001);
    EXPECT_NEAR(242.0, y, 0.001);

    EXPECT_TRUE(timeline.EvaluateMotion(static_cast<std::size_t>(2), 2.0, &x, &y));
    EXPECT_GT(y, 317.0);
    EXPECT_NEAR(800.0, x, 0.001);
}
TEST(SvgSmilTiming, KeyTimesRepeatAndFreeze) {
    svg::SvgSmilTimeline timeline;
    ASSERT_TRUE(timeline.Parse(
        "<svg><rect id='r'><animate href='#r' attributeName='x' "
        "values='10;50;100' keyTimes='0;.5;1' dur='2s' repeatCount='2' fill='freeze'/></rect></svg>"));

    double value = 0.0;
    EXPECT_TRUE(timeline.EvaluateLength("r", "x", 1.0, &value));
    EXPECT_NEAR(50.0, value, 0.001);
    EXPECT_TRUE(timeline.EvaluateLength("r", "x", 4.0, &value));
    EXPECT_NEAR(100.0, value, 0.001);
}

TEST(SvgSmilTiming, RepeatDurStopsAtBudget) {
    svg::SvgSmilTimeline timeline;
    ASSERT_TRUE(timeline.Parse(
        "<svg><rect id='r'><animate href='#r' attributeName='x' "
        "from='0' to='100' dur='1s' repeatDur='2.5s' fill='remove'/></rect></svg>"));

    double value = -1.0;
    EXPECT_TRUE(timeline.EvaluateLength("r", "x", 2.0, &value));
    EXPECT_NEAR(0.0, value, 0.001);
    EXPECT_FALSE(timeline.EvaluateLength("r", "x", 3.0, &value));
}

TEST(SvgSmilTiming, OffsetBeginDelaysAnimation) {
    svg::SvgSmilTimeline timeline;
    ASSERT_TRUE(timeline.Parse(
        "<svg><rect id='r'><animate href='#r' attributeName='x' "
        "from='10' to='110' begin='500ms' dur='1s'/></rect></svg>"));

    double value = 0.0;
    EXPECT_TRUE(timeline.EvaluateLength("r", "x", 0.25, &value));
    EXPECT_NEAR(10.0, value, 0.001);
    EXPECT_TRUE(timeline.EvaluateLength("r", "x", 1.0, &value));
    EXPECT_NEAR(60.0, value, 0.001);
}
