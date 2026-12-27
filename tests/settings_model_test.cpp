#include "settingsmodel.h"
#include "theme.h"

#include "gtest_lite.h"

TEST(SettingsModel, CategoriesHaveOneStableOrder) {
    const std::vector<settingsui::Category> categories = settingsui::Categories();
    ASSERT_TRUE(categories.size() == 5);
    EXPECT_TRUE(categories[0] == settingsui::Category::General);
    EXPECT_TRUE(categories[1] == settingsui::Category::Appearance);
    EXPECT_TRUE(categories[2] == settingsui::Category::Documents);
    EXPECT_TRUE(categories[3] == settingsui::Category::Privacy);
    EXPECT_TRUE(categories[4] == settingsui::Category::About);
}

TEST(SettingsModel, ChoicesAndLinksAreSharedData) {
    const auto themes = settingsui::Choices(settingsui::SettingId::Theme);
    ASSERT_TRUE(themes.size() == 3);
    EXPECT_TRUE(std::string(themes[0]) == "System");
    EXPECT_TRUE(std::string(themes[1]) == "Light");
    EXPECT_TRUE(std::string(themes[2]) == "Dark");

    const auto widths = settingsui::Choices(settingsui::SettingId::ContentWidth);
    ASSERT_TRUE(widths.size() == 4);
    EXPECT_TRUE(std::string(widths[0]) == "Standard (800)");
    EXPECT_TRUE(std::string(widths[3]) == "Full width");
    EXPECT_TRUE(std::string(settingsui::Url(
                    settingsui::SettingId::PrivacyPolicy)) ==
                "https://github.com/olebhartvigsen/MarkDownIt/"
                "blob/main/PRIVACY.md");
    EXPECT_TRUE(std::string(settingsui::Url(
                    settingsui::SettingId::ReportIssue)) ==
                "https://github.com/olebhartvigsen/MarkDownIt/issues/new");
    EXPECT_TRUE(std::string(settingsui::Url(settingsui::SettingId::Theme)).empty());
    EXPECT_TRUE(std::string(settingsui::Title(settingsui::Category::About)) ==
                "About");
}

TEST(SettingsModel, ValueAndApplyOwnTheStoredValues) {
    AppSettings settings;
    settings.analyticsEnabled = false;
    settings.documentLineNumbers = true;
    settings.themeMode = 2;
    settings.contentWidthMode = 1;
    settings.zoomFactor = 1.25f;

    EXPECT_TRUE(settingsui::Value(settings, settingsui::SettingId::Analytics) == 0);
    EXPECT_TRUE(settingsui::Value(settings, settingsui::SettingId::LineNumbers) == 1);
    EXPECT_TRUE(settingsui::Value(settings, settingsui::SettingId::Theme) == 2);
    EXPECT_TRUE(settingsui::Value(settings, settingsui::SettingId::Zoom) == 125);

    const unsigned lineEffects = settingsui::Apply(
        settings, settingsui::SettingId::LineNumbers, 0);
    EXPECT_FALSE(settings.documentLineNumbers);
    EXPECT_TRUE(lineEffects == (settingsui::kSave | settingsui::kLineNumbers));

    settingsui::Apply(settings, settingsui::SettingId::Theme, 99);
    EXPECT_TRUE(settings.themeMode == 2);
    settingsui::Apply(settings, settingsui::SettingId::ContentWidth, -2);
    EXPECT_TRUE(settings.contentWidthMode == 0);

    const unsigned zoomEffects = settingsui::Apply(
        settings, settingsui::SettingId::Zoom, 700);
    EXPECT_TRUE(settings.zoomFactor == zoom::kDefaultZoom);
    EXPECT_TRUE(zoomEffects == (settingsui::kSave | settingsui::kZoom));

    const unsigned linkEffects = settingsui::Apply(
        settings, settingsui::SettingId::ReportIssue, 1);
    EXPECT_TRUE(linkEffects == settingsui::kOpenUrl);
    EXPECT_TRUE(settingsui::Apply(settings, settingsui::SettingId::SourceCode, 1) ==
                settingsui::kOpenUrl);
}

TEST(SettingsModel, WindowMetricsAreNamedOnce) {
    EXPECT_TRUE(kSettingsMetrics.windowWidth == 720.0f);
    EXPECT_TRUE(kSettingsMetrics.windowHeight == 480.0f);
    EXPECT_TRUE(kSettingsMetrics.sidebarWidth == 180.0f);
    EXPECT_TRUE(kSettingsMetrics.rowHeight == 44.0f);
}

TEST(SettingsModel, RowsRespectThePortAndCategory) {
    AppSettings settings;
    const auto winGeneral = settingsui::Rows(settingsui::Port::Windows,
                                              settingsui::Category::General);
    ASSERT_TRUE(winGeneral.size() == 6);
    EXPECT_TRUE(winGeneral[0].id == settingsui::SettingId::DefaultReader);
    EXPECT_TRUE(winGeneral[1].id == settingsui::SettingId::DefaultSvgReader);
    EXPECT_TRUE(winGeneral[2].id == settingsui::SettingId::DefaultMermaidReader);
    EXPECT_TRUE(winGeneral[3].id == settingsui::SettingId::DefaultJsonReader);
    EXPECT_TRUE(winGeneral[4].id == settingsui::SettingId::DefaultCsvReader);
    EXPECT_TRUE(winGeneral[5].id == settingsui::SettingId::ClearRecent);
    for (size_t i = 0; i < 5; ++i) {
        EXPECT_TRUE(winGeneral[i].kind == settingsui::Kind::Button);
        EXPECT_TRUE(std::string(winGeneral[i].button) == "Set as Default");
        EXPECT_TRUE(settingsui::Apply(settings, winGeneral[i].id, 1) ==
                    settingsui::kFileAssociation);
    }

    const auto macGeneral = settingsui::Rows(settingsui::Port::Mac,
                                             settingsui::Category::General);
    ASSERT_TRUE(macGeneral.size() == winGeneral.size());
    for (size_t i = 0; i < macGeneral.size(); ++i) {
        EXPECT_TRUE(macGeneral[i].id == winGeneral[i].id);
        EXPECT_TRUE(macGeneral[i].kind == winGeneral[i].kind);
    }

    const auto winAppearance = settingsui::Rows(
        settingsui::Port::Windows, settingsui::Category::Appearance);
    ASSERT_TRUE(winAppearance.size() == 2);
    EXPECT_TRUE(winAppearance[1].id == settingsui::SettingId::ContentWidth);

    const auto macAppearance = settingsui::Rows(
        settingsui::Port::Mac, settingsui::Category::Appearance);
    ASSERT_TRUE(macAppearance.size() == 1);
    EXPECT_TRUE(macAppearance[0].id == settingsui::SettingId::Theme);

    for (const auto port : {settingsui::Port::Windows, settingsui::Port::Mac}) {
        const auto about = settingsui::Rows(port, settingsui::Category::About);
        ASSERT_TRUE(about.size() == 6);
        EXPECT_TRUE(about[0].id == settingsui::SettingId::Version);
        EXPECT_TRUE(about[4].id == settingsui::SettingId::ReportIssue);
        EXPECT_TRUE(about[4].kind == settingsui::Kind::Button);
        EXPECT_TRUE(about[4].button != nullptr);
        EXPECT_TRUE(std::string(about[4].button) == "Open");
        EXPECT_TRUE(about[5].id == settingsui::SettingId::ThirdParty);
        EXPECT_TRUE(about[4].category == settingsui::Category::About);
    }
}
