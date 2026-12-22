#include "macos/settings_mac.h"

#include "gtest_lite.h"

TEST(SettingsMac, ClearRecentFilesEmptiesTheSavedList) {
    platform::MacSettings settings;
    settings.AddRecentFile("first.md");
    settings.AddRecentFile("second.md");
    ASSERT_TRUE(!settings.recentFiles().empty());

    settings.ClearRecentFiles();

    EXPECT_TRUE(settings.recentFiles().empty());
}
