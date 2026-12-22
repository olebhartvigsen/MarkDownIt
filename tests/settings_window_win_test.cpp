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
    }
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
