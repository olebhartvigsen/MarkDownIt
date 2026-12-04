#include "gtest_lite.h"
#include "svglink.h"

TEST(SvgLinkAction, SafeExternalTargets) {
    svg::SvgLinkAction https = svg::ResolveLinkAction("https://example.com/docs", "_blank");
    EXPECT_EQ("OpenExternal", https.kind);
    EXPECT_EQ("https://example.com/docs", https.url);

    svg::SvgLinkAction mail = svg::ResolveLinkAction("mailto:a@b.dk", "_self");
    EXPECT_EQ("OpenExternal", mail.kind);
    EXPECT_EQ("mailto:a@b.dk", mail.url);
}

TEST(SvgLinkAction, UnsafeAndUnsupportedTargetsDenied) {
    EXPECT_EQ("Denied", svg::ResolveLinkAction("http://example.com", "_blank").kind);
    EXPECT_EQ("Denied", svg::ResolveLinkAction("javascript:alert(1)", "_blank").kind);
    EXPECT_EQ("Denied", svg::ResolveLinkAction("https://example.com", "_top").kind);
    EXPECT_EQ("Denied", svg::ResolveLinkAction("relative/path", "_blank").kind);
}

TEST(SvgLinkAction, SameDocumentFragmentIgnoresTarget) {
    svg::SvgLinkAction fragment = svg::ResolveLinkAction("#region-a", "_top");
    EXPECT_EQ("ShowFragment", fragment.kind);
    EXPECT_EQ("region-a", fragment.fragment);
}
