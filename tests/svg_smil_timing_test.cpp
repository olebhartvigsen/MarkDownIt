#include "gtest_lite.h"
#include "svgsmil.h"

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
