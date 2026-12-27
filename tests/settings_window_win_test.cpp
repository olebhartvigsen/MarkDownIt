#include <windows.h>

#include "settings_window_win.h"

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

TEST(SettingsWindowWin, EveryModelRowHasANativeControl) {
    FakeSettingsHost host;
    HWND dialog = SettingsWindowWin::CreateForTesting(nullptr, &host);
    ASSERT_TRUE(dialog != nullptr);

    for (settingsui::Category category : settingsui::Categories()) {
        EXPECT_TRUE(SettingsWindowWin::SelectCategoryForTesting(dialog, category));
        const auto rows = settingsui::Rows(settingsui::Port::Windows, category);
        EXPECT_TRUE(SettingsWindowWin::ControlCount(dialog) == rows.size());
        for (const settingsui::Row& row : rows) {
            EXPECT_TRUE(SettingsWindowWin::ControlForSetting(dialog, row.id) !=
                        nullptr);
        }
        RECT client = {};
        GetClientRect(dialog, &client);
        for (const settingsui::Row& row : rows) {
            HWND control = SettingsWindowWin::ControlForSetting(dialog, row.id);
            ASSERT_TRUE(control != nullptr);
            RECT rect = {};
            GetWindowRect(control, &rect);
            MapWindowPoints(nullptr, dialog,
                            reinterpret_cast<POINT*>(&rect), 2);
            EXPECT_TRUE(rect.top >= client.top);
            EXPECT_TRUE(rect.bottom <= client.bottom);
        }
    }
    DestroyWindow(dialog);
}

TEST(SettingsWindowWin, DefaultFileButtonsPerformTheirOwnAction) {
    FakeSettingsHost host;
    HWND dialog = SettingsWindowWin::CreateForTesting(nullptr, &host);
    ASSERT_TRUE(dialog != nullptr);
    SettingsWindowWin::SelectCategoryForTesting(
        dialog, settingsui::Category::General);

    const settingsui::SettingId settings[] = {
        settingsui::SettingId::DefaultReader,
        settingsui::SettingId::DefaultSvgReader,
        settingsui::SettingId::DefaultMermaidReader,
        settingsui::SettingId::DefaultJsonReader,
        settingsui::SettingId::DefaultCsvReader,
    };
    for (settingsui::SettingId setting : settings) {
        HWND control = SettingsWindowWin::ControlForSetting(dialog, setting);
        ASSERT_TRUE(control != nullptr);
        SendMessageW(dialog, WM_COMMAND,
                     MAKEWPARAM(GetDlgCtrlID(control), BN_CLICKED),
                     reinterpret_cast<LPARAM>(control));
        EXPECT_TRUE(host.effects == settingsui::kFileAssociation);
        EXPECT_TRUE(host.lastSetting == setting);
    }
    DestroyWindow(dialog);
}

TEST(SettingsWindowWin, ReportIssueButtonOpensTheSharedLink) {
    FakeSettingsHost host;
    HWND dialog = SettingsWindowWin::CreateForTesting(nullptr, &host);
    ASSERT_TRUE(dialog != nullptr);
    SettingsWindowWin::SelectCategoryForTesting(
        dialog, settingsui::Category::About);
    HWND control = SettingsWindowWin::ControlForSetting(
        dialog, settingsui::SettingId::ReportIssue);
    ASSERT_TRUE(control != nullptr);

    SendMessageW(dialog, WM_COMMAND,
                 MAKEWPARAM(GetDlgCtrlID(control), BN_CLICKED),
                 reinterpret_cast<LPARAM>(control));

    EXPECT_TRUE(host.effects == settingsui::kOpenUrl);
    EXPECT_TRUE(host.lastSetting == settingsui::SettingId::ReportIssue);
    DestroyWindow(dialog);
}

TEST(SettingsWindowWin, AnalyticsCheckboxWritesTheSharedSetting) {
    FakeSettingsHost host;
    host.settings.analyticsEnabled = true;
    HWND dialog = SettingsWindowWin::CreateForTesting(nullptr, &host);
    ASSERT_TRUE(dialog != nullptr);
    SettingsWindowWin::SelectCategoryForTesting(
        dialog, settingsui::Category::Privacy);
    HWND control = SettingsWindowWin::ControlForSetting(
        dialog, settingsui::SettingId::Analytics);
    ASSERT_TRUE(control != nullptr);

    SendMessageW(control, BM_SETCHECK, BST_UNCHECKED, 0);
    SendMessageW(dialog, WM_COMMAND,
                 MAKEWPARAM(GetDlgCtrlID(control), BN_CLICKED),
                 reinterpret_cast<LPARAM>(control));

    EXPECT_FALSE(host.settings.analyticsEnabled);
    EXPECT_TRUE(host.effects == settingsui::kSave);
    EXPECT_TRUE(host.lastSetting == settingsui::SettingId::Analytics);
    DestroyWindow(dialog);
}
