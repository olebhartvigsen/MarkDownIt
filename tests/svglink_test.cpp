// Links inside a diagram: the scan, the hit test and the URL gate.
//
// All of it is shared code with no platform header, so the suite runs on
// both runners and pins the answer a click gives.

#include "gtest_lite.h"
#include "svglink.h"
#include "svgtree.h"
#include "svginteraction.h"
#include "svgsmil.h"
#include "macos/svg_mac.h"

#include <string>
#include <algorithm>

namespace {

TEST(SvgLinks, FindsAnAnchorAroundAShape) {
    const std::string xml =
        "<svg><a href='https://example.com/docs'>"
        "<rect x='10' y='20' width='100' height='40'/>"
        "</a></svg>";
    const std::vector<svg::LinkBox> links = svg::CollectLinks(xml);
    ASSERT_EQ(links.size(), 1u);
    EXPECT_NEAR(links[0].x, 10.0f, 0.01f);
    EXPECT_NEAR(links[0].y, 20.0f, 0.01f);
    EXPECT_NEAR(links[0].width, 100.0f, 0.01f);
    EXPECT_NEAR(links[0].height, 40.0f, 0.01f);
    EXPECT_TRUE(links[0].href == "https://example.com/docs");
}

TEST(SvgLinks, ReadsTheOlderXlinkAttribute) {
    const std::string xml =
        "<a xlink:href='https://example.com/x'>"
        "<circle cx='50' cy='50' r='20'/></a>";
    const std::vector<svg::LinkBox> links = svg::CollectLinks(xml);
    ASSERT_EQ(links.size(), 1u);
    EXPECT_TRUE(links[0].href == "https://example.com/x");
    EXPECT_NEAR(links[0].x, 30.0f, 0.01f);
    EXPECT_NEAR(links[0].width, 40.0f, 0.01f);
}

TEST(SvgLinks, TakesTheUnionOfTheChildren) {
    // A label beside its box is one target, not two.
    const std::string xml =
        "<a href='https://example.com'>"
        "<rect x='0' y='0' width='40' height='20'/>"
        "<text x='60' y='15'>label</text>"
        "</a>";
    const std::vector<svg::LinkBox> links = svg::CollectLinks(xml);
    ASSERT_EQ(links.size(), 1u);
    EXPECT_NEAR(links[0].x, 0.0f, 0.01f);
    EXPECT_GT(links[0].x + links[0].width, 60.0f);
    EXPECT_NEAR(links[0].y, 0.0f, 0.01f);
}

TEST(SvgLinks, DecodesEntitiesInTheHref) {
    const std::string xml =
        "<a href='https://example.com/?a=1&amp;b=2'><rect width='5' height='5'/></a>";
    const std::vector<svg::LinkBox> links = svg::CollectLinks(xml);
    ASSERT_EQ(links.size(), 1u);
    EXPECT_TRUE(links[0].href == "https://example.com/?a=1&b=2");
}

TEST(SvgLinks, SkipsAnchorsWithNoShape) {
    const std::string xml = "<a href='https://example.com'></a><rect/>";
    EXPECT_EQ(svg::CollectLinks(xml).size(), 0u);
}

TEST(SvgLinks, DoesNotMistakeOtherElementsForAnchors) {
    // <animate> and <adapter> both start with "<a".
    const std::string xml =
        "<svg><animate href='https://example.com' attributeName='x'/>"
        "<rect width='4' height='4'/></svg>";
    EXPECT_EQ(svg::CollectLinks(xml).size(), 0u);
}

TEST(SvgLinks, HitTestPrefersTheLastDrawnBox) {
    // Two links overlap; the reader clicks what is on top, which is the
    // one painted last.
    const std::vector<svg::LinkBox> links = {
        {0.0f, 0.0f, 100.0f, 100.0f, "https://first"},
        {20.0f, 20.0f, 40.0f, 40.0f, "https://second"},
    };
    const svg::LinkBox* hit = svg::LinkAt(links, 30.0f, 30.0f);
    ASSERT_TRUE(hit != nullptr);
    EXPECT_TRUE(hit->href == "https://second");
    // Outside the top box but inside the first, the first answers.
    hit = svg::LinkAt(links, 90.0f, 90.0f);
    ASSERT_TRUE(hit != nullptr);
    EXPECT_TRUE(hit->href == "https://first");
    // And nothing outside both.
    EXPECT_TRUE(svg::LinkAt(links, 200.0f, 200.0f) == nullptr);
}

TEST(SvgLinks, OnlyWebAndMailSchemesAreOpenable) {
    EXPECT_TRUE(svg::IsOpenableUrl("https://example.com"));
    EXPECT_TRUE(svg::IsOpenableUrl("HTTPS://EXAMPLE.COM"));
    EXPECT_TRUE(svg::IsOpenableUrl("mailto:someone@example.com"));
    // Unencrypted links are refused: a reader cannot tell a plain-http
    // target from a rewritten one.
    EXPECT_FALSE(svg::IsOpenableUrl("http://example.com"));
    EXPECT_FALSE(svg::IsOpenableUrl("HTTP://EXAMPLE.COM"));
    // A diagram is untrusted input: nothing else reaches the shell.
    EXPECT_FALSE(svg::IsOpenableUrl("javascript:alert(1)"));
    EXPECT_FALSE(svg::IsOpenableUrl("data:text/html,<script>"));
    EXPECT_FALSE(svg::IsOpenableUrl("file:///etc/passwd"));
    EXPECT_FALSE(svg::IsOpenableUrl("relative/path.html"));
    EXPECT_FALSE(svg::IsOpenableUrl(""));
}

TEST(SvgLinks, AreasPlaceTheBoxesWhereThePictureWasDrawn) {
    // A picture at (100, 50) at scale 2 puts user unit (5, 5) at
    // (110, 60). A second area of the same picture at the origin holds
    // that point at user unit (10, 10), and the later area wins where
    // both hold a box, the paint order of the page.
    svg::LinkArea scaled;
    scaled.x = 100.0f;
    scaled.y = 50.0f;
    scaled.scale = 2.0f;
    scaled.links = {{0.0f, 0.0f, 10.0f, 10.0f, "https://scaled"}};
    svg::LinkArea unscaled;
    unscaled.x = 100.0f;
    unscaled.y = 50.0f;
    unscaled.links = {{0.0f, 0.0f, 20.0f, 20.0f, "https://unscaled"}};
    const std::vector<svg::LinkArea> areas = {scaled, unscaled};

    const svg::LinkBox* hit = svg::LinkInAreas(areas, 110.0f, 60.0f);
    ASSERT_TRUE(hit != nullptr);
    EXPECT_TRUE(hit->href == "https://unscaled");
    // With the later area gone, the scaled one answers, and outside both
    // nothing does. Both lists are named: the answer points into the
    // list, so a temporary would be freed before it is read.
    const std::vector<svg::LinkArea> onlyScaled = {scaled};
    hit = svg::LinkInAreas(onlyScaled, 110.0f, 60.0f);
    ASSERT_TRUE(hit != nullptr);
    EXPECT_TRUE(hit->href == "https://scaled");
    EXPECT_TRUE(svg::LinkInAreas(areas, 300.0f, 300.0f) == nullptr);
    // A picture that drew at no scale is skipped rather than divided by
    // zero.
    svg::LinkArea flat = scaled;
    flat.scale = 0.0f;
    const std::vector<svg::LinkArea> onlyFlat = {flat};
    EXPECT_TRUE(svg::LinkInAreas(onlyFlat, 110.0f, 60.0f) == nullptr);
}

TEST(SvgTree, HrefWinsOverXlinkHrefAndIndexIsDocumentOrder) {
    svg::SvgTree tree;
    ASSERT_TRUE(tree.Parse(
        "<svg><g id='first'><a href='https://modern' "
        "xlink:href='https://legacy'><rect id='shape'/></a></g>"
        "<a xlink:href='https://older'><circle/></a></svg>"));

    const svg::SvgElement* modern = tree.FindId("first");
    ASSERT_TRUE(modern != nullptr);
    ASSERT_EQ(modern->children.size(), 1u);

    const svg::SvgElement* anchor = tree.FindTag("a", 0);
    ASSERT_TRUE(anchor != nullptr);
    EXPECT_TRUE(anchor->Href() == "https://modern");
    ASSERT_EQ(tree.Elements().size(), 6u);
}

TEST(SvgInteraction, HiddenIdsExportOnlyHiddenElements) {
    svg::SvgInteraction interaction;
    interaction.SetHidden("category-b");
    interaction.SetHidden("category-c");

    const std::vector<std::string> ids = interaction.HiddenIds();
    ASSERT_EQ(ids.size(), 2u);
    EXPECT_TRUE(std::find(ids.begin(), ids.end(), "category-b") != ids.end());
    EXPECT_TRUE(std::find(ids.begin(), ids.end(), "category-c") != ids.end());
}
TEST(SvgInteraction, ViewEditViewResetsVisibility) {
    svg::SvgInteraction interaction;
    interaction.SetMode(svg::SvgMode::View);
    interaction.SetHidden("category-b");
    interaction.SetTarget("category-a");
    EXPECT_FALSE(interaction.IsVisible("category-b"));
    EXPECT_TRUE(interaction.TargetId() == "category-a");

    interaction.SetMode(svg::SvgMode::Edit);
    EXPECT_TRUE(interaction.IsVisible("category-b"));
    EXPECT_TRUE(interaction.TargetId().empty());

    interaction.SetMode(svg::SvgMode::View);
    EXPECT_TRUE(interaction.IsVisible("category-b"));
}

TEST(SvgInteraction, PointerAndFocusStateClearsInEditMode) {
    svg::SvgInteraction interaction;
    interaction.SetHovered("button-a");
    interaction.SetActive("button-a");
    interaction.SetFocused("button-a");
    EXPECT_TRUE(interaction.HoveredId() == "button-a");
    EXPECT_TRUE(interaction.ActiveId() == "button-a");
    EXPECT_TRUE(interaction.FocusedId() == "button-a");

    interaction.SetMode(svg::SvgMode::Edit);
    EXPECT_TRUE(interaction.HoveredId().empty());
    EXPECT_TRUE(interaction.ActiveId().empty());
    EXPECT_TRUE(interaction.FocusedId().empty());
}

TEST(SvgInteraction, AllAndExclusiveVisibility) {
    svg::SvgInteraction interaction;
    interaction.SetHidden("b");
    interaction.SetHidden("c");
    EXPECT_FALSE(interaction.IsVisible("b"));
    EXPECT_FALSE(interaction.IsVisible("c"));
    EXPECT_TRUE(interaction.IsVisible("a"));

    interaction.SetVisible("b");
    interaction.SetVisible("c");
    EXPECT_TRUE(interaction.IsVisible("b"));
    EXPECT_TRUE(interaction.IsVisible("c"));
}

TEST(SvgInteraction, ToggleHiddenStateChangesOnEachClick) {
    svg::SvgInteraction interaction;
    interaction.Toggle("details");
    EXPECT_FALSE(interaction.IsVisible("details"));
    interaction.Toggle("details");
    EXPECT_TRUE(interaction.IsVisible("details"));
}

TEST(SvgSelector, EmptyAndUnknownFragmentClearTarget) {
    svg::SvgInteraction interaction;
    interaction.SetTarget("category-b");
    interaction.SetTarget("");
    EXPECT_TRUE(interaction.TargetId().empty());

    interaction.SetTarget("missing-id");
    interaction.SetTarget("");
    EXPECT_TRUE(interaction.TargetId().empty());
}
TEST(SvgSelector, TargetFragmentKeepsOnlyMatchingSiblingVisible) {
    svg::SvgInteraction interaction;
    interaction.SetTarget("category-b");

    EXPECT_TRUE(interaction.TargetId() == "category-b");
    interaction.SetHidden("category-a");
    interaction.SetHidden("category-c");
    EXPECT_FALSE(interaction.IsVisible("category-a"));
    EXPECT_TRUE(interaction.IsVisible("category-b"));

    interaction.SetTarget("");
    interaction.ResetVisibility();
    EXPECT_TRUE(interaction.IsVisible("category-a"));
    EXPECT_TRUE(interaction.IsVisible("category-c"));
}
TEST(SvgSelector, HoverClassIdAndTypeMatch) {
    svg::SvgInteraction interaction;
    interaction.SetHovered("button-a");

    EXPECT_TRUE(interaction.SetElement("button-a", "rect", "control"));
    EXPECT_TRUE(interaction.MatchesSelector("rect", "control", "button-a"));
    EXPECT_TRUE(interaction.MatchesStateSelector("hover"));
    EXPECT_FALSE(interaction.MatchesStateSelector("active"));
}
TEST(SvgInteraction, RectHitTestReturnsTopmostId) {
    svg::SvgInteraction interaction;
    interaction.AddHitRect("back", 0.0f, 0.0f, 100.0f, 100.0f);
    interaction.AddHitRect("front", 20.0f, 20.0f, 40.0f, 40.0f);

    svg::SvgHit hit;
    EXPECT_TRUE(interaction.HitTest(30.0f, 30.0f, &hit));
    EXPECT_TRUE(hit.id == "front");
    EXPECT_FALSE(interaction.HitTest(150.0f, 150.0f, &hit));

    interaction.SetMode(svg::SvgMode::Edit);
    EXPECT_FALSE(interaction.HitTest(30.0f, 30.0f, &hit));
}

TEST(SvgSmil, ClickBeginsAndEndsSet) {
    svg::SvgSmilTimeline timeline;
    ASSERT_TRUE(timeline.Parse(
        "<svg><set href='#b' attributeName='visibility' to='hidden' "
        "begin='a.click' end='all.click'/><set href='#c' "
        "attributeName='display' to='none' begin='a.click' end='all.click;b.click'/>"
        "</svg>"));

    svg::SvgInteraction interaction;
    timeline.OnClick("a", interaction);
    EXPECT_FALSE(interaction.IsVisible("b"));
    EXPECT_FALSE(interaction.IsVisible("c"));

    timeline.OnClick("all", interaction);
    EXPECT_TRUE(interaction.IsVisible("b"));
    EXPECT_TRUE(interaction.IsVisible("c"));
}

TEST(SvgSmil, AnimateTransformTranslateAndScale) {
    svg::SvgSmilTimeline timeline;
    ASSERT_TRUE(timeline.Parse(
        "<svg><animateTransform href='#shape' attributeName='transform' "
        "type='translate' from='0 0' to='100 50' dur='1s'/></svg>"));

    double x = 0.0;
    double y = 0.0;
    EXPECT_TRUE(timeline.EvaluateTranslate("shape", 0.5, &x, &y));
    EXPECT_NEAR(x, 50.0, 0.001);
    EXPECT_NEAR(y, 25.0, 0.001);
}
TEST(SvgSmil, AnimationDriverTicksOnlyInViewMode) {
    svg::SvgAnimationDriver driver;
    driver.SetActive(true);
    EXPECT_TRUE(driver.Active());

    double t = 0.0;
    EXPECT_TRUE(driver.Tick(0.5, &t));
    EXPECT_NEAR(t, 0.5, 0.001);

    driver.SetActive(false);
    EXPECT_FALSE(driver.Active());
    EXPECT_FALSE(driver.Tick(1.0, &t));
}

TEST(SvgSmil, AnimatesLinearLengthAtFixedTime) {
    svg::SvgSmilTimeline timeline;
    ASSERT_TRUE(timeline.Parse(
        "<svg><animate href='#bar' attributeName='width' from='0' to='100' dur='1s'/></svg>"));

    double width = 100.0;
    EXPECT_TRUE(timeline.EvaluateLength("bar", "width", 0.0, &width));
    EXPECT_NEAR(width, 0.0, 0.001);
    EXPECT_TRUE(timeline.EvaluateLength("bar", "width", 0.5, &width));
    EXPECT_NEAR(width, 50.0, 0.001);
    EXPECT_FALSE(timeline.EvaluateLength("bar", "width", 1.0, &width));
    EXPECT_NEAR(width, 50.0, 0.001);
}
TEST(SvgSmil, EditModeStopsSetEffects) {
    svg::SvgSmilTimeline timeline;
    ASSERT_TRUE(timeline.Parse("<set href='#b' attributeName='visibility' to='hidden' begin='a.click'/>"));
    svg::SvgInteraction interaction;
    interaction.SetMode(svg::SvgMode::Edit);
    timeline.OnClick("a", interaction);
    EXPECT_TRUE(interaction.IsVisible("b"));
}
TEST(SvgSmil, MultipleTagFiltersStackWithOr) {
    svg::SvgSmilTimeline timeline;
    ASSERT_TRUE(timeline.Parse(
        "<svg><rect id='story-a' data-state='Ready' data-pilot='1' data-tags='konfiguration;pilot'/><rect id='story-b' data-state='Ready' data-pilot='1' data-tags='ux;pilot'/><rect id='filter-tag-konfiguration'/><rect id='filter-tag-ux'/></svg>"));
    svg::SvgInteraction interaction;
    timeline.OnClick("filter-tag-konfiguration", interaction);
    EXPECT_TRUE(interaction.IsVisible("story-a"));
    EXPECT_FALSE(interaction.IsVisible("story-b"));
    timeline.OnClick("filter-tag-ux", interaction);
    EXPECT_TRUE(interaction.IsVisible("story-a"));
    EXPECT_TRUE(interaction.IsVisible("story-b"));
    timeline.OnClick("filter-tag-konfiguration", interaction);
    EXPECT_FALSE(interaction.IsVisible("story-a"));
    EXPECT_TRUE(interaction.IsVisible("story-b"));
}
TEST(SvgSmil, FiltersSurviveRepaintsThatHandTheSameSource) {
    // The draw pass hands the source over every frame. Without the gate the
    // repeated parse wiped the active set, so only one button could be on.
    const std::string xml =
        "<svg><rect id='story-a' data-state='Ready' data-pilot='1' data-tags='konfiguration;pilot'/>"
        "<rect id='story-b' data-state='Ready' data-pilot='1' data-tags='ux;pilot'/>"
        "<rect id='story-c' data-state='Ready' data-pilot='1' data-tags='andet'/>"
        "<rect id='filter-tag-konfiguration'/><rect id='filter-tag-ux'/></svg>";
    svg::SvgSmilTimeline timeline;
    svg::SvgInteraction interaction;
    svg::SvgSourceGate gate;
    const auto repaint = [&] {
        if (gate.NeedsParse(xml)) timeline.Parse(xml);
    };
    repaint();
    timeline.OnClick("filter-tag-konfiguration", interaction);
    repaint();
    timeline.OnClick("filter-tag-ux", interaction);
    repaint();
    EXPECT_TRUE(interaction.IsVisible("story-a"));
    EXPECT_TRUE(interaction.IsVisible("story-b"));
    EXPECT_FALSE(interaction.IsVisible("story-c"));
    timeline.OnClick("filter-tag-konfiguration", interaction);
    repaint();
    EXPECT_FALSE(interaction.IsVisible("story-a"));
    EXPECT_TRUE(interaction.IsVisible("story-b"));
    // A reset asks for a fresh parse, which clears every filter.
    gate.Invalidate();
    repaint();
    timeline.OnClick("filter-tag-konfiguration", interaction);
    EXPECT_TRUE(interaction.IsVisible("story-a"));
    EXPECT_FALSE(interaction.IsVisible("story-b"));
}

TEST(SvgSmil, SourceGateParsesOnlyOnChange) {
    svg::SvgSourceGate gate;
    EXPECT_TRUE(gate.NeedsParse("<svg/>"));
    EXPECT_FALSE(gate.NeedsParse("<svg/>"));
    EXPECT_TRUE(gate.NeedsParse("<svg><g/></svg>"));
    gate.Invalidate();
    EXPECT_TRUE(gate.NeedsParse("<svg><g/></svg>"));
}

TEST(SvgTree, LinkHrefIsNavigationNotAnExternalResource) {
    svg::SvgTree tree;
    ASSERT_TRUE(tree.Parse("<svg><a href='https://example.com/docs'><rect width='10' height='10'/></a></svg>"));
    EXPECT_EQ(tree.ExternalResources().size(), 0u);
}
TEST(SvgTree, ListsExternalResourceReferences) {
    svg::SvgTree tree;
    ASSERT_TRUE(tree.Parse(
        "<svg><image href='https://example.com/a.png'/><use href='../shape.svg#x'/><style>@import url('https://example.com/a.css');</style><rect fill='url(https://example.com/fill.svg)'/></svg>"));

    const std::vector<std::string> refs = tree.ExternalResources();
    ASSERT_EQ(refs.size(), 4u);
}
TEST(SvgDocTransform, PercentageWidthUsesViewBoxWidth) {
    platform::SvgDoc doc;
    ASSERT_TRUE(doc.Load("<svg width='100%' viewBox='0 0 1000 752'><rect width='100' height='100' fill='red'/></svg>"));
    EXPECT_NEAR(1000.0f, doc.Width(), 0.001f);
    EXPECT_NEAR(752.0f, doc.Height(), 0.001f);
}

TEST(SvgTree, RejectsExternalResourceReferences) {
    svg::SvgTree tree;
    ASSERT_TRUE(tree.Parse(
        "<svg><image href='https://example.com/a.png'/><image href='data:image/png;base64,AA'/><use href='#shape'/></svg>"));

    EXPECT_FALSE(tree.IsEmbeddedResource(tree.FindTag("image", 0)->Attribute("href")));
    EXPECT_TRUE(tree.IsEmbeddedResource("data:image/png;base64,AA"));
    EXPECT_TRUE(tree.IsEmbeddedResource("#shape"));
}

}  // namespace
