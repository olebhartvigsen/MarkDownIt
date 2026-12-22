#include "settings_window_win.h"

#include <dwmapi.h>
#include <uxtheme.h>

#include <algorithm>
#include <string>
#include <vector>

#include "theme.h"

#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "uxtheme.lib")

namespace {

constexpr int kSidebarId = 1000;
constexpr int kFirstControlId = 2000;

struct ControlBinding {
    settingsui::SettingId setting;
    HWND window = nullptr;
    int id = 0;
};

struct InitData {
    settingsui::SettingsHost* host = nullptr;
    bool dark = false;
    bool testing = false;
};

struct DialogState {
    settingsui::SettingsHost* host = nullptr;
    bool dark = false;
    bool testing = false;
    bool highContrast = false;
    settingsui::Category category = settingsui::Category::General;
    HWND sidebar = nullptr;
    HWND title = nullptr;
    HWND card = nullptr;
    HFONT font = nullptr;
    HFONT titleFont = nullptr;
    HBRUSH background = nullptr;
    std::vector<ControlBinding> controls;
};

std::wstring WideFromUtf8(const char* text) {
    if (!text || !*text) return {};
    const int count = MultiByteToWideChar(
        CP_UTF8, 0, text, -1, nullptr, 0);
    if (count <= 0) return {};
    std::wstring out(static_cast<size_t>(count), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text, -1, out.data(), count);
    out.pop_back();
    return out;
}

void PushWord(std::vector<BYTE>& buffer, WORD value) {
    buffer.push_back(static_cast<BYTE>(value));
    buffer.push_back(static_cast<BYTE>(value >> 8));
}

void PushDword(std::vector<BYTE>& buffer, DWORD value) {
    PushWord(buffer, static_cast<WORD>(value));
    PushWord(buffer, static_cast<WORD>(value >> 16));
}

void PushString(std::vector<BYTE>& buffer, const wchar_t* text) {
    while (*text) {
        PushWord(buffer, *text++);
    }
    PushWord(buffer, 0);
}

void Align(std::vector<BYTE>& buffer) {
    while (buffer.size() % 4 != 0) buffer.push_back(0);
}

std::vector<BYTE> BuildTemplate(bool visible) {
    std::vector<BYTE> buffer;
    DWORD style = WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_THICKFRAME |
                  DS_MODALFRAME | DS_SETFONT;
    if (visible) style |= WS_VISIBLE;
    PushDword(buffer, style);
    PushDword(buffer, 0);
    PushWord(buffer, 0);
    PushWord(buffer, 0);
    PushWord(buffer, 0);
    PushWord(buffer, 480);
    PushWord(buffer, 270);
    PushWord(buffer, 0);
    PushWord(buffer, 0);
    PushString(buffer, L"Settings");
    PushWord(buffer, 9);
    PushString(buffer, L"Segoe UI");
    Align(buffer);
    return buffer;
}

DialogState* StateOf(HWND dialog) {
    return reinterpret_cast<DialogState*>(
        GetWindowLongPtrW(dialog, GWLP_USERDATA));
}

int Dpi(HWND window) {
    const UINT value = GetDpiForWindow(window);
    return value ? static_cast<int>(value) : 96;
}

int Scale(HWND window, float points) {
    return MulDiv(static_cast<int>(points), Dpi(window), 96);
}

bool IsHighContrast() {
    HIGHCONTRASTW info = {};
    info.cbSize = sizeof(info);
    return SystemParametersInfoW(SPI_GETHIGHCONTRAST,
                                 sizeof(info), &info, 0) != FALSE &&
           (info.dwFlags & HCF_HIGHCONTRASTON) != 0;
}

HWND CreateChild(HWND dialog, const wchar_t* className,
                 const wchar_t* text, DWORD style, int id,
                 int x, int y, int width, int height,
                 DWORD extendedStyle = 0) {
    DialogState* state = StateOf(dialog);
    HWND child = CreateWindowExW(
        extendedStyle, className, text, WS_CHILD | WS_VISIBLE | style,
        x, y, width, height, dialog, reinterpret_cast<HMENU>(
            static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr), nullptr);
    if (child && state->font) SendMessageW(child, WM_SETFONT,
        reinterpret_cast<WPARAM>(state->font), TRUE);
    if (child && !state->highContrast) {
        SetWindowTheme(child,
            state->dark ? L"DarkMode_Explorer" : L"Explorer", nullptr);
    }
    return child;
}

void ClearContent(HWND dialog) {
    DialogState* state = StateOf(dialog);
    if (!state) return;
    for (const ControlBinding& control : state->controls) {
        if (control.window) DestroyWindow(control.window);
    }
    state->controls.clear();
    if (state->card) DestroyWindow(state->card);
    if (state->title) DestroyWindow(state->title);
    state->card = nullptr;
    state->title = nullptr;
}

void SelectCategory(HWND dialog, settingsui::Category category) {
    DialogState* state = StateOf(dialog);
    if (!state) return;
    state->category = category;
    ClearContent(dialog);

    RECT client = {};
    GetClientRect(dialog, &client);
    const int sidebarWidth = Scale(dialog, kSettingsMetrics.sidebarWidth);
    const int pad = Scale(dialog, kSettingsMetrics.padding);
    const int contentX = sidebarWidth + pad;
    const int contentWidth = client.right - contentX - pad > 1
        ? client.right - contentX - pad : 1;
    const int titleHeight = Scale(dialog, 30.0f);
    const int rowHeight = Scale(dialog, 64.0f);

    state->title = CreateChild(
        dialog, WC_STATICW,
        WideFromUtf8(settingsui::Title(category)).c_str(), SS_LEFT,
        kSidebarId + 1, contentX, pad, contentWidth, titleHeight);
    if (state->title && state->titleFont) {
        SendMessageW(state->title, WM_SETFONT,
                     reinterpret_cast<WPARAM>(state->titleFont), TRUE);
    }

    const std::vector<settingsui::Row> rows =
        settingsui::Rows(settingsui::Port::Windows, category);
    const int cardTop = pad + titleHeight + pad / 2;
    const int cardHeight = std::max(
        rowHeight, static_cast<int>(rows.size()) * rowHeight + pad / 2);
    state->card = CreateChild(dialog, WC_BUTTONW, L"",
        BS_GROUPBOX, kSidebarId + 2,
        contentX, cardTop, contentWidth, cardHeight);

    const int textX = contentX + pad;
    const int controlWidth = Scale(dialog, 150.0f);
    const int controlX = contentX + contentWidth - controlWidth - pad;
    int y = cardTop + pad / 2;
    int nextId = kFirstControlId;
    for (const settingsui::Row& row : rows) {
        const int bindingId = nextId++;
        HWND label = CreateChild(dialog, WC_STATICW,
            WideFromUtf8(row.label).c_str(), SS_LEFT,
            nextId++, textX, y, controlX - textX - pad / 2,
            Scale(dialog, 18.0f));
        if (label) state->controls.push_back({row.id, label, -1});

        if (row.help[0] && row.kind != settingsui::Kind::Info) {
            HWND help = CreateChild(dialog, WC_STATICW,
                WideFromUtf8(row.help).c_str(), SS_LEFT | SS_NOPREFIX,
                nextId++, textX, y + Scale(dialog, 19.0f),
                controlX - textX - pad / 2, Scale(dialog, 34.0f));
            if (help) state->controls.push_back({row.id, help, -1});
        }

        HWND control = nullptr;
        switch (row.kind) {
        case settingsui::Kind::Switch:
            control = CreateChild(dialog, WC_BUTTONW, L"",
                BS_AUTOCHECKBOX | WS_TABSTOP, bindingId,
                controlX, y + Scale(dialog, 3.0f),
                Scale(dialog, 24.0f), Scale(dialog, 24.0f));
            SendMessageW(control, BM_SETCHECK,
                settingsui::Value(state->host->Settings(), row.id)
                    ? BST_CHECKED : BST_UNCHECKED, 0);
            break;
        case settingsui::Kind::Choice: {
            control = CreateChild(dialog, WC_COMBOBOXW, L"",
                CBS_DROPDOWNLIST | CBS_HASSTRINGS | WS_TABSTOP,
                bindingId, controlX, y, controlWidth,
                Scale(dialog, 180.0f), WS_EX_CLIENTEDGE);
            for (const char* choice : settingsui::Choices(row.id)) {
                const std::wstring wide = WideFromUtf8(choice);
                SendMessageW(control, CB_ADDSTRING, 0,
                             reinterpret_cast<LPARAM>(wide.c_str()));
            }
            SendMessageW(control, CB_SETCURSEL,
                settingsui::Value(state->host->Settings(), row.id), 0);
            break;
        }
        case settingsui::Kind::Button:
            control = CreateChild(dialog, WC_BUTTONW,
                WideFromUtf8(row.button).c_str(),
                BS_PUSHBUTTON | WS_TABSTOP, bindingId,
                controlX, y, controlWidth, Scale(dialog, 26.0f));
            break;
        case settingsui::Kind::Info: {
            std::string value = row.id == settingsui::SettingId::Version
                ? "Version " + state->host->Version() : row.help;
            control = CreateChild(dialog, WC_STATICW,
                WideFromUtf8(value.c_str()).c_str(), SS_RIGHT,
                bindingId, controlX, y, controlWidth,
                Scale(dialog, 36.0f));
            break;
        }
        }
        if (control && control != label) {
            state->controls.push_back({row.id, control, bindingId});
        }
        y += rowHeight;
    }
}

void BuildSidebar(HWND dialog) {
    DialogState* state = StateOf(dialog);
    RECT client = {};
    GetClientRect(dialog, &client);
    state->sidebar = CreateChild(dialog, WC_LISTBOXW, L"",
        LBS_NOTIFY | LBS_HASSTRINGS | LBS_NOINTEGRALHEIGHT | WS_VSCROLL |
        WS_TABSTOP, kSidebarId, 0, 0,
        Scale(dialog, kSettingsMetrics.sidebarWidth), client.bottom,
        WS_EX_CLIENTEDGE);
    const auto categories = settingsui::Categories();
    for (settingsui::Category category : categories) {
        const std::wstring text = WideFromUtf8(settingsui::Title(category));
        SendMessageW(state->sidebar, LB_ADDSTRING, 0,
                     reinterpret_cast<LPARAM>(text.c_str()));
    }
    SendMessageW(state->sidebar, LB_SETCURSEL, 0, 0);
}

void LayoutDialog(HWND dialog) {
    DialogState* state = StateOf(dialog);
    if (!state) return;
    RECT client = {};
    GetClientRect(dialog, &client);
    if (state->sidebar) {
        MoveWindow(state->sidebar, 0, 0,
                   Scale(dialog, kSettingsMetrics.sidebarWidth),
                   client.bottom, TRUE);
    }
    SelectCategory(dialog, state->category);
}

void ApplyControl(HWND dialog, HWND control) {
    DialogState* state = StateOf(dialog);
    if (!state) return;
    for (const ControlBinding& binding : state->controls) {
        if (binding.window != control || binding.id < 0) continue;
        int value = 0;
        wchar_t className[64] = {};
        GetClassNameW(control, className,
                      static_cast<int>(sizeof(className) / sizeof(className[0])));
        const LONG style = static_cast<LONG>(
            GetWindowLongPtrW(control, GWL_STYLE));
        if ((style & BS_TYPEMASK) == BS_AUTOCHECKBOX) {
            value = SendMessageW(control, BM_GETCHECK, 0, 0) == BST_CHECKED;
        } else if (CompareStringOrdinal(className, -1, WC_COMBOBOXW, -1,
                                        TRUE) == CSTR_EQUAL) {
            value = static_cast<int>(SendMessageW(
                control, CB_GETCURSEL, 0, 0));
        }
        const unsigned effects = settingsui::Apply(
            state->host->Settings(), binding.setting, value);
        state->host->Perform(effects, binding.setting);
        return;
    }
}

INT_PTR CALLBACK DialogProc(HWND dialog, UINT message, WPARAM wp, LPARAM lp) {
    switch (message) {
    case WM_INITDIALOG: {
        const InitData* init = reinterpret_cast<const InitData*>(lp);
        DialogState* state = new DialogState;
        state->host = init->host;
        state->dark = init->dark;
        state->testing = init->testing;
        state->highContrast = IsHighContrast();
        SetWindowLongPtrW(dialog, GWLP_USERDATA,
                          reinterpret_cast<LONG_PTR>(state));
        state->font = CreateFontW(
            -Scale(dialog, 13.0f), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
            DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
            CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
        state->titleFont = CreateFontW(
            -Scale(dialog, 22.0f), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
            DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
            CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
        state->background = CreateSolidBrush(
            state->dark ? RGB(32, 32, 32) : GetSysColor(COLOR_WINDOW));
        if (!state->highContrast) {
            const BOOL dark = state->dark ? TRUE : FALSE;
            DwmSetWindowAttribute(dialog, 20, &dark, sizeof(dark));
            DwmSetWindowAttribute(dialog, 19, &dark, sizeof(dark));
            SetWindowTheme(dialog,
                state->dark ? L"DarkMode_Explorer" : L"Explorer", nullptr);
        }
        BuildSidebar(dialog);
        SelectCategory(dialog, settingsui::Category::General);
        return TRUE;
    }
    case WM_COMMAND: {
        const int id = LOWORD(wp);
        const HWND control = reinterpret_cast<HWND>(lp);
        const int notification = HIWORD(wp);
        if (id == kSidebarId && notification == LBN_SELCHANGE) {
            const auto selected = static_cast<size_t>(
                SendMessageW(control, LB_GETCURSEL, 0, 0));
            const auto categories = settingsui::Categories();
            if (selected < categories.size()) SelectCategory(dialog, categories[selected]);
            return TRUE;
        }
        if (control && id >= kFirstControlId &&
            (notification == BN_CLICKED || notification == CBN_SELCHANGE)) {
            ApplyControl(dialog, control);
            return TRUE;
        }
        if (id == IDCANCEL) {
            EndDialog(dialog, IDCANCEL);
            return TRUE;
        }
        break;
    }
    case WM_DPICHANGED: {
        const RECT* wanted = reinterpret_cast<const RECT*>(lp);
        SetWindowPos(dialog, nullptr, wanted->left, wanted->top,
                     wanted->right - wanted->left,
                     wanted->bottom - wanted->top,
                     SWP_NOACTIVATE | SWP_NOZORDER);
        LayoutDialog(dialog);
        return TRUE;
    }
    case WM_SIZE:
        LayoutDialog(dialog);
        return TRUE;
    case WM_ERASEBKGND: {
        DialogState* state = StateOf(dialog);
        if (!state || !state->dark || state->highContrast) break;
        RECT client = {};
        GetClientRect(dialog, &client);
        FillRect(reinterpret_cast<HDC>(wp), &client, state->background);
        return TRUE;
    }
    case WM_CTLCOLORDLG:
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORBTN:
    case WM_CTLCOLORLISTBOX: {
        DialogState* state = StateOf(dialog);
        if (!state || !state->dark || state->highContrast) break;
        HDC dc = reinterpret_cast<HDC>(wp);
        SetTextColor(dc, RGB(240, 240, 240));
        SetBkColor(dc, RGB(32, 32, 32));
        return reinterpret_cast<INT_PTR>(state->background);
    }
    case WM_CLOSE:
        EndDialog(dialog, IDCANCEL);
        return TRUE;
    case WM_NCDESTROY: {
        DialogState* state = StateOf(dialog);
        SetWindowLongPtrW(dialog, GWLP_USERDATA, 0);
        if (state) {
            ClearContent(dialog);
            if (state->font) DeleteObject(state->font);
            if (state->titleFont) DeleteObject(state->titleFont);
            if (state->background) DeleteObject(state->background);
            delete state;
        }
        return TRUE;
    }
    default:
        break;
    }
    return FALSE;
}

}  // namespace

INT_PTR SettingsWindowWin::Show(HWND owner, settingsui::SettingsHost* host,
                                bool darkAppearance) {
    InitData init{host, darkAppearance, false};
    std::vector<BYTE> bytes = BuildTemplate(true);
    return DialogBoxIndirectParamW(
        GetModuleHandleW(nullptr),
        reinterpret_cast<DLGTEMPLATE*>(bytes.data()), owner,
        DialogProc, reinterpret_cast<LPARAM>(&init));
}

HWND SettingsWindowWin::CreateForTesting(
        HWND owner, settingsui::SettingsHost* host, bool darkAppearance) {
    InitData init{host, darkAppearance, true};
    std::vector<BYTE> bytes = BuildTemplate(false);
    return CreateDialogIndirectParamW(
        GetModuleHandleW(nullptr),
        reinterpret_cast<DLGTEMPLATE*>(bytes.data()), owner,
        DialogProc, reinterpret_cast<LPARAM>(&init));
}

bool SettingsWindowWin::SelectCategoryForTesting(
        HWND dialog, settingsui::Category category) {
    if (!StateOf(dialog)) return false;
    SelectCategory(dialog, category);
    return true;
}

HWND SettingsWindowWin::ControlForSetting(
        HWND dialog, settingsui::SettingId setting) {
    DialogState* state = StateOf(dialog);
    if (!state) return nullptr;
    for (const ControlBinding& control : state->controls) {
        if (control.setting == setting && control.id >= kFirstControlId) {
            return control.window;
        }
    }
    return nullptr;
}

size_t SettingsWindowWin::ControlCount(HWND dialog) {
    DialogState* state = StateOf(dialog);
    if (!state) return 0;
    size_t count = 0;
    for (const ControlBinding& control : state->controls) {
        if (control.id >= kFirstControlId) ++count;
    }
    return count;
}
