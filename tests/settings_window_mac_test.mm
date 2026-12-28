#import <AppKit/AppKit.h>

#include "macos/settings_window_mac.h"

#include "gtest_lite.h"

namespace {

class FakeSettingsHost final : public settingsui::SettingsHost {
public:
    AppSettings& Settings() override { return settings; }
    std::string Version() const override { return "9.8.7"; }
    void Perform(unsigned value, settingsui::SettingId setting) override {
        effects = value;
        lastSetting = setting;
    }

    AppSettings settings;
    unsigned effects = 0;
    settingsui::SettingId lastSetting = settingsui::SettingId::Version;
};

}  // namespace

TEST(SettingsWindowMac, EveryModelRowHasANativeControl) {
    FakeSettingsHost host;
    MacSettingsWindow* window =
        [[MacSettingsWindow alloc] initWithHost:&host];
    ASSERT_TRUE(window != nil);
    EXPECT_TRUE([window visibleSidebarRowCountForTesting] ==
                settingsui::Categories().size());

    for (const settingsui::Category category : settingsui::Categories()) {
        [window selectCategoryForTesting:category];
        const auto rows = settingsui::Rows(settingsui::Port::Mac, category);
        EXPECT_TRUE([window controlCountForTesting] == rows.size());
        for (const settingsui::Row& row : rows) {
            NSControl* control = [window controlForSetting:row.id];
            EXPECT_TRUE(control != nil);
            EXPECT_TRUE(NSWidth([control frame]) > 0.0);
            EXPECT_TRUE(NSHeight([control frame]) > 0.0);
            NSView* ancestor = control;
            while (ancestor && ancestor != [[window window] contentView]) {
                EXPECT_TRUE(NSWidth([ancestor frame]) > 0.0);
                EXPECT_TRUE(NSHeight([ancestor frame]) > 0.0);
                ancestor = [ancestor superview];
            }
            EXPECT_TRUE(ancestor == [[window window] contentView]);
        }
        EXPECT_TRUE([window controlsAreRightAlignedForTesting]);
        EXPECT_TRUE([window categoryTitleIsLeftAlignedForTesting]);
        EXPECT_TRUE([window contentStartsAtTopForTesting]);
        EXPECT_TRUE([window controlsDoNotOverlapForTesting]);
        EXPECT_TRUE([window cardHasFullOuterBorderForTesting]);
    }
}

TEST(SettingsWindowMac, DefaultFileButtonsPerformTheirOwnAction) {
    FakeSettingsHost host;
    MacSettingsWindow* window =
        [[MacSettingsWindow alloc] initWithHost:&host];
    [window selectCategoryForTesting:settingsui::Category::General];

    const settingsui::SettingId settings[] = {
        settingsui::SettingId::DefaultReader,
        settingsui::SettingId::DefaultSvgReader,
        settingsui::SettingId::DefaultMermaidReader,
        settingsui::SettingId::DefaultJsonReader,
        settingsui::SettingId::DefaultCsvReader,
    };
    for (settingsui::SettingId setting : settings) {
        NSControl* control = [window controlForSetting:setting];
        ASSERT_TRUE(control != nil);
        [control sendAction:[control action] to:[control target]];
        EXPECT_TRUE(host.effects == settingsui::kFileAssociation);
        EXPECT_TRUE(host.lastSetting == setting);
    }
}

TEST(SettingsWindowMac, ReportIssueButtonOpensTheSharedLink) {
    FakeSettingsHost host;
    MacSettingsWindow* window =
        [[MacSettingsWindow alloc] initWithHost:&host];
    [window selectCategoryForTesting:settingsui::Category::About];
    NSControl* control =
        [window controlForSetting:settingsui::SettingId::ReportIssue];
    ASSERT_TRUE(control != nil);

    [control sendAction:[control action] to:[control target]];

    EXPECT_TRUE(host.effects == settingsui::kOpenUrl);
    EXPECT_TRUE(host.lastSetting == settingsui::SettingId::ReportIssue);
}

TEST(SettingsWindowMac, AnalyticsSwitchWritesTheSharedSetting) {
    FakeSettingsHost host;
    host.settings.analyticsEnabled = true;
    MacSettingsWindow* window =
        [[MacSettingsWindow alloc] initWithHost:&host];
    [window selectCategoryForTesting:settingsui::Category::Privacy];
    NSControl* control =
        [window controlForSetting:settingsui::SettingId::Analytics];
    ASSERT_TRUE(control != nil);

    [(NSSwitch*)control setState:NSControlStateValueOff];
    [control sendAction:[control action] to:[control target]];

    EXPECT_FALSE(host.settings.analyticsEnabled);
    EXPECT_TRUE(host.effects == settingsui::kSave);
    EXPECT_TRUE(host.lastSetting == settingsui::SettingId::Analytics);
}
