#include "gtest_lite.h"
#include "svgsmil.h"


TEST(SvgSmilTiming, TransformReplacementOwnTargetAndAdditiveMode) {
    svg::SvgSmilTimeline replace;
    ASSERT_TRUE(replace.Parse(
        "<svg><rect id='r'><animateTransform attributeName='transform' "
        "type='translate' to='20 0' dur='1s' fill='freeze'/></rect></svg>"));
    svg::SvgTransform transform;
    EXPECT_TRUE(replace.EvaluateTransform("r", 1.0, &transform));
    EXPECT_FALSE(transform.additiveSum);

    svg::SvgSmilTimeline additive;
    ASSERT_TRUE(additive.Parse(
        "<svg><rect id='r'><animateTransform attributeName='transform' "
        "type='translate' to='20 0' dur='1s' additive='sum'/></rect></svg>"));
    EXPECT_TRUE(additive.EvaluateTransform("r", 0.5, &transform));
    EXPECT_TRUE(transform.additiveSum);
}

TEST(SvgSmilTiming, PartialRepeatFreezesTransformAndMotion) {
    svg::SvgSmilTimeline timeline;
    ASSERT_TRUE(timeline.Parse(
        "<svg><rect id='r'/><animateTransform href='#r' attributeName='transform' "
        "type='translate' from='0' to='100' dur='1s' repeatDur='2.5s' fill='freeze'/>"
        "<rect id='m'/><animateMotion href='#m' path='M0 0 L100 0' dur='1s' "
        "repeatDur='2.5s' fill='freeze'/></svg>"));
    svg::SvgTransform transform;
    EXPECT_TRUE(timeline.EvaluateTransform("r", 5.0, &transform));
    EXPECT_NEAR(50.0, transform.e, 0.001);
    double x = -1.0;
    double y = -1.0;
    EXPECT_TRUE(timeline.EvaluateMotion("m", 5.0, &x, &y));
    EXPECT_NEAR(50.0, x, 0.001);
}

TEST(SvgSmilTiming, ValuesDefaultToEvenKeyTimes) {
    svg::SvgSmilTimeline timeline;
    ASSERT_TRUE(timeline.Parse(
        "<svg><rect id='r'><animate attributeName='x' values='0;100;0' dur='2s'/></rect></svg>"));
    double value = -1.0;
    EXPECT_TRUE(timeline.EvaluateLength("r", "x", 0.5, &value));
    EXPECT_NEAR(50.0, value, 0.001);
    EXPECT_TRUE(timeline.EvaluateLength("r", "x", 1.5, &value));
    EXPECT_NEAR(50.0, value, 0.001);
}

TEST(SvgSmilTiming, SingleColorValueDoesNotIndexPastTheEnd) {
    svg::SvgSmilTimeline timeline;
    ASSERT_TRUE(timeline.Parse(
        "<svg><rect id='r'><animateColor attributeName='fill' values='red' keyTimes='0' dur='1s'/></rect></svg>"));
    svg::SvgAnimatedColor color;
    EXPECT_TRUE(timeline.EvaluateColor("r", "fill", 0.5,
                                       {0.0, 0.0, 0.0, 1.0}, &color));
}

TEST(SvgSmilTiming, MotionResolvesMpathReferences) {
    svg::SvgSmilTimeline timeline;
    ASSERT_TRUE(timeline.Parse(
        "<svg><path id='route' d='M10 20 L110 20'/><rect id='box'>"
        "<animateMotion dur='2s' begin='0s'><mpath href='#route'/></animateMotion>"
        "</rect></svg>"));

    double x = -1.0;
    double y = -1.0;
    EXPECT_TRUE(timeline.EvaluateMotion("box", 1.0, &x, &y));
    EXPECT_NEAR(60.0, x, 0.001);
    EXPECT_NEAR(20.0, y, 0.001);
}

TEST(SvgSmilTiming, MotionFromToWithoutPath) {
    svg::SvgSmilTimeline timeline;
    ASSERT_TRUE(timeline.Parse(
        "<svg><rect id='box'/><animateMotion href='#box' dur='1s' "
        "from='10 20' to='110 20'/></svg>"));

    double x = -1.0;
    double y = -1.0;
    EXPECT_TRUE(timeline.EvaluateMotion("box", 0.5, &x, &y));
    EXPECT_NEAR(60.0, x, 0.001);
    EXPECT_NEAR(20.0, y, 0.001);
}

TEST(SvgSmilTiming, MotionRepeatsIndefinitely) {
    svg::SvgSmilTimeline timeline;
    ASSERT_TRUE(timeline.Parse(
        "<svg><rect id='box'/><animateMotion href='#box' dur='1s' "
        "repeatCount='indefinite' path='M0 0 L100 0'/></svg>"));

    double x = -1.0;
    double y = -1.0;
    EXPECT_TRUE(timeline.EvaluateMotion("box", 1.5, &x, &y));
    EXPECT_NEAR(50.0, x, 0.001);
}

TEST(SvgSmilTiming, AnimateTransformSupportsBy) {
    svg::SvgSmilTimeline timeline;
    ASSERT_TRUE(timeline.Parse(
        "<svg><rect id='box'><animateTransform attributeName='transform' "
        "type='translate' by='20 40' dur='2s'/></rect></svg>"));

    svg::SvgTransform transform;
    EXPECT_TRUE(timeline.EvaluateTransform("box", 1.0, &transform));
    EXPECT_NEAR(10.0, transform.e, 0.001);
    EXPECT_NEAR(20.0, transform.f, 0.001);
}

TEST(SvgSmilTiming, MotionSupportsCubicPathsAndExplicitTargets) {
    svg::SvgSmilTimeline timeline;
    ASSERT_TRUE(timeline.Parse(
        "<svg><rect id='box'/><animateMotion href='#box' dur='1s' "
        "path='M0 0 C0 100 100 0 100 100'/></svg>"));

    double x = -1.0;
    double y = -1.0;
    EXPECT_TRUE(timeline.EvaluateMotion("box", 0.5, &x, &y));
    EXPECT_NEAR(50.0, x, 1.0);
    EXPECT_NEAR(50.0, y, 1.0);
}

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
TEST(SvgSmilTiming, SamplesTimedSetAndAnimatedColor) {
    svg::SvgSmilTimeline timeline;
    ASSERT_TRUE(timeline.Parse(
        "<svg><rect id='box'><set attributeName='visibility' to='hidden' begin='1s' dur='2s'/>"
        "<animateColor attributeName='fill' from='#ff0000' to='#0000ff' dur='2s' fill='freeze'/>"
        "</rect></svg>"));

    std::string value;
    EXPECT_TRUE(timeline.EvaluateString("box", "visibility", 1.5, "visible", &value));
    EXPECT_EQ(std::string("hidden"), value);
    EXPECT_FALSE(timeline.EvaluateString("box", "visibility", 3.5, "visible", &value));

    svg::SvgAnimatedColor color;
    EXPECT_TRUE(timeline.EvaluateColor("box", "fill", 1.0,
                                       {1.0, 0.0, 0.0, 1.0}, &color));
    EXPECT_NEAR(0.5, color.r, 0.001);
    EXPECT_NEAR(0.5, color.b, 0.001);
}

TEST(SvgSmilTiming, AnimateTransformSupportsRotation) {
    svg::SvgSmilTimeline timeline;
    ASSERT_TRUE(timeline.Parse(
        "<svg><rect id='box'><animateTransform attributeName='transform' type='rotate' "
        "from='0' to='90' dur='2s'/></rect></svg>"));

    svg::SvgTransform transform;
    EXPECT_TRUE(timeline.EvaluateTransform("box", 1.0, &transform));
    EXPECT_NEAR(0.7071, transform.a, 0.001);
    EXPECT_NEAR(0.7071, transform.b, 0.001);
    EXPECT_NEAR(-0.7071, transform.c, 0.001);
    EXPECT_NEAR(0.7071, transform.d, 0.001);
}

TEST(SvgSmilTiming, IndefiniteRepeatKeepsCycling) {
    svg::SvgSmilTimeline timeline;
    ASSERT_TRUE(timeline.Parse(
        "<svg><rect id='box'><animate attributeName='x' from='0' to='10' "
        "dur='1s' repeatCount='indefinite'/></rect></svg>"));

    double value = -1.0;
    EXPECT_TRUE(timeline.EvaluateLength("box", "x", 4.25, &value));
    EXPECT_NEAR(2.5, value, 0.001);
}

TEST(SvgSmilTiming, AdditiveAndAccumulatedRepeatsCompose) {
    svg::SvgSmilTimeline timeline;
    ASSERT_TRUE(timeline.Parse(
        "<svg><rect id='box'><animate attributeName='width' from='0' to='10' "
        "dur='1s' repeatCount='3' additive='sum' accumulate='sum'/></rect></svg>"));

    double value = 0.0;
    EXPECT_TRUE(timeline.EvaluateLength("box", "width", 1.5, 20.0, &value));
    EXPECT_NEAR(35.0, value, 0.001);
}

TEST(SvgSmilTiming, SplineCalcModeUsesKeySplines) {
    svg::SvgSmilTimeline timeline;
    ASSERT_TRUE(timeline.Parse(
        "<svg><rect id='box'><animate attributeName='x' to='0' from='100' "
        "dur='4s' keyTimes='0;1' calcMode='spline' "
        "keySplines='.25 .5 .25 .85'/></rect></svg>"));

    double value = -1.0;
    EXPECT_TRUE(timeline.EvaluateLength("box", "x", 2.0, 100.0, &value));
    EXPECT_NEAR(18.8, value, 1.0);
}

TEST(SvgSmilTiming, DiscreteCalcModeDoesNotInterpolate) {
    svg::SvgSmilTimeline timeline;
    ASSERT_TRUE(timeline.Parse(
        "<svg><rect id='box'><animate attributeName='x' values='0;50;100' "
        "keyTimes='0;.5;1' calcMode='discrete' dur='2s'/></rect></svg>"));

    double value = -1.0;
    EXPECT_TRUE(timeline.EvaluateLength("box", "x", 0.75, &value));
    EXPECT_NEAR(0.0, value, 0.001);
    EXPECT_TRUE(timeline.EvaluateLength("box", "x", 1.25, &value));
    EXPECT_NEAR(50.0, value, 0.001);
}

TEST(SvgSmilTiming, ByAnimationUsesUnderlyingValue) {
    svg::SvgSmilTimeline timeline;
    ASSERT_TRUE(timeline.Parse(
        "<svg><rect id='box'><animate attributeName='x' by='40' dur='2s'/></rect></svg>"));

    double value = 0.0;
    EXPECT_TRUE(timeline.EvaluateLength("box", "x", 1.0, 25.0, &value));
    EXPECT_NEAR(45.0, value, 0.001);
}

TEST(SvgSmilTiming, ParsesSmilClockValues) {
    svg::SvgSmilTimeline timeline;
    ASSERT_TRUE(timeline.Parse(
        "<svg><rect id='box'><animate attributeName='width' from='0' to='100' "
        "begin='1min' dur='00:02'/></rect></svg>"));

    double value = -1.0;
    EXPECT_TRUE(timeline.EvaluateLength("box", "width", 61.0, &value));
    EXPECT_NEAR(50.0, value, 0.001);
}

TEST(SvgSmilTiming, AnimateUsesImplicitParentTarget) {
    svg::SvgSmilTimeline timeline;
    ASSERT_TRUE(timeline.Parse(
        "<svg><rect id='box' width='10'>"
        "<animate attributeName='width' from='10' to='110' dur='1s'/>"
        "</rect></svg>"));

    double value = 0.0;
    EXPECT_TRUE(timeline.EvaluateLength("box", "width", 0.5, &value));
    EXPECT_NEAR(60.0, value, 0.001);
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

TEST(SvgSmilTiming, FreezeUsesPartialRepeatPosition) {
    svg::SvgSmilTimeline timeline;
    ASSERT_TRUE(timeline.Parse(
        "<svg><rect id='r'><animate attributeName='x' from='0' to='100' "
        "dur='1s' repeatDur='2.5s' fill='freeze'/></rect></svg>"));

    double value = -1.0;
    EXPECT_TRUE(timeline.EvaluateLength("r", "x", 5.0, &value));
    EXPECT_NEAR(50.0, value, 0.001);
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

TEST(SvgSmilTiming, MotionKeyPointsMapTimelineToPathProgress) {
    svg::SvgSmilTimeline timeline;
    ASSERT_TRUE(timeline.Parse(
        "<svg><rect id='box'/><animateMotion href='#box' dur='1s' "
        "keyTimes='0;.25;1' keyPoints='0;.5;1' "
        "path='M0 0 L100 0'/></svg>"));

    double x = -1.0;
    double y = -1.0;
    EXPECT_TRUE(timeline.EvaluateMotion("box", 0.625, &x, &y));
    EXPECT_NEAR(75.0, x, 0.001);
    EXPECT_NEAR(0.0, y, 0.001);
}

TEST(SvgSmilTiming, MotionFixedRotateReportsAngle) {
    svg::SvgSmilTimeline timeline;
    ASSERT_TRUE(timeline.Parse(
        "<svg><rect id='box'/><animateMotion href='#box' dur='1s' rotate='45' "
        "path='M0 0 L100 0'/></svg>"));

    double x = -1.0;
    double y = -1.0;
    double angle = -1.0;
    EXPECT_TRUE(timeline.EvaluateMotion("box", 0.5, &x, &y, &angle));
    EXPECT_NEAR(50.0, x, 0.001);
    EXPECT_NEAR(0.0, y, 0.001);
    EXPECT_NEAR(45.0, angle, 0.001);
}

TEST(SvgSmilTiming, SyncbaseBeginStartsAfterReferenceEnd) {
    svg::SvgSmilTimeline timeline;
    ASSERT_TRUE(timeline.Parse(
        "<svg><rect id='a'/><animate id='aend' href='#a' attributeName='x' "
        "from='0' to='100' dur='1s'/><rect id='b'/><animate href='#b' "
        "attributeName='x' from='10' to='110' begin='aend.end' dur='1s'/></svg>"));

    double value = -1.0;
    EXPECT_FALSE(timeline.EvaluateLength("b", "x", 0.5, 0.0, &value));
    EXPECT_TRUE(timeline.EvaluateLength("b", "x", 1.5, 0.0, &value));
    EXPECT_NEAR(60.0, value, 0.001);
}

TEST(SvgSmilTiming, MinExtendsActiveDuration) {
    svg::SvgSmilTimeline timeline;
    ASSERT_TRUE(timeline.Parse(
        "<svg><rect id='r'><animate href='#r' attributeName='x' "
        "from='0' to='100' dur='1s' min='2s'/></rect></svg>"));

    double value = -1.0;
    EXPECT_TRUE(timeline.EvaluateLength("r", "x", 1.5, 0.0, &value));
    EXPECT_NEAR(100.0, value, 0.001);
}

TEST(SvgSmilTiming, MaxCapsActiveDuration) {
    svg::SvgSmilTimeline timeline;
    ASSERT_TRUE(timeline.Parse(
        "<svg><rect id='r'><animate href='#r' attributeName='x' "
        "from='0' to='100' dur='5s' max='2s' fill='freeze'/></rect></svg>"));

    double value = -1.0;
    EXPECT_TRUE(timeline.EvaluateLength("r", "x", 3.0, 0.0, &value));
    EXPECT_NEAR(40.0, value, 0.001);
}

TEST(SvgSmilTiming, RestartNeverIgnoresLaterBegin) {
    svg::SvgSmilTimeline timeline;
    ASSERT_TRUE(timeline.Parse(
        "<svg><rect id='r'><animate href='#r' attributeName='x' "
        "from='0' to='100' begin='0s;1s' dur='2s' restart='never'/></rect></svg>"));

    double value = -1.0;
    EXPECT_TRUE(timeline.EvaluateLength("r", "x", 1.5, 0.0, &value));
    EXPECT_NEAR(75.0, value, 0.001);
}

TEST(SvgSmilTiming, OffsetBeginDelaysAnimation) {
    svg::SvgSmilTimeline timeline;
    ASSERT_TRUE(timeline.Parse(
        "<svg><rect id='r'><animate href='#r' attributeName='x' "
        "from='10' to='110' begin='500ms' dur='1s'/></rect></svg>"));

    double value = 0.0;
    EXPECT_FALSE(timeline.EvaluateLength("r", "x", 0.25, &value));
    EXPECT_NEAR(0.0, value, 0.001);
    EXPECT_TRUE(timeline.EvaluateLength("r", "x", 1.0, &value));
    EXPECT_NEAR(60.0, value, 0.001);
}
