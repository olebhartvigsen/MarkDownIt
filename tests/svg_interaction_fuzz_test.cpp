#include "gtest_lite.h"
#include "svgtree.h"
#include "svgsmil.h"

#include <cstdint>
#include <string>

namespace {
std::uint32_t Next(std::uint32_t* state) {
    *state = *state * 1664525u + 1013904223u;
    return *state;
}
}

TEST(SvgInteractionFuzz, FixedSeedMutationsStayBounded) {
    const std::string seed = "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"240\" height=\"140\"><rect id=\"r\" width=\"40\" height=\"40\"/></svg>";
    std::uint32_t state = 0x5eed1234u;
    for (int caseNo = 0; caseNo < 2000; ++caseNo) {
        std::string xml = seed;
        const unsigned op = Next(&state) % 3u;
        if (op == 0u && !xml.empty()) xml.erase(xml.begin() + (Next(&state) % xml.size()));
        if (op == 1u) xml.insert(xml.begin() + (Next(&state) % (xml.size() + 1)), char(Next(&state) & 0xff));
        if (op == 2u) xml += "<!--";
        svg::SvgTree tree;
        tree.Parse(xml);
    }
    EXPECT_TRUE(true);
}

TEST(SvgInteractionPerf, AnimationTickOnlyWhenActive) {
    svg::SvgAnimationDriver driver;
    double time = 0.0;
    EXPECT_FALSE(driver.Tick(0.0, &time));
    driver.SetActive(true);
    EXPECT_TRUE(driver.Tick(3.0, &time));
    EXPECT_NEAR(3.0, time, 0.0001);
}
