#pragma once

#include <windows.h>

#include "settingsmodel.h"

class SettingsWindowWin {
public:
    static INT_PTR Show(HWND owner, settingsui::SettingsHost* host,
                        bool darkAppearance);

    static HWND CreateForTesting(HWND owner, settingsui::SettingsHost* host,
                                 bool darkAppearance = false);
    static bool SelectCategoryForTesting(HWND dialog,
                                         settingsui::Category category);
    static HWND ControlForSetting(HWND dialog, settingsui::SettingId setting);
    static size_t ControlCount(HWND dialog);

private:
    SettingsWindowWin() = delete;
};
