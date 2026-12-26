#include "app.h"
#include "analytics.h"
#include "json.h"
#include "imagepath.h"
#include "textenc.h"
#include "windows/render_target_win.h"
#include "windows/telemetry_win.h"
// The seam, for the whole TelemetrySink the factory returns. Safe here:
// renderer.h has already undefined the DrawText macro windows.h installs
// (AGENTS.md, "Build gotcha").
#include "platform/seams.h"
#include "commands.h"
#include "commandstate.h"
#include "formatting.h"
#include "platformservices.h"
#include "resource.h"
#include "ribbon.h"
#include "fileassoc.h"
#include "csvdocument.h"
#include "documentparse.h"
#include "parser.h"
#include "navigation.h"
#include "tableedit.h"
#include "office/markdown_bridge.h"
#include "office/office_session.h"
#include "office/docx_import.h"
#include "office/docx_export.h"
#include "office/pdf_export.h"
#include "print_win.h"
#include "print_winrt.h"
#include "layout/print_pages.h"
#include "print_pdf.h"
#include "settings_window_win.h"

namespace platform {

// Whether the OS is in its dark app appearance.
//
// Windows keeps the answer in the personalization key, not behind a
// documented API: AppsUseLightTheme is 1 for light and 0 for dark. A
// missing value means the user never chose, which Windows treats as
// light, so that is the answer here too. The Windows shell asks this
// once at startup and again on WM_SETTINGCHANGE, which is the live
// adoption path the appearance requirement asks for.
bool SystemPrefersDark() {
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER,
                      L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                      0, KEY_QUERY_VALUE, &key) != ERROR_SUCCESS) {
        return false;
    }
    DWORD value = 1, size = sizeof(value), type = 0;
    const LONG result =
        RegQueryValueExW(key, L"AppsUseLightTheme", nullptr, &type,
                         reinterpret_cast<BYTE*>(&value), &size);
    RegCloseKey(key);
    if (result != ERROR_SUCCESS || type != REG_DWORD) return false;
    return value == 0;
}

bool OpenExternalUrl(const std::string& url) {
    std::string lower;
    lower.reserve(url.size());
    for (const char ch : url) {
        if (static_cast<unsigned char>(ch) < 0x20) return false;
        lower.push_back(ch >= 'A' && ch <= 'Z' ?
                        static_cast<char>(ch - 'A' + 'a') : ch);
    }
    const bool safeScheme = lower.rfind("https://", 0) == 0 ||
                            lower.rfind("http://", 0) == 0 ||
                            lower.rfind("mailto:", 0) == 0;
    if (!safeScheme) return false;
    const std::wstring wide = textenc::Utf8ToWide(url);
    return reinterpret_cast<INT_PTR>(ShellExecuteW(
        nullptr, L"open", wide.c_str(), nullptr, nullptr,
        SW_SHOWNORMAL)) > 32;
}

}  // namespace platform

namespace {

// SetPreferredAppMode, uxtheme ordinal 135. Undocumented, stable since
// 1903, and the only way to make the frames of a Win32 process follow a
// choice the user made inside the app rather than the OS setting.
// 0 default (follow the OS), 1 allow dark, 2 force dark, 3 force light.
using SetPreferredAppModeFn = int(WINAPI*)(int);

// RefreshImmersiveColorPolicyState, ordinal 104. Clearing an earlier
// ForceDark without this leaves some controls dark, which is the known
// asymmetry the reference implementations work around.
using RefreshPolicyFn = void(WINAPI*)();

// True when the user runs a high contrast theme. The palette is fixed,
// so it must not override the system's own colours in that case.
bool HighContrastActive() {
    HIGHCONTRASTW high = {};
    high.cbSize = sizeof(high);
    if (!SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(high), &high, 0)) {
        return false;
    }
    return (high.dwFlags & HCF_HIGHCONTRASTON) != 0;
}

// Pushes the mode into uxtheme. Called before the first window and on
// every later switch.
void ApplyPreferredAppMode(theme::ThemeMode mode) {
    // uxtheme is loaded by the time a window exists (comctl32 and the
    // ribbon both pull it in), so this asks for the handle rather than
    // searching for the file, which avoids depending on a load flag that
    // is not declared by every SDK the project builds against.
    HMODULE ux = GetModuleHandleW(L"uxtheme.dll");
    const bool loaded_here = ux == nullptr;
    if (!ux) ux = LoadLibraryW(L"uxtheme.dll");
    if (!ux) return;
    const auto set_mode = reinterpret_cast<SetPreferredAppModeFn>(
        GetProcAddress(ux, MAKEINTRESOURCEA(135)));
    const auto refresh = reinterpret_cast<RefreshPolicyFn>(
        GetProcAddress(ux, MAKEINTRESOURCEA(104)));
    if (set_mode) {
        switch (mode) {
            case theme::ThemeMode::Dark: set_mode(2); break;
            case theme::ThemeMode::Light: set_mode(3); break;
            default: set_mode(0); break;
        }
    }
    if (refresh) refresh();
    if (loaded_here) FreeLibrary(ux);
}

}  // namespace
#include <commdlg.h>
#include <commctrl.h>
#include <windowsx.h>

#include <windows.h>
#include <dwmapi.h>
#include <uxtheme.h>
#include <imm.h>
#include <shellapi.h>
#include <d2d1.h>
#include <d2d1_3.h>
#include <dwrite.h>
#include <cwchar>
#include <vector>
#include <fstream>
#include <sstream>
#include <string>
#include <memory>
#include <thread>
#include <cstdio>
#include <cmath>
#include <algorithm>
#include <mmsystem.h>
#pragma comment(lib, "winmm.lib")
#include <vector>
#include <utility>
#include <cctype>
#include <cwctype>
#include <cstdint>
#include "crash_trace.h"







// Defined below, near the table commands. The key handler needs it too, so it
// is declared here rather than moving the definition up.
static const Node* FindContainingTable(const Document& doc, uint32_t offset);

const wchar_t* AppWindow::kClassName = L"MarkDownItWindow";
const wchar_t* AppWindow::kContentClassName = L"MarkDownItContent";

// IDs 1..6 serve startup/reparse/scroll/settings; 7 is the main QA timer.
// This timer belongs only to the content window and never touches input.
static constexpr UINT_PTR kZoomHudTimerId = 8;

template <typename T>
inline void SafeRelease(T*& p) {
    if (p) { p->Release(); p = nullptr; }
}

static UINT GetWindowDpi(HWND hwnd) {
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    if (user32) {
        typedef UINT (WINAPI *PFN_GetDpiForWindow)(HWND);
        auto fn = (PFN_GetDpiForWindow)GetProcAddress(user32, "GetDpiForWindow");
        if (fn) return fn(hwnd);
    }
    return 96;
}

// The document controller owns the buffer, the selection, the editor
// and the undo stack; the window aliases them, and its commands run
// through the controller bodies. What a command changed ends here:
// reparse through OnBufferChanged, then paint now, because a ribbon
// click steals focus from the content window and the deferred
// InvalidateRect may not deliver a WM_PAINT until the user clicks
// back into the document (the old wrapper bodies each did this).
AppWindow::AppWindow()
    : controller_(),
      buffer_(controller_.buffer()),
      sel_(controller_.selection()),
      editor_(controller_.editor()),
      undo_stack_(controller_.undo()),
      // The parsed document and the pending typing format live in the
      // controller now (family 3); the names stay as references so the
      // reparse paths and the typing paths keep the same objects.
      doc_(controller_.document()),
      pending_bold_(controller_.pending().bold),
      pending_italic_(controller_.pending().italic),
      pending_bold_set_(controller_.pending().boldSet),
      pending_italic_set_(controller_.pending().italicSet),
      pending_run_active_(controller_.pending().runActive),
      pending_run_suffix_bytes_(controller_.pending().runSuffixBytes) {
    controller_.SetDocumentChangedHandler([this] {
        OnBufferChanged();
        ForceRepaintNow();
    });
    // A pending format toggle with an empty caret changes no text: the
    // shell only refreshes its buttons, through the same handler the
    // selection paths already use.
    controller_.SetSelectionChangedHandler([this] {
        InvalidateFormatButtons();
    });
}

// Process selected text for clipboard copy in view mode.
// Converts soft line breaks (single \n within a paragraph) to spaces,
// preserving:
//   - Paragraph breaks: \n\n (double newline) stays as-is
//   - Forced breaks: two trailing spaces + \n stays as-is
//   - Single \n not part of the above becomes a space
static std::string CleanSelectionForCopy(const std::string& src) {
    std::string out;
    out.reserve(src.size());
    for (size_t i = 0; i < src.size(); ++i) {
        char c = src[i];
        if (c != '\n') {
            out += c;
            continue;
        }
        // Check for paragraph break (\n\n) or start-of-text \n
        bool prevIsNL = (i > 0 && src[i - 1] == '\n');
        bool nextIsNL = (i + 1 < src.size() && src[i + 1] == '\n');
        // Check for forced break: two spaces before \n
        bool forcedBreak = (i >= 2 && src[i - 1] == ' ' && src[i - 2] == ' ');

        if (prevIsNL || nextIsNL || forcedBreak) {
            // Keep paragraph breaks and forced breaks as-is
            out += '\n';
        } else {
            // Soft break within a paragraph: replace with space.
            // Avoid double spaces if the previous char is already a space.
            if (out.empty() || out.back() == ' ' || out.back() == '\n')
                continue; // skip, already separated
            out += ' ';
        }
    }
    return out;
}

static std::wstring ImeUtf8ToWide(const std::string& text) {
    if (text.empty()) return {};
    int needed = MultiByteToWideChar(CP_UTF8, 0, text.data(),
        static_cast<int>(text.size()), nullptr, 0);
    if (needed <= 0) return {};
    std::wstring wide(static_cast<size_t>(needed), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(),
        static_cast<int>(text.size()), wide.data(), needed);
    return wide;
}

// The prompt a typed column filter asks with. The dialog template lives in
// app.rc; this keeps the one field's text and whether the reader accepted it.
namespace {

struct FilterPromptState {
    std::wstring text;
    bool accepted = false;
};

INT_PTR CALLBACK FilterPromptProc(HWND dlg, UINT message, WPARAM wparam,
                                  LPARAM lparam) {
    if (message == WM_INITDIALOG) {
        FilterPromptState* state =
            reinterpret_cast<FilterPromptState*>(lparam);
        SetWindowLongPtrW(dlg, GWLP_USERDATA,
                          reinterpret_cast<LONG_PTR>(state));
        HWND edit = GetDlgItem(dlg, IDC_FILTER_TEXT);
        if (edit && state) {
            SetWindowTextW(edit, state->text.c_str());
            SendMessageW(edit, EM_SETSEL, 0, -1);
            SetFocus(edit);
        }
        return FALSE;  // the focus is set here, not by the dialog manager
    }
    FilterPromptState* state = reinterpret_cast<FilterPromptState*>(
        GetWindowLongPtrW(dlg, GWLP_USERDATA));
    if (message != WM_COMMAND || !state) return FALSE;
    switch (LOWORD(wparam)) {
        case IDOK: {
            HWND edit = GetDlgItem(dlg, IDC_FILTER_TEXT);
            const int length = edit ? GetWindowTextLengthW(edit) : 0;
            if (length > 0 && edit) {
                state->text.assign(static_cast<size_t>(length), L'\0');
                GetWindowTextW(edit, state->text.data(), length + 1);
            } else {
                state->text.clear();
            }
            state->accepted = true;
            EndDialog(dlg, IDOK);
            return TRUE;
        }
        case IDCANCEL:
            EndDialog(dlg, IDCANCEL);
            return TRUE;
        default:
            break;
    }
    return FALSE;
}

}  // namespace

static std::string ImeWideToUtf8(const std::wstring& text) {
    if (text.empty()) return {};
    int needed = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS,
        text.data(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
    if (needed <= 0) {
        needed = WideCharToMultiByte(CP_UTF8, 0, text.data(),
            static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
    }
    if (needed <= 0) return {};
    std::string out(static_cast<size_t>(needed), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(),
        static_cast<int>(text.size()), out.data(), needed, nullptr, nullptr);
    return out;
}

std::string AppWindow::SelectionForClipboard() const {
    const std::string& source = buffer_.Text();
    uint32_t start = std::min(sel_.Start(), static_cast<uint32_t>(source.size()));
    uint32_t end = std::min(start + sel_.Length(), static_cast<uint32_t>(source.size()));
    if (start >= end) return {};

    // Source view shows the raw Markdown, so the clipboard gets it byte
    // for byte. Running the rendered-view filters over it turned soft
    // line breaks into spaces and dropped syntax the user could plainly
    // see on screen, so a copy from source mode no longer matched what
    // was displayed.
    if (source_view_) return source.substr(start, end - start);

    // WYSIWYG selection is exported as visible text. Markdown delimiters,
    // list prefixes and fence markers are not user-visible characters and
    // must not leak into CF_UNICODETEXT or the lossless application format.
    std::string visible;
    for (uint32_t at = start; at < end;) {
        uint32_t next = NextGraphemeBoundary(source, at);
        if (next <= at) break;
        bool rendered = layout_cache_.OffsetIsRendered(at);
        bool lineBreak = source[at] == '\n' || source[at] == '\r';
        if (rendered || lineBreak)
            visible.append(source, at, next - at);
        at = next;
    }
    if (visible.empty() && layout_cache_.Blocks().empty()) {
        // Raw source view and documents whose layout is not ready still
        // need normal clipboard behavior rather than silently copying none.
        visible = source.substr(start, end - start);
    }
    return editing_ ? visible : CleanSelectionForCopy(visible);
}

AppWindow::~AppWindow() {
    SafeRelease(d2d_ctx5_);
    SafeRelease(rt_);
    SafeRelease(d2d_factory_);
    SafeRelease(dw_factory_);
    renderer_.Release();
}

static void EnableDpiAwareness() {
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    if (user32) {
        typedef BOOL (WINAPI *PFN_SetProcessDpiAwarenessContext)(HANDLE);
        auto fn = (PFN_SetProcessDpiAwarenessContext)
            GetProcAddress(user32, "SetProcessDpiAwarenessContext");
        if (fn) {
            if (fn((HANDLE)(LONG_PTR)-4)) return;
            if (fn((HANDLE)(LONG_PTR)-3)) return;
            if (fn((HANDLE)(LONG_PTR)-2)) return;
        }
    }
    SetProcessDPIAware();
}

// Save window placement to registry. Called at shutdown.
static void SaveWinPlacement(HWND hwnd) {
    WINDOWPLACEMENT wp;
    ZeroMemory(&wp, sizeof(wp));
    wp.length = sizeof(wp);
    if (!GetWindowPlacement(hwnd, &wp)) return;

    HKEY hKey = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\MarkDownIt", 0, nullptr, 0,
            KEY_SET_VALUE, nullptr, &hKey, nullptr) != ERROR_SUCCESS)
        return;

    DWORD maximized = IsZoomed(hwnd) ? 1u : 0u;
    RegSetValueExW(hKey, L"WindowPlacement", 0, REG_BINARY,
        reinterpret_cast<BYTE*>(&wp), sizeof(wp));
    RegSetValueExW(hKey, L"WindowMaximized", 0, REG_DWORD,
        reinterpret_cast<BYTE*>(&maximized), sizeof(maximized));

    RegCloseKey(hKey);
}

// Restore window placement from registry if available and on-screen.
// Returns true on successful restore (also calls ShowWindow itself).
static bool RestoreWinPlacement(HWND hwnd) {
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\MarkDownIt", 0,
            KEY_QUERY_VALUE, &hKey) != ERROR_SUCCESS)
        return false;

    DWORD size = sizeof(WINDOWPLACEMENT);
    DWORD type = 0;
    WINDOWPLACEMENT wp;
    ZeroMemory(&wp, sizeof(wp));
    wp.length = sizeof(wp);
    LSTATUS lr = RegQueryValueExW(hKey, L"WindowPlacement", nullptr, &type,
        reinterpret_cast<BYTE*>(&wp), &size);

    DWORD maxVal = 0;
    DWORD maxSz = sizeof(maxVal);
    DWORD maxType = 0;
    RegQueryValueExW(hKey, L"WindowMaximized", nullptr, &maxType,
        reinterpret_cast<BYTE*>(&maxVal), &maxSz);

    RegCloseKey(hKey);

    if (lr != ERROR_SUCCESS || type != REG_BINARY || wp.length != sizeof(WINDOWPLACEMENT))
        return false;

    // Validate that the restored rect is at least partially on-screen.
    // Minimum visible window: 200x100 pixels.
    RECT rc = wp.rcNormalPosition;
    HMONITOR hMon = MonitorFromRect(&rc, MONITOR_DEFAULTTONEAREST);
    if (!hMon) return false;

    MONITORINFO mi;
    ZeroMemory(&mi, sizeof(mi));
    mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoW(hMon, &mi)) return false;

    RECT work = mi.rcWork;
    int visLeft = (rc.left > work.left) ? rc.left : work.left;
    int visTop = (rc.top > work.top) ? rc.top : work.top;
    int visRight = (rc.right < work.right) ? rc.right : work.right;
    int visBottom = (rc.bottom < work.bottom) ? rc.bottom : work.bottom;
    int visW = visRight - visLeft;
    int visH = visBottom - visTop;
    if (visW < 200 || visH < 100) return false;

    wp.showCmd = SW_SHOWNORMAL;
    wp.flags = 0;
    SetWindowPlacement(hwnd, &wp);
    ShowWindow(hwnd, maxVal ? SW_SHOWMAXIMIZED : SW_SHOWNORMAL);
    return true;
}

// Fil button hidden via COM API (OnCreateUICommand returns E_NOTIMPL for APPLICATIONMENU)

bool AppWindow::Init(HINSTANCE hInst, int nCmdShow, const std::wstring& cmdLine) {
    hinst_ = hInst;
    if (!cmdLine.empty()) {
        pending_file_ = cmdLine;
    }
    EnableDpiAwareness();

    // Register the main window class.
    WNDCLASSW wc = {};
    wc.lpfnWndProc   = WndProcThunk;
    wc.hInstance     = hInst;
    wc.lpszClassName = kClassName;
    wc.hCursor       = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;
    wc.style         = CS_HREDRAW | CS_VREDRAW;
    wc.hIcon         = LoadIconW(hInst, MAKEINTRESOURCEW(IDI_APPICON));
    if (!RegisterClassW(&wc)) {
        MessageBoxW(nullptr, L"RegisterClass failed", L"MarkDownIt", MB_ICONERROR);
        return false;
    }

    // Register the content child window class.
    WNDCLASSW wc2 = {};
    wc2.lpfnWndProc   = ContentWndProcThunk;
    wc2.hInstance     = hInst;
    wc2.lpszClassName = kContentClassName;
    wc2.hCursor       = LoadCursor(nullptr, IDC_ARROW);
    wc2.hbrBackground = nullptr;
    wc2.style         = CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS;
    if (!RegisterClassW(&wc2)) {
        MessageBoxW(nullptr, L"RegisterClass (content) failed", L"MarkDownIt", MB_ICONERROR);
        return false;
    }

    int sw = GetSystemMetrics(SM_CXSCREEN);
    int sh = GetSystemMetrics(SM_CYSCREEN);
    int w = 900, h = 640;
    int x = (sw - w) / 2, y = (sh - h) / 2;

    // WS_CLIPCHILDREN is a window style, never a class style (a class
    // style register attempt rejects it). On the window it keeps the
    // chrome fill out of the ribbon's and the content's areas.
    hwnd_ = CreateWindowExW(
        WS_EX_ACCEPTFILES, kClassName, L"MarkDownIt",
        WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
        x, y, w, h,
        nullptr, nullptr, hInst, this);

    if (!hwnd_) {
        MessageBoxW(nullptr, L"CreateWindow failed", L"MarkDownIt", MB_ICONERROR);
        return false;
    }

    // Restore saved window placement, or use default if not available.
    if (!RestoreWinPlacement(hwnd_)) {
        ShowWindow(hwnd_, nCmdShow);
    }
    UpdateWindow(hwnd_);

    // Initialize the Ribbon Framework after the window is visible.
    InitRibbon(hwnd_, this);

    // The native chrome takes the appearance the window resolved in
    // OnCreate, and this is the second half of that: the ribbon only
    // exists once LoadUI has run above, so the property that darkens it
    // can be written no earlier than here. OnCreate already took the
    // frame, the scrollbars and the background brush before the first
    // ShowWindow, so nothing flashes light. Before this call, only a
    // toggle by hand reached ApplyNativeTheme, which is why a launch
    // that started dark (System on a dark desktop, or a pinned Dark)
    // drew a dark page inside a light frame and a light ribbon.
    ApplyNativeTheme();

    // Force a content resize + repaint. The ribbon may not fire
    // OnViewChanged immediately, so we ensure the content window
    // is positioned correctly right after initialization.
    ResizeContentWindow();
    Repaint();

    // Set a one-shot timer to re-layout and repaint after the ribbon
    // has had time to report its height. The ribbon's OnViewChanged
    // callback may fire asynchronously, so this is a safety net.
    SetTimer(hwnd_, 1, 300, nullptr);

    // The capture pipeline drives a state walk through the environment;
    // an ordinary launch never enters it.
    {
        char qaStates[1024] = {};
        if (GetEnvironmentVariableA("MARKDOWNIT_QA_STATES", qaStates,
                                    sizeof(qaStates)) > 0) {
            StartQAWalk(qaStates);
        }
    }

    // Register .md/.markdown file association based on the saved setting.
    // (settings_ was already loaded in OnCreate, before LoadSampleDoc.)
    {
        if (settings_.fileAssoc) {
            wchar_t exePath[MAX_PATH] = {};
            GetModuleFileNameW(hInst, exePath, MAX_PATH);
            RegisterFileAssociation(exePath, FileAssociationKind::Markdown);
        }
        // Apply content width setting to the renderer.
        renderer_.SetContentWidthMode(settings_.contentWidthMode);
        // The window opens reading: push the mode so the very first
        // paint draws the blank line next to a list as a strip. The
        // renderer's own default keeps the editing heights for the
        // export paths, so the app states its mode here, the way the
        // mac app does before its first document.
        renderer_.SetEditing(editing_);

        // The renderer uses the saved width from the first frame.
    }

    return true;
}

int AppWindow::Run() {
    MSG msg;
    while (GetMessage(&msg, nullptr, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }
    return (int)msg.wParam;
}

void AppWindow::EnsureRenderer() {
    if (renderer_inited_ || !dw_factory_) return;
    renderer_inited_ = renderer_.Init();
    renderer_.SetLayoutCache(&layout_cache_);
    renderer_.SetD2DDeviceContext5(d2d_ctx5_);
    layout_cache_.SetSourceText(&buffer_.Text());
    renderer_.SetSourceText(&buffer_.Text());
    renderer_.SetDocumentLineNumbers(settings_.documentLineNumbers);
}

void AppWindow::InitEditor() {
    editor_ = EditController(&buffer_, &sel_);
    editor_.SetUndoStack(&undo_stack_);
    // Ctrl+Delete removes whole words on the boundaries the reader sees,
    // through the same frame seam Ctrl+Arrow steps with.
    editor_.SetWordStep([this](uint32_t offset, bool left) {
        return renderer_.StepWord(offset, left);
    });
}

void AppWindow::OnKeyDown(HWND hwnd, WPARAM vk, LPARAM lp) {
    if (!has_focus_) return;

    // A navigation action ends pending typing-format state. The state only
    // applies while the caret remains at the insertion point.
    if (vk == VK_LEFT || vk == VK_RIGHT || vk == VK_UP || vk == VK_DOWN ||
        vk == VK_HOME || vk == VK_END || vk == VK_PRIOR || vk == VK_NEXT) {
        controller_.ClearPendingFormat();
    }

    bool shift = (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0;
    bool ctrl = (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0;

    // No shortcut is spelled out here any more: the eight that used to
    // live above the switch (zoom in, zoom out, Actual Size, New, Find,
    // Replace, Edit Mode, Outline) are rows of the command table now
    // (menu review F19), so the key, the modifiers and the action are
    // one fact and a drift between the ribbon and the keyboard is not
    // possible. The dispatch below asks the table for the command the
    // key names.
    // Interactive SVG: keyboard focus and activation stay in the shared
    // model. Tab and Shift+Tab move in it, Enter activates a link and Space
    // activates a non-link interactive element.
    if (!editing_ && controller_.fileFormat().isSvg) {
        if (vk == VK_TAB) {
            if (shift) renderer_.SvgFocusPrevious();
            else renderer_.SvgFocusNext();
            Repaint();
            return;
        }
        if (vk == VK_RETURN || vk == VK_SPACE) {
            std::string id;
            if (renderer_.SvgActivateFocused(vk == VK_RETURN, &id) && !id.empty()) {
                renderer_.ActivateSvgFragment("#" + id);
                Repaint();
            }
            return;
        }
    }
    // standard pane-navigation key. Works in both modes; when the pane
    // is hidden or was never created the key does nothing.
    if (vk == VK_F6) {
        if (outline_.IsCreated() && outline_.IsVisible()) {
            if (GetFocus() == outline_.Handle()) {
                SetFocus(hwnd_content_);
            } else {
                SetFocus(outline_.Handle());
            }
        }
        return;
    }
    // Marker shortcut, available in every mode like the clipboard
    // aliases: annotating a document is not editing it (marker guide 17).
    //   Ctrl+Shift+H -> mark the selection, or unmark when it is marked
    if (ctrl && shift && vk == 0x48) {  // H
        ToggleMarkSelection();
        return;
    }

    // Standard Windows clipboard aliases. Keep these before the main
    // switch so they work in the same modes as Ctrl+C/X/V.
    if (vk == VK_INSERT && ctrl && !shift) {
        if (!sel_.Empty()) {
            uint32_t s = sel_.Start();
            uint32_t len = sel_.Length();
            std::string sel_text = SelectionForClipboard();
            ClipboardCopy(hwnd_content_, sel_text);
        }
        return;
    }
    if (vk == VK_INSERT && shift && !ctrl) {
        // Paste is editing: a read-only document stays untouched (no-op),
        // and no shortcut may itself switch the mode.
        if (!editing_) return;
        std::string rawText;
        std::string text = ClipboardPasteRaw(hwnd_content_, &rawText);
        // A CSV paste is records, not markdown text: the shared planner
        // quotes each field and writes one record per line.
        if (controller_.InTableDocument()) {
            if (!rawText.empty() && controller_.PasteCsvText(rawText)) {
                pending_run_active_ = false;
                OnBufferChanged();
            }
            return;
        }
        // Same in-cell paste rule as Ctrl+V: strip row syntax. The
        // selection's anchor side decides, matching CaretInTable().
        if (!text.empty() && CaretInTable())
            text = SanitizePasteForTableCell(text);
        if (!text.empty() && !CaretInTable()) {
            // Excel rows become a table (§40) in one paste.
            std::string table;
            uint32_t cellCaret = 0;
            if (TabSeparatedToMarkdownTable(rawText, &table, &cellCaret)) {
                InsertPastedTableAtCaret(table, cellCaret);
                return;
            }
        }
        if (!text.empty()) {
            pending_run_active_ = false;
            pending_run_suffix_bytes_ = 0;
            editor_.InsertText(text);
            OnBufferChanged();
        }
        return;
    }
    if (vk == VK_DELETE && shift && !ctrl) {
        if (!sel_.Empty()) {
            // Cut is editing: a read-only document stays untouched, and no
            // shortcut may itself switch the mode.
            if (!editing_) return;
            std::string sel_text = SelectionForClipboard();
            if (ClipboardCut(hwnd_content_, sel_text)) {
                // A CSV cell selection is one splice inside one field.
                if (controller_.InTableDocument())
                    controller_.DeleteCsvSelection();
                else
                    editor_.DeleteSelection();
                OnBufferChanged();
            }
        }
        return;
    }

    // Any direct keyboard action can move or replace the caret. The find
    // bar asks for the caret offset every time it navigates, so a moved
    // caret needs no bookkeeping here.

    // Whether the key a command row names may act now. The shared state
    // answers it, except for Replace: its key opens the find bar in read
    // mode with the replace half down, which is what Ctrl+H has always
    // done, and the bar chooses what the writing half may do there (find
    // guide 4). The bar itself stays up in both modes.
    auto keyCanAct = [this](const commands::CommandSpec* spec) {
        if (!spec) return false;
        if (commands::Enabled(spec->id, CommandContext())) return true;
        return spec->id == commands::CommandId::Replace &&
               commands::Enabled(commands::CommandId::Find, CommandContext());
    };

    // In view mode, suppress editing keys but allow navigation, selection
    // and copy (Ctrl+A/C). Cut and paste are editing too, so they stay
    // no-ops here rather than switching modes; plain typing stays blocked
    // in OnChar.
    if (!editing_) {
        bool isNavigation = (vk == VK_LEFT || vk == VK_RIGHT ||
            vk == VK_UP || vk == VK_DOWN ||
            vk == VK_HOME || vk == VK_END ||
            vk == VK_PRIOR || vk == VK_NEXT);
        bool isCopy = (ctrl && vk == 0x43); // Ctrl+C
        bool isCut = (ctrl && !shift && vk == 0x58); // Ctrl+X
        bool isPaste = (ctrl && !shift && vk == 0x56); // Ctrl+V
        bool isSelectAll = (ctrl && vk == 0x41); // Ctrl+A
        // A command the shared state says can act keeps its key here too:
        // Ctrl+P must print the page being read, and the table that names the
        // key is the same table that answers when the command can run. An
        // editing command still waits, because its requirements ask for the
        // mode this gate is standing in for.
        bool isCommandKey = false;
        if (const commands::CommandSpec* spec = commands::MatchWinAccelerator(
                static_cast<uint32_t>(vk), ctrl, shift)) {
            isCommandKey = keyCanAct(spec);
        }
        // Shift extends navigation (selection) but nothing else: Shift with
        // any non-navigation key (Backspace, Tab, letter combos) would
        // otherwise fall through to the edit handlers below and mutate the
        // buffer while in view mode.
        if (!isNavigation && !isCopy && !isCut && !isPaste &&
            !isSelectAll && !isCommandKey)
            return;
    }

    if (vk != 0x41) last_selectall_tier_ = 0;  // any other key ends the Ctrl+A escalation run

    // Command accelerators. The command table answers for the case
    // ladder that used to sit inside the switch below: each row names
    // its key and the modifiers it requires (commands.h), and a key
    // pressed with modifiers no row names still answers nothing
    // here. The switch keeps the keys that are not commands
    // (navigation, Tab, Backspace, Delete, Return) and hands the rest
    // to DefWindowProcW.
    if (const commands::CommandSpec* spec = commands::MatchWinAccelerator(
            static_cast<uint32_t>(vk), ctrl, shift)) {
        // A command that cannot act takes no key press either: the
        // keyboard asks the same question the ribbon does, so a fence
        // keeps its source and a read-only page cannot be written to
        // through a shortcut the menu would have greyed. The key is
        // swallowed here, the way a handled command key is.
        if (!keyCanAct(spec)) return;
        switch (spec->id) {
            case commands::CommandId::Reload:
                // OnReload (not Reload): prompts before discarding unsaved edits.
                OnReload();
                break;
            case commands::CommandId::Heading1:
            case commands::CommandId::Heading2:
            case commands::CommandId::Heading3:
            case commands::CommandId::Heading4:
            case commands::CommandId::Heading5:
            case commands::CommandId::Heading6: {
                int level = 0;
                if (commands::HeadingLevel(spec->id, &level)) SetHeading(level);
                break;
            }
            case commands::CommandId::Numbering:
                ToggleNumbering();
                break;
            case commands::CommandId::Bullets:
                ToggleBullets();
                break;
            case commands::CommandId::Quote:
                ToggleQuote();
                break;
            case commands::CommandId::Bold:
                ToggleBold();
                break;
            case commands::CommandId::SelectAll:
                SelectAll();
                break;
            case commands::CommandId::Italic:
                ToggleItalic();
                break;
            case commands::CommandId::Link:
                InsertLinkCmd();
                break;
            case commands::CommandId::Strike:
                // The keyboard path and the ribbon resolve to the one
                // controller body now (family 3).
                ToggleStrike();
                break;
            case commands::CommandId::Cut:
                // An empty selection is a no-op and must not switch modes.
                // Cut is editing: read-only documents stay untouched, and
                // no shortcut may itself switch the mode.
                if (!sel_.Empty() && editing_) {
                    std::string sel_text = SelectionForClipboard();
                    if (ClipboardCut(hwnd_content_, sel_text)) {
                        // A CSV cell selection is one splice inside one field.
                        if (controller_.InTableDocument())
                            controller_.DeleteCsvSelection();
                        else
                            editor_.DeleteSelection();
                        OnBufferChanged();
                    }
                }
                break;
            case commands::CommandId::Code:
                ToggleCode();
                break;
            case commands::CommandId::SaveAs:
                SaveAs();
                break;
            case commands::CommandId::Print:
                Print();
                break;
            case commands::CommandId::Save:
                Save();
                break;
            case commands::CommandId::Copy:
                // SelectionForClipboard already applies the view-mode cleanup
                // (soft line breaks become spaces, paragraph and forced breaks
                // survive), so the text is used exactly as returned.
                if (!sel_.Empty()) {
                    ClipboardCopy(hwnd_content_, SelectionForClipboard());
                }
                break;
            case commands::CommandId::CopyFormatted: {
                if (sel_.Empty()) break;
                const std::string& source = buffer_.Text();
                const uint32_t start = std::min<uint32_t>(
                    sel_.Start(), static_cast<uint32_t>(source.size()));
                const uint32_t end = std::min<uint32_t>(
                    start + sel_.Length(), static_cast<uint32_t>(source.size()));
                ClipboardCopyFormatted(hwnd_content_, SelectionForClipboard(),
                                       source.substr(start, end - start),
                                       MarkdownSelectionToHtml(doc_, start, end));
                break;
            }
            case commands::CommandId::Paste: {
                // Paste is editing: read-only documents stay untouched and
                // no shortcut switches the mode by itself.
                if (!editing_) break;
                std::string rawText;
                std::string text = ClipboardPasteRaw(hwnd_content_, &rawText);
        // A CSV paste is records, not markdown text: the shared planner
        // quotes each field and writes one record per line.
        if (controller_.InTableDocument()) {
            if (!rawText.empty() && controller_.PasteCsvText(rawText)) {
                pending_run_active_ = false;
                OnBufferChanged();
            }
            break;
        }
                if (!text.empty()) {
                    // Tables are single-line Markdown syntax: a paste
                    // inside a cell must never introduce pipes or row
                    // breaks (nested tables are not expressible here).
                    // The selection's anchor side decides, like Tab.
                    if (CaretInTable())
                        text = SanitizePasteForTableCell(text);
                    if (!CaretInTable()) {
                        // Excel rows become a table (§40) in one paste.
                        std::string table;
                        uint32_t cellCaret = 0;
                        if (TabSeparatedToMarkdownTable(rawText, &table, &cellCaret)) {
                            InsertPastedTableAtCaret(table, cellCaret);
                            break;
                        }
                    }
                    if (!text.empty()) {
                        controller_.ClearPendingFormat();
                        editor_.InsertText(text);
                        OnBufferChanged();
                    }
                }
                break;
            }
            case commands::CommandId::PasteMarkdown: {
                if (!editing_) break;
                std::string text = ClipboardPasteMarkdown(hwnd_content_);
                if (text.empty()) break;
                if (CaretInTable()) text = SanitizePasteForTableCell(text);
                text = FilterClipboardControlChars(text, true);
                if (text.empty()) break;
                pending_run_active_ = false;
                controller_.ClearPendingFormat();
                editor_.InsertText(text);
                OnBufferChanged();
                break;
            }
            case commands::CommandId::New:
                NewDocument();
                break;
            case commands::CommandId::Find:
                ShowFindReplace(false);
                break;
            case commands::CommandId::Replace:
                // Read mode lands here too: the bar opens with its
                // replace half down, the state it has always opened in.
                ShowFindReplace(true);
                break;
            case commands::CommandId::EditToggle:
                SetEdit(!editing_);
                break;
            case commands::CommandId::Outline:
                ToggleOutline();
                break;
            case commands::CommandId::Settings:
                ShowSettings();
                break;
            case commands::CommandId::ZoomIn:
                ZoomIn();
                break;
            case commands::CommandId::ZoomOut:
                ZoomOut();
                break;
            case commands::CommandId::ZoomReset:
                ResetZoom();
                break;
            case commands::CommandId::Undo:
                controller_.ClearPendingFormat();
                ApplyUndo(false);
                break;
            case commands::CommandId::Redo:
                controller_.ClearPendingFormat();
                ApplyUndo(true);
                break;
            default:
                break;
        }
        return;
    }

    switch (vk) {
        case VK_LEFT: {
            const uint32_t stepped =
                ctrl ? renderer_.StepWord(sel_.active.offset, /*left=*/true)
                     : MoveLeft(buffer_, sel_.active.offset, &layout_cache_);
            uint32_t newOffset =
                HorizontalTarget(sel_, /*left=*/true, shift, stepped);
            // Cell boundary rule (plan 12): the caret may not leave its
            // cell with Left/Right; Tab owns structural cell movement.
            TableCellRef fromCell;
            if (TableCellAtOffset(doc_, buffer_.Text(), sel_.active.offset, &fromCell) &&
                !fromCell.separatorRow && !ctrl) {
                if (newOffset < fromCell.srcOffset)
                    newOffset = fromCell.srcOffset;
                else if (newOffset > fromCell.srcEnd)
                    newOffset = fromCell.srcEnd;
            }
            desiredX_ = -1.0f;
            if (!shift) editor_.BreakUndoCoalesce();
            if (shift) sel_.active = {newOffset};
            else sel_.Collapse({newOffset});
            UpdateCaretPosition();
            Repaint();
            break;
        }
        case VK_RIGHT: {
            const uint32_t stepped =
                ctrl ? renderer_.StepWord(sel_.active.offset, /*left=*/false)
                     : MoveRight(buffer_, sel_.active.offset, &layout_cache_);
            uint32_t newOffset =
                HorizontalTarget(sel_, /*left=*/false, shift, stepped);
            // Cell boundary rule (plan 12): the caret may not leave its
            // cell with Left/Right; Tab owns structural cell movement.
            TableCellRef fromCell;
            if (TableCellAtOffset(doc_, buffer_.Text(), sel_.active.offset, &fromCell) &&
                !fromCell.separatorRow && !ctrl) {
                if (newOffset > fromCell.srcEnd)
                    newOffset = fromCell.srcEnd;
                else if (newOffset < fromCell.srcOffset)
                    newOffset = fromCell.srcOffset;
            }
            desiredX_ = -1.0f;
            if (!shift) editor_.BreakUndoCoalesce();
            if (shift) sel_.active = {newOffset};
            else sel_.Collapse({newOffset});
            UpdateCaretPosition();
            Repaint();
            break;
        }
        case VK_UP: {
            if (!editing_) {
                // View mode: scroll up by one line height.
                float lineHeight = 20.0f;
                if (rt_) {
                    D2D1_SIZE_F sz = rt_->GetSize();
                    lineHeight = sz.height / 40.0f;
                    if (lineHeight < 16.0f) lineHeight = 16.0f;
                }
                StartSpring(scrollY_ - lineHeight);
                break;
            }
            if (ctrl) {
                // The edge key the mac has always had on Command: the
                // first drawn line of the document, whatever view is up.
                const uint32_t edge = DocumentEdgeTarget(
                    layout_cache_, sel_.active.offset, /*start=*/true);
                desiredX_ = -1.0f;
                if (!shift) editor_.BreakUndoCoalesce();
                if (shift) sel_.active = {edge};
                else sel_.Collapse({edge});
                UpdateCaretPosition();
                Repaint();
                break;
            }
            float lineHeight = 20.0f;
            if (rt_) {
                D2D1_SIZE_F sz = rt_->GetSize();
                lineHeight = sz.height / 40.0f; // rough estimate
                if (lineHeight < 16.0f) lineHeight = 16.0f;
            }
            uint32_t newOffset = (!shift && !sel_.Empty())
                ? sel_.Start()
                : MoveVertical(layout_cache_, sel_.active.offset,
                               -1, &desiredX_, scrollY_, lineHeight);
            if (shift) sel_.active = {newOffset};
            else sel_.Collapse({newOffset});
            UpdateCaretPosition();
            Repaint();
            break;
        }
        case VK_DOWN: {
            if (!editing_) {
                // View mode: scroll down by one line height.
                float lineHeight = 20.0f;
                if (rt_) {
                    D2D1_SIZE_F sz = rt_->GetSize();
                    lineHeight = sz.height / 40.0f;
                    if (lineHeight < 16.0f) lineHeight = 16.0f;
                }
                StartSpring(scrollY_ + lineHeight);
                break;
            }
            if (ctrl) {
                // The edge key the mac has always had on Command: the
                // last drawn line of the document, whatever view is up.
                const uint32_t edge = DocumentEdgeTarget(
                    layout_cache_, sel_.active.offset, /*start=*/false);
                desiredX_ = -1.0f;
                if (!shift) editor_.BreakUndoCoalesce();
                if (shift) sel_.active = {edge};
                else sel_.Collapse({edge});
                UpdateCaretPosition();
                Repaint();
                break;
            }
            float lineHeight = 20.0f;
            if (rt_) {
                D2D1_SIZE_F sz = rt_->GetSize();
                lineHeight = sz.height / 40.0f;
                if (lineHeight < 16.0f) lineHeight = 16.0f;
            }
            // Inside a table, Down walks rows and keeps the column
            // (plan Task 16b step 5). Outside one, it stays a visual line.
            uint32_t newOffset = 0;
            bool handled = false;
            const Node* tbl = FindContainingTable(doc_, sel_.active.offset);
            if (tbl && sel_.Empty()) {
                const uint32_t tblEnd = tbl->srcOffset + tbl->srcLength;
                handled = TableVerticalMove(buffer_.Text(), tbl->srcOffset,
                                            tblEnd, sel_.active.offset,
                                            1, &newOffset);
            }
            if (!handled) {
                newOffset = (!shift && !sel_.Empty())
                    ? sel_.End()
                    : MoveVertical(layout_cache_, sel_.active.offset,
                                   1, &desiredX_, scrollY_, lineHeight);
            }
            if (shift) sel_.active = {newOffset};
            else sel_.Collapse({newOffset});
            UpdateCaretPosition();
            Repaint();
            break;
        }
        case VK_HOME: {
            uint32_t newOffset;
            if (ctrl) {
                newOffset = 0;
            } else if (!shift && !sel_.Empty()) {
                // Home is a line key: collapse to the start of the
                // selection's first line, not the selection edge.
                newOffset = MoveLineStart(layout_cache_, sel_.Start());
            } else {
                newOffset = MoveLineStart(layout_cache_, sel_.active.offset);
            }
            desiredX_ = -1.0f;
            if (!shift) editor_.BreakUndoCoalesce();
            if (shift) sel_.active = {newOffset};
            else sel_.Collapse({newOffset});
            UpdateCaretPosition();
            Repaint();
            break;
        }
        case VK_END: {
            uint32_t newOffset;
            if (ctrl) {
                newOffset = static_cast<uint32_t>(buffer_.Length());
            } else if (!shift && !sel_.Empty()) {
                // End is a line key: collapse to the end of the
                // selection's last line, not the selection edge.
                newOffset = MoveLineEnd(layout_cache_, sel_.End());
            } else {
                newOffset = MoveLineEnd(layout_cache_, sel_.active.offset);
            }
            desiredX_ = -1.0f;
            if (!shift) editor_.BreakUndoCoalesce();
            if (shift) sel_.active = {newOffset};
            else sel_.Collapse({newOffset});
            UpdateCaretPosition();
            Repaint();
            break;
        }
        case VK_NEXT: {  // Page Down
            float page = rt_ ? rt_->GetSize().height : static_cast<float>(clientH_);
            float lineHeight = 20.0f;
            float caretX = 0.0f;
            float caretY = 0.0f;
            float caretH = lineHeight;
            if (layout_cache_.OffsetToCaretRect(sel_.active.offset,
                                                &caretX, &caretY, &caretH)) {
                lineHeight = std::max(1.0f, caretH);
            }
            float amount = std::max(lineHeight, page - lineHeight);
            float targetScroll = ClampScroll(scrollY_ + amount);
            if (editing_) {
                // The page target is the shared answer the mac page keys
                // already ask: the nearest drawn line to the point one page
                // away, so a page that reaches past the last block lands on
                // its last line instead of moving nothing.
                const uint32_t newOff = PageTarget(
                    layout_cache_, sel_.active.offset, &desiredX_, amount,
                    /*up=*/false);
                if (newOff != sel_.active.offset) {
                    if (shift) sel_.active = {newOff};
                    else sel_.Collapse({newOff});
                }
            }
            StartSpring(targetScroll);
            if (editing_) UpdateCaretPosition();
            Repaint();
            break;
        }
        case VK_PRIOR: {  // Page Up
            float page = rt_ ? rt_->GetSize().height : static_cast<float>(clientH_);
            float lineHeight = 20.0f;
            float caretX = 0.0f;
            float caretY = 0.0f;
            float caretH = lineHeight;
            if (layout_cache_.OffsetToCaretRect(sel_.active.offset,
                                                &caretX, &caretY, &caretH)) {
                lineHeight = std::max(1.0f, caretH);
            }
            float amount = std::max(lineHeight, page - lineHeight);
            float targetScroll = ClampScroll(scrollY_ - amount);
            if (editing_) {
                const uint32_t newOff = PageTarget(
                    layout_cache_, sel_.active.offset, &desiredX_, amount,
                    /*up=*/true);
                if (newOff != sel_.active.offset) {
                    if (shift) sel_.active = {newOff};
                    else sel_.Collapse({newOff});
                }
            }
            StartSpring(targetScroll);
            if (editing_) UpdateCaretPosition();
            Repaint();
            break;
        }
        case VK_TAB: {
            // A .json row has no markdown meaning and no indentation to
            // give: Tab would write spaces into the body and change the
            // file's shape, so it does nothing until the row walk lands.
            if (!source_view_ && controller_.InJsonDocument()) break;
            // Markdown tables keep each cell on one source line. Tab moves
            // between cells instead of inserting indentation or changing the
            // table prefix. Shift+Tab moves in the opposite direction.
            uint32_t tableOffset = 0;
            if (IsOffsetInTable(doc_, sel_.active.offset) ||
                (!sel_.Empty() && IsOffsetInTable(doc_, sel_.Start()))) {
                // Tab with a selection replaces the selection like a
                // normal editor: collapse to the cell boundary target.
                if (MoveTableCell(doc_, sel_.active.offset, shift, &tableOffset)) {
                    sel_.Collapse({tableOffset});
                    editor_.BreakUndoCoalesce();
                    desiredX_ = -1.0f;
                    UpdateCaretPosition();
                    Repaint();
                } else if (!shift && !controller_.InTableDocument()) {
                    // Tab from the last cell appends a blank row with the
                    // active column count and puts the caret in its first
                    // cell. One undo entry removes row and caret change.
                    // The controller owns the body (family 5). A CSV record
                    // is not a markdown row, so the Table document stops at
                    // its last cell until the row commands land.
                    controller_.AppendRowToTable();
                    desiredX_ = -1.0f;
                    UpdateCaretPosition();
                }
                break;
            }
            // In fenced code, Tab is literal four-space indentation. Outside
            // code blocks, retain the Markdown list indentation behavior.
            bool inCodeBlock = false;
            for (const auto& node : doc_.nodes) {
                if ((node.block == BlockKind::CodeBlock ||
                     node.block == BlockKind::MermaidFlowchart ||
                     node.block == BlockKind::MermaidPie ||
                     node.block == BlockKind::MermaidSequence ||
                     node.block == BlockKind::MermaidGantt ||
                     node.block == BlockKind::MermaidState) &&
                    sel_.active.offset >= node.srcOffset &&
                    sel_.active.offset <= node.srcOffset + node.srcLength) {
                    inCodeBlock = true;
                    break;
                }
            }
            if (inCodeBlock && !shift) {
                editor_.InsertText("    ");
            } else if (shift && inCodeBlock) {
                const std::string& source = buffer_.Text();
                const size_t newline = sel_.active.offset == 0
                    ? std::string::npos
                    : source.rfind('\n', sel_.active.offset - 1);
                const uint32_t lineStart = newline == std::string::npos
                    ? 0 : static_cast<uint32_t>(newline + 1);
                uint32_t spaces = 0;
                while (lineStart + spaces < source.size() && spaces < 4 &&
                       source[lineStart + spaces] == ' ') ++spaces;
                if (spaces == 4) {
                    editor_.ReplaceTextRange(lineStart, 4, "", EditType::Other);
                }
                editor_.BreakUndoCoalesce();
            } else {
                IndentLine(&buffer_, &sel_, &undo_stack_);
                editor_.BreakUndoCoalesce();
            }
            OnBufferChanged();
            break;
        }
        case VK_BACK: {
            pending_run_active_ = false;
            pending_run_suffix_bytes_ = 0;
            // The shared route decides the body (decision D6). A CSV cell
            // deletes through its field planner, never a delimiter and never
            // half of a doubled quote, and Ctrl+Backspace is refused with it:
            // a word step would run across the delimiters. The source view
            // deletes the file's own bytes, where a word step is still a
            // byte step. A .json tree is a view and has no delete body.
            const DocumentController::TextRoute route =
                controller_.RouteForTextInput(source_view_);
            if (route == DocumentController::TextRoute::kCell) {
                if (!ctrl) controller_.DeleteTableCellText(false);
                break;
            }
            // The rendered .json tree takes no caret and no delete: its
            // only editable surface is the source view (owner decision,
            // 2026-11-30).
            if (route == DocumentController::TextRoute::kNone) break;
            if (route == DocumentController::TextRoute::kSource) {
                if (ctrl) {
                    editor_.DeleteWordBackward();
                } else {
                    controller_.DeleteSourceText(false);
                }
                break;
            }
            // Structural Backspace must see the current document, including
            // an item whose last character was just deleted during debounce.
            if (!ctrl && reparse_pending_ && editor_.MayRemoveEmptyBullet()) {
                OnReparseTimer();
            }
            const size_t lengthBefore = buffer_.Length();
            if (ctrl) {
                editor_.DeleteWordBackward();
            } else if (IsOffsetInTable(doc_, sel_.active.offset)) {
                // Inside a cell the boundary rule replaces the global
                // one: the cell's left pipe is never consumed.
                editor_.DeleteBackwardInCell(doc_);
            } else {
                editor_.DeleteBackward(&doc_);
            }
            if (buffer_.Length() != lengthBefore) OnBufferChanged();
            break;
        }
        case VK_DELETE: {
            pending_run_active_ = false;
            pending_run_suffix_bytes_ = 0;
            // The forward twin of the Backspace branch above, through the
            // same shared route: the source view deletes the file's bytes.
            const DocumentController::TextRoute route =
                controller_.RouteForTextInput(source_view_);
            if (route == DocumentController::TextRoute::kCell) {
                if (!ctrl) controller_.DeleteTableCellText(true);
                break;
            }
            // The forward twin of the tree refusal above.
            if (route == DocumentController::TextRoute::kNone) break;
            if (route == DocumentController::TextRoute::kSource) {
                if (ctrl) {
                    editor_.DeleteWordForward();
                } else {
                    controller_.DeleteSourceText(true);
                }
                break;
            }
            const size_t lengthBefore = buffer_.Length();
            if (ctrl) {
                editor_.DeleteWordForward();
            } else if (IsOffsetInTable(doc_, sel_.active.offset)) {
                // Inside a cell the closing pipe is never consumed.
                editor_.DeleteForwardInCell(doc_);
            } else {
                editor_.DeleteForward(&doc_);
            }
            if (buffer_.Length() != lengthBefore) OnBufferChanged();
            break;
        }
        case VK_RETURN:
            pending_run_active_ = false;
            pending_run_suffix_bytes_ = 0;
            // The shared body owns the whole answer (decision D7): a CSV
            // record and a JSON body refuse the key, the source view inserts
            // the byte, and markdown gets its paragraph rules.
            if (controller_.InsertReturn(source_view_, shift)) {
                // Force immediate visual update after Enter; don't wait
                // for the debounced reparse timer.
                ForceRepaintNow();
            }
            break;
        default:
            DefWindowProcW(hwnd, WM_KEYDOWN, vk, lp);
            break;
    }
}

// Remove entries from the recent list whose file is gone from disk.
// GetFileAttributesW is the cheap existence probe: it fails for
// missing files, directories and unreadable paths alike, and the
// INVALID_FILE_ATTRIBUTES check covers all three. Missing entries are
// dropped from the in-memory list and the settings are rewritten right
// away, so the registry never re-offers a card whose click can only
// fail.
void AppWindow::PruneMissingRecentFiles() {
    if (settings_.recentFiles.empty()) return;
    const size_t before = settings_.recentFiles.size();
    std::vector<RecentFile> kept;
    kept.reserve(settings_.recentFiles.size());
    for (const RecentFile& entry : settings_.recentFiles) {
        if (entry.path.empty()) continue;  // defensive: no path, no card
        const DWORD attrs = GetFileAttributesW(entry.path.c_str());
        if (attrs == INVALID_FILE_ATTRIBUTES || (attrs & FILE_ATTRIBUTE_DIRECTORY)) {
            continue;  // gone from disk (or never was a file)
        }
        kept.push_back(entry);
    }
    if (kept.size() != before) {
        settings_.recentFiles = std::move(kept);
        SaveSettings(settings_);
    }
}

void AppWindow::LoadSampleDoc() {
    HideZoomHud();
    // Instead of showing a placeholder text, show the welcome screen
    // with recent files cards.
    welcome_mode_ = true;
    // No document behind the screen, so every command that needs one
    // stands down while it is up.
    InvalidateCommandStates();
    // The welcome screen owns the whole content band; the outline has
    // no document to show.
    if (outline_.IsCreated() && outline_.IsVisible())
        ShowWindow(outline_.Handle(), SW_HIDE);
    if (dw_factory_) {
        // A recent list that offers dead paths is worse than an empty
        // one: the card says the file is there, the click says it is
        // not. Remove missing files before display, and keep the
        // registry in step so they do not come back next session.
        PruneMissingRecentFiles();
        welcome_.SetRecentFiles(settings_.recentFiles);
    }
    if (rt_) {
        D2D1_SIZE_F sz = rt_->GetSize();
        welcome_.Layout(sz.width, sz.height);
    }
    // Clear any document content
    doc_ = Document{};
    buffer_.SetText("");
    layout_cache_.Clear();
    renderer_.ClearSvgCache();
    scrollY_ = 0.0f;
    totalH_ = 0.0f;
    UpdateScrollInfo();
    Repaint();
}

void AppWindow::Repaint() {
    // Anything but a scroll lays the document out afresh.
    renderer_.SetLayoutReuse(false);
    if (hwnd_content_) InvalidateRect(hwnd_content_, nullptr, FALSE);
}

// A frame that only moves the view: the layout of the last frame is
// still the right one, so the paint skips the walk of the whole document.
void AppWindow::RepaintScroll() {
    renderer_.SetLayoutReuse(true);
    if (hwnd_content_) InvalidateRect(hwnd_content_, nullptr, FALSE);
}

void AppWindow::ForceRepaintNow() {
    if (!hwnd_content_) return;
    RedrawWindow(hwnd_content_, nullptr, nullptr,
        RDW_INVALIDATE | RDW_UPDATENOW | RDW_ERASE);
    UpdateCaretPosition();
}

void AppWindow::ScheduleReparse() {
    // For small documents (< 100 KB), reparse immediately.
    // For larger ones, debounce with a 150 ms timer.
    if (buffer_.Text().size() < 100 * 1024) {
        if (reparse_timer_) { KillTimer(hwnd_content_, reparse_timer_); reparse_timer_ = 0; }
        reparse_pending_ = false;
        OnReparseTimer();
        return;
    }
    if (reparse_timer_) return; // already scheduled
    reparse_pending_ = true;
    reparse_timer_ = SetTimer(hwnd_content_, 2, 150, nullptr);
}

void AppWindow::ToggleSourceView() {
    // A .json tree is a view, so leaving its source view means leaving edit
    // mode and going back to the read-only tree (owner decision,
    // 2026-11-30). The mode hook is the one that moves this flag, so it is
    // asked first; SetEdit turns the view off on its way.
    if (source_view_ && controller_.EditsInSourceView()) {
        SetEdit(false);
        return;
    }
    SetSourceView(!source_view_);
}

// The one place the source-view flag moves. The toggle, the mode hook and
// a document open all end here, so all three refresh the same things: the
// view's own layout, the scroll, the ribbon toggle and the find scope.
void AppWindow::SetSourceView(bool on) {
    if (source_view_ == on) {
        if (!on && controller_.fileFormat().isSvg && !svg_animation_timer_) {
            svg_animation_started_ = GetTickCount64();
            svg_animation_timer_ = SetTimer(hwnd_content_, 9, 16, nullptr);
        }
        return;
    }
    source_view_ = on;
    if (on) {
        if (svg_animation_timer_) {
            KillTimer(hwnd_content_, svg_animation_timer_);
            svg_animation_timer_ = 0;
        }
        svg_animation_started_ = 0;
    } else if (controller_.fileFormat().isSvg && !svg_animation_timer_) {
        svg_animation_started_ = GetTickCount64();
        svg_animation_timer_ = SetTimer(hwnd_content_, 9, 16, nullptr);
    }
    // Invalidate the ribbon toggle state.
    if (g_pRibbonFramework) {
        g_pRibbonFramework->InvalidateUICommand(IDC_CMD_SOURCE,
            UI_INVALIDATIONS_PROPERTY, &UI_PKEY_BooleanValue);
    }
    scrollY_ = 0.0f;
    StopScrollAnimation();
    layout_cache_.Clear();
    renderer_.ClearSvgCache();
    ForceRepaintNow();
    if (hwnd_content_) SetFocus(hwnd_content_);
    // Find works in both views, but WHICH text counts as rendered differs:
    // in source view every byte is on screen, so the same query can return
    // different matches than in the rendered view. Recompute (guide 4).
    if (find_bar_.IsVisible()) RefreshFindResults(false);
}

void AppWindow::OnReparseTimer() {
    reparse_pending_ = false;
    if (reparse_timer_) { KillTimer(hwnd_content_, reparse_timer_); reparse_timer_ = 0; }
    // A reparse follows every document change; the stored anchors are
    // resolved against the new text so markers follow edited documents
    // (marker guide 15).
    ResolveMarkerAnchors();
    // In source view, we don't need to reparse the markdown; the
    // raw text is displayed directly. Just rebuild the layout cache.
    if (source_view_) {
        layout_cache_.Clear();
    renderer_.ClearSvgCache();
        UpdateScrollInfo();
        ForceRepaintNow();
        return;
    }
    // A markdown edit only changes the blocks it touches, so the parse is
    // applied to the document already on screen instead of rebuilding it. The
    // choice between that and a full parse is shared (ReparseDocument), so the
    // macOS app takes the same path with the same buffer knowledge; the shells
    // do not each own a copy of the policy.
    ReparseDocument(buffer_.Text(), ImeWideToUtf8(file_path_),
                    controller_.tableFilters(), controller_.jsonView(), doc_,
                    buffer_.reparseRange(),
                    controller_.fileFormat().tableDelimiter);
    buffer_.ClearReparseRange();
    layout_cache_.Clear();
    renderer_.ClearSvgCache();
    UpdateScrollInfo();
    // Force synchronous repaint so the layout cache is rebuilt before
    // UpdateCaretPosition runs. Repaint() is async (InvalidateRect) and
    // would leave the cache empty, causing OffsetToCaretRect to fail
    // and the caret to disappear.
    ForceRepaintNow();

    // Find searches displayed text, and a reparse can change what is
    // displayed: a CSV column filter hides rows, and a row that is gone
    // must leave the count. Re-run the open query against the layout
    // that was just rebuilt, the same rule the source-view toggle
    // follows (guide 4).
    if (find_bar_.IsVisible() && find_bar_.state().HasQuery())
        RefreshFindResults(false);

    // Outline refresh rides the reparse: every document change that
    // can alter headings (typing, paste, cut, undo, redo) flows through
    // here, so one hook covers the whole spec event table.
    outline_items_ = CollectHeadings(doc_);
    SyncOutlinePane();
    if (outline_.IsCreated() && outline_.IsVisible())
        outline_.SetItems(outline_items_);
    UpdateOutlineActive();
}

// Show the pane when the setting wants it and the document has headings,
// hide it otherwise. Lays out only when the state actually changes.
void AppWindow::SyncOutlinePane() {
    // The ribbon button follows whether there is anything to outline.
    const bool canOutline = !outline_items_.empty();
    if (canOutline != outline_button_enabled_) {
        outline_button_enabled_ = canOutline;
        if (g_pRibbonFramework)
            g_pRibbonFramework->InvalidateUICommand(IDC_CMD_OUTLINE,
                UI_INVALIDATIONS_PROPERTY, &UI_PKEY_Enabled);
    }
    if (!outline_.IsCreated()) return;
    const bool want = settings_.outlineVisible && !welcome_mode_ &&
                      !outline_items_.empty();
    if (want == outline_.IsVisible()) return;
    if (want) {
        outline_.SetItems(outline_items_);
        ShowWindow(outline_.Handle(), SW_SHOW);
    } else {
        ShowWindow(outline_.Handle(), SW_HIDE);
    }
    ResizeContentWindow();
    UpdateScrollInfo();
}

void AppWindow::OnBufferChanged() {
    MarkDirty();
    InvalidateFormatButtons();
    OnFindDocumentChanged();
    layout_cache_.Clear();
    renderer_.ClearSvgCache();
    ScheduleReparse();
}

// The document changed underneath an open Find bar. Every stored match
// offset is stale now, so the search is recomputed rather than kept, and
// no stale position is ever used for a later replacement (guide 31).
void AppWindow::OnFindDocumentChanged() {
    if (!find_bar_.IsVisible()) return;
    RefreshFindResults(false);
}

void AppWindow::ScrollCaretIntoView(float caretY, float caretH) {
    if (!rt_) return;
    float viewH = rt_->GetSize().height;
    // Margin so the caret never sits glued to the very edge.
    float margin = 8.0f;
    if (caretY - margin < scrollY_) {
        // Caret above the viewport: scroll up.
        scrollY_ = ClampScroll(caretY - margin);
        StopScrollAnimation();
        UpdateScrollInfo();
        Repaint();
    } else if (caretY + caretH + margin > scrollY_ + viewH) {
        // Caret below the viewport: scroll down.
        scrollY_ = ClampScroll(caretY + caretH + margin - viewH);
        StopScrollAnimation();
        UpdateScrollInfo();
        Repaint();
    }
}

void AppWindow::UpdateCaretPosition() {
    if (!has_focus_ || !hwnd_content_) return;
    // Outline active-heading follow (one-way; the pane never pushes
    // back). Runs first so every early return below still syncs it.
    UpdateOutlineActive();
    if (!editing_) {
        // No caret in view mode, but the selection still changed and the
        // marker toggle follows it, so feed the ribbon the new state.
        InvalidateMarkerToggleUI();
        return;
    }
    InvalidateFormatButtons();

    // Hide the caret when text is selected; only show it when the
    // selection is collapsed to a single point (no active selection).
    if (!sel_.Empty()) {
        HidePaintedCaret();
        // Still scroll to follow the moving (active) end of a
        // shift-extended selection; but only when the offset actually
        // changed since the last follow, so wheel scrolling is never
        // fought by caret-follow.
        float sx, sy, sh;
        if (sel_.active.offset != last_scroll_offset_ &&
            layout_cache_.OffsetToCaretRect(sel_.active.offset, &sx, &sy, &sh)) {
            last_scroll_offset_ = sel_.active.offset;
            ScrollCaretIntoView(sy, sh);
        }
        return;
    }

    float x, y, h;
    if (layout_cache_.OffsetToCaretRect(sel_.active.offset, &x, &y, &h)) {
        // Keep the caret inside the viewport after keyboard navigation.
        // Only when the offset changed since the last follow: wheel and
        // trackpad scrolling move scrollY_ under a stationary caret,
        // and re-scrolling here would fight the user's scroll.
        if (sel_.active.offset != last_scroll_offset_) {
            last_scroll_offset_ = sel_.active.offset;
            ScrollCaretIntoView(y, h);
        }
        if (qa_active_) return;
        ShowPaintedCaret(x, y, h);
    } else {
        // OffsetToCaretRect failed (offset not in any block or block has
        // no layout). Hide the caret so it doesn't appear at a stale
        // position from a previous click.
        HidePaintedCaret();
    }
}

std::string AppWindow::FindLinkAtOffset(uint32_t offset) const {
    // The parser records rendered link text plus its trailing caret boundary
    // for hit testing, not the Markdown delimiters around the link.
    for (const auto& n : doc_.nodes) {
        for (const auto& ib : n.children) {
            if (ib.kind != InlineKind::Link) continue;
            const uint32_t end = ib.srcOffset + ib.srcLength;
            if (offset >= ib.srcOffset && offset < end)
                return ib.url;
            if (offset == end && !layout_cache_.OffsetIsRendered(offset))
                return ib.url;
        }
        if (n.block != BlockKind::Table) continue;
        for (const auto& row : n.rows) {
            for (const auto& cell : row.cells) {
                for (const auto& link : cell.links) {
                    const uint32_t end = link.srcOffset + link.srcLength;
                    if (offset >= link.srcOffset && offset < end)
                        return link.url;
                    if (offset == end &&
                        !layout_cache_.OffsetIsRendered(offset))
                        return link.url;
                }
            }
        }
    }
    return {};
}

static void AppendCodePointUtf8(std::string& out, char32_t cp) {
    if (cp <= 0x7F) out.push_back(static_cast<char>(cp));
    else if (cp <= 0x7FF) {
        out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp <= 0xFFFF) {
        out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else {
        out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
}

void AppWindow::OpenLink(const std::string& url) {
    if (url.empty()) return;

    // Internal anchor link: #section or #heading-text
    if (url[0] == '#') {
        const std::string anchor = SlugifyAnchor(url.substr(1));
        for (const auto& n : doc_.nodes) {
            if (n.block != BlockKind::Heading) continue;
            std::string headingText;
            for (const auto& ib : n.children) {
                for (char32_t cp : ib.text) AppendCodePointUtf8(headingText, cp);
            }
            if (SlugifyAnchor(headingText) == anchor) {
                int blkIdx = layout_cache_.BlockForOffset(n.srcOffset);
                if (blkIdx >= 0) {
                    const auto& blocks = layout_cache_.Blocks();
                    StartSpring(blocks[blkIdx].y - 50.0f);
                }
                return;
            }
        }
        return;
    }

    // External link: open in default browser via ShellExecuteW.
    // Only allow http/https/mailto schemes; a crafted document could
    // otherwise invoke arbitrary URI handlers (file:, search-ms:, ...).
    std::string lowerUrl;
    for (char c : url) lowerUrl += (c >= 'A' && c <= 'Z') ? c - 'A' + 'a' : c;
    bool safeScheme =
        lowerUrl.rfind("http://", 0) == 0 ||
        lowerUrl.rfind("https://", 0) == 0 ||
        lowerUrl.rfind("mailto:", 0) == 0;
    if (!safeScheme) return;

    // Convert UTF-8 URL to UTF-16.
    std::wstring wideUrl;
    for (size_t i = 0; i < url.size(); ) {
        unsigned char c = static_cast<unsigned char>(url[i]);
        if (c < 0x80) {
            wideUrl += static_cast<wchar_t>(c);
            i += 1;
        } else if (c < 0xC0) {
            i += 1; // continuation byte, skip
        } else if (c < 0xE0) {
            if (i + 1 < url.size()) {
                wchar_t ch = ((c & 0x1F) << 6) |
                    (static_cast<unsigned char>(url[i+1]) & 0x3F);
                wideUrl += ch;
                i += 2;
            } else { i += 1; }
        } else if (c < 0xF0) {
            if (i + 2 < url.size()) {
                uint32_t cp = ((c & 0x0F) << 12) |
                    ((static_cast<unsigned char>(url[i+1]) & 0x3F) << 6) |
                    (static_cast<unsigned char>(url[i+2]) & 0x3F);
                wideUrl += static_cast<wchar_t>(cp);
                i += 3;
            } else { i += 1; }
        } else {
            if (i + 3 < url.size()) {
                uint32_t cp = ((c & 0x07) << 18) |
                    ((static_cast<unsigned char>(url[i+1]) & 0x3F) << 12) |
                    ((static_cast<unsigned char>(url[i+2]) & 0x3F) << 6) |
                    (static_cast<unsigned char>(url[i+3]) & 0x3F);
                // Surrogate pair
                cp -= 0x10000;
                wideUrl += static_cast<wchar_t>(0xD800 + (cp >> 10));
                wideUrl += static_cast<wchar_t>(0xDC00 + (cp & 0x3FF));
                i += 4;
            } else { i += 1; }
        }
    }
    ShellExecuteW(hwnd_, L"open", wideUrl.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

void AppWindow::OnLButtonDown(HWND hwnd, int x, int y) {
    SetFocus(hwnd);
    // A new press starts a new sequence, whatever the last one did.
    gesture_.OnPress();
    // A click moves or extends the caret. Navigation continues from the new
    // caret position, which is the recommended behaviour for a word
    // processor (guide 30), and the bar reads it live.
    diag::Trace("OnLButtonDown enter");

    // Welcome screen: clicking a card opens that file.
    if (welcome_mode_) {
        D2D1_SIZE_F sz = rt_ ? rt_->GetSize() : D2D1::SizeF(800, 600);
        welcome_.Layout(sz.width, sz.height);
        float scale = 96.0f / static_cast<float>(dpi_);
        const float wx = static_cast<float>(x) * scale;
        const float wy = static_cast<float>(y) * scale;
        // The two actions sit above the cards, so they are asked first.
        if (welcome_.HitsOpenButton(wx, wy)) {
            OpenFileDialog();
            gesture_.Consume();
            return;
        }
        if (welcome_.HitsNewButton(wx, wy)) {
            NewDocument();
            gesture_.Consume();
            return;
        }
        int idx = welcome_.HitTest(wx, wy);
        if (idx >= 0) {
            std::wstring path = textenc::Utf8ToWide(welcome_.GetPath(idx));
            if (!path.empty()) {
                OpenFile(path);
            }
        }
        gesture_.Consume();
        return;
    }

    last_selectall_tier_ = 0;
    // A link inside a diagram opens in the browser. Checked before the
    // caret work, so a press on a shape does not also move the caret.
    {
        const float pressScale = 96.0f / static_cast<float>(dpi_);
        svg::SvgHit hit;
        if (renderer_.SvgHitAt(static_cast<float>(x) * pressScale,
                               static_cast<float>(y) * pressScale, &hit)) {
            renderer_.SvgSetActive(hit.id);
            renderer_.ActivateSvgElement(hit.id);
        } else {
            renderer_.SvgSetActive(std::string());
        }
        std::string href;
        if (renderer_.SvgLinkAt(static_cast<float>(x) * pressScale,
                                static_cast<float>(y) * pressScale + scrollY_,
                                &href)) {
            const svg::SvgLinkAction action = svg::ResolveLinkAction(href, "");
            if (action.kind == "ShowFragment") {
                renderer_.ActivateSvgFragment("#" + action.fragment);
                ForceRepaintNow();
                gesture_.Consume();
                return;
            }
            if (action.kind == "OpenExternal") {
                const std::wstring wide = textenc::Utf8ToWide(action.url);
                ShellExecuteW(nullptr, L"open", wide.c_str(), nullptr, nullptr,
                              SW_SHOWNORMAL);
                gesture_.Consume();
                return;
            }
        }
    }
    SetCapture(hwnd);
    float scale = 96.0f / static_cast<float>(dpi_);
    // The click arrives in client pixels; the layout speaks document
    // points, so both axes take the scroll the frame was drawn with.
    // The x used to skip the horizontal scroll, which put every caret and
    // every filter press a scroll's width off in a wide table.
    float docX = static_cast<float>(x) * scale + scrollX_;
    float docY = static_cast<float>(y) * scale + scrollY_;

    // Ensure the layout cache is populated. The cache may be empty
    // if OnBufferChanged cleared it and WM_PAINT hasn't fired yet.
    if (layout_cache_.Blocks().empty()) {
        ForceRepaintNow();
    }

    bool shiftDown = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
    // A click ends the pending typing format: the canonical caret moves,
    // and the next characters start fresh (word processor guide A to H).
    controller_.ClearPendingFormat();
    word_dragging_ = false;
    paragraph_dragging_ = false;
    selection_dragging_ = false;
    text_drag_candidate_ = false;
    text_dragging_ = false;
    text_drag_start_ = 0;
    text_drag_length_ = 0;
    text_drag_last_x_ = x;
    text_drag_last_y_ = y;
    text_drag_down_x_ = x;
    text_drag_down_y_ = y;
    // The anchor stays where it is; only the active end moves. This
    // works for text clicks, margin clicks, and empty-space clicks.
    // Link-click behavior is suppressed when Shift is held.
    if (shiftDown) {
        // First, try to get a text offset at the click position.
        uint32_t offset = layout_cache_.PointToOffsetAtOrAfterBlock(docX, docY);
        if (offset != UINT32_MAX) {
            // Shift+click on text: extend selection to this offset.
            margin_selecting_ = false;
            sel_.active = {offset};
        } else {
            // Shift+click in the margin: extend selection to the
            // entire visual line at this y position.
            int blkIdx = layout_cache_.FindBlockAtY(docY);
            if (blkIdx >= 0) {
                uint32_t lineStart = 0, lineEnd = 0;
                float lineTopRel = 0.0f;
                bool gotLine = layout_cache_.GetLineRangeAtY(
                    blkIdx, docY, &lineStart, &lineEnd, &lineTopRel);
                if (gotLine) {
                    // Extend the selection to include this line.
                    // If the anchor is before the line, extend active
                    // to lineEnd; if after, extend to lineStart.
                    uint32_t anchorOff = sel_.anchor.offset;
                    if (anchorOff <= lineStart) {
                        sel_.active = {lineEnd};
                    } else {
                        sel_.active = {lineStart};
                    }
                } else {
                    const auto& blocks = layout_cache_.Blocks();
                    const auto& bl = blocks[blkIdx];
                    uint32_t anchorOff = sel_.anchor.offset;
                    if (anchorOff <= bl.srcOffset) {
                        sel_.active = {bl.srcOffset + bl.srcLength};
                    } else {
                        sel_.active = {bl.srcOffset};
                    }
                }
            } else {
                // Shift+click in empty space: snap to nearest end.
                sel_.active = {sel_.active.offset};
            }
        }
        if (editing_) UpdateCaretPosition();
        Repaint();
        return;
    }

    // Triple-click detection: if this click follows a double-click
    // within the system double-click time and at roughly the same
    // y position, treat it as a triple-click that selects the full
    // paragraph/block containing the clicked position.
    DWORD now = GetTickCount();
    DWORD dblClickTime = GetDoubleClickTime();
    if (click_count_ >= 2 &&
        (now - last_click_time_) <= dblClickTime &&
        abs(y - last_click_y_) < 5) {
        click_count_ = 0; // reset
        // Triple-click: select the full block/paragraph. Inside a table
        // cell the paragraph equivalent is the ROW (plan 19): the block
        // is the whole table, which only Ctrl+A tier 3 expands to.
        {
            uint32_t off = layout_cache_.PointToOffsetAtOrAfterBlock(docX, docY);
            if (off != UINT32_MAX) {
                TableCellRef cellRef;
                if (TableCellAtOffset(doc_, buffer_.Text(), off, &cellRef) &&
                    !cellRef.separatorRow && cellRef.rowIndex != SIZE_MAX) {
                    const Node& node = doc_.nodes[cellRef.tableIndex];
                    const TableRow& row = node.rows[cellRef.rowIndex];
                    uint32_t rowStart = UINT32_MAX;
                    uint32_t rowEnd = 0;
                    for (const TableCell& c : row.cells) {
                        rowStart = std::min(rowStart, c.srcOffset);
                        rowEnd = std::max(rowEnd, c.srcEnd);
                    }
                    const uint32_t textLen =
                        static_cast<uint32_t>(buffer_.Text().size());
                    if (rowEnd > rowStart) {
                        sel_.anchor = {rowStart};
                        sel_.active = {std::min(rowEnd, textLen)};
                        margin_selecting_ = false;
                        paragraph_dragging_ = true;
                        selection_dragging_ = false;
                        last_selectall_tier_ = 2;
                        last_selectall_caret_ = std::min(rowEnd, textLen);
                        if (editing_) UpdateCaretPosition();
                        Repaint();
                        return;
                    }
                }
            }
        }
        int blkIdx = layout_cache_.FindBlockAtY(docY);
        if (blkIdx < 0) {
            // Try via the offset.
            uint32_t off = layout_cache_.PointToOffsetAtOrAfterBlock(docX, docY);
            if (off != UINT32_MAX)
                blkIdx = layout_cache_.BlockForOffset(off);
        }
        if (blkIdx >= 0) {
            uint32_t blockStart = 0, blockEnd = 0;
            if (!GetBlockSelectionRange(source_view_ ? nullptr : &doc_, layout_cache_, blkIdx,
                                                     &blockStart, &blockEnd)) {
                return;
            }
            sel_.anchor = {blockStart};
            sel_.active = {blockEnd};
            margin_selecting_ = false;
            paragraph_dragging_ = true;
            selection_dragging_ = false;
            paragraph_anchor_block_ = blkIdx;
            if (editing_) UpdateCaretPosition();
            Repaint();
            return;
        }
    }
    // Track click count for triple-click detection.
    if (click_count_ >= 2 ||
        (now - last_click_time_) > dblClickTime ||
        abs(y - last_click_y_) >= 5) {
        click_count_ = 1;
    } else {
        click_count_++;
    }
    last_click_time_ = now;
    last_click_y_ = y;

    // A .json tree gives every node that holds children a fold mark, and a
    // click on one belongs to the tree: it folds or opens that node and
    // never moves the caret. The document is reparsed from the buffer with
    // the new fold state, so an open Find loses a folded node's matches the
    // same way it loses a filtered row's. The mark is only drawn while the
    // document is the page on screen (commandstate.h, the one rule).
    if (commands::DocumentHitTargetsLive(welcome_mode_, source_view_) &&
        controller_.InJsonDocument()) {
        std::string jsonPath;
        if (renderer_.JsonToggleAt(docX, docY, &jsonPath)) {
            controller_.ToggleJsonNode(jsonPath);
            OnReparseTimer();
            gesture_.Consume();
            return;
        }
    }

    // A table document's header carries a filter button per column, and a
    // click on one belongs to the button: it opens the column's menu and
    // never moves the caret. The button is only drawn while the table is
    // the page on screen, so it asks the same one rule as the fold mark.
    if (commands::DocumentHitTargetsLive(welcome_mode_, source_view_) &&
        controller_.InTableDocument()) {
        size_t filterColumn = 0;
        if (renderer_.TableFilterAt(docX, docY, &filterColumn)) {
            ShowTableFilterMenu(filterColumn);
            gesture_.Consume();
            return;
        }
    }

    // Link click handling: clicking a link opens it in both view and
    // edit mode. In edit mode, if the click is NOT on a link, the
    // caret is placed as usual.
    {
        uint32_t linkOffset = layout_cache_.PointToOffsetAtOrAfterBlock(docX, docY);
        if (linkOffset != UINT32_MAX) {
            std::string url = FindLinkAtOffset(linkOffset);
            if (!url.empty()) {
            if (!editing_ || (GetKeyState(VK_CONTROL) & 0x8000)) {
                OpenLink(url);
                gesture_.Consume();
                return;
            }
            }
        }
    }

    uint32_t offset = layout_cache_.PointToOffsetAtOrAfterBlock(docX, docY);
    diag::TraceFmt("DOWN doc=(%.1f,%.1f) clicks=%d off=%u", docX, docY,
                   click_count_, offset);

    // Table projection (plan 51): identify the cell first, then the
    // caret inside it. Whitespace, cell padding and the gap between the
    // text and the pipes never move the caret to a neighbor cell.
    if (offset == UINT32_MAX) {
        // Missed all text blocks: if the click's y is inside the band of
        // a cached table cell row, project into that row's nearest cell.
        // Pick the cell block whose x-span contains the click; a click
        // in the padding beside a cell stays in that cell (plan 51).
        int rowBlock = layout_cache_.HitTestBlock(docX, docY);
        for (float dy = 1.0f; dy <= 6.0f && rowBlock < 0; dy += 1.0f) {
            rowBlock = layout_cache_.FindNearestBlockInRow(docX, docY - dy);
            if (rowBlock < 0)
                rowBlock = layout_cache_.FindNearestBlockInRow(docX,
                                                               docY + dy);
        }
        if (rowBlock >= 0) {
            const auto& bl = layout_cache_.Blocks()[
                static_cast<size_t>(rowBlock)];
            TableCellRef cellRef;
            if (TableCellAtOffset(doc_, buffer_.Text(), bl.srcOffset, &cellRef) &&
                !cellRef.separatorRow) {
                const std::string& text = buffer_.Text();
                offset = (docX <= (bl.x + bl.width * 0.5f))
                    ? std::min(cellRef.srcOffset,
                               static_cast<uint32_t>(text.size()))
                    : std::min(cellRef.srcEnd,
                               static_cast<uint32_t>(text.size()));
            }
        }
    } else {
        // A resolved offset can still sit on hidden cell syntax (the
        // closing pipe). Keep the caret inside the containing cell.
        TableCellRef cellRef;
        if (TableCellAtOffset(doc_, buffer_.Text(), offset, &cellRef) &&
            !cellRef.separatorRow) {
            const std::string& text = buffer_.Text();
            if (offset < cellRef.srcOffset)
                offset = std::min(cellRef.srcOffset,
                                  static_cast<uint32_t>(text.size()));
            else if (offset > cellRef.srcEnd)
                offset = std::min(cellRef.srcEnd,
                                  static_cast<uint32_t>(text.size()));
        }
    }

    // Check if the click is in the left margin (no text block hit at x).
    // If so, select the visual line at that y position (like Word).
    if (offset == UINT32_MAX) {
        // Click missed all text blocks; in the left margin.
        // Find the block at this y and select the single visual line.
        int blkIdx = layout_cache_.FindBlockAtY(docY);
        if (blkIdx >= 0) {
            uint32_t lineStart = 0, lineEnd = 0;
            float lineTopRel = 0.0f;
            bool gotLine = layout_cache_.GetLineRangeAtY(blkIdx, docY,
                    &lineStart, &lineEnd, &lineTopRel);
            if (gotLine) {
                sel_.anchor = {lineStart};
                sel_.active = {lineEnd};
            } else {
                if (!GetBlockSelectionRange(source_view_ ? nullptr : &doc_, layout_cache_, blkIdx,
                                                         &lineStart, &lineEnd)) {
                    return;
                }
                lineTopRel = 0.0f;
            }
            margin_selecting_ = true;
            margin_anchor_block_ = blkIdx;
            margin_anchor_start_ = lineStart;
            margin_anchor_end_ = lineEnd;
            {
                const auto& blocks = layout_cache_.Blocks();
                margin_anchor_y_ = blocks[blkIdx].y + lineTopRel;
            }
            if (editing_) UpdateCaretPosition();
            Repaint();
            return;
        }
    }

    margin_selecting_ = false;
    if (offset != UINT32_MAX) {
        // A press inside an existing selection starts an internal text drag.
        // Keep the selection until movement crosses the system threshold.
        if (editing_ && !sel_.Empty() && offset >= sel_.Start() &&
            offset < sel_.End()) {
            text_drag_candidate_ = true;
            text_drag_start_ = sel_.Start();
            text_drag_length_ = sel_.Length();
        } else {
            sel_.Collapse({offset});
            selection_dragging_ = true;
        }
    } else {
        // Click landed on empty space (no text block, no margin line).
        // Clear any active selection.
        sel_.Collapse({sel_.active.offset});
    }
    // Only update caret position in edit mode; in view mode we have no caret.
    if (editing_) UpdateCaretPosition();
    diag::Trace("OnLButtonDown end");
    Repaint();
}

void AppWindow::OnLButtonDblClk(HWND hwnd, int x, int y) {
    SetFocus(hwnd);
    if (welcome_mode_) return; // single-click handles welcome screen clicks
    // Track for triple-click: double-click counts as the 2nd click.
    click_count_ = std::max(click_count_, 2);
    last_click_time_ = GetTickCount();
    last_click_y_ = y;
    float scale = 96.0f / static_cast<float>(dpi_);
    // The click arrives in client pixels; the layout speaks document
    // points, so both axes take the scroll the frame was drawn with.
    // The x used to skip the horizontal scroll, which put every caret and
    // every filter press a scroll's width off in a wide table.
    float docX = static_cast<float>(x) * scale + scrollX_;
    float docY = static_cast<float>(y) * scale + scrollY_;
    uint32_t offset = layout_cache_.PointToOffsetAtOrAfterBlock(docX, docY);
    if (offset == UINT32_MAX) return;

    const std::string& text = buffer_.Text();
    if (offset > text.size()) return;
    // Inside a table cell a double-click selects the whole cell
    // (plan 19 tier 1); word granularity is for prose only.
    TableCellRef cellRef;
    if (TableCellAtOffset(doc_, buffer_.Text(), offset, &cellRef) &&
        !cellRef.separatorRow && cellRef.srcEnd > cellRef.srcOffset) {
        sel_.anchor = {cellRef.srcOffset};
        sel_.active = {std::min(cellRef.srcEnd,
                                static_cast<uint32_t>(text.size()))};
        word_anchor_start_ = cellRef.srcOffset;
        word_anchor_end_ = cellRef.srcEnd;
        word_anchor_caret_ = offset;
        word_dragging_ = true;
        paragraph_dragging_ = false;
        last_selectall_tier_ = 1;
        last_selectall_caret_ = static_cast<uint32_t>(text.size()) < cellRef.srcEnd
            ? static_cast<uint32_t>(text.size()) : cellRef.srcEnd;
        SetCapture(hwnd);
        if (editing_) UpdateCaretPosition();
        Repaint();
        return;
    }
    // Use the same Unicode word boundaries as Ctrl+Left/Ctrl+Right.
    // This operates on grapheme boundaries, not UTF-8 bytes.
    uint32_t start = 0;
    uint32_t end = 0;
    WordSpanAt(buffer_, offset, &start, &end);
    if (start == end && offset < text.size()) {
        end = NextGraphemeBoundary(text, offset);
    }
    while (start < end && !layout_cache_.OffsetIsRendered(start)) {
        uint32_t next = NextGraphemeBoundary(text, start);
        if (next <= start) break;
        start = next;
    }
    while (end > start && end <= text.size() &&
           !layout_cache_.OffsetIsRendered(
               PrevGraphemeBoundary(text, end))) {
        uint32_t prev = PrevGraphemeBoundary(text, end);
        if (prev >= end) break;
        end = prev;
    }

    diag::TraceFmt("DBLCLK off=%u span=[%u,%u) txtlen=%zu",
                   offset, start, end, text.size());
    sel_.anchor = {start};
    sel_.active = {end};
    word_anchor_start_ = start;
    word_anchor_end_ = end;
    word_anchor_caret_ = offset;
    word_dragging_ = true;
    paragraph_dragging_ = false;
    SetCapture(hwnd);
    if (editing_) UpdateCaretPosition();
    Repaint();
}

// The band's two actions carry a glyph and no words, so each one names
// itself in a tooltip: one tool per action, on the content window, in its
// pixels. The control is told again only when a rect moved.
void AppWindow::UpdateWelcomeTips() {
    if (!welcome_tips_ || !hwnd_content_) return;
    if (!welcome_mode_) {
        if (welcome_tips_added_) {
            SendMessageW(welcome_tips_, TTM_POP, 0, 0);
        }
        return;
    }

    const float scale = static_cast<float>(dpi_) / 96.0f;
    const platform::Rect fresh = welcome_.NewButtonRect();
    const platform::Rect open = welcome_.OpenButtonRect();
    RECT freshPx = {};
    freshPx.left = static_cast<LONG>(fresh.x * scale);
    freshPx.top = static_cast<LONG>(fresh.y * scale);
    freshPx.right = static_cast<LONG>((fresh.x + fresh.width) * scale);
    freshPx.bottom = static_cast<LONG>((fresh.y + fresh.height) * scale);
    RECT openPx = {};
    openPx.left = static_cast<LONG>(open.x * scale);
    openPx.top = static_cast<LONG>(open.y * scale);
    openPx.right = static_cast<LONG>((open.x + open.width) * scale);
    openPx.bottom = static_cast<LONG>((open.y + open.height) * scale);

    if (welcome_tips_added_ &&
        EqualRect(&freshPx, &welcome_new_tip_rect_) &&
        EqualRect(&openPx, &welcome_open_tip_rect_)) {
        return;
    }
    welcome_new_tip_rect_ = freshPx;
    welcome_open_tip_rect_ = openPx;

    TOOLINFOW info = {};
    info.cbSize = sizeof(info);
    info.hwnd = hwnd_content_;
    info.uFlags = TTF_SUBCLASS;
    if (!welcome_tips_added_) {
        info.uId = 1;
        info.rect = freshPx;
        info.lpszText = const_cast<LPWSTR>(L"New document");
        SendMessageW(welcome_tips_, TTM_ADDTOOLW, 0,
                     reinterpret_cast<LPARAM>(&info));
        info.uId = 2;
        info.rect = openPx;
        info.lpszText = const_cast<LPWSTR>(L"Open document");
        SendMessageW(welcome_tips_, TTM_ADDTOOLW, 0,
                     reinterpret_cast<LPARAM>(&info));
        welcome_tips_added_ = true;
        return;
    }
    info.uId = 1;
    info.rect = freshPx;
    SendMessageW(welcome_tips_, TTM_NEWTOOLRECTW, 0,
                 reinterpret_cast<LPARAM>(&info));
    info.uId = 2;
    info.rect = openPx;
    SendMessageW(welcome_tips_, TTM_NEWTOOLRECTW, 0,
                 reinterpret_cast<LPARAM>(&info));
}

void AppWindow::OnMouseMove(HWND hwnd, int x, int y) {
    // A tooltip left over from the page is popped when a document took its
    // place; in the page's own mode this only re-registers a moved rect.
    UpdateWelcomeTips();

    // Welcome screen: track hover for card highlight.
    if (welcome_mode_) {
        D2D1_SIZE_F sz = rt_ ? rt_->GetSize() : D2D1::SizeF(800, 600);
        welcome_.Layout(sz.width, sz.height);
        float scale = 96.0f / static_cast<float>(dpi_);
        const float wx = static_cast<float>(x) * scale;
        const float wy = static_cast<float>(y) * scale;
        const bool openHover = welcome_.HitsOpenButton(wx, wy);
        const bool freshHover = welcome_.HitsNewButton(wx, wy);
        const int cardHover =
            (openHover || freshHover) ? -1 : welcome_.HitTest(wx, wy);
        if (cardHover != welcome_hover_ || openHover != welcome_open_hover_ ||
            freshHover != welcome_new_hover_) {
            welcome_hover_ = cardHover;
            welcome_open_hover_ = openHover;
            welcome_new_hover_ = freshHover;
            Repaint();
        }
        return;
    }

    // A link inside a diagram shows the hand, the same cue the text
    // links give, so a reader can see the shape is clickable.
    {
        const float scale = 96.0f / static_cast<float>(dpi_);
        svg::SvgHit hit;
        const bool svgHit = renderer_.SvgHitAt(static_cast<float>(x) * scale,
                                               static_cast<float>(y) * scale, &hit);
        renderer_.SvgSetHovered(svgHit ? hit.id : std::string());
        std::string href;
        if (renderer_.SvgLinkAt(static_cast<float>(x) * scale,
                                static_cast<float>(y) * scale + scrollY_,
                                &href)) {
            const svg::SvgLinkAction action = svg::ResolveLinkAction(href, "");
            if (action.kind == "OpenExternal" || action.kind == "ShowFragment") {
                SetCursor(LoadCursorW(nullptr, IDC_HAND));
            }
        }
    }

    // A press the window answered itself owns the movement too: it opened
    // a document or followed a link, and it placed no caret to drag from.
    if (gesture_.Consumed()) return;

    if (!(GetAsyncKeyState(VK_LBUTTON) & 0x8000)) return;
    float scale = 96.0f / static_cast<float>(dpi_);
    int hitY = y;
    if (y < 0 || y > clientH_) {
        float distance = y < 0 ? static_cast<float>(-y)
                               : static_cast<float>(y - clientH_);
        float step = std::min(96.0f, std::max(24.0f, distance * 0.5f));
        if (y < 0) StartSpring(scrollY_ - step);
        else StartSpring(scrollY_ + step);
        hitY = std::max(0, std::min(clientH_, y));
    } else if (text_dragging_) {
        StopScrollAnimation();
    }
    // The click arrives in client pixels; the layout speaks document
    // points, so both axes take the scroll the frame was drawn with.
    // The x used to skip the horizontal scroll, which put every caret and
    // every filter press a scroll's width off in a wide table.
    float docX = static_cast<float>(x) * scale + scrollX_;
    float docY = static_cast<float>(hitY) * scale + scrollY_;

    // Ensure the layout cache is populated during drag operations.
    if (layout_cache_.Blocks().empty()) {
        ForceRepaintNow();
    }

    text_drag_last_x_ = x;
    text_drag_last_y_ = y;
    if (text_drag_candidate_ && !text_dragging_) {
        int dx = x - text_drag_down_x_;
        int dy = y - text_drag_down_y_;
        const int dragX = std::max(1, static_cast<int>(
            GetSystemMetrics(SM_CXDRAG) * dpi_ / 96));
        const int dragY = std::max(1, static_cast<int>(
            GetSystemMetrics(SM_CYDRAG) * dpi_ / 96));
        if (std::abs(dx) >= dragX || std::abs(dy) >= dragY) {
            text_dragging_ = true;
            word_dragging_ = false;
            paragraph_dragging_ = false;
            selection_dragging_ = false;
        }
    }
    if (text_dragging_) return;

    if (paragraph_dragging_ && paragraph_anchor_block_ >= 0) {
        int currentBlock = layout_cache_.FindBlockAtY(docY);
        if (currentBlock >= 0) {
            int first = std::min(paragraph_anchor_block_, currentBlock);
            int last = std::max(paragraph_anchor_block_, currentBlock);
            uint32_t firstStart = 0, ignoredEnd = 0;
            uint32_t ignoredStart = 0, lastEnd = 0;
            if (!GetBlockSelectionRange(source_view_ ? nullptr : &doc_, layout_cache_, first, &firstStart,
                                                     &ignoredEnd) ||
                !GetBlockSelectionRange(source_view_ ? nullptr : &doc_, layout_cache_, last, &ignoredStart,
                                                     &lastEnd)) {
                return;
            }
            if (currentBlock >= paragraph_anchor_block_) {
                sel_.anchor = {firstStart};
                sel_.active = {lastEnd};
            } else {
                sel_.anchor = {lastEnd};
                sel_.active = {firstStart};
            }
            if (editing_) UpdateCaretPosition();
            Repaint();
        }
        return;
    }

    uint32_t offset = layout_cache_.PointToOffsetAtOrAfterBlock(docX, docY);
    if (word_dragging_) {
        if (offset != UINT32_MAX) {
            if (offset >= word_anchor_caret_) {
                sel_.anchor = {word_anchor_start_};
                sel_.active = {MoveWordRight(buffer_, offset)};
            } else {
                sel_.anchor = {word_anchor_end_};
                sel_.active = {MoveWordLeft(buffer_, offset)};
            }
            if (editing_) UpdateCaretPosition();
            Repaint();
        }
        return;
    }

    if (margin_selecting_ && margin_anchor_block_ >= 0) {
        // Extending a margin selection by visual lines.
        // Find the block and visual line at the current y position.
        int blkIdx = layout_cache_.FindBlockAtY(docY);
        if (blkIdx >= 0) {
            uint32_t curStart = 0, curEnd = 0;
            bool gotLine = layout_cache_.GetLineRangeAtY(
                blkIdx, docY, &curStart, &curEnd);
            if (!gotLine) {
                if (!GetBlockSelectionRange(source_view_ ? nullptr : &doc_, layout_cache_, blkIdx,
                                                         &curStart, &curEnd)) {
                    return;
                }
            }

            // Determine drag direction by comparing current y with anchor y.
            const auto& blocks = layout_cache_.Blocks();
            bool draggingDown;
            if (blkIdx > margin_anchor_block_) {
                draggingDown = true;
            } else if (blkIdx < margin_anchor_block_) {
                draggingDown = false;
            } else {
                // Same block: compare current docY with anchor line's y.
                draggingDown = (docY >= margin_anchor_y_);
            }

            if (draggingDown) {
                // anchor = start of anchor line, active = end of current line
                sel_.anchor = {margin_anchor_start_};
                sel_.active = {curEnd};
            } else {
                // anchor = end of anchor line, active = start of current line
                sel_.anchor = {margin_anchor_end_};
                sel_.active = {curStart};
            }
        }
        if (editing_) UpdateCaretPosition();
        Repaint();
        return;
    }

    offset = layout_cache_.PointToOffsetAtOrAfterBlock(docX, docY);
    if (offset != UINT32_MAX) {
        // Cell-boundary rule extended to drag (plan 18): when the
        // selection's fixed end sits inside a cell, the dragged end
        // never leaves that cell — text selection may not escape the
        // cell walls the way a click cannot.
        const uint32_t fixedEnd = sel_.anchor.offset <= offset
            ? sel_.anchor.offset : sel_.active.offset;
        TableCellRef dragCell;
        if (TableCellAtOffset(doc_, buffer_.Text(), fixedEnd, &dragCell) &&
            !dragCell.separatorRow) {
            const uint32_t textLen =
                static_cast<uint32_t>(buffer_.Text().size());
            if (offset < dragCell.srcOffset)
                offset = std::min(dragCell.srcOffset, textLen);
            else if (offset > dragCell.srcEnd)
                offset = std::min(dragCell.srcEnd, textLen);
        }
        sel_.active = {offset};
    }
    if (editing_) UpdateCaretPosition();
    Repaint();
}

void AppWindow::FinishTextDrag() {
    if (!text_dragging_ || !editing_) return;
    float scale = 96.0f / static_cast<float>(dpi_);
    float docX = static_cast<float>(text_drag_last_x_) * scale;
    float docY = static_cast<float>(text_drag_last_y_) * scale + scrollY_;
    uint32_t drop = layout_cache_.PointToOffsetAtOrAfterBlock(docX, docY);
    if (drop == UINT32_MAX) return;
    drop = layout_cache_.NormalizeToRenderedCaret(drop);
    if (drop == UINT32_MAX) return;

    // Table guard (plan 57): a drop inside a cell may not carry table
    // syntax — pipes or line breaks would corrupt the row, and a nested
    // table is unrepresentable. Fold the segment for cell drops;
    // anything that would still break the line is rejected outright.
    TableCellRef dropRef;
    const bool dropInTable = TableCellAtOffset(doc_, buffer_.Text(), drop,
                                               &dropRef);
    const bool dropInCell = dropInTable && !dropRef.separatorRow;
    std::string moved;
    uint32_t newStart = 0;
    if (!MoveTextRange(buffer_.Text(), text_drag_start_, text_drag_length_,
                       drop, &moved, &newStart)) return;

    uint32_t segmentLen = text_drag_length_;
    if (dropInTable && !dropInCell) {
        // The delimiter row is table syntax, not editable text: any
        // drop onto it is refused.
        return;
    }
    if (dropInCell) {
        std::string segment = moved.substr(newStart, segmentLen);
        if (segment.find('|') != std::string::npos) return;  // reject
        segment = SanitizePasteForTableCell(segment);
        if (segment.size() != segmentLen) {
            moved.replace(newStart, segmentLen, segment);
            segmentLen = static_cast<uint32_t>(segment.size());
        }
    }

    Selection before = sel_;
    std::string original = buffer_.Text();
    buffer_.Splice(0, static_cast<uint32_t>(original.size()), moved);
    Selection after;
    after.anchor = {newStart};
    after.active = {newStart + segmentLen};
    sel_ = after;

    UndoEntry entry{};
    entry.offset = 0;
    entry.removed = std::move(original);
    entry.inserted = std::move(moved);
    entry.selBefore = before;
    entry.selAfter = after;
    entry.timestamp = GetTickCount64();
    entry.type = EditType::Other;
    undo_stack_.Push(entry);
    editor_.BreakUndoCoalesce();
    OnBufferChanged();
    ForceRepaintNow();
}

void AppWindow::OnLButtonUp(HWND hwnd) {
    renderer_.SvgSetActive(std::string());
    gesture_.OnRelease();
    FinishTextDrag();
    // The selection just settled; the marker toggle follows it. This
    // covers view mode, where no caret update runs to do the same.
    InvalidateMarkerToggleUI();
    ReleaseCapture();
    margin_selecting_ = false;
    margin_anchor_block_ = -1;
    word_dragging_ = false;
    paragraph_dragging_ = false;
    selection_dragging_ = false;
    text_drag_candidate_ = false;
    text_dragging_ = false;
    text_drag_start_ = 0;
    text_drag_length_ = 0;
    paragraph_anchor_block_ = -1;
}

// Create the system caret at the selection's active end and show it.
// This runs whenever focus or edit mode turns the caret on (SetEdit,
// OnSetFocus). When the layout is not ready yet, typically an empty
// document before its first paint, a 16 DIP caret stands in; the next
// UpdateCaretPosition after the paint resizes and repositions it.
// The flags always mirror reality: caret_visible_ true means a shown
// caret exists, so a focus loss that destroys the caret clears them.
bool AppWindow::EnsureCaretVisible() {
    // The QA walk drives its pictures with no caret at all: a still
    // frame must not depend on the blink phase, the rule the mac walk
    // follows when it parks the caret off.
    if (qa_active_) return false;
    if (!has_focus_ || !hwnd_content_ || !editing_) return false;
    // While a selection is shown, the caret is the selection's active
    // end, not a separate blinking line (cursor-blinking guide), so
    // focus changes never turn one on over a selection.
    if (!sel_.Empty()) return false;
    float x = 0.0f, y = 0.0f, h = 0.0f;
    const bool haveRect =
        layout_cache_.OffsetToCaretRect(sel_.active.offset, &x, &y, &h);
    if (!haveRect) h = 16.0f;  // fallback height, top of the viewport
    ShowPaintedCaret(x, y, h);
    return caret_visible_;
}

// The caret is painted into the page by the shared frame. Windows writes
// the document into a Direct2D surface, and the system caret is blitted
// into the window DC, where the next Present covers it: that is why no
// caret ever showed in edit mode. The rect comes from the shared cache,
// so the bar sits where the text was measured, on both ports.
void AppWindow::ShowPaintedCaret(float x, float y, float height) {
    if (!hwnd_content_ || qa_active_) return;
    caret_doc_x_ = x;
    caret_doc_y_ = y;
    caret_doc_h_ = height;
    caret_height_ = static_cast<int>(height * static_cast<float>(dpi_) / 96.0f);
    caret_visible_ = true;
    caret_paint_on_ = true;
    renderer_.SetCaretRect(true, caret_doc_x_, caret_doc_y_, caret_doc_h_);
    UINT blink = GetCaretBlinkTime();
    if (blink == 0 || blink == (UINT)-1) blink = 530;
    SetTimer(hwnd_content_, 8, blink, nullptr);
    InvalidateRect(hwnd_content_, nullptr, FALSE);
}

void AppWindow::HidePaintedCaret() {
    const bool was = caret_visible_ || caret_paint_on_;
    caret_visible_ = false;
    caret_paint_on_ = true;
    caret_height_ = 0;
    if (hwnd_content_) {
        KillTimer(hwnd_content_, 8);
        renderer_.SetCaretRect(false, 0.0f, 0.0f, 0.0f);
        if (was) InvalidateRect(hwnd_content_, nullptr, FALSE);
    }
}

void AppWindow::BlinkPaintedCaret() {
    if (!caret_visible_ || !hwnd_content_) return;
    caret_paint_on_ = !caret_paint_on_;
    renderer_.SetCaretRect(caret_paint_on_, caret_doc_x_, caret_doc_y_,
                           caret_doc_h_);
    InvalidateRect(hwnd_content_, nullptr, FALSE);
}

void AppWindow::OnSetFocus(HWND hwnd) {
    has_focus_ = true;
    // The caret is visible while the editor has focus (cursor-blinking
    // guide), and only exists in edit mode: view mode has no caret.
    if (!editing_ || caret_visible_) return;
    EnsureCaretVisible();
}

void AppWindow::OnKillFocus(HWND hwnd) {
    OnImeEndComposition();
    has_focus_ = false;
    // The caret disappears with focus (cursor-blinking guide). The flags
    // reset with it, so a later re-focus re-establishes the painted caret
    // instead of trusting stale state.
    HidePaintedCaret();
}

void AppWindow::OnImeComposition(LPARAM lp) {
    if (!editing_ || !hwnd_content_) return;
    HIMC context = ImmGetContext(hwnd_content_);
    if (!context) return;

    auto readComposition = [&](DWORD flag) -> std::wstring {
        LONG bytes = ImmGetCompositionStringW(context, flag, nullptr, 0);
        if (bytes <= 0) return {};
        std::wstring value(static_cast<size_t>(bytes) / sizeof(wchar_t), L'\0');
        ImmGetCompositionStringW(context, flag, value.data(), bytes);
        return value;
    };

    bool hasResult = (lp & GCS_RESULTSTR) != 0;
    std::string result;
    if (hasResult) {
        result = ImeWideToUtf8(readComposition(GCS_RESULTSTR));
    }
    std::string preedit;
    if (lp & GCS_COMPSTR) {
        preedit = ImeWideToUtf8(readComposition(GCS_COMPSTR));
    }

    // A CSV cell takes the committed string through the field planner. The
    // marked text has no cell state (its raw splices would land between the
    // quotes), so it is not drawn there, and the commit is quoted like any
    // other typed text.
    if (controller_.InTableDocument()) {
        if (hasResult && !result.empty()) {
            controller_.InsertTableCellText(result);
        }
        ImmReleaseContext(hwnd_content_, context);
        return;
    }
    // A .json document has no IME body of its own: its only editable
    // surface is the source view, where a committed string is plain bytes
    // through the normal composition path (owner decision, 2026-11-30).

    if (!ime_composing_) {
        ime_selection_before_ = sel_;
        uint32_t sourceLength = static_cast<uint32_t>(buffer_.Text().size());
        ime_source_start_ = std::min(sel_.Start(), sourceLength);
        uint32_t replaceLength = std::min(sel_.Length(),
                                          sourceLength - ime_source_start_);
        ime_replaced_text_ = buffer_.Text().substr(
            ime_source_start_, replaceLength);
        if (replaceLength != 0) {
            buffer_.Splice(ime_source_start_, replaceLength, {});
            sel_.Collapse({ime_source_start_});
        }
        ime_composing_ = true;
    }

    if (!ime_preedit_.empty()) {
        buffer_.Splice(ime_source_start_,
            static_cast<uint32_t>(ime_preedit_.size()), {});
        ime_preedit_.clear();
    }

    if (hasResult) {
        buffer_.Splice(ime_source_start_, 0, result);
        sel_.Collapse({ime_source_start_ + static_cast<uint32_t>(result.size())});

        UndoEntry entry{};
        entry.offset = ime_source_start_;
        entry.removed = ime_replaced_text_;
        entry.inserted = result;
        entry.selBefore = ime_selection_before_;
        entry.selAfter = sel_;
        entry.timestamp = GetTickCount64();
        entry.type = EditType::Insert;
        undo_stack_.Push(entry);

        ime_composing_ = false;
        ime_replaced_text_.clear();
        ime_preedit_.clear();
        OnBufferChanged();
    } else {
        ime_preedit_ = preedit;
        if (!ime_preedit_.empty()) {
            buffer_.Splice(ime_source_start_, 0, ime_preedit_);
            sel_.Collapse({ime_source_start_ +
                static_cast<uint32_t>(ime_preedit_.size())});
        } else {
            sel_.Collapse({ime_source_start_});
        }
        bool wasDirty = dirty_;
        OnBufferChanged();
        if (!wasDirty) dirty_ = false;
    }
    ImmReleaseContext(hwnd_content_, context);
}

void AppWindow::OnImeEndComposition() {
    if (!ime_composing_) return;
    if (!ime_preedit_.empty()) {
        buffer_.Splice(ime_source_start_,
            static_cast<uint32_t>(ime_preedit_.size()), {});
    }
    buffer_.Splice(ime_source_start_, 0, ime_replaced_text_);
    sel_ = ime_selection_before_;
    ime_composing_ = false;
    ime_preedit_.clear();
    ime_replaced_text_.clear();
    bool wasDirty = dirty_;
    OnBufferChanged();
    if (!wasDirty) dirty_ = false;
}

void AppWindow::OnChar(HWND hwnd, wchar_t ch) {
    if (!has_focus_) return;

    // In view mode, no character input is accepted.
    // Edit mode is entered explicitly via the Edit button or Ctrl+E.
    if (!editing_) return;

    // Handle surrogate pairs: emoji and CJK arrive as two WM_CHAR messages.
    if (ch >= 0xD800 && ch <= 0xDBFF) {
        // High surrogate: buffer it and wait for the low.
        surrogate_buf_ = ch;
        has_surrogate_ = true;
        return;
    }
    if (has_surrogate_ && ch >= 0xDC00 && ch <= 0xDFFF) {
        // Low surrogate: combine with the buffered high.
        char32_t cp = 0x10000 + ((surrogate_buf_ - 0xD800) << 10) + (ch - 0xDC00);
        char utf8[5] = {};
        if (cp <= 0x7F) { utf8[0] = (char)cp; }
        else if (cp <= 0x7FF) {
            utf8[0] = 0xC0 | (cp >> 6);
            utf8[1] = 0x80 | (cp & 0x3F);
        } else if (cp <= 0xFFFF) {
            utf8[0] = 0xE0 | (cp >> 12);
            utf8[1] = 0x80 | ((cp >> 6) & 0x3F);
            utf8[2] = 0x80 | (cp & 0x3F);
        } else {
            utf8[0] = 0xF0 | (cp >> 18);
            utf8[1] = 0x80 | ((cp >> 12) & 0x3F);
            utf8[2] = 0x80 | ((cp >> 6) & 0x3F);
            utf8[3] = 0x80 | (cp & 0x3F);
        }
        has_surrogate_ = false;
        TypeTypedCharacter(std::string(utf8), /*autoformat=*/false);
        return;
    }
    has_surrogate_ = false;

    // Filter control characters below 0x20 except tab.
    if (ch < 0x20 && ch != '	') return;

    // Convert UTF-16 code unit to UTF-8.
    char32_t cp = static_cast<char32_t>(ch);
    char utf8[5] = {};
    if (cp <= 0x7F) {
        utf8[0] = (char)cp;
    } else if (cp <= 0x7FF) {
        utf8[0] = 0xC0 | (cp >> 6);
        utf8[1] = 0x80 | (cp & 0x3F);
    } else {
        utf8[0] = 0xE0 | (cp >> 12);
        utf8[1] = 0x80 | ((cp >> 6) & 0x3F);
        utf8[2] = 0x80 | (cp & 0x3F);
    }
    TypeTypedCharacter(std::string(utf8), /*autoformat=*/true);
}

// One typed character, by the shared route (decision D6). A CSV field goes
// through its shared field planner, the source view edits the file's bytes
// as typed, and a markdown document keeps its escaping. A .json document is
// edited only in the source view; its rendered tree answers kNone, so a
// keystroke there is not a text input at all (owner decision, 2026-11-30).
// The route is the controller's, so the two ports cannot disagree about
// which body runs.
void AppWindow::TypeTypedCharacter(const std::string& text, bool autoformat) {
    switch (controller_.RouteForTextInput(source_view_)) {
        case DocumentController::TextRoute::kCell:
            controller_.InsertTableCellText(text);
            return;
        case DocumentController::TextRoute::kSource:
            controller_.InsertSourceText(text);
            return;
        case DocumentController::TextRoute::kNone:
            return;
        case DocumentController::TextRoute::kMarkdown:
            break;
    }
    std::string escaped = EscapeForInsert(
        buffer_, sel_.active.offset, text,
        IsOffsetInTable(doc_, sel_.active.offset));
    controller_.ApplyPendingTypingFormat(escaped);
    if (autoformat && !escaped.empty()) {
        CheckAutoformat(&buffer_, &sel_, escaped[0]);
    }
    OnBufferChanged();
}

// Standalone diagram-file support (.mmd = mermaid source, .svg =
// plain SVG). Neither is markdown on disk: the buffer shows the
// content wrapped in a fence (```mermaid / ```svg) so the regular
// markdown pipeline parses and renders it as a diagram; saving
// unwraps the fence again, leaving the file on disk unchanged.

// Case-insensitive check whether the path ends with the extension
// (including the dot, e.g. L".mmd").
void AppWindow::OpenFile(const std::wstring& path) {
    // Exit edit mode: destroy caret, invalidate ribbon state.
    if (editing_) {
        SetEdit(false);
    }
    welcome_mode_ = false; // leaving welcome screen

    // Track this file in the recent list.
    AddRecentFile(settings_, path);
    SaveSettings(settings_);


    std::ifstream f(path.c_str(), std::ios::binary);
    if (!f.is_open()) {
        MessageBoxW(hwnd_, L"Could not open file", L"MarkDownIt", MB_ICONWARNING);
        return;
    }
    std::stringstream ss;
    ss << f.rdbuf();
    std::string raw = ss.str();
    // Same load path as the .docx import: BOM, line endings, the .mmd/.svg
    // fence, parse, buffer swap, view reset, watcher.
    LoadDocumentText(raw, path);
}

// Load UTF-8 markdown into the editor: the sequence OpenFile has always run
// after it read a file (BOM strip, line endings, the .mmd/.svg fence, parse,
// buffer swap, view reset, watcher). The .docx import loads its converted
// markdown the same way. path is the file the text came from; an empty path
// means the text has no file on disk yet, so the document is untitled,
// nothing is watched and Save falls back to Save As. The caller ends edit
// mode and tracks recent files; this function only loads.
void AppWindow::LoadDocumentText(const std::string& raw, const std::wstring& path) {
    HideZoomHud();
    welcome_mode_ = false;  // a document is in the editor


    // BOM, line ends and the standalone .mmd and .svg fence are decoded in
    // the controller; the DoSave twin is BytesForSaving. A ```svg fence
    // is a picture only in a standalone .svg file. In a .md file the
    // author wrote that fence as code, so it renders as code.
    controller_.LoadFile(raw, ImeWideToUtf8(path));
    const std::string utf8 = buffer_.Text();
    renderer_.SetStandaloneSvg(controller_.fileFormat().isSvg);

    doc_ = Document{};
    ParseDocument(utf8, ImeWideToUtf8(path), controller_.tableFilters(),
                  controller_.jsonView(), doc_,
                  controller_.fileFormat().tableDelimiter);
    file_path_ = path;
    // A relative image or SVG path in this document resolves against
    // the directory that holds it, not the process's working directory.
    renderer_.SetBaseDir(imagepath::DirectoryOf(ImeWideToUtf8(path)));
    // A table document is a CSV or a TSV and its cells are edited one field
    // at a time (plan 2026-11-29, slice 1), so it opens in reading mode like
    // any file; the reader enters edit mode with the same toggle. Nothing
    // here has to force the mode off any more.
    ClearDirty();
    scrollY_ = 0.0f;
    StopScrollAnimation();
    totalH_ = 0.0f;
    sel_.Collapse({0});
    find_bar_.state().Invalidate();
    renderer_.ClearSearchMatches();
    layout_cache_.Clear();
    renderer_.ClearSvgCache();
    // Update source text pointers (buffer may have been reallocated).
    layout_cache_.SetSourceText(&buffer_.Text());
    renderer_.SetSourceText(&buffer_.Text());
    // A .json opens as its tree. Its view follows the mode, so a source
    // view left on by an earlier document does not survive the open; the
    // controller owns that rule and this is where the shell applies it on
    // load, as SetEdit does on a mode change (owner rule, 2026-11-30).
    SetSourceView(controller_.SourceViewForMode(source_view_));

    std::wstring title = L"MarkDownIt";
    if (!path.empty()) {
        size_t slash = path.find_last_of(L"\\/");
        std::wstring base = (slash != std::wstring::npos)
            ? path.substr(slash + 1) : path;
        if (!base.empty()) title = L"MarkDownIt - " + base;
    }
    SetWindowTextW(hwnd_, title.c_str());

    UpdateScrollInfo();
    // Load the marker sidecar for this document and resolve its anchors
    // against the fresh text (marker guide 12.7).
    LoadMarkersForDocument();
    // Fill the outline from the freshly parsed document and sync the
    // active heading to the reset caret position (the reparse hook only
    // fires on later edits).
    outline_items_ = CollectHeadings(doc_);
    // A fresh document starts with no active pane row: the viewport
    // probe re-picks one on the first scroll or paint after this load.
    outline_.SetActive(-1);
    if (outline_.IsCreated() && outline_.IsVisible())
        outline_.SetItems(outline_items_);
    UpdateOutlineActive();
    // A newly loaded document re-shows the pane if the session left it
    // open (the welcome screen keeps it hidden). Laying out right away
    // matters: ShowWindow flips IsWindowVisible before the pane has
    // any geometry, and without a resize pass it would sit at its
    // 10x10 creation size behind the document, absorbing the first
    // outline toggle (which would "hide" the invisible pane).
    // The same pass hides it for a document with no headings.
    SyncOutlinePane();
    // Force render target recreation; the D2D hwnd target can become
    // invalid after the GetOpenFileNameW modal dialog closes.
    SafeRelease(rt_);
    RedrawWindow(hwnd_content_, nullptr, nullptr,
        RDW_INVALIDATE | RDW_UPDATENOW | RDW_ERASE);

    // An untitled buffer has no file to watch.
    if (!path.empty()) {
        watcher_.Start(hwnd_, path);
        file_watch_.Remember(CurrentFileStamp(path));
    } else {
        watcher_.Stop();
        file_watch_.Forget();
    }

    // A fresh open leaves welcome mode and invalidates the ribbon's file
    // kind, edit mode and format state. The load itself changed every axis
    // the shell previously reported, so letting the old welcome-state
    // answers stay live leaves a document-open Edit button disabled on
    // Windows even though commands::Enabled says it is live.
    InvalidateCommandStates();
    if (g_pRibbonFramework) {
        g_pRibbonFramework->InvalidateUICommand(IDC_CMD_EDIT,
            UI_INVALIDATIONS_PROPERTY, &UI_PKEY_BooleanValue);
    }
}

void AppWindow::Reload() {
    if (file_path_.empty()) return;
    find_bar_.state().Invalidate();
    renderer_.ClearSearchMatches();
    std::ifstream f(file_path_.c_str(), std::ios::binary);
    if (!f.is_open()) return;
    std::stringstream ss;
    ss << f.rdbuf();
    std::string raw = ss.str();

    // Same decode as OpenFile, otherwise a saved reload writes a double BOM.
    controller_.LoadFile(raw, ImeWideToUtf8(file_path_));
    const std::string utf8 = buffer_.Text();

    float savedY = scrollY_;
    doc_ = Document{};
    ParseDocument(utf8, ImeWideToUtf8(file_path_), controller_.tableFilters(),
                  controller_.jsonView(), doc_,
                  controller_.fileFormat().tableDelimiter);
    // The buffer pointer may have been reallocated; stale layouts, SVG
    // documents and decoded bitmaps are all bound to the old content.
    layout_cache_.Clear();
    renderer_.ClearSvgCache();
    layout_cache_.SetSourceText(&buffer_.Text());
    renderer_.SetSourceText(&buffer_.Text());
    undo_stack_.Clear();
    UpdateScrollInfo();
    if (scrollY_ > savedY) scrollY_ = savedY;
    UpdateScrollInfo();
    // A reload re-reads the file but keeps the document identity, so the
    // marker sidecar is re-loaded and re-resolved like a fresh open.
    LoadMarkersForDocument();

    // The file kind (.md, .mmd, .svg), the headings and the history all
    // changed, so the whole ribbon re-asks what it can do.
    InvalidateCommandStates();
    // What the disk says now is what this window is showing.
    file_watch_.Remember(CurrentFileStamp(file_path_));
    Repaint();
}

// The Reload command: the reader asked for the disk again, so the only
// question left is what happens to the changes in this window.
void AppWindow::OnReload() {
    if (file_path_.empty()) return;
    if (dirty_) {
        int result = MessageBoxW(hwnd_,
            L"Reading the file again replaces what is in this window.\n\n"
            L"The changes in this window are not saved yet.",
            L"MarkDownIt - Reload",
            MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2);
        if (result != IDYES) return;
    }
    ReloadKeepingPlace();
}

// The file changed while this window was not the one writing it. What to do
// about it is the shared policy's call (filewatch_model.h): nothing when the
// disk did not really move, a reload when the buffer is clean, and a
// question when it holds edits that a reload would throw away.
void AppWindow::OnFileChangedOnDisk() {
    if (file_path_.empty()) return;
    const watch::Stamp now = CurrentFileStamp(file_path_);
    switch (file_watch_.Observe(now, dirty_)) {
        case watch::Change::None:
            return;
        case watch::Change::Ask: {
            const int result = MessageBoxW(hwnd_,
                L"The file has changed on disk since it was opened.\n\n"
                L"Read it again and lose the unsaved changes in this window?",
                L"MarkDownIt - File Changed on Disk",
                MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2);
            // Either answer settles this change: reloading reads it, and
            // keeping the page means the reader has seen the news already.
            file_watch_.Accept(now);
            if (result != IDYES) return;
            break;
        }
        case watch::Change::Reload:
            file_watch_.Accept(now);
            break;
    }
    ReloadKeepingPlace();
}

// Reads the file again and puts the reader back: the page under the caret,
// and the caret where it was. A reload is not a reason to lose the place,
// and the mode stays where the reader put it.
void AppWindow::ReloadKeepingPlace() {
    if (file_path_.empty()) return;
    const uint32_t caret = sel_.active.offset;

    Reload();

    // The page is the disk's now, so nothing here is unsaved.
    ClearDirty();
    const uint32_t length = static_cast<uint32_t>(buffer_.Text().size());
    sel_.Collapse(CaretPos{caret > length ? length : caret});
    UpdateCaretPosition();
    Repaint();
}

void AppWindow::OnDropFiles(HWND hwnd, HDROP hDrop) {
    wchar_t path[MAX_PATH] = {};
    UINT count = DragQueryFileW(hDrop, 0xFFFFFFFF, nullptr, 0);
    if (count > 0) {
        DragQueryFileW(hDrop, 0, path, MAX_PATH);
        OpenFile(path);
    }
    DragFinish(hDrop);
}

void AppWindow::OnCreate(HWND hwnd) {
    hwnd_ = hwnd;

    // The modern print contract for this window, if the machine has the
    // stack for it: one registration per window for the process, the
    // dialog itself is opened by Print. A false here is not an error;
    // Ctrl+P falls back to the classic panel.
    print_winrt::RegisterWindow(hwnd);

    // Load settings FIRST; LoadSampleDoc (below) needs recentFiles.
    settings_ = LoadSettings();
    renderer_.SetDocumentLineNumbers(settings_.documentLineNumbers);

    // The one app_start event of this launch, off the startup path. The
    // transport blocks for up to two seconds on a bad network, so it runs on
    // a detached thread and the window never waits for it. The setting is
    // the only gate: nothing is built, and no socket is opened, when the
    // reader turned the switch off. The thread touches no UI, and every
    // failure goes to the trace log inside the transport (PRIVACY.md).
    const bool analyticsEnabled = settings_.analyticsEnabled;
    if (analyticsEnabled) {
        auto sink = platform::CreateTelemetrySink();
        auto systemProps = platform::CurrentSystemProps();
        try {
            std::thread([sink = std::move(sink), systemProps,
                         analyticsEnabled]() {
                analytics::TrackAppStart(*sink, systemProps, analyticsEnabled);
            }).detach();
        } catch (...) {
            // A thread that cannot start means one skipped event. Analytics
            // is never a reason to fail a launch.
        }
    }

    // The appearance, resolved before the first window exists so the
    // first frame is already in the right colours. The stored mode or the
    // environment override picks the mode; System asks the OS here.
    theme_mode_ =
        theme::StartupThemeMode(theme::ThemeModeFromInt(settings_.themeMode));
    appearance_ = theme::ResolveAppearance(theme_mode_, platform::SystemPrefersDark());
    page_palette_ = PaletteFor(ActiveMarkdownStyle(), appearance_);
    renderer_.SetTheme(page_palette_);
    welcome_.SetPalette(platform::WelcomePaletteFor(appearance_));
        welcome_.SetDark(theme::IsDark(appearance_));
    // The outline pane is part of the window, not the page, but a dark
    // page beside a grey pane reads as two documents side by side. In
    // dark the pane takes the page colour; in light it keeps the warm
    // chrome it has always had.
    {
        outline_.ApplyChromePalette(
            SidePanePaletteFor(appearance_, ActiveMarkdownStyle()));
        if (outline_.IsCreated()) {
            InvalidateRect(outline_.Handle(), nullptr, TRUE);
        }
    }
    ApplyPreferredAppMode(theme_mode_);

    // Zoom is a global view setting, not per-document state: restore
    // the factor persisted by the previous session so it carries across
    // launches and across documents within a session. This must happen
    // BEFORE EnsureRenderer (below) because Renderer::Init bakes the
    // current zoom into every text format it creates; ApplyZoom
    // recreates the renderer for the same reason on live zoom changes.
    renderer_.SetZoom(settings_.zoomFactor);

    D2D1_FACTORY_OPTIONS opts = {};
    HRESULT hr = D2D1CreateFactory(
        D2D1_FACTORY_TYPE_SINGLE_THREADED,
        __uuidof(ID2D1Factory1),
        &opts,
        reinterpret_cast<void**>(&d2d_factory_));
    if (FAILED(hr) || !d2d_factory_) {
        MessageBoxW(hwnd, L"D2D1CreateFactory failed", L"MarkDownIt", MB_ICONERROR);
        return;
    }

    hr = DWriteCreateFactory(
        DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
        reinterpret_cast<IUnknown**>(&dw_factory_));
    if (FAILED(hr) || !dw_factory_) {
        MessageBoxW(hwnd, L"DWriteCreateFactory failed", L"MarkDownIt", MB_ICONERROR);
        return;
    }

    // Create the content child window. The D2D render target will be
    // created on this child, NOT on the main window. This prevents
    // the D2D Present() from overwriting the ribbon's rendering.
    hwnd_content_ = CreateWindowExW(
        0, kContentClassName, L"",
        WS_CHILD | WS_VISIBLE | WS_VSCROLL | WS_HSCROLL | WS_CLIPSIBLINGS,
        0, 0, 0, 0,
        hwnd, nullptr, hinst_, this);
    if (!hwnd_content_) {
        MessageBoxW(hwnd, L"CreateWindow (content) failed", L"MarkDownIt", MB_ICONERROR);
        return;
    }

    // The welcome screen's two actions carry a glyph and no words, so a
    // tooltip names each of them. It is told where they are as the band is
    // laid out (UpdateWelcomeTips).
    welcome_tips_ = CreateWindowExW(
        0, TOOLTIPS_CLASSW, nullptr,
        WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX,
        CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT,
        hwnd_content_, nullptr, hinst_, nullptr);
    if (welcome_tips_) {
        SetWindowPos(welcome_tips_, HWND_TOPMOST, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }

    // Create D2D render target on the child window.
    RECT rc;
    GetClientRect(hwnd_content_, &rc);
    D2D1_SIZE_U size = D2D1::SizeU(
        (rc.right - rc.left) > 0 ? (rc.right - rc.left) : 1,
        (rc.bottom - rc.top) > 0 ? (rc.bottom - rc.top) : 1);
    D2D1_RENDER_TARGET_PROPERTIES rtProps = D2D1::RenderTargetProperties();
    rtProps.pixelFormat = D2D1::PixelFormat(
        DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED);
    hr = d2d_factory_->CreateHwndRenderTarget(
        rtProps, D2D1::HwndRenderTargetProperties(hwnd_content_, size), &rt_);
    if (FAILED(hr)) {
        MessageBoxW(hwnd, L"CreateHwndRenderTarget failed", L"MarkDownIt", MB_ICONERROR);
        return;
    }
    dpi_ = GetWindowDpi(hwnd_);
    rt_->SetDpi(static_cast<float>(dpi_), static_cast<float>(dpi_));

    // Outline pane: created once, lazily filled, hidden until toggled.
    // Same windowing as the find strip (child HWND under the main
    // window), same factories as the document renderer.
    if (outline_.Create(hwnd_, d2d_factory_, dw_factory_, dpi_)) {
        outline_.SetNavigateCallback([this](uint32_t offset) {
            NavigateToHeading(offset);
        });
        // F6 from the pane cycles back to the document window; the
        // pane itself knows nothing about it.
        outline_.SetFocusCycleCallback([this]() {
            if (hwnd_content_) SetFocus(hwnd_content_);
        });
        // A finished splitter drag commits the width to settings.
        outline_.SetWidthCommittedCallback([this](float w) {
            settings_.outlineWidthDip = w;
            SaveSettings(settings_);
        });
    }
    outline_.SetWidthDip(settings_.outlineWidthDip);
    // Restore the last session's pane state: ResizeContentWindow shows
    // the pane with geometry when settings remember it as open, so
    // nothing here flips visibility without a following layout pass.
    // (The first file load fills the list via the reparse hook.)

    // Try to get ID2D1DeviceContext5 for SVG support (Windows 10 Creators Update+).
    // If QI fails, the app runs without SVG; diagrams fall back to code blocks.
    if (rt_) {
        HRESULT qi = rt_->QueryInterface(
            __uuidof(ID2D1DeviceContext5),
            reinterpret_cast<void**>(&d2d_ctx5_));
        if (FAILED(qi)) {
            d2d_ctx5_ = nullptr;
        }
    }

    EnsureRenderer();
    if (pending_file_.empty()) {
        LoadSampleDoc();
    }
    // else: a file will be opened via timer 3 from OpenPendingFile.
    // Show a blank document until then (no flash of sample text).
    // The frame half of the appearance: DWM's caption, the scrollbar
    // theme and the window's background brush are written here, while
    // the window is still hidden, so the first frame the reader sees is
    // already in the resolved colours. The ribbon is not loaded yet, so
    // SetRibbonDarkMode inside sees no framework and does nothing; Init
    // calls this again after InitRibbon for that half.
    ApplyNativeTheme();
    InitEditor();
    UpdateScrollInfo();
}

void AppWindow::UpdateScrollInfo() {
    if (!hwnd_content_) return;

    float clientHDip = static_cast<float>(clientH_);
    if (rt_) {
        D2D1_SIZE_F rtSize = rt_->GetSize();
        clientHDip = rtSize.height;
    }

    float maxScroll = 0.0f;
    if (totalH_ > clientHDip) {
        maxScroll = totalH_ - clientHDip;
    }

    if (scrollY_ < 0.0f) scrollY_ = 0.0f;
    if (scrollY_ > maxScroll) scrollY_ = maxScroll;

    // Horizontal range: the content column's width at the current zoom
    // against the viewport width. Content narrower than the viewport
    // means no horizontal scrolling at all, which is what keeps the page
    // centred at low zoom.
    float clientWDip = static_cast<float>(clientW_);
    if (rt_) {
        D2D1_SIZE_F rtSize = rt_->GetSize();
        clientWDip = rtSize.width;
    }
    // The scroll range has to describe the column as actually drawn, not
    // the uncapped width mode value: an over-wide range lets the user
    // scroll into empty space past the end of the content (zoom guide
    // section 4).
    const float contentW = renderer_.ContentWidthDip(clientWDip);
    float maxScrollX = 0.0f;
    if (contentW > clientWDip && clientWDip > 0.0f) {
        maxScrollX = contentW - clientWDip;
    }
    if (scrollX_ < 0.0f) scrollX_ = 0.0f;
    if (scrollX_ > maxScrollX) scrollX_ = maxScrollX;

    SCROLLINFO si = {};
    si.cbSize = sizeof(si);
    si.fMask  = SIF_RANGE | SIF_PAGE | SIF_POS;
    si.nMin   = 0;
    si.nMax   = static_cast<int>(totalH_);
    si.nPage  = static_cast<UINT>(clientHDip > 0 ? clientHDip : 1);
    si.nPos   = static_cast<int>(scrollY_);
    SetScrollInfo(hwnd_content_, SB_VERT, &si, TRUE);

    SCROLLINFO sih = {};
    sih.cbSize = sizeof(sih);
    sih.fMask  = SIF_RANGE | SIF_PAGE | SIF_POS;
    sih.nMin   = 0;
    sih.nMax   = static_cast<int>(contentW);
    sih.nPage  = static_cast<UINT>(clientWDip > 0.0f ? clientWDip : 1);
    sih.nPos   = static_cast<int>(scrollX_);
    SetScrollInfo(hwnd_content_, SB_HORZ, &sih, TRUE);

    // Outline scroll-follow: every scroll path funnels through here,
    // so one sync covers wheel, scrollbar drag, spring and momentum
    // equally. UpdateOutlineActive picks caret rule (visible caret,
    // edit mode) or viewport probe (view mode, or caret scrolled out).
    UpdateOutlineActive();
}

void AppWindow::ResizeContentWindow() {
    if (!hwnd_ || !hwnd_content_) return;

    RECT rc;
    GetClientRect(hwnd_, &rc);
    int contentY = static_cast<int>(g_ribbonHeight);
    int contentH = rc.bottom - contentY;

    // The docked find strip claims its height while it is open, so no line
    // of text hides behind the bar. Hiding the bar gives the height back.
    if (find_bar_.IsVisible() && find_bar_.IsCreated()) {
        const int stripH = find_bar_.HeightPx();
        if (stripH < contentH) contentH -= stripH;
    }
    if (contentH < 1) contentH = 1;

    // The outline pane claims a left band while it is visible. The
    // content window moves right and loses the pane width; every
    // scrollbar range follows through the normal resize path.
    int paneX = 0;
    // A pane remembered as open (settings) counts as on even before
    // its first ShowWindow: the layout pass then gives it geometry at
    // the same time it becomes visible, so it can never sit invisible
    // at creation size absorbing a toggle click.
    // A document without headings (plain text, a picture) has nothing to
    // outline, so the pane stays away for it whatever the setting says;
    // the setting itself is untouched and applies to the next document
    // that has headings.
    const bool paneOn = outline_.IsCreated() && !welcome_mode_
        && !outline_items_.empty()
        && (outline_.IsVisible() || settings_.outlineVisible);
    if (paneOn) {
        const float scale = static_cast<float>(dpi_) / 96.0f;
        const int paneW = static_cast<int>(outline_.WidthDip() * scale);
        if (paneW < rc.right - rc.left) paneX = paneW;
        SetWindowPos(outline_.Handle(), nullptr,
            0, contentY, paneX, contentH,
            SWP_NOZORDER | SWP_NOACTIVATE | SWP_SHOWWINDOW);
        outline_.SetRect(0, contentY, paneX, contentH, dpi_);
    } else if (outline_.IsCreated()) {
        SetWindowPos(outline_.Handle(), nullptr, 0, 0, 0, 0,
            SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOMOVE | SWP_NOSIZE
            | SWP_HIDEWINDOW);
    }

    SetWindowPos(hwnd_content_, nullptr,
        paneX, contentY,
        rc.right - rc.left - paneX, contentH,
        SWP_NOZORDER | SWP_NOACTIVATE);

    // The strip is part of this layout, so it is re-docked here rather than
    // from a message handler of its own.
    find_bar_.Dock();
}

void AppWindow::OnSize(HWND hwnd, int width, int height) {
    ResizeContentWindow();
    // Debounce-save window placement so bounds persist even if the app
    // crashes or is killed (not just on clean shutdown).
    SetTimer(hwnd_, 5, 500, nullptr);
}

void AppWindow::OnContentSize(HWND hwnd, int width, int height) {
    clientH_ = height;
    clientW_ = width;
    if (rt_) {
        D2D1_SIZE_U size = D2D1::SizeU(
            width > 0 ? width : 1, height > 0 ? height : 1);
        HRESULT hr = rt_->Resize(size);
        if (FAILED(hr) || hr == D2DERR_RECREATE_TARGET) {
            RecreateRenderTarget();
        }
    } else {
        RecreateRenderTarget();
    }
    UpdateScrollInfo();
    // Force immediate repaint (not deferred). This ensures the newly
    // exposed area gets painted right away during a resize drag.
    RedrawWindow(hwnd, nullptr, nullptr,
        RDW_INVALIDATE | RDW_UPDATENOW | RDW_ERASE);
}


// Clamp a scroll position to valid range [0, maxScroll].
float AppWindow::ClampScroll(float y) const {
    float clientHDip = static_cast<float>(clientH_);
    if (rt_) clientHDip = rt_->GetSize().height;
    float maxScroll = 0.0f;
    if (totalH_ > clientHDip) maxScroll = totalH_ - clientHDip;
    if (y < 0.0f) y = 0.0f;
    if (y > maxScroll) y = maxScroll;
    return y;
}

// ── Smooth scroll physics engine ─────────────────────────────────
//
// Three phases, all driven by a single 16 ms timer (ID 4):
//
// 1. SPRING - mouse wheel, arrow keys, scrollbar line/page clicks.
//    spring_target_ is the rest position; each tick applies:
//       force   = (target − pos) × stiffness
//       vel    += force − damping × vel
//       pos    += vel
//    Critically damped → smooth ease-out, multi-notch accumulation.
//
// 2. TRACKPAD - precision touchpad / high-frequency wheel.
//    Each WM_MOUSEWHEEL event applies its delta immediately (1:1)
//    and records an exponential moving average of recent velocity.
//    The timer runs but does nothing while events arrive.
//    When events stop for >80 ms, → MOMENTUM.
//
// 3. MOMENTUM - fingers lifted, scroll glides with friction.
//    pos += vel; vel *= friction (0.955 per 16 ms tick).
//    Stops when |vel| < 0.5 or hit an edge.
//
// SB_THUMBTRACK (scrollbar drag) bypasses all physics; instant jump.
// ─────────────────────────────────────────────────────────────────

// Spring constants (tuned for ~300 ms settle with critical damping).
// Natural frequency of the critically damped spring, in 1/s. The step is
// solved in closed form from the real elapsed time, so the motion is the
// same whether the timer fires every 8 or every 30 ms. 15 settles a notch
// in about half a second with the long soft tail of macOS scrolling.
static const float SPRING_OMEGA     = 15.0f;
static const float SPRING_SETTLE    = 0.5f;   // stop when within 0.5px of target
static const float SPRING_MIN_VEL   = 0.3f;   // stop when velocity below this

// Mouse wheel: pixels per notch (WHEEL_DELTA = 120).
static const float WHEEL_STEP_PX = 120.0f;

// Trackpad: scale raw delta to screen DIPs.
static const float TRACKPAD_SCALE = 0.75f;

// Momentum friction: vel *= FRICTION each 16ms tick.
// 0.955 ≈ 3.5% velocity loss per tick ≈ ~2 s glide from 20 px/tick.
static const float MOMENTUM_FRICTION = 0.955f;
static const float MOMENTUM_MIN_VEL  = 0.5f;    // stop threshold (px/tick)

// Scroll frame timing, summed while an animation runs and written as one
// line when it ends (never per frame, a trace line costs about a ms).
namespace {
struct ScrollPaintStats {
    int frames = 0;
    double measureMs = 0, renderMs = 0, endMs = 0, maxFrameMs = 0;
};
ScrollPaintStats g_scrollStats;
double QpcMs() {
    LARGE_INTEGER f, c;
    QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&c);
    return 1000.0 * static_cast<double>(c.QuadPart) /
           static_cast<double>(f.QuadPart);
}
}  // namespace

float AppWindow::ScrollStepSeconds() {
    LARGE_INTEGER f, c;
    QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&c);
    float dt = 1.0f / 60.0f;
    if (scroll_last_qpc_ != 0) {
        dt = static_cast<float>(c.QuadPart - scroll_last_qpc_) /
             static_cast<float>(f.QuadPart);
    }
    scroll_last_qpc_ = c.QuadPart;
    // A stall (window drag, breakpoint) must not fling the page.
    return std::min(std::max(dt, 0.001f), 0.05f);
}

void AppWindow::EnsureScrollTimer() {
    if (!scroll_timer_) {
        // The default timer resolution is about 15.6 ms, which makes a
        // 16 ms timer fire every 16 or 31 ms and the scroll judder.
        timeBeginPeriod(1);
        scroll_last_qpc_ = 0;
        scroll_timer_ = SetTimer(hwnd_content_, 4, 8, nullptr);
    }
}

void AppWindow::StopScrollTimer() {
    if (scroll_timer_) {
        KillTimer(hwnd_content_, scroll_timer_);
        scroll_timer_ = 0;
        timeEndPeriod(1);
        if (g_scrollStats.frames > 0) {
            const double n = g_scrollStats.frames;
            diag::TraceFmt("SCROLLPAINT frames=%d measure=%.2f render=%.2f "
                           "enddraw=%.2f avg ms, worst frame %.1f ms",
                           g_scrollStats.frames, g_scrollStats.measureMs / n,
                           g_scrollStats.renderMs / n,
                           g_scrollStats.endMs / n, g_scrollStats.maxFrameMs);
        }
        g_scrollStats = ScrollPaintStats();
    }
    scroll_phase_ = 0; // IDLE
    momentum_vel_ = 0.0f;
}

// Full stop (also called from OpenFile, OnDestroy).
void AppWindow::StopScrollAnimation() {
    StopScrollTimer();
    spring_target_ = scrollY_;
}

// Start a spring animation toward targetY (mouse wheel, keyboard, scrollbar).
void AppWindow::StartSpring(float targetY) {
    spring_target_ = ClampScroll(targetY);
    float diff = std::fabs(spring_target_ - scrollY_);
    if (diff < SPRING_SETTLE) {
        scrollY_ = spring_target_;
        StopScrollTimer();
        UpdateScrollInfo();
        Repaint();
        return;
    }
    // If coming from momentum (trackpad release), preserve the velocity
    // as initial spring velocity for a seamless hand-off.
    if (scroll_phase_ == 3 && std::fabs(momentum_vel_) > 1.0f) {
        // Already moving; spring will absorb it.
    } else {
        momentum_vel_ = 0.0f;
    }
    scroll_phase_ = 1; // SPRING
    EnsureScrollTimer();
}

// Trackpad scroll: apply delta immediately (1:1) and track velocity.
void AppWindow::BeginTrackpadScroll(float delta, DWORD now) {
    // Cancel any spring/momentum; trackpad takes over.
    scroll_phase_ = 2; // TRACKPAD
    spring_target_ = scrollY_; // no spring while trackpad is active

    // Apply delta immediately (1:1, no animation latency).
    float prev = scrollY_;
    scrollY_ = ClampScroll(scrollY_ + delta);
    float actual = scrollY_ - prev;

    // Track velocity as exponential moving average of recent deltas.
    // Use the actual (clamped) delta so hitting an edge zeroes velocity.
    // If same direction, blend smoothly; if reversed, snap.
    // The velocity is px per 16 ms tick, taken from the real gap between
    // events: precision touchpads send a delta every 4 to 12 ms, and a
    // per event value would glide at a fraction of the finger's speed.
    float gapMs = static_cast<float>(now - trackpad_last_event_);
    if (trackpad_last_event_ == 0 || gapMs > 100.0f) gapMs = 16.0f;
    gapMs = std::min(std::max(gapMs, 4.0f), 50.0f);
    trackpad_last_event_ = now;
    const float inst = actual * (16.0f / gapMs);
    if ((momentum_vel_ > 0) != (delta > 0)) {
        momentum_vel_ = inst; // direction reversed → snap
    } else {
        momentum_vel_ = momentum_vel_ * 0.6f + inst * 0.4f; // EMA
    }

    // Start the timer so it can detect when trackpad events stop
    // (→ transition to momentum when idle for >80ms).
    EnsureScrollTimer();

    UpdateScrollInfo();
    RepaintScroll();
}

// Transition from TRACKPAD idle to MOMENTUM (fingers lifted after flick).
void AppWindow::EnterMomentum() {
    if (std::fabs(momentum_vel_) < MOMENTUM_MIN_VEL) {
        scroll_phase_ = 0; // IDLE
        StopScrollTimer();
        return;
    }
    scroll_phase_ = 3; // MOMENTUM
    // The clock was not read while the fingers moved, so the first glide
    // step would see a long stale gap and jump. Start it from now.
    ScrollStepSeconds();
    EnsureScrollTimer();
}

// Called every 16 ms by the scroll timer.
void AppWindow::OnScrollTick() {
    // Continue semantic selection while the pointer is held outside the
    // content viewport. WM_MOUSEMOVE is not guaranteed to repeat there.
    if ((margin_selecting_ || word_dragging_ || paragraph_dragging_ ||
         selection_dragging_ || text_dragging_) &&
        GetCapture() == hwnd_content_ &&
        (GetAsyncKeyState(VK_LBUTTON) & 0x8000)) {
        POINT pt{};
        GetCursorPos(&pt);
        ScreenToClient(hwnd_content_, &pt);
        if (pt.y < 0 || pt.y > clientH_)
            OnMouseMove(hwnd_content_, pt.x, pt.y);
    }

    if (scroll_phase_ == 1) {
        // ── SPRING ──────────────────────────────────────────────
        // Semi-implicit Euler: update velocity first, then position.
        // Closed-form critically damped step. momentum_vel_ holds px per
        // 16 ms tick between phases; here it is converted to px/s.
        const float dt = ScrollStepSeconds();
        const float diff = spring_target_ - scrollY_;
        const float d = -diff;                       // offset from rest
        const float v = momentum_vel_ * (1000.0f / 16.0f);
        const float e = std::exp(-SPRING_OMEGA * dt);
        const float j = v + SPRING_OMEGA * d;
        const float nd = (d + j * dt) * e;
        const float nv = (v - SPRING_OMEGA * j * dt) * e;
        scrollY_ = spring_target_ + nd;
        momentum_vel_ = nv * (16.0f / 1000.0f);
        UpdateScrollInfo();
        RepaintScroll();
        if (editing_) UpdateCaretPosition();

        if (std::fabs(momentum_vel_) < SPRING_MIN_VEL && std::fabs(diff) < SPRING_SETTLE) {
            scrollY_ = spring_target_;
            StopScrollTimer();
            UpdateScrollInfo();
            RepaintScroll();
        }

    } else if (scroll_phase_ == 2) {
        // ── TRACKPAD idle detection ────────────────────────────
        // Timer runs during trackpad input to detect when events stop.
        // If no wheel event for >80ms, fingers were lifted → momentum.
        ScrollStepSeconds();  // keep the clock fresh for the hand-off
        DWORD now = GetTickCount();
        if (now - last_wheel_time_ > 80) {
            EnterMomentum();
        }

    } else if (scroll_phase_ == 3) {
        // ── MOMENTUM ───────────────────────────────────────────
        const float ticks = ScrollStepSeconds() * (1000.0f / 16.0f);
        scrollY_ += momentum_vel_ * ticks;
        momentum_vel_ *= std::pow(MOMENTUM_FRICTION, ticks);

        // Clamp at edges; stop dead (no bounce).
        float prev = scrollY_;
        scrollY_ = ClampScroll(scrollY_);
        if (scrollY_ != prev) {
            momentum_vel_ = 0.0f; // hit edge
        }

        UpdateScrollInfo();
        RepaintScroll();
        if (editing_) UpdateCaretPosition();

        if (std::fabs(momentum_vel_) < MOMENTUM_MIN_VEL) {
            StopScrollTimer();
        }
    }
}

// ── Scrollbar / keyboard ──────────────────────────────────────────
void AppWindow::OnContentVScroll(HWND hwnd, int code, int pos) {
    float page = static_cast<float>(clientH_ > 0 ? clientH_ : 1);
    if (rt_) {
        D2D1_SIZE_F rtSize = rt_->GetSize();
        page = rtSize.height;
    }

    float targetY = scrollY_;
    switch (code) {
        case SB_LINEUP:        targetY = scrollY_ - 30.0f; break;
        case SB_LINEDOWN:      targetY = scrollY_ + 30.0f; break;
        case SB_PAGEUP:        targetY = scrollY_ - page; break;
        case SB_PAGEDOWN:      targetY = scrollY_ + page; break;
        case SB_THUMBTRACK:
        case SB_THUMBPOSITION: {
            SCROLLINFO si = {};
            si.cbSize = sizeof(si);
            si.fMask = SIF_TRACKPOS;
            GetScrollInfo(hwnd, SB_VERT, &si);
            // Thumb drag: instant jump, no physics.
            StopScrollTimer();
            scrollY_ = static_cast<float>(si.nTrackPos);
            spring_target_ = scrollY_;
            UpdateScrollInfo();
            RepaintScroll();
            UpdateCaretPosition();
            return;
        }
        case SB_TOP:     targetY = 0.0f; break;
        case SB_BOTTOM:  targetY = totalH_; break;
    }

    StartSpring(targetY);
}

// Horizontal scrolling. No spring: a horizontal drag maps straight to an
// offset, and the vertical spring is tuned for wheel momentum, which would
// feel wrong when dragging a scrollbar thumb sideways.
void AppWindow::OnContentHScroll(HWND hwnd, int code, int pos) {
    (void)pos;
    float page = static_cast<float>(clientW_ > 0 ? clientW_ : 1);
    if (rt_) {
        D2D1_SIZE_F rtSize = rt_->GetSize();
        page = rtSize.width;
    }

    float targetX = scrollX_;
    switch (code) {
        case SB_LINEUP:        targetX = scrollX_ - 40.0f; break;
        case SB_LINEDOWN:      targetX = scrollX_ + 40.0f; break;
        case SB_PAGEUP:        targetX = scrollX_ - page * 0.9f; break;
        case SB_PAGEDOWN:      targetX = scrollX_ + page * 0.9f; break;
        case SB_THUMBTRACK:
        case SB_THUMBPOSITION: {
            SCROLLINFO si = {};
            si.cbSize = sizeof(si);
            si.fMask = SIF_TRACKPOS;
            GetScrollInfo(hwnd, SB_HORZ, &si);
            scrollX_ = static_cast<float>(si.nTrackPos);
            if (scrollX_ < 0.0f) scrollX_ = 0.0f;
            UpdateScrollInfo();
            RepaintScroll();
            UpdateCaretPosition();
            return;
        }
        case SB_LEFT:  targetX = 0.0f; break;
        case SB_RIGHT: targetX = renderer_.ContentWidthDip(page); break;
    }

    if (targetX < 0.0f) targetX = 0.0f;
    scrollX_ = targetX;
    UpdateScrollInfo();
    RepaintScroll();
    UpdateCaretPosition();
}

// ── Mouse wheel / trackpad ────────────────────────────────────────
void AppWindow::OnContentMouseWheel(HWND hwnd, int delta) {
    DWORD now = GetTickCount();
    last_wheel_time_ = now;

    // Distinguish trackpad (small deltas) from mouse wheel (WHEEL_DELTA=120).
    // A precision trackpad sends small deltas (1-30) in rapid succession.
    // Only use delta magnitude; timing alone catches fast mouse scrolling.
    bool isTrackpad = (std::abs(delta) < WHEEL_DELTA);

    if (isTrackpad) {
        // ── Trackpad: 1:1 direct follow with velocity tracking ──
        float deltaScroll = -static_cast<float>(delta) * TRACKPAD_SCALE;
        BeginTrackpadScroll(deltaScroll, now);
        return;
    }

    // ── Mouse wheel: ratchet + spring ─────────────────────────
    // If we were in momentum (fingers previously lifted), cancel it.
    if (scroll_phase_ == 3) {
        momentum_vel_ = 0.0f;
        scroll_phase_ = 0;
    }

    float deltaScroll = -static_cast<float>(delta) / static_cast<float>(WHEEL_DELTA) * WHEEL_STEP_PX;

    // Accumulate into the spring target; rapid notches build up speed.
    if (scroll_phase_ == 1) {
        spring_target_ = ClampScroll(spring_target_ + deltaScroll);
    } else {
        StartSpring(scrollY_ + deltaScroll);
    }
}

void AppWindow::RecreateRenderTarget() {
    SafeRelease(d2d_ctx5_);
    SafeRelease(rt_);
    if (d2d_factory_ && hwnd_content_) {
        RECT rc;
        GetClientRect(hwnd_content_, &rc);
        D2D1_SIZE_U size = D2D1::SizeU(
            (rc.right - rc.left) > 0 ? (rc.right - rc.left) : 1,
            (rc.bottom - rc.top) > 0 ? (rc.bottom - rc.top) : 1);
        D2D1_RENDER_TARGET_PROPERTIES rtProps = D2D1::RenderTargetProperties();
        rtProps.pixelFormat = D2D1::PixelFormat(
            DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED);
        d2d_factory_->CreateHwndRenderTarget(
            rtProps, D2D1::HwndRenderTargetProperties(hwnd_content_, size), &rt_);
        if (rt_) {
            rt_->SetDpi(static_cast<float>(dpi_), static_cast<float>(dpi_));
            HRESULT qi = rt_->QueryInterface(
                __uuidof(ID2D1DeviceContext5),
                reinterpret_cast<void**>(&d2d_ctx5_));
            if (FAILED(qi)) {
                d2d_ctx5_ = nullptr;
            }
        }
    }
    // The renderer holds its own copy of the device context (for SVG and
    // the diagram paths). Republish it, or it keeps pointing at the
    // released context (use-after-free on the next SVG paint). Cached
    // SVG documents and inline bitmaps were created against the old
    // target, so drop them too.
    renderer_.SetD2DDeviceContext5(d2d_ctx5_);
    renderer_.ClearSvgCache();
}

void AppWindow::UpdateDpi() {
    UINT newDpi = GetWindowDpi(hwnd_);
    if (newDpi == dpi_ && rt_) return;
    dpi_ = newDpi;
    if (rt_) {
        rt_->SetDpi(static_cast<float>(dpi_), static_cast<float>(dpi_));
    }
}

void AppWindow::ShowZoomHud(float oldZoom, float newZoom) {
    if (!hwnd_content_ || welcome_mode_) return;
    if (!zoom_hud_.ShowZoomChange(oldZoom, newZoom, GetTickCount64())) return;
    if (!zoom_hud_timer_)
        zoom_hud_timer_ = SetTimer(hwnd_content_, kZoomHudTimerId, 16, nullptr);
    // Do not leave a permanent overlay behind if a timer cannot be armed.
    if (!zoom_hud_timer_) zoom_hud_.Hide();
}

void AppWindow::HideZoomHud() {
    const bool wasActive = zoom_hud_.Active();
    zoom_hud_.Hide();
    if (zoom_hud_timer_) {
        KillTimer(hwnd_content_, zoom_hud_timer_);
        zoom_hud_timer_ = 0;
    }
    if (wasActive) Repaint();
}

void AppWindow::PaintZoomHud() {
    if (!rt_ || !dw_factory_) return;
    const float alpha = zoom_hud_.Opacity(GetTickCount64());
    zoom_hud_painted_opacity_ = alpha;
    if (alpha <= 0.0f) return;

    // All resources are local to this paint. No brush survives a device
    // loss, and no document zoom or monitor pixel scale enters the font.
    IDWriteTextFormat* format = nullptr;
    IDWriteTextLayout* layout = nullptr;
    IDWriteTypography* typography = nullptr;
    ID2D1SolidColorBrush* brush = nullptr;
    wchar_t text[16] = {};
    const int length = swprintf_s(text, 16, L"%d%%", zoom_hud_.Percent());
    HRESULT hr = dw_factory_->CreateTextFormat(L"Segoe UI", nullptr,
        DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_FONT_STYLE_NORMAL,
        DWRITE_FONT_STRETCH_NORMAL, zoomhud::kFontSizeDip, L"en-us", &format);
    if (SUCCEEDED(hr)) {
        format->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        hr = dw_factory_->CreateTextLayout(text, static_cast<UINT32>(length),
            format, 256.0f, 64.0f, &layout);
    }
    if (SUCCEEDED(hr) && SUCCEEDED(dw_factory_->CreateTypography(&typography))) {
        // Tabular figures match the Mac monospaced-digit system font.
        const DWRITE_FONT_FEATURE figures = {DWRITE_FONT_FEATURE_TAG_TABULAR_FIGURES, 1};
        typography->AddFontFeature(figures);
        layout->SetTypography(typography, DWRITE_TEXT_RANGE{0, static_cast<UINT32>(length)});
    }
    DWRITE_TEXT_METRICS metrics = {};
    if (SUCCEEDED(hr)) hr = layout->GetMetrics(&metrics);
    if (SUCCEEDED(hr))
        hr = rt_->CreateSolidColorBrush(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.72f * alpha), &brush);
    if (SUCCEEDED(hr)) {
        const float width = (std::max)(zoomhud::kMinWidthDip,
            metrics.widthIncludingTrailingWhitespace + 2.0f * zoomhud::kPaddingXDip);
        const float height = metrics.height + 2.0f * zoomhud::kPaddingYDip;
        const auto viewport = rt_->GetSize();
        if (!zoomhud::FitsViewport(viewport.width, viewport.height, width, height)) {
            SafeRelease(brush);
            SafeRelease(typography);
            SafeRelease(layout);
            SafeRelease(format);
            return;
        }
        const float left = (viewport.width - width) * 0.5f;
        const float top = zoomhud::kTopDip;
        const auto pill = D2D1::RoundedRect(
            D2D1::RectF(left, top, left + width, top + height),
            zoomhud::kRadiusDip, zoomhud::kRadiusDip);

        // The document renderer may leave a scroll/zoom transform behind.
        // Paint in viewport DIPs, then restore every state changed here.
        D2D1_MATRIX_3X2_F savedTransform;
        rt_->GetTransform(&savedTransform);
        const auto savedTextAntialias = rt_->GetTextAntialiasMode();
        rt_->SetTransform(D2D1::Matrix3x2F::Identity());
        rt_->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
        rt_->FillRoundedRectangle(pill, brush);
        brush->SetColor(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.12f * alpha));
        rt_->DrawRoundedRectangle(pill, brush, 0.8f);
        brush->SetColor(D2D1::ColorF(1.0f, 1.0f, 1.0f, alpha));
        rt_->DrawTextLayout(D2D1::Point2F(
            left + (width - metrics.widthIncludingTrailingWhitespace) * 0.5f,
            top + zoomhud::kPaddingYDip), layout, brush);
        rt_->SetTextAntialiasMode(savedTextAntialias);
        rt_->SetTransform(savedTransform);
    }
    SafeRelease(brush);
    SafeRelease(typography);
    SafeRelease(layout);
    SafeRelease(format);
}

void AppWindow::OnContentPaint(HWND hwnd) {
    const double t0 = QpcMs();
    double tMeasure = 0, tRender = 0;
    if (!rt_) {
            RecreateRenderTarget();
        if (!rt_) { ValidateRect(hwnd, nullptr); return; }
    }

    // Welcome screen: no document to measure/render.
    if (welcome_mode_) {
        PAINTSTRUCT ps;
        BeginPaint(hwnd, &ps);
        rt_->BeginDraw();
        D2D1_SIZE_F size = rt_->GetSize();
        rt_->Clear(page_palette_.pageBg);
        welcome_.Layout(size.width, size.height);
        UpdateWelcomeTips();
        {
            platform::D2DTarget target(rt_, dw_factory_);
            welcome_.Render(&target, &welcome_engine_, size.width,
                            size.height, welcome_hover_,
                            welcome_open_hover_, welcome_new_hover_);
        }
        HRESULT hr = rt_->EndDraw();
        if (hr == D2DERR_RECREATE_TARGET) {
            RecreateRenderTarget();
            RedrawWindow(hwnd, nullptr, nullptr,
                RDW_INVALIDATE | RDW_UPDATENOW | RDW_ERASE);
        }
        EndPaint(hwnd, &ps);
        return;
    }

    if (renderer_inited_ && dw_factory_) {
        D2D1_SIZE_F size = rt_->GetSize();
        if (source_view_) {
            totalH_ =
                renderer_.MeasureSourceView(buffer_.Text(), size.width, 0.0f);
        } else {
            totalH_ = renderer_.Measure(doc_, size.width, 0.0f);
        }
        UpdateScrollInfo();
    }
    const double t1 = QpcMs();
    tMeasure = t1 - t0;

    PAINTSTRUCT ps;
    BeginPaint(hwnd, &ps);
    rt_->BeginDraw();
    rt_->Clear(page_palette_.pageBg);

    if (renderer_inited_ && dw_factory_) {
        D2D1_SIZE_F size = rt_->GetSize();
        // The target the frame draws through is the seam. One wrapper
        // over the device context, built without a factory argument so it
        // keeps the shared DirectWrite factory the replay has always
        // drawn its runs with, the same object the welcome screen's
        // painter gets from its own call.
        platform::D2DTarget paintTarget(rt_);
        if (source_view_) {
            // RenderSourceView doesn't clear the cache itself.
            layout_cache_.Clear();
            renderer_.RenderSourceView(paintTarget, buffer_.Text(),
                size.width, size.height, scrollY_, 0.0f, scrollX_, &sel_);
        } else {
            renderer_.Render(paintTarget, doc_, size.width, size.height,
                scrollY_, 0.0f, scrollX_, &sel_);
        }
    }

    PaintZoomHud();
    const double t2 = QpcMs();
    tRender = t2 - t1;

    HRESULT hr = rt_->EndDraw();
    if (scroll_phase_ != 0) {
        const double t3 = QpcMs();
        g_scrollStats.frames++;
        g_scrollStats.measureMs += tMeasure;
        g_scrollStats.renderMs += tRender;
        g_scrollStats.endMs += t3 - t2;
        g_scrollStats.maxFrameMs = std::max(g_scrollStats.maxFrameMs, t3 - t0);
    }
    if (hr == D2DERR_RECREATE_TARGET) {
        RecreateRenderTarget();
        // Force immediate repaint after target recreation.
        RedrawWindow(hwnd, nullptr, nullptr,
            RDW_INVALIDATE | RDW_UPDATENOW | RDW_ERASE);
    }
    EndPaint(hwnd, &ps);
    // Reuse is granted per frame; the next one has to ask again.
    renderer_.SetLayoutReuse(false);
    UpdateCaretPosition();
}


// ---------------------------------------------------------------------
// The QA walk
// ---------------------------------------------------------------------
// The capture pipeline photographs the app in named states. With
// MARKDOWNIT_QA_STATES set, the window walks that list on a timer: each
// state is applied, announced in the QA log (MARKDOWNIT_QA_LOG) with
// the document rectangle the capture script crops to, and the window
// closes itself at the end. An ordinary launch never enters this path.

static const UINT_PTR kQATimerId = 7;

void AppWindow::QALogLine(const std::string& line) const {
    if (qa_log_path_.empty()) return;
    if (FILE* log = fopen(qa_log_path_.c_str(), "a")) {
        fprintf(log, "%s\n", line.c_str());
        fclose(log);
    }
}

void AppWindow::StartQAWalk(const std::string& states) {
    qa_states_.clear();
    size_t start = 0;
    while (start <= states.size()) {
        const size_t comma = states.find(',', start);
        const size_t stop =
            comma == std::string::npos ? states.size() : comma;
        if (stop > start)
            qa_states_.push_back(states.substr(start, stop - start));
        if (comma == std::string::npos) break;
        start = comma + 1;
    }
    if (qa_states_.empty()) return;
    qa_active_ = true;
    // Any caret already up comes down: the pictures carry no caret,
    // the rule the mac walk follows too.
    HidePaintedCaret();

    char logPath[2048] = {};
    if (GetEnvironmentVariableA("MARKDOWNIT_QA_LOG", logPath,
                                sizeof(logPath)) > 0) {
        qa_log_path_ = logPath;
    } else {
        qa_log_path_ = "markdownit-qa.log";
    }
    remove(qa_log_path_.c_str());

    // The appearance this launch resolved before the first frame, and
    // whether the chrome was themed for it. A state walk has always
    // switched the mode by hand, so it could never show that the
    // startup path missed the native half; this line is the record that
    // it did not. hc is the high contrast bail-out, which wins over the
    // resolved appearance on purpose.
    {
        char line[120];
        snprintf(line, sizeof(line), "qa launch: appearance=%d mode=%s hc=%d",
                 static_cast<int>(appearance_),
                 theme::ThemeModeName(theme_mode_),
                 HighContrastActive() ? 1 : 0);
        QALogLine(line);
    }

    // The walk pins the window to the size the mac walk uses, so the
    // two captures line up.
    RECT want = {0, 0, 1000, 760};
    if (AdjustWindowRectEx(&want, WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                           FALSE, WS_EX_ACCEPTFILES)) {
        int w = want.right - want.left;
        int h = want.bottom - want.top;
        // The whole window must be on screen for the capture, so it is
        // clamped to the work area and centered inside it: a window
        // taller than the screen put the find bar's replace row under
        // the taskbar in the picture.
        RECT work = {};
        if (!SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0)) {
            work.left = 0;
            work.top = 0;
            work.right = GetSystemMetrics(SM_CXSCREEN);
            work.bottom = GetSystemMetrics(SM_CYSCREEN);
        }
        if (w > work.right - work.left) w = work.right - work.left;
        if (h > work.bottom - work.top) h = work.bottom - work.top;
        const int x = work.left + ((work.right - work.left) - w) / 2;
        const int y = work.top + ((work.bottom - work.top) - h) / 2;
        SetWindowPos(hwnd_, nullptr, x, y, w, h,
                     SWP_NOZORDER | SWP_NOACTIVATE);
        ResizeContentWindow();
        Repaint();
    }
    // The pane is half of the mac window, and the capture wants both.
    if (!IsOutlineVisible()) ToggleOutline();

    qa_index_ = 0;
    SetTimer(hwnd_, kQATimerId, 2500, nullptr);
}

// The lines-on state leaves the stored setting on for its own frame. The
// walk puts the default back before any other state is applied, so no
// other capture inherits it. The value goes through the store, the read
// and the renderer the way the state that turned it on did, so the
// restore proves the same path.
void AppWindow::QARestoreLineNumbers() {
    if (!qa_line_numbers_on_) return;
    qa_line_numbers_on_ = false;
    settings_.documentLineNumbers = false;
    SaveSettings(settings_);
    settings_ = LoadSettings();
    renderer_.SetDocumentLineNumbers(settings_.documentLineNumbers);
    UpdateScrollInfo();
    Repaint();
}

void AppWindow::QAAdvance() {
    if (qa_index_ >= qa_states_.size()) {
        QARestoreLineNumbers();
        if (qa_settings_window_) {
            DestroyWindow(qa_settings_window_);
            qa_settings_window_ = nullptr;
        }
        QALogLine("qa states done");
        KillTimer(hwnd_, kQATimerId);
        // The shared state below edits the document on purpose; its
        // edits belong to the capture alone. The walk has no hands to
        // answer the unsaved-changes prompt, so the window must close
        // without one.
        ClearDirty();
        PostMessage(hwnd_, WM_CLOSE, 0, 0);
        return;
    }
    const std::string state = qa_states_[qa_index_];
    // The lines-on state keeps the stored setting on for its own frame.
    // Every other state keeps the default off, so the walk puts the
    // stored value back before it applies the next one.
    if (state != "lines-on") QARestoreLineNumbers();
    const bool settingsState = state.rfind("settings-", 0) == 0;
    if (!settingsState && qa_settings_window_) {
        DestroyWindow(qa_settings_window_);
        qa_settings_window_ = nullptr;
    }
    if (settingsState) {
        if (qa_settings_window_) DestroyWindow(qa_settings_window_);
        const bool dark = state == "settings-dark";
        qa_settings_window_ = SettingsWindowWin::CreateForTesting(
            hwnd_, this, dark);
        settingsui::Category category = settingsui::Category::General;
        if (state == "settings-appearance" || dark) {
            category = settingsui::Category::Appearance;
        } else if (state == "settings-documents") {
            category = settingsui::Category::Documents;
        } else if (state == "settings-privacy") {
            category = settingsui::Category::Privacy;
        } else if (state == "settings-about") {
            category = settingsui::Category::About;
        }
        if (qa_settings_window_) {
            SettingsWindowWin::SelectCategoryForTesting(
                qa_settings_window_, category);
            ShowWindow(qa_settings_window_, SW_SHOW);
            SetForegroundWindow(qa_settings_window_);
            UpdateWindow(qa_settings_window_);
        }
    }
    if (state == "find") {
        ShowFindReplace(false);
        // A live query, so the capture carries the match count and the
        // highlight, like the mac walk's find state.
        find_bar_.SetSearchText(L"list");
        RefreshFindResults(false);
    } else if (state == "edit") {
        SetEdit(true);
        // The picture must not depend on what the find state's scroll
        // left behind: re-derive the pane's highlight.
        UpdateOutlineActive();
        char line[128];
        snprintf(line, sizeof(line), "qa outline row after edit=%d visible=%d",
                 outline_.Active(), outline_.IsVisible() ? 1 : 0);
        QALogLine(line);
    } else if (state == "outline") {
        if (!IsOutlineVisible()) ToggleOutline();
        UpdateOutlineActive();
        char line[128];
        snprintf(line, sizeof(line),
                 "qa outline row after outline=%d visible=%d",
                 outline_.Active(), outline_.IsVisible() ? 1 : 0);
        QALogLine(line);
    } else if (state == "source") {
        if (!IsSourceView()) ToggleSourceView();
        // The source view always carries the line-number column, so the
        // walk logs how many source lines it numbers: a column that went
        // missing fails on the count instead of passing as a quiet frame.
        size_t lines = 1;
        for (const char c : buffer_.Text()) {
            if (c == '\n') ++lines;
        }
        char line[96];
        snprintf(line, sizeof(line), "qa source: lines=%zu", lines);
        QALogLine(line);
    } else if (state == "lines-on") {
        // The rendered page with the shared line-number column on, reached
        // the way the reader reaches it: the stored value is written, read
        // back through the same load the app runs at startup, and only
        // then drawn. The state holds the setting for its own frame alone;
        // QAAdvance puts the stored default back before the next state.
        // The fixture is the walk's own showcase page, so the frame shows
        // the numbered text at the top and the count is many lines, not
        // one or two.
        if (IsSourceView()) ToggleSourceView();
        settings_.documentLineNumbers = true;
        SaveSettings(settings_);
        settings_ = LoadSettings();
        renderer_.SetDocumentLineNumbers(settings_.documentLineNumbers);
        qa_line_numbers_on_ = true;
        scrollY_ = 0.0f;
        StopScrollAnimation();
        UpdateScrollInfo();
        if (renderer_inited_ && dw_factory_ && rt_) {
            const D2D1_SIZE_F size = rt_->GetSize();
            totalH_ = renderer_.Measure(doc_, size.width, 0.0f);
        }
        ForceRepaintNow();
        // The number of marks the column drew: zero means the setting did
        // not reach the frame, which the picture alone would not say.
        char line[128];
        snprintf(line, sizeof(line), "qa lines-on: lines=%u",
                 renderer_.LineNumbersDrawn());
        QALogLine(line);
    } else if (state == "lower" || state == "end" || state == "tail" ||
               state == "tail2") {
        // The lower half of the page and its foot, and the foot the
        // guideline review added: the deep nesting, the long unbroken
        // tokens, the wide table and the long code block, the parts
        // the states above cannot photograph. The source state leaves
        // the raw view on, so the picture goes back to the rendered
        // page first (the toggle rebuilds the layout in one pass); the
        // jump anchors to a heading's own offset a fixed drop below
        // the top, so both platforms frame the same content even
        // though their bars and metrics differ a little.
        if (IsSourceView()) ToggleSourceView();
        int heading = 10;   // tail2: the long code block
        float drop = 24.0f;
        if (state == "lower") {
            heading = 2;
            drop = 96.0f;
        } else if (state == "end") {
            heading = 5;
            drop = 96.0f;
        } else if (state == "tail") {
            heading = 8;
        }
        if (heading < static_cast<int>(outline_items_.size())) {
            int blkIdx = layout_cache_.BlockForOffset(
                outline_items_[heading].offset);
            if (blkIdx >= 0) {
                const auto& blocks = layout_cache_.Blocks();
                float target = blocks[blkIdx].y - drop;
                if (target < 0.0f) target = 0.0f;
                scrollY_ = ClampScroll(target);
                StopScrollAnimation();
                UpdateScrollInfo();
                Repaint();
            }
        }
    } else if (state == "csv-pinned") {
        // Excel's frozen first row, the same picture the mac walk takes:
        // a data file scrolled past its header so the band stands at the
        // pane's top edge over the body. The state reads its own file, so
        // it does not depend on what the shared state left behind.
        std::wstring dir;
        const size_t slash = file_path_.find_last_of(L"\\/");
        if (slash != std::wstring::npos) {
            dir = file_path_.substr(0, slash + 1);
        }
        const std::wstring path = dir + L"table-long.csv";
        std::ifstream f(path.c_str(), std::ios::binary);
        if (f.is_open()) {
            std::stringstream ss;
            ss << f.rdbuf();
            LoadDocumentText(ss.str(), path);
            // The state reads its own file, so it also sets its own mode: a
            // table document no longer opens read only by itself (plan
            // 2026-11-29, slice 1), and the state before this one leaves edit
            // mode on. The picture is the reading one, exactly as the mac
            // walk's OpenPath draws it.
            if (editing_) SetEdit(false);
            // The measure runs in the paint, so a scroll here would clamp
            // against the height the previous document left behind: measure
            // the page that was just loaded, then ask for the scroll the
            // picture is supposed to show.
            if (renderer_inited_ && dw_factory_ && rt_) {
                const D2D1_SIZE_F size = rt_->GetSize();
                totalH_ = renderer_.Measure(doc_, size.width, 0.0f);
            }
            scrollY_ = ClampScroll(260.0f);
            StopScrollAnimation();
            UpdateScrollInfo();
            Repaint();
        }
        char line[160];
        snprintf(line, sizeof(line),
                 "qa csv-pinned: scroll=%.0f editing=%d",
                 (double)scrollY_, editing_ ? 1 : 0);
        QALogLine(line);
    } else if (state == "json-tree" || state == "json-find") {
        // A .json tree, with one node folded: the json-tree state is the
        // picture of the tree and its disclosure marks, and json-find adds
        // the search that must not count the folded subtree. Both open
        // their own file, the twin of the mac walk's states.
        std::wstring dir;
        const size_t slash = file_path_.find_last_of(L"\\/");
        if (slash != std::wstring::npos) {
            dir = file_path_.substr(0, slash + 1);
        }
        const std::wstring path = dir + L"json-tree.json";
        std::ifstream f(path.c_str(), std::ios::binary);
        if (f.is_open()) {
            std::stringstream ss;
            ss << f.rdbuf();
            LoadDocumentText(ss.str(), path);
            if (renderer_inited_ && dw_factory_ && rt_) {
                const D2D1_SIZE_F size = rt_->GetSize();
                totalH_ = renderer_.Measure(doc_, size.width, 0.0f);
            }
            // Fold the hosts array, so one subtree is gone from the page
            // and from everything Find may search. The state is set, not
            // flipped: json-find runs after json-tree in the same walk, and
            // a flip would open what the state before it closed.
            controller_.SetJsonNodeCollapsed("/hosts", true);
            OnReparseTimer();
            if (state == "json-find") {
                ShowFindReplace(false);
                find_bar_.SetSearchText(L"Viborg");
                RefreshFindResults(false);
            }
            scrollY_ = 0.0f;
            StopScrollAnimation();
            UpdateScrollInfo();
            Repaint();
        }
        char line[192];
        snprintf(line, sizeof(line),
                 "qa %s: matches=%zu rows=%zu visible=%d",
                 state.c_str(), find_bar_.state().MatchCount(),
                 doc_.nodes.size(), find_bar_.IsVisible() ? 1 : 0);
        QALogLine(line);
    } else if (state == "csv-find") {
        // Find inside a table document: a word that is plainly in a cell,
        // with the bar open and the match count in the log. The state
        // opens its own file, the twin of the mac walk's state, so the
        // picture and the logged count prove the search sees cell text.
        std::wstring dir;
        const size_t slash = file_path_.find_last_of(L"\\/");
        if (slash != std::wstring::npos) {
            dir = file_path_.substr(0, slash + 1);
        }
        const std::wstring path = dir + L"table-long.csv";
        std::ifstream f(path.c_str(), std::ios::binary);
        if (f.is_open()) {
            std::stringstream ss;
            ss << f.rdbuf();
            LoadDocumentText(ss.str(), path);
            if (renderer_inited_ && dw_factory_ && rt_) {
                const D2D1_SIZE_F size = rt_->GetSize();
                totalH_ = renderer_.Measure(doc_, size.width, 0.0f);
            }
            // The query is a city in the second data row, in a cell near
            // the top of the page, so the match is in the frame.
            ShowFindReplace(false);
            find_bar_.SetSearchText(L"Copenhagen");
            RefreshFindResults(false);
            scrollY_ = 0.0f;
            StopScrollAnimation();
            UpdateScrollInfo();
            Repaint();
        }
        // The row numbers the CSV table now carries: the count and the
        // first and last source line, so a table that lost its column, or
        // renumbered a filtered set from one, fails on the numbers.
        size_t rows = 0;
        uint32_t firstLine = 0;
        uint32_t lastLine = 0;
        for (const Node& node : doc_.nodes) {
            if (node.block != BlockKind::Table) continue;
            rows = node.rows.size();
            if (!node.rows.empty()) {
                firstLine = node.rows.front().sourceLine;
                lastLine = node.rows.back().sourceLine;
            }
            break;
        }
        char line[224];
        snprintf(line, sizeof(line),
                 "qa csv-find: matches=%zu visible=%d rows=%zu first=%u "
                 "last=%u",
                 find_bar_.state().MatchCount(),
                 find_bar_.IsVisible() ? 1 : 0, rows, firstLine, lastLine);
        QALogLine(line);
    } else if (state == "csv-edit" || state == "json-edit") {
        // The pixels of an edit in progress (plan 2026-11-29, section 7.2),
        // the twin of the mac states. Each opens its own file and sets its
        // own mode, so the frame never depends on what the state before it
        // left behind. The trace carries a count on either side of the edit,
        // so a state whose edit silently stopped happening fails the smoke
        // on the numbers instead of passing as a quiet frame.
        std::wstring dir;
        const size_t slash = file_path_.find_last_of(L"\\/");
        if (slash != std::wstring::npos) {
            dir = file_path_.substr(0, slash + 1);
        }
        const bool isJson = state == "json-edit";
        // The find state before this one in the walk leaves its bar open on
        // a query that no longer names anything here.
        if (find_bar_.IsVisible()) CloseFindBar();
        const std::wstring path = dir + (isJson ? L"json-tree.json"
                                               : L"table-long.csv");
        std::ifstream f(path.c_str(), std::ios::binary);
        if (f.is_open()) {
            std::stringstream ss;
            ss << f.rdbuf();
            LoadDocumentText(ss.str(), path);
            if (renderer_inited_ && dw_factory_ && rt_) {
                const D2D1_SIZE_F size = rt_->GetSize();
                totalH_ = renderer_.Measure(doc_, size.width, 0.0f);
            }
            // The state sets its own mode, so the frame never depends on
            // what the state before it left behind: reading first, then the
            // edit toggle, which is the way a reader lands here. A .json
            // enters its source view from the mode hook, in both
            // directions, so one toggle is enough.
            if (editing_) SetEdit(false);
            SetEdit(true);
            scrollY_ = 0.0f;
            StopScrollAnimation();
            UpdateScrollInfo();
        }
        if (isJson) {
            // The edit happens in the source view (owner decision,
            // 2026-11-30): entering edit mode put the .json here, and the
            // typed characters are plain bytes into the file. The frame
            // photographs that view, and the logged growth is the buffer's,
            // so a state whose edit stopped happening logs a zero delta.
            const std::string& text = buffer_.Text();
            const size_t at = text.find("\"Odense\"");
            const uint32_t caret = static_cast<uint32_t>(
                at == std::string::npos ? 1 : at + 7);
            const size_t bytesBefore = buffer_.Length();
            sel_.Collapse({caret});
            controller_.InsertSourceText("zz");
            OnReparseTimer();
            UpdateCaretPosition();
            Repaint();
            char line[192];
            snprintf(line, sizeof(line),
                     "qa json-edit: chars=%zu rows=%zu bytes=%zu->%zu",
                     buffer_.Length() - bytesBefore, doc_.nodes.size(),
                     bytesBefore, buffer_.Length());
            QALogLine(line);
        } else {
            // The caret goes to the end of a named cell's text: row 2 (the
            // record whose first field is "Office 02"), column 1, the city.
            // The two typed characters are what the frame photographs, and
            // the count that is logged is the cell's own growth, so a state
            // whose edit stopped happening logs zero and fails the smoke.
            size_t rows = 0;
            uint32_t caret = 0;
            size_t cellBefore = 0;
            for (const Node& node : doc_.nodes) {
                if (node.block != BlockKind::Table) continue;
                rows = node.rows.size();
                if (node.rows.size() > 2 && node.rows[2].cells.size() > 1) {
                    const TableCell& cell = node.rows[2].cells[1];
                    caret = cell.srcEnd;
                    cellBefore = cell.text.size();
                }
                break;
            }
            sel_.Collapse({caret});
            desiredX_ = -1.0f;
            controller_.InsertTableCellText("zz");
            OnReparseTimer();
            size_t cellAfter = cellBefore;
            for (const Node& node : doc_.nodes) {
                if (node.block != BlockKind::Table) continue;
                if (node.rows.size() > 2 && node.rows[2].cells.size() > 1) {
                    cellAfter = node.rows[2].cells[1].text.size();
                }
                break;
            }
            UpdateCaretPosition();
            Repaint();
            const size_t typed = cellAfter > cellBefore ? cellAfter - cellBefore : 0;
            char line[192];
            snprintf(line, sizeof(line),
                     "qa csv-edit: chars=%zu rows=%zu cell=%zu->%zu", typed,
                     rows, cellBefore, cellAfter);
            QALogLine(line);
        }
    } else if (state == "json-return") {
        // The JSON page in both directions, the regression of 2026-11-30:
        // the tree while reading, the source view while editing, and the
        // tree again when edit mode leaves. The trace carries the view flag
        // at each of the three moments, so a source view that outlives the
        // mode fails on the numbers; the frame is the tree it returned to.
        std::wstring dir;
        const size_t slash = file_path_.find_last_of(L"\\/");
        if (slash != std::wstring::npos) {
            dir = file_path_.substr(0, slash + 1);
        }
        const std::wstring path = dir + L"json-tree.json";
        std::ifstream f(path.c_str(), std::ios::binary);
        size_t rows = 0;
        int view = 0;
        int edit = 0;
        int back = 0;
        if (f.is_open()) {
            std::stringstream ss;
            ss << f.rdbuf();
            LoadDocumentText(ss.str(), path);
            if (editing_) SetEdit(false);
            for (const Node& node : doc_.nodes) {
                if (node.block == BlockKind::JsonRow) ++rows;
            }
            view = source_view_ ? 1 : 0;
            SetEdit(true);
            edit = source_view_ ? 1 : 0;
            SetEdit(false);
            back = source_view_ ? 1 : 0;
            if (renderer_inited_ && dw_factory_ && rt_) {
                const D2D1_SIZE_F size = rt_->GetSize();
                totalH_ = renderer_.Measure(doc_, size.width, 0.0f);
            }
            scrollY_ = 0.0f;
            StopScrollAnimation();
            UpdateScrollInfo();
            Repaint();
        }
        char line[160];
        snprintf(line, sizeof(line),
                 "qa json-return: rows=%zu view=%d edit=%d back=%d", rows,
                 view, edit, back);
        QALogLine(line);
    } else if (state == "diagram-sequence" || state == "diagram-gantt" ||
               state == "diagram-pie" || state == "diagram-state" ||
               state == "diagram-pie-uneven" ||
               state == "diagram-pie-many") {
        // One state per diagram kind, plus the two pie shapes the percent
        // labels have to survive (four uneven slices, and more slices than
        // the twelve colour palette), each on a page that holds that
        // diagram and nothing else. The layout showcase has only a
        // flowchart, and adding the other kinds to it would move the
        // heading anchors the lower states scroll to. The pages live
        // outside tests/fixtures/parity, which is the only place the
        // layout dump goldens read, so no stored golden moves. A page
        // with one block also keeps the frame honest: if a painter stops
        // drawing, the picture below its heading is empty.
        if (IsSourceView()) ToggleSourceView();
        if (editing_) SetEdit(false);
        std::wstring dir;
        const size_t slash = file_path_.find_last_of(L"\\/");
        if (slash != std::wstring::npos) {
            dir = file_path_.substr(0, slash + 1);
        }
        const wchar_t* file = L"diagram-sequence.md";
        if (state == "diagram-gantt") file = L"diagram-gantt.md";
        else if (state == "diagram-pie") file = L"diagram-pie.md";
        else if (state == "diagram-state") file = L"diagram-state.md";
        else if (state == "diagram-pie-uneven") file = L"diagram-pie-uneven.md";
        else if (state == "diagram-pie-many") file = L"diagram-pie-many.md";
        const std::wstring path = dir + file;
        std::ifstream f(path.c_str(), std::ios::binary);
        if (f.is_open()) {
            std::stringstream ss;
            ss << f.rdbuf();
            LoadDocumentText(ss.str(), path);
            if (renderer_inited_ && dw_factory_ && rt_) {
                const D2D1_SIZE_F size = rt_->GetSize();
                totalH_ = renderer_.Measure(doc_, size.width, 0.0f);
            }
            // The page's own top is where the state was asked to look.
            scrollY_ = 0.0f;
            StopScrollAnimation();
            UpdateScrollInfo();
            ForceRepaintNow();
        }
        char line[160];
        snprintf(line, sizeof(line), "qa %s: headings=%zu scroll=%.0f",
                 state.c_str(), outline_items_.size(), (double)scrollY_);
        QALogLine(line);
    } else if (state == "welcome-dark") {
        // The home screen at night, the twin of the mac state of the same
        // name. The screen carries its own branded palette, so this is
        // the only way to see that the dark set is actually applied.
        SetThemeMode(theme::ThemeMode::Dark);
        // The screen, not LoadSampleDoc: that one clears the buffer, and
        // the states after this one print and type into the document.
        welcome_mode_ = true;
        InvalidateCommandStates();
        welcome_.SetRecentFiles(settings_.recentFiles);
        if (rt_) {
            const D2D1_SIZE_F size = rt_->GetSize();
            welcome_.Layout(size.width, size.height);
        }
        ForceRepaintNow();
        QALogLine("qa welcome-dark");
    } else if (state == "dark") {
        // The dark appearance, the twin of the mac walk's "dark" state.
        // The mac state returns to the top of the page and out of source
        // view first, so this does the same: the two pictures have to
        // show the same place, or the comparison fails on the scroll
        // position rather than on the appearance.
        if (source_view_) ToggleSourceView();
        scrollY_ = 0.0f;
        StopScrollAnimation();
        UpdateScrollInfo();
        SetThemeMode(theme::ThemeMode::Dark);
        ForceRepaintNow();
        char line[120];
        snprintf(line, sizeof(line), "qa dark: appearance=%d page=%.3f",
                 static_cast<int>(appearance_),
                 static_cast<double>(page_palette_.pageBg.r));
        QALogLine(line);
    } else if (state == "print-pages") {
        // Pagination without a printer, the same numbers the mac walk
        // reports: the fixed A4 page, the shared layout at the width the
        // page leaves for text, the cut, and the item count of the first two
        // pages. The printer's own paper differs from this one; the model and
        // the cut do not.
        layout::PrintPage page;
        std::shared_ptr<const layout::DocumentLayout> laid;
        if (renderer_inited_ && dw_factory_) {
            laid = renderer_.PrintLayout(doc_, page.ContentWidth());
        }
        const std::vector<layout::PrintBand> bands =
            laid ? layout::PaginateDocument(*laid, page)
                 : std::vector<layout::PrintBand>();
        size_t items1 = 0;
        size_t items2 = 0;
        if (laid && !bands.empty()) {
            items1 = layout::SliceForBand(laid->list, bands[0]).items.size();
            if (bands.size() > 1) {
                items2 =
                    layout::SliceForBand(laid->list, bands[1]).items.size();
            }
        }
        int wrote = 0;
        const char* pdfPath = getenv("MARKDOWNIT_QA_PDF");
        if (pdfPath != nullptr && *pdfPath != '\0' && laid &&
            !bands.empty()) {
            // The print bands themselves through the shared writer, page
            // for page. The mac walk writes its file with AppKit; the
            // numbers that follow stay the same either way.
            print_pdf::WriteReport report;
            const std::string bytes =
                print_pdf::WriteBytes(*laid, page, bands, &report);
            FILE* file = fopen(pdfPath, "wb");
            if (file != nullptr) {
                const size_t written =
                    fwrite(bytes.data(), 1, bytes.size(), file);
                fclose(file);
                if (!bytes.empty() && written == bytes.size() &&
                    report.pages == static_cast<int>(bands.size())) {
                    wrote = 1;
                }
            }
        }
        char line[200];
        snprintf(line, sizeof(line),
                 "qa print-pages: pages=%d items1=%zu items2=%zu top2=%.1f "
                 "width=%.1f height=%.1f wrote=%d",
                 (int)bands.size(), items1, items2,
                 bands.size() > 1 ? (double)bands[1].top : 0.0,
                 (double)page.ContentWidth(), (double)page.ContentHeight(),
                 wrote);
        QALogLine(line);
    } else if (state == "shared") {
        // The shared walk, one capture state per new visible feature
        // (plan, capture parity): the document controller and the
        // shared paths are now what the editing commands run through
        // on both platforms, so the state drives the whole sequence
        // end to end and the capture compares the two results. A line
        // typed below the showcase's first table, the typed words
        // bolded, the "A table" heading moved one level up and a row
        // inserted under the table's own last row, all through the
        // same command bodies the ribbon carries.
        if (IsSourceView()) ToggleSourceView();
        SetEdit(true);
        static const char kTypedWords[] = "A line the shared walk typed";
        const size_t kTypedLen = sizeof(kTypedWords) - 1;
        const std::string text(buffer_.Text());
        const size_t third = text.find("| Third");
        const size_t rowEnd = (third == std::string::npos)
            ? std::string::npos : text.find('\n', third);
        const size_t headAt = text.find("### A table");
        if (third != std::string::npos &&
                rowEnd != std::string::npos &&
                headAt != std::string::npos) {
            const uint32_t typedAt =
                static_cast<uint32_t>(rowEnd + 1);
            // Type the line right below the table, through the same
            // edit controller the keyboard path drives.
            sel_.anchor = {typedAt};
            sel_.active = {typedAt};
            pending_run_active_ = false;
            pending_run_suffix_bytes_ = 0;
            editor_.InsertText(kTypedWords);
            OnBufferChanged();
            // Bold them through the ribbon's own command.
            sel_.anchor = {typedAt};
            sel_.active = {typedAt + static_cast<uint32_t>(kTypedLen)};
            ToggleBold();
            // The heading the table sits under, one level up. The
            // showcase spells it level 3, so level 2 applies on both
            // sides: the ribbon's own toggle resolves only when the
            // current level equals the pressed one.
            sel_.Collapse({static_cast<uint32_t>(headAt + 3)});
            SetHeading(2);
            // A row under the table's own last row, through the
            // table command family. The offsets above moved, so the
            // row is found again in the fresh text.
            const std::string after(buffer_.Text());
            const size_t thirdAfter = after.find("| Third");
            if (thirdAfter != std::string::npos) {
                sel_.Collapse({static_cast<uint32_t>(thirdAfter + 2)});
                AddTableRow(true);
            }
            // Leave the pane without a selection band, the way the
            // other edit states do.
            sel_.Collapse({typedAt});
            UpdateCaretPosition();
            char line[128];
            snprintf(line, sizeof(line),
                     "qa shared: bytes=%zu caret=%u editing=%d",
                     buffer_.Text().size(), sel_.active.offset,
                     editing_ ? 1 : 0);
            QALogLine(line);
        } else {
            QALogLine("qa shared: showcase anchors missing");
        }
        // Frame the shared ground: the heading, the table with its
        // fresh row and the typed line below, anchored the way the
        // lower states anchor.
        int heading = 3;
        float drop = 24.0f;
        if (heading < static_cast<int>(outline_items_.size())) {
            int blkIdx = layout_cache_.BlockForOffset(
                outline_items_[heading].offset);
            if (blkIdx >= 0) {
                const auto& blocks = layout_cache_.Blocks();
                float target = blocks[blkIdx].y - drop;
                if (target < 0.0f) target = 0.0f;
                scrollY_ = ClampScroll(target);
                StopScrollAnimation();
                UpdateScrollInfo();
                Repaint();
            }
        }
    }

    // A blinking caret is a coin toss in a still picture; park it so
    // every capture is in the same phase on both platforms.
    HidePaintedCaret();

    // The document rectangle in screen pixels with a top-left origin:
    // the capture script crops the picture to the part the two
    // platforms share.
    RECT rc = {0, 0, 0, 0};
    POINT origin = {0, 0};
    if (settingsState && qa_settings_window_) {
        RECT client = {};
        GetClientRect(qa_settings_window_, &client);
        origin = {client.left, client.top};
        ClientToScreen(qa_settings_window_, &origin);
        rc = client;
    } else if (hwnd_content_) {
        GetClientRect(hwnd_content_, &rc);
        ClientToScreen(hwnd_content_, &origin);
    }
    char line[256];
    snprintf(line, sizeof(line), "qa state ready: %s rect=%ld,%ld,%ld,%ld",
             state.c_str(), origin.x, origin.y,
             rc.right - rc.left, rc.bottom - rc.top);
    QALogLine(line);

    ++qa_index_;
    SetTimer(hwnd_, kQATimerId, 5000, nullptr);
}

void AppWindow::ProcessPendingFile() {
    if (pending_file_.empty()) return;
    std::wstring path;
    path.swap(pending_file_);
    OpenFile(path);
}

void AppWindow::MarkDirty() {
    if (!dirty_) {
        dirty_ = true;
        UpdateTitleBar();
    }
}

void AppWindow::ClearDirty() {
    if (dirty_) {
        dirty_ = false;
        UpdateTitleBar();
    }
}

void AppWindow::UpdateTitleBar() {
    std::wstring title = L"MarkDownIt";
    if (!file_path_.empty()) {
        size_t slash = file_path_.find_last_of(L"\\/");
        std::wstring base = (slash != std::wstring::npos)
            ? file_path_.substr(slash + 1) : file_path_;
        title = L"MarkDownIt - " + base;
    }
    if (dirty_) title = L"*" + title;
    SetWindowTextW(hwnd_, title.c_str());
}

bool AppWindow::DoSave(const std::wstring& path) {
    // A .json body that no longer parses is refused with the parser's own
    // error, line and column included (decision D4). The window stays open
    // and the edit stays in the buffer, so the reader can repair it: the
    // promise is that MarkDownIt never writes a broken .json over a good
    // file.
    std::string refusal;
    if (!controller_.CanSave(&refusal)) {
        MessageBoxW(hwnd_, ImeUtf8ToWide(refusal).c_str(),
                    L"Save refused", MB_OK | MB_ICONWARNING);
        return false;
    }
    // The bytes for the disk: fence taken away, BOM and line ends put
    // back (controller_.BytesForSaving).
    const std::string out = controller_.BytesForSaving();

    // Atomic save: write to temp file in same directory, then rename.
    std::wstring tempPath = path + L".mdtmp";

    // Suspend the file watcher during save so our own write doesn't trigger reload.
    watcher_.Stop();

    FILE* fp = nullptr;
    if (_wfopen_s(&fp, tempPath.c_str(), L"wb") != 0 || !fp) {
        watcher_.Start(hwnd_, file_path_);
        return false;
    }
    if (fwrite(out.data(), 1, out.size(), fp) != out.size()) {
        // Partial write (disk full etc.): do not rename over the target.
        fclose(fp);
        DeleteFileW(tempPath.c_str());
        watcher_.Start(hwnd_, file_path_);
        return false;
    }
    fflush(fp);
    fclose(fp);

    // MoveFileEx with MOVEFILE_REPLACE_EXISTING for atomic replace.
    BOOL ok = MoveFileExW(tempPath.c_str(), path.c_str(),
        MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
    if (!ok) {
        // Try to delete the temp file.
        DeleteFileW(tempPath.c_str());
        watcher_.Start(hwnd_, file_path_);
        return false;
    }

    // Restart watcher. The stamp it starts from is the file this save
    // just wrote, so the write does not come back as a change on disk.
    if (!file_path_.empty()) {
        watcher_.Start(hwnd_, file_path_);
        file_watch_.Remember(CurrentFileStamp(file_path_));
    }

    ClearDirty();
    return true;
}

bool AppWindow::Save() {
    if (file_path_.empty()) return SaveAs();
    return DoSave(file_path_);
}

bool AppWindow::SaveAs() {
    std::wstring path = SaveDialog();
    if (path.empty()) return false;
    file_path_ = path;
    renderer_.SetBaseDir(imagepath::DirectoryOf(ImeWideToUtf8(path)));
    UpdateTitleBar();
    bool ok = DoSave(path);
    if (ok) watcher_.Start(hwnd_, file_path_);
    return ok;
}

// File > Print. The modern flow first: Ctrl+P opens the system print
// dialog through the Windows.Graphics.Printing contract (print_winrt),
// with the panel's own preview pane fed page by page from the shared
// page model, the shared cut and the shared band painter. When the
// contract is not usable, MARKDOWNIT_NO_MODERN_PRINT is set or the
// dialog cannot open, the classic panel below stands in: the same page
// model and the same cut, one path through the printer DC. The mac panel
// shows its own pages inside AppKit; that stays the ledgered difference
// of the ports. Cancelling is not an error, and printing never changes
// the document or the view. A print job that fails with a reason puts it
// on screen: a job that dies quietly reads as "this app cannot print".
//
// The office helper below (OfficeUtf8ToWide) lives beside the export
// handlers; it is declared here because Print comes first in the file
// and the compiler reads top to bottom.
static std::wstring OfficeUtf8ToWide(const std::string& text);
void AppWindow::Print() {
    std::wstring title = L"MarkDownIt";
    if (!file_path_.empty()) {
        const size_t slash = file_path_.find_last_of(L"\\/");
        title = (slash == std::wstring::npos) ? file_path_
                                              : file_path_.substr(slash + 1);
    }
    if (print_winrt::ModernPrintEnabled()) {
        // The builder answers the contract's paginate requests on this
        // thread, inside this window's message loop: the description
        // from the dialog becomes a shared PrintPage, the page's width
        // walks the printer layout, the cut gives the bands.
        print_winrt::DialogInputs inputs;
        inputs.title = title;
        inputs.build = [this](print_winrt::PageBuild* pb) {
            pb->page = layout::PrintPageFromDescription(
                pb->sheetWidth, pb->sheetHeight, pb->imageableX,
                pb->imageableY, pb->imageableW, pb->imageableH);
            if (!(pb->page.ContentWidth() > 0.0f) ||
                !(pb->page.ContentHeight() > 0.0f)) {
                pb->ok = false;
                return;
            }
            auto laid =
                renderer_.PrintLayout(doc_, pb->page.ContentWidth());
            if (!laid) {
                pb->ok = false;
                return;
            }
            pb->bands = layout::PaginateDocument(*laid, pb->page);
            pb->laid = std::move(laid);
            pb->ok = !pb->bands.empty();
        };
        if (print_winrt::ShowPrintDialog(hwnd_, inputs)) return;
    }
    std::string message;
    if (!print_win::PrintDocument(hwnd_, renderer_, dw_factory_, doc_,
                                  title, &message) &&
        !message.empty()) {
        MessageBoxW(hwnd_, OfficeUtf8ToWide(message).c_str(),
                    L"MarkDownIt - Udskrift", MB_ICONWARNING);
    }
}

std::wstring AppWindow::SaveDialog() {
    wchar_t szFile[MAX_PATH] = {};
    OPENFILENAMEW ofn = {};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwnd_;
    ofn.lpstrFile = szFile;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrFilter = L"Markdown (*.md)\0*.md\0Mermaid (*.mmd;*.mermaid)\0*.mmd;*.mermaid\0SVG (*.svg)\0*.svg\0CSV tables (*.csv;*.tsv)\0*.csv;*.tsv\0All Files (*.*)\0*.*\0";
    ofn.lpstrDefExt = L"md";
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;
    if (file_path_.empty()) {
        ofn.lpstrFileTitle = nullptr;
    } else {
        // Pre-fill with current path.
        wcscpy_s(szFile, MAX_PATH, file_path_.c_str());
    }
    if (GetSaveFileNameW(&ofn)) return szFile;
    return {};
}

// Save dialog for an export: the same shape as SaveDialog, with the
// export's own filter, extension and a default name derived from the
// current document. OFN_OVERWRITEPROMPT makes the dialog ask before an
// existing file is replaced.
std::wstring AppWindow::ExportSaveDialog(const wchar_t* filter, const wchar_t* defExt,
                                        const std::wstring& defaultName) {
    wchar_t szFile[MAX_PATH] = {};
    OPENFILENAMEW ofn = {};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwnd_;
    ofn.lpstrFile = szFile;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrFilter = filter;
    ofn.lpstrDefExt = defExt;
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;
    if (!defaultName.empty() && defaultName.size() < static_cast<size_t>(MAX_PATH)) {
        wcscpy_s(szFile, MAX_PATH, defaultName.c_str());
    }
    if (GetSaveFileNameW(&ofn)) return szFile;
    return {};
}

// Default target for an export of the current document: the document's own
// path with the export's extension instead of the markdown one, so the
// dialog opens beside the file the user is editing. A document with no
// file on disk gets "document" plus the extension.
std::wstring AppWindow::ExportDefaultName(const wchar_t* ext) const {
    if (!file_path_.empty()) {
        // Replace the markdown extension, and only that one: a dot in a
        // directory name stays part of the path.
        std::wstring base = file_path_;
        const size_t dot = base.find_last_of(L'.');
        const size_t slash = base.find_last_of(L"\\/");
        if (dot != std::wstring::npos &&
            (slash == std::wstring::npos || dot > slash)) {
            base = base.substr(0, dot);
        }
        if (!base.empty()) return base + ext;
    }
    return L"document" + std::wstring(ext);
}

int AppWindow::PromptSaveDiscardCancel() {
    return MessageBoxW(hwnd_,
        L"The document has unsaved changes. Save before continuing?",
        L"MarkDownIt", MB_YESNOCANCEL | MB_ICONQUESTION);
}

void AppWindow::OnClose() {
    if (dirty_) {
        int result = PromptSaveDiscardCancel();
        if (result == IDCANCEL) return;
        if (result == IDYES) {
            if (!Save()) return; // save failed or cancelled, don't close
        }
        // IDNO: discard, proceed to close
    }
    DestroyWindow(hwnd_);
}

void AppWindow::ShowTableFilterMenu(std::size_t column) {
    if (!controller_.InTableDocument()) return;
    const std::vector<csvdoc::FilterMenuItem> items = csvdoc::FilterMenu(
        buffer_.Text(), ImeWideToUtf8(file_path_), column,
        controller_.tableFilters(), 40);
    if (items.empty()) return;

    HMENU menu = CreatePopupMenu();
    if (!menu) return;
    // Item ids start at one: TrackPopupMenu answers zero when the reader
    // clicks away, and that means the filter stays as it is.
    for (std::size_t i = 0; i < items.size(); ++i) {
        const csvdoc::FilterMenuItem& item = items[i];
        // A separator sits above the first value, it does not replace it.
        if (item.separator) {
            AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        }
        const std::wstring label = textenc::Utf8ToWide(item.label);
        AppendMenuW(menu, MF_STRING | (item.checked ? MF_CHECKED : 0),
                    static_cast<UINT_PTR>(i + 1), label.c_str());
    }
    POINT at{};
    GetCursorPos(&at);
    const UINT_PTR picked = TrackPopupMenu(
        menu, TPM_RETURNCMD | TPM_LEFTALIGN | TPM_TOPALIGN | TPM_RIGHTBUTTON,
        at.x, at.y, 0, hwnd_, nullptr);
    DestroyMenu(menu);
    if (picked == 0 || picked > items.size()) return;

    const csvdoc::FilterMenuItem& item = items[picked - 1];
    if (item.prompt) {
        // A typed filter: the rows whose cell contains the text. This is how
        // a reader reaches a value the menu does not list, and how they ask
        // for a part of one.
        FilterPromptState prompt;
        prompt.text = ImeUtf8ToWide(item.query);
        const INT_PTR answered = DialogBoxParamW(
            GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDD_FILTER_PROMPT),
            hwnd_, FilterPromptProc, reinterpret_cast<LPARAM>(&prompt));
        if (answered != IDOK || !prompt.accepted) return;
        controller_.SetTableFilter(column, ImeWideToUtf8(prompt.text),
                                   /*exact=*/false);
    } else if (item.clear) {
        controller_.SetTableFilter(column, std::string());
    } else {
        controller_.SetTableFilter(column, item.query, item.exact);
    }
    // The filter changes the node list, so the document is parsed again and
    // the page redraws from it.
    OnReparseTimer();
}

void AppWindow::NewDocument() {
    if (dirty_) {
        int result = PromptSaveDiscardCancel();
        if (result == IDCANCEL) return;
        if (result == IDYES) {
            if (!Save()) return; // save failed or cancelled, keep document
        }
        // IDNO: discard changes, continue with the new document
    }
    // Exit edit mode like OpenFile does: destroys the caret and
    // invalidates the ribbon format state.
    if (editing_) SetEdit(false);
    // Empty path means untitled: nothing watched, Save falls back to
    // Save As, title shows no file name (LoadDocumentText handles all
    // of this: buffer swap, view reset, watcher, title).
    LoadDocumentText("", L"");
    // A new document is for writing; enter edit mode so the caret is
    // ready without a trip to the Edit toggle first.
    SetEdit(true);
}

void AppWindow::ShowRecentDocuments() {
    // The find bar belongs to a document, and this page has none: a
    // search field over the recent files searches nothing.
    if (find_bar_.IsVisible()) CloseFindBar();
    // Same guard as NewDocument: do not silently drop unsaved edits
    // just because the user wants to see the recents view.
    if (dirty_) {
        int result = PromptSaveDiscardCancel();
        if (result == IDCANCEL) return;
        if (result == IDYES) {
            if (!Save()) return; // save failed or cancelled, keep document
        }
        // IDNO: discard changes, continue to the recents view
    }
    if (editing_) SetEdit(false);
    LoadSampleDoc();
}

void AppWindow::SetEdit(bool on) {
    editing_ = on;
    // The document controller gates its own command bodies: keep its
    // edit flag in step, so a family command in read mode is a no-op
    // there too.
    controller_.SetEditing(on);
    // A .json document is edited in the source view and read as its tree
    // (owner decision, 2026-11-30). The controller owns the rule, the view
    // is the shell's, so it is applied here once and in both directions:
    // entering edit mode enters the bytes, leaving it goes back to the tree.
    SetSourceView(controller_.SourceViewForMode(source_view_));
    // The layout follows the mode: reading draws the blank line next
    // to a list as a thin strip, editing keeps its full line. The next
    // paint re-measures and picks the new height up.
    renderer_.SetEditing(on);
    // Find works in every view, but Replace only makes sense where the
    // document can change. Re-gate whenever edit mode flips, so a bar left
    // open across the toggle greys the two buttons out (guide 4).
    find_bar_.SetReplaceEnabled(editing_);
    if (!on && caret_visible_) {
        HidePaintedCaret();
    }
    // The previous focus was the ribbon or find control. Return it here so
    // WM_SETFOCUS can synchronously establish has_focus_ before layout and
    // caret work. The final focus restoration below happens after ribbon
    // invalidation, so framework property callbacks cannot steal it again.
    // Invalidate the Edit toggle and all format buttons so the ribbon
    // re-queries their pressed and enabled state.
    if (g_pRibbonFramework) {
        g_pRibbonFramework->InvalidateUICommand(IDC_CMD_EDIT,
            UI_INVALIDATIONS_PROPERTY, &UI_PKEY_BooleanValue);
        static const UINT toggleCmds[] = {
            IDC_CMD_BOLD, IDC_CMD_ITALIC, IDC_CMD_CODE, IDC_CMD_STRIKE,
            IDC_CMD_H1, IDC_CMD_H2, IDC_CMD_H3,
            IDC_CMD_BULLETS, IDC_CMD_NUMBERING, IDC_CMD_QUOTE,
            IDC_CMD_LINK, IDC_CMD_CLEARFORMAT,
            IDC_CMD_INDENT, IDC_CMD_OUTDENT
        };
        for (auto cmd : toggleCmds) {
            g_pRibbonFramework->InvalidateUICommand(cmd,
                UI_INVALIDATIONS_PROPERTY, &UI_PKEY_Enabled);
            g_pRibbonFramework->InvalidateUICommand(cmd,
                UI_INVALIDATIONS_PROPERTY, &UI_PKEY_BooleanValue);
        }
        // Edit mode gates every mutating command, so the whole ribbon
        // re-asks its enabled state; the file kind and the code block
        // ride along in the same answer.
        InvalidateCommandStates();
        // The marker toggle follows the caret: pressed whenever the
        // selection touches a marker. The BooleanValue query is keyed on
        // the selection, and this path runs on every selection change.
        g_pRibbonFramework->InvalidateUICommand(IDC_CMD_MARK,
            UI_INVALIDATIONS_PROPERTY, &UI_PKEY_Enabled);
        g_pRibbonFramework->InvalidateUICommand(IDC_CMD_MARK,
            UI_INVALIDATIONS_PROPERTY, &UI_PKEY_BooleanValue);
    }
    Repaint();
    if (on) {
        if (hwnd_content_) SetFocus(hwnd_content_);
        ForceRepaintNow();
        EnsureCaretVisible();
        UpdateCaretPosition();
        // Ribbon callbacks can finish after the Execute verb. Retry once.
        if (hwnd_content_) SetTimer(hwnd_content_, 7, 50, nullptr);
    } else if (hwnd_content_) {
        KillTimer(hwnd_content_, 7);
    }
}
// The format state query lives in the document controller (family 3):
// this shell forwards so the ribbon keeps its local call sites.
FormatState AppWindow::GetFormatState() const {
    return controller_.GetFormatState();
}

// The command state the ribbon reads: the document half comes from the
// shared controller (mode, file kind, caret context, selection, history,
// headings), the window half from this window. Sizing the document does
// not matter here, only what a command could act on.
commands::Context AppWindow::CommandContext() {
    commands::Context ctx = commands::FromDocument(controller_);
    ctx.welcome = welcome_mode_;
    ctx.sourceView = source_view_;
    ctx.findHasQuery = find_bar_.state().HasQuery();
    ctx.canZoomIn = CanZoomIn();
    ctx.canZoomOut = CanZoomOut();
    ctx.wrap = renderer_.Wrap();
    ctx.outlineVisible = IsOutlineVisible();
    ctx.darkMode = appearance_ == theme::Appearance::Dark;
    ctx.lineNumbers = settings_.documentLineNumbers;
    return ctx;
}

// Every command the table carries answers its enabled state from
// CommandContext(), so one invalidation sweep keeps the whole ribbon in
// step with the document, the mode and the file.
void AppWindow::InvalidateCommandStates() {
    if (!g_pRibbonFramework) return;
    for (const commands::CommandSpec& spec : commands::kCommands) {
        if (spec.ribbonId == 0) continue;
        g_pRibbonFramework->InvalidateUICommand(spec.ribbonId,
            UI_INVALIDATIONS_PROPERTY, &UI_PKEY_Enabled);
    }
}

void AppWindow::InvalidateFormatButtons() {
    FormatState fs = GetFormatState();
    // The Code toggle is the block's toggle as well, so the ribbon asks
    // the shared block answer beside the caret's format state, the same
    // answer the mac format bar reads.
    const commands::Context ctx = CommandContext();
    UpdateRibbonFormatState(
        fs, commands::BlockOf(ctx) == commands::BarBlock::Code);
    // Invalidate Undo/Redo enabled state so the buttons reflect whether
    // there is undo/redo history available.
    if (g_pRibbonFramework) {
        // Undo/redo, the table commands, the clipboard and the format
        // family all answer from the caret and the history, so a caret
        // move re-asks the whole ribbon.
        InvalidateCommandStates();
        // The marker toggle follows the caret: pressed whenever the
        // selection touches a marker. The BooleanValue query is keyed on
        // the selection, and this path runs on every selection change.
        g_pRibbonFramework->InvalidateUICommand(IDC_CMD_MARK,
            UI_INVALIDATIONS_PROPERTY, &UI_PKEY_Enabled);
        g_pRibbonFramework->InvalidateUICommand(IDC_CMD_MARK,
            UI_INVALIDATIONS_PROPERTY, &UI_PKEY_BooleanValue);
    }
}

// The inline format family lives in the document controller
// (documentcontroller.cpp, family 3). The strip-all removal engine
// (RemoveAllFormattingInSelection) and the span expansion moved with
// it in the shape they already had as the shared formatting module's
// ClearInlineFormatting; what stays here is the shell that forwards
// to the controller bodies.

// The bold and italic shells: the empty caret pending path and the
// shared marker semantics both live in the controller body
// (DocumentController::ToggleBold / ToggleItalic). The legacy
// Windows shortcut that stripped every bold run from a multi run
// selection is gone on purpose: both ports unified on the shared
// per-run toggle semantics, and ClearFormat kept the strip-all
// engine (the divergence 1 resolution of the controller-extraction
// map, pinned by tests/transcripts/inline_formatting).
void AppWindow::ToggleBold() {
    controller_.ToggleBold();
}

void AppWindow::ToggleItalic() {
    controller_.ToggleItalic();
}

void AppWindow::ToggleStrike() {
    controller_.ToggleStrike();
}

// Code keeps its shell because the whole line branch reads the
// buffer; the branch itself moved with it (the controller body
// answers the fenced block or the shared inline marker pair).
void AppWindow::ToggleCode() {
    controller_.ToggleCode();
}

// Build an in-memory dialog template for the Insert Link dialog.
// This avoids needing a .rc resource file.
static std::vector<BYTE> BuildLinkDialogTemplate() {
    // Align helper: pad to 4-byte boundary.
    auto align = [](std::vector<BYTE>& buf) {
        while (buf.size() % 4 != 0) buf.push_back(0);
    };
    auto pushStr = [](std::vector<BYTE>& buf, const wchar_t* s) {
        while (*s) {
            buf.push_back(static_cast<BYTE>(*s & 0xFF));
            buf.push_back(static_cast<BYTE>(*s >> 8));
            s++;
        }
        buf.push_back(0); buf.push_back(0); // null terminator
    };

    std::vector<BYTE> buf;
    // DLGTEMPLATE
    DWORD style = WS_POPUP | WS_VISIBLE | WS_CAPTION | WS_SYSMENU
                | DS_MODALFRAME | DS_SETFONT;
    pushStr(buf, L"Segoe UI"); // menu (none... actually this is menu field)
    // Wait, DLGTEMPLATE order is: style, exStyle, cdit, x, y, cx, cy
    // Then: menu, class, title, (if DS_SETFONT: fontSize, font)
    // Let me rebuild properly.
    buf.clear();

    // DLGTEMPLATE fields (6 dwords):
    // style
    buf.push_back(style & 0xFF); buf.push_back((style>>8) & 0xFF);
    buf.push_back((style>>16) & 0xFF); buf.push_back((style>>24) & 0xFF);
    // exStyle
    buf.push_back(0); buf.push_back(0); buf.push_back(0); buf.push_back(0);
    // cdit = 4 (label + edit + OK + Cancel buttons). WORD field.
    buf.push_back(4); buf.push_back(0);
    // x, y, cx, cy (in dialog units)
    // cx=200, cy=80
    WORD cx = 200, cy = 80;
    buf.push_back(10); buf.push_back(0);  // x
    buf.push_back(10); buf.push_back(0);  // y
    buf.push_back(cx & 0xFF); buf.push_back(cx >> 8);  // cx
    buf.push_back(cy & 0xFF); buf.push_back(cy >> 8);  // cy

    // menu: none (empty string)
    buf.push_back(0); buf.push_back(0);
    // class: none (empty string = default)
    buf.push_back(0); buf.push_back(0);
    // title
    pushStr(buf, L"Insert Link");
    // font (since DS_SETFONT): fontSize (WORD) + typeface (WSTR)
    WORD fontSize = 9;
    buf.push_back(fontSize & 0xFF); buf.push_back(fontSize >> 8);
    pushStr(buf, L"Segoe UI");

    align(buf);

    // --- Item 1: static text label ---
    // DLGITEMTEMPLATE: style, exStyle, x, y, cx, cy, id
    DWORD labStyle = WS_CHILD | WS_VISIBLE | SS_LEFT;
    buf.push_back(labStyle & 0xFF); buf.push_back((labStyle>>8)&0xFF);
    buf.push_back((labStyle>>16)&0xFF); buf.push_back((labStyle>>24)&0xFF);
    buf.push_back(0); buf.push_back(0); buf.push_back(0); buf.push_back(0); // exStyle
    buf.push_back(10); buf.push_back(0); // x
    buf.push_back(10); buf.push_back(0); // y
    buf.push_back(180); buf.push_back(0); // cx
    buf.push_back(12); buf.push_back(0); // cy
    buf.push_back(1000); buf.push_back(0); // id = 1000

    // class: static
    buf.push_back(0x0082); buf.push_back(0); // atom for STATIC
    // title
    pushStr(buf, L"Link URL:");
    // creation data: none
    buf.push_back(0); buf.push_back(0);

    align(buf);

    // --- Item 2: edit control ---
    DWORD editStyle = WS_CHILD | WS_VISIBLE | WS_BORDER | WS_TABSTOP
                    | ES_AUTOHSCROLL;
    buf.push_back(editStyle & 0xFF); buf.push_back((editStyle>>8)&0xFF);
    buf.push_back((editStyle>>16)&0xFF); buf.push_back((editStyle>>24)&0xFF);
    buf.push_back(0); buf.push_back(0); buf.push_back(0); buf.push_back(0); // exStyle
    buf.push_back(10); buf.push_back(0); // x
    buf.push_back(25); buf.push_back(0); // y
    buf.push_back(180); buf.push_back(0); // cx
    buf.push_back(14); buf.push_back(0); // cy
    buf.push_back(1001); buf.push_back(0); // id = 1001

    // class: edit
    buf.push_back(0x0081); buf.push_back(0); // atom for EDIT
    // title: empty
    buf.push_back(0); buf.push_back(0);
    // creation data: none
    buf.push_back(0); buf.push_back(0);

    align(buf);

    // --- Item 3: OK button ---
    DWORD btnStyle = WS_CHILD | WS_VISIBLE | WS_TABSTOP
                   | BS_PUSHBUTTON | BS_DEFPUSHBUTTON;
    buf.push_back(btnStyle & 0xFF); buf.push_back((btnStyle>>8)&0xFF);
    buf.push_back((btnStyle>>16)&0xFF); buf.push_back((btnStyle>>24)&0xFF);
    buf.push_back(0); buf.push_back(0); buf.push_back(0); buf.push_back(0); // exStyle
    buf.push_back(140); buf.push_back(0); // x
    buf.push_back(50); buf.push_back(0); // y
    buf.push_back(50); buf.push_back(0); // cx
    buf.push_back(14); buf.push_back(0); // cy
    buf.push_back(IDOK & 0xFF); buf.push_back(IDOK >> 8); // id = IDOK

    // class: button
    buf.push_back(0x0080); buf.push_back(0); // atom for BUTTON
    // title
    pushStr(buf, L"OK");
    // creation data: none
    buf.push_back(0); buf.push_back(0);

    align(buf);

    // --- Item 4: Cancel button ---
    DWORD btnCancelStyle = WS_CHILD | WS_VISIBLE | WS_TABSTOP
                         | BS_PUSHBUTTON;
    buf.push_back(btnCancelStyle & 0xFF); buf.push_back((btnCancelStyle>>8)&0xFF);
    buf.push_back((btnCancelStyle>>16)&0xFF); buf.push_back((btnCancelStyle>>24)&0xFF);
    buf.push_back(0); buf.push_back(0); buf.push_back(0); buf.push_back(0);
    buf.push_back(80); buf.push_back(0); // x (right of OK)
    buf.push_back(50); buf.push_back(0); // y
    buf.push_back(50); buf.push_back(0); // cx
    buf.push_back(14); buf.push_back(0); // cy
    buf.push_back(IDCANCEL & 0xFF); buf.push_back(IDCANCEL >> 8);

    // class: button
    buf.push_back(0x0080); buf.push_back(0);
    // title
    pushStr(buf, L"Cancel");
    // creation data: none
    buf.push_back(0); buf.push_back(0);

    align(buf);

    return buf;
}

// Dialog procedure for the Insert Link dialog.
static INT_PTR CALLBACK LinkDialogProc(HWND hDlg, UINT msg, WPARAM wp, LPARAM lp) {
    static std::wstring* pResult = nullptr;
    switch (msg) {
    case WM_INITDIALOG: {
        pResult = reinterpret_cast<std::wstring*>(lp);
        // Pre-fill with https://
        SetDlgItemTextW(hDlg, 1001, L"https://");
        // Focus the URL field and select all.
        HWND hEdit = GetDlgItem(hDlg, 1001);
        SetFocus(hEdit);
        Edit_SetSel(hEdit, 0, -1);
        return FALSE; // we already set focus
    }
    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case IDOK: {
            wchar_t buf[2048];
            GetDlgItemTextW(hDlg, 1001, buf, 2048);
            if (pResult) *pResult = buf;
            EndDialog(hDlg, IDOK);
            return TRUE;
        }
        case IDCANCEL:
            EndDialog(hDlg, IDCANCEL);
            return TRUE;
        }
        break;
    case WM_CLOSE:
        EndDialog(hDlg, IDCANCEL);
        return TRUE;
    }
    return FALSE;
}

// Convert wstring to UTF-8 string.
static std::string WideToUtf8(const std::wstring& ws) {
    std::string out;
    for (wchar_t ch : ws) {
        if (ch < 0x80) out += static_cast<char>(ch);
        else if (ch < 0x800) {
            out += static_cast<char>(0xC0 | (ch >> 6));
            out += static_cast<char>(0x80 | (ch & 0x3F));
        } else {
            out += static_cast<char>(0xE0 | (ch >> 12));
            out += static_cast<char>(0x80 | ((ch >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (ch & 0x3F));
        }
    }
    return out;
}


// Find & Replace session.
//
// The bar is modeless, so all of this runs against a live, editable
// document (find guide 31). The split of responsibility is the point of
// guide 62: the bar owns search state and visual state, this file owns
// document state and undo. Neither one reaches into the other.

// Scope filter. Decides which candidate ranges take part in the search,
// which is how Find stays inside what the user can actually see and
// edit (guide 4). Two rules:
//   * In the rendered view, only RENDERED text takes part. Hidden
//     Markdown syntax (the asterisks of bold, the pipes of a table) is
//     not text the reader sees, so searching it would report matches
//     that are not on screen.
//   * When Find is scoped to the selection, only bytes inside it.
// A candidate the filter rejects is skipped, not consumed, so a later
// overlapping match is still found.
bool AppWindow::FindScopeFilter(uint32_t start, uint32_t length,
                                void* context) {
    const FindScopeContext* scope =
        static_cast<const FindScopeContext*>(context);
    if (!scope || !scope->app) return true;
    if (scope->withinSelection) {
        // A match must lie wholly inside the selection, so Replace All can
        // never touch a byte outside it (guide 51).
        if (start < scope->selectionStart) return false;
        if (start + length > scope->selectionEnd) return false;
    }
    // In source view every byte of the buffer is on screen, so the layout
    // cache says nothing useful and would wrongly reject text.
    if (scope->app->IsSourceView()) return true;
    return scope->app->layout_cache_.RangeIsRendered(start, length);
}

// Turn a match into a document selection: select exactly the matched bytes
// and bring it into view (guide 7). The whole match is selected, not just
// the caret parked in front of it, so the user sees what Replace will hit.
void AppWindow::ApplyFindSelection(uint32_t offset, uint32_t length) {
    if (length == 0) return;
    sel_.anchor = {offset};
    sel_.active = {offset + length};
    UpdateCaretPosition();
    // A paint is needed before the caret rect exists, and the scroll that
    // follows needs the rebuilt layout cache.
    ForceRepaintNow();
    float cx = 0.0f, cy = 0.0f, ch = 0.0f;
    if (layout_cache_.OffsetToCaretRect(sel_.active.offset, &cx, &cy, &ch))
        ScrollCaretIntoView(cy, ch);
    Repaint();
}

// Hand the current match list to the renderer. Document byte offsets all
// the way through, so zoom, scroll and relayout cannot change which text is
// marked (guide 64).
void AppWindow::UpdateFindHighlight() {
    if (!find_bar_.IsVisible() || find_bar_.state().Matches().empty()) {
        renderer_.ClearSearchMatches();
        return;
    }
    renderer_.SetSearchMatches(&find_bar_.state().Matches(),
                               find_bar_.state().CurrentIndex());
}

// Re-run the search against the live document and publish the result.
void AppWindow::RefreshFindResults(bool adoptCurrentMatch) {
    FindReplaceState& state = find_bar_.state();
    state.Refresh(buffer_.Text(), &AppWindow::FindScopeFilter,
                  &find_scope_);
    if (adoptCurrentMatch && state.HasQuery())
        state.AdoptMatchAt(sel_.active.offset);
    find_bar_.SyncFromState();
    // A query arms Find Next, Find Previous and Replace; an empty field
    // takes them away again.
    InvalidateCommandStates();
    UpdateFindHighlight();
    TextMatch current{};
    if (state.CurrentMatch(&current))
        ApplyFindSelection(current.start, current.length);
    else
        Repaint();
}

// Marker layer commands. A marker annotates the rendered document; it is
// stored in a temp sidecar, never in the Markdown file, and marker changes
// never mark the document dirty (marker guide 12, 17 and 18).

std::string AppWindow::MarkerDocumentPath() const {
    if (file_path_.empty()) return std::string();
    return ImeWideToUtf8(file_path_);
}

// Re-query the ribbon for the marker toggle state. Called wherever the
// selection or the marker set changes and no caret update will follow:
// view-mode selections never run UpdateCaretPosition, and the toggle
// command itself executes while the ribbon button is pressed.
void AppWindow::InvalidateMarkerToggleUI() {
    if (!g_pRibbonFramework) return;
    g_pRibbonFramework->InvalidateUICommand(IDC_CMD_MARK,
        UI_INVALIDATIONS_PROPERTY, &UI_PKEY_Enabled);
    g_pRibbonFramework->InvalidateUICommand(IDC_CMD_MARK,
        UI_INVALIDATIONS_PROPERTY, &UI_PKEY_BooleanValue);
}

void AppWindow::RefreshMarkerRanges() {
    marker_ranges_.clear();
    for (const auto& m : marker_store_.Markers()) {
        if (!m.resolved || m.end <= m.start) continue;
        marker_ranges_.push_back(
            {m.start, static_cast<uint32_t>(m.end - m.start)});
    }
    renderer_.SetMarkers(&marker_ranges_, true);
}

void AppWindow::ResolveMarkerAnchors() {
    marker_store_.Resolve(buffer_.Text());
    RefreshMarkerRanges();
}

void AppWindow::LoadMarkersForDocument() {
    marker_ranges_.clear();
    const std::string path = MarkerDocumentPath();
    if (!path.empty()) {
        marker_store_.LoadFor(path, buffer_.Text());
    }
    ResolveMarkerAnchors();
}

void AppWindow::SaveMarkers() {
    const std::string path = MarkerDocumentPath();
    if (!path.empty()) marker_store_.Save(path, buffer_.Text());
}

bool AppWindow::SelectionHasMarker() const {
    if (sel_.Empty()) return false;
    const uint32_t s = sel_.Start();
    const uint32_t e = s + sel_.Length();
    for (const auto& m : marker_store_.Markers()) {
        if (m.end > s && m.start < e) return true;
    }
    return false;
}

void AppWindow::ToggleMarkSelection() {
    // One button, one shortcut: a selection that touches a marker
    // unmarks it, any other selection marks it. A partially marked
    // selection also reads as marked, so the button shows pressed.
    diag::TraceFmt("MARKTOG enter sel=[%u,%u) len=%u", sel_.Start(),
                   sel_.Length());
    if (SelectionHasMarker()) {
        diag::Trace("MARKTOG branch remove");
        RemoveMarkerAtSelection();
    } else {
        diag::Trace("MARKTOG branch mark");
        MarkSelection();
    }
    InvalidateMarkerToggleUI();
}

void AppWindow::MarkSelection() {
    diag::TraceFmt("MARKSEL enter sel=[%u,%u)", sel_.Start(),
                   sel_.Length());
    if (sel_.Empty()) {
        diag::Trace("MARKSEL empty");
        return;
    }
    // The blanks come off before the clip: the clip widens a range to the
    // drawn spans it touches, so a space beside the words would pull it out
    // to a hidden delimiter, and a code span's backticks would land in the
    // mark.
    const std::string& document = buffer_.Text();
    uint32_t from = sel_.Start();
    uint32_t to = from + sel_.Length();
    while (from < to && IsBlankByte(document[from])) ++from;
    while (to > from && IsBlankByte(document[to - 1])) --to;
    if (from >= to) {
        diag::Trace("MARKSEL only blanks");
        return;
    }

    uint32_t lo = 0;
    uint32_t hi = 0;
    if (!layout_cache_.ClipToRendered(from, to - from, &lo, &hi)) {
        diag::Trace("MARKSEL clip failed");
        return;  // the selection covers no rendered text
    }
    diag::TraceFmt("MARKSEL clip=[%u,%u)", lo, hi);
    if (!marker_store_.Add(buffer_.Text(), lo, hi)) {
        diag::Trace("MARKSEL add rejected");
        return;
    }
    diag::Trace("MARKSEL add ok");
    SaveMarkers();
    RefreshMarkerRanges();
    Repaint();
}

void AppWindow::RemoveMarkerAtSelection() {
    if (sel_.Empty()) {
        diag::Trace("MARKRM sel empty");
        return;
    }
    const size_t removed = marker_store_.RemoveIntersecting(
        sel_.Start(), sel_.Start() + sel_.Length());
    diag::TraceFmt("MARKRM removed=%zu", removed);
    if (removed == 0) return;
    SaveMarkers();
    RefreshMarkerRanges();
    Repaint();
}

// Pull the live view and edit state into the bar. Called on every Show and
// whenever the view changes, because the bar deliberately does not remember
// either (guide 4).
void AppWindow::SyncFindBarFromDocument() {
    // Find works in every view. Replace only makes sense where the document
    // can change, so it is gated on edit mode and the bar greys the two
    // buttons out rather than silently ignoring a click.
    find_bar_.SetReplaceEnabled(editing_);
}

// Wire the bar's callbacks once. The bar never touches the buffer or the
// undo stack itself; everything it wants applied comes through here.
void AppWindow::WireFindBar() {
    FindBarListener listener;
    listener.caretOffset = [this]() { return sel_.active.offset; };

    listener.onSearchChanged = [this]() {
        // Incremental search: the bar reports a new query, the result is
        // recomputed right away without an Enter (guide 5).
        RefreshFindResults(true);
    };

    listener.onSelectionChanged = [this](uint32_t offset, uint32_t length) {
        ApplyFindSelection(offset, length);
        UpdateFindHighlight();
    };

    listener.onReplaceCurrent = [this](uint32_t offset, uint32_t length) {
        if (!editing_ || length == 0) return;
        // The controller replaces the match (one undo step, table cell
        // sanitizing) and leaves the inserted text selected.
        controller_.ReplaceMatch(offset, length,
                                 WideToUtf8(find_bar_.GetReplaceText()));
        // Continue from where the replacement ended, still searching for the
        // ORIGINAL query, never for the text just inserted (guide 22).
        RefreshFindResults(false);
        find_bar_.SelectMatchAt(sel_.active.offset);
    };

    listener.onReplaceAll = [this](const std::wstring& query,
                                   const std::wstring& replacement,
                                   const FindStateOptions&) {
        if (!editing_) return;
        FindReplaceState& state = find_bar_.state();
        // SetReplaceText cannot change which ranges match, so the
        // existing match list stays valid.
        state.SetReplaceText(WideToUtf8(replacement));
        std::string result;
        const size_t count = state.BuildReplacedDocument(buffer_.Text(),
                                                         &result);
        // Zero means nothing matched. Not applying it keeps an empty
        // Replace All from marking the document dirty (guide 59).
        if (count == 0) {
            find_bar_.SetStatusText(L"No matches");
            return;
        }
        // ONE undo entry for the whole sweep (guide 17).
        controller_.ReplaceAllText(result);
        RefreshFindResults(false);
        wchar_t message[128] = {};
        _snwprintf_s(message, _TRUNCATE, L"%zu replacements made.", count);
        find_bar_.SetStatusText(message);
        ForceRepaintNow();
    };

    listener.onClose = [this]() {
        CloseFindBar();
    };

    find_bar_.SetListener(std::move(listener));
}

void AppWindow::CloseFindBar() {
    renderer_.ClearSearchMatches();
    find_bar_.state().Invalidate();
    find_bar_.Hide();
    // The strip is gone; give its height back to the content.
    ResizeContentWindow();
    if (hwnd_content_) SetFocus(hwnd_content_);
    Repaint();
}

void AppWindow::ShowFindReplace(bool replaceMode) {
    if (welcome_mode_) return;
    WireFindBar();

    // Ctrl+F on an already open bar focuses the field and selects its text
    // so a new term can be typed straight away (guide 2.1).
    if (find_bar_.IsVisible()) {
        find_bar_.SetReplaceEnabled(editing_);
        // The function follows the shortcut: Ctrl+H turns the replace half
        // on, Ctrl+F drops back to Find mode. Same window, same text.
        find_bar_.SetMode(replaceMode ? FindBarMode::FindReplace
                                      : FindBarMode::Find);
        find_bar_.FocusAndSelectSearchText();
        return;
    }

    SyncFindBarFromDocument();

    // The layout cache decides what counts as rendered text, so it has to
    // exist before the first search (guide 4).
    ForceRepaintNow();

    // Seed the query from the selection, otherwise keep the last one
    // (guide 9 and 54). A single-line selection is the useful case: a
    // multi-line one would fill the field with newlines.
    if (find_bar_.state().SearchText().empty() && !sel_.Empty() &&
        sel_.Length() < 512) {
        const std::string selected =
            buffer_.Text().substr(sel_.Start(), sel_.Length());
        if (selected.find('\n') == std::string::npos) {
            find_bar_.SetSearchText(ImeUtf8ToWide(selected));
        }
    }

    find_scope_.app = this;
    find_scope_.withinSelection = false;
    find_scope_.selectionStart = sel_.Start();
    find_scope_.selectionEnd = sel_.Start() + sel_.Length();

    if (!find_bar_.Show(hwnd_, replaceMode ? FindBarMode::FindReplace
                                           : FindBarMode::Find)) return;

    // The strip now claims its height from the content area.
    ResizeContentWindow();

    // The strip took over the band the content window vacated. Paint its
    // face once, right away, so no document pixels linger there until a
    // natural invalidate arrives.
    if (HWND bar_wnd = find_bar_.Handle()) {
        RedrawWindow(bar_wnd, nullptr, nullptr,
                     RDW_INVALIDATE | RDW_ERASE | RDW_UPDATENOW);
    }

    RefreshFindResults(true);
}

void AppWindow::InsertLinkCmd() {
    if (!editing_) return;
    // Ctrl+K with an empty caret may open the dialog, but it must not create
    // an empty link because the base editor specification requires a
    // non-empty visible selection for link formatting.
    bool hadSelection = !sel_.Empty();
    // Build the dialog template in memory.
    auto tmpl = BuildLinkDialogTemplate();
    std::wstring url;
    INT_PTR result = DialogBoxIndirectParamW(
        GetModuleHandle(NULL),
        reinterpret_cast<DLGTEMPLATE*>(tmpl.data()),
        hwnd_,
        LinkDialogProc,
        reinterpret_cast<LPARAM>(&url));
    if (result != IDOK || url.empty() || !hadSelection) return;
    // The dialog is the port's; the link insert moved to the
    // controller (family 3), one body for both ports.
    controller_.ToggleInlineLink(WideToUtf8(url));
}

// The splice and its undo entry live in the document controller now,
// shared by both ports and stamped on the platform clock; the table
// and find paths call through this shell.
void AppWindow::SpliceWithUndo(uint32_t offset, uint32_t length,
                               const std::string& replacement) {
    controller_.SpliceWithUndo(offset, length, replacement);
}

// Table support: insert table, add/remove row/column
// ---------------------------------------------------------------------------

// ---------------------------------------------------------------------------
// Word-style grid table picker: a popup showing cells you hover to select
// the table size, then click to insert.
// ---------------------------------------------------------------------------

struct TableGridPicker {
    static constexpr int kMaxCols = 10;
    static constexpr int kMaxRows = 8;
    static constexpr int kCellSize = 16;   // logical pixels per cell
    static constexpr int kMargin = 6;      // padding around grid
    static constexpr int kLabelH = 22;     // bottom label "3 x 3 Table"

    int selCols = 3;
    int selRows = 3;
    // Geometry in physical pixels, scaled from the logical constants
    // above by the content window DPI when the popup is created. Paint
    // and mouse hit-testing both read these so they cannot drift apart.
    int cell = kCellSize;
    int margin = kMargin;
    int labelH = kLabelH;
    HWND hPopup = nullptr;
    HWND hParent = nullptr;
    bool tracking = false;
};

static TableGridPicker g_gridPicker;

static LRESULT CALLBACK GridPickerProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(h, &ps);

        int n = TableGridPicker::kMaxCols;
        int m = TableGridPicker::kMaxRows;
        int cs = g_gridPicker.cell;
        int margin = g_gridPicker.margin;
        int labelH = g_gridPicker.labelH;

        // Draw background
        RECT rc;
        GetClientRect(h, &rc);
        FillRect(hdc, &rc, GetSysColorBrush(COLOR_BTNFACE));

        // Draw grid cells
        for (int row = 0; row < m; ++row) {
            for (int col = 0; col < n; ++col) {
                int x = margin + col * cs;
                int y = margin + row * cs;
                RECT cell = {x, y, x + cs - 1, y + cs - 1};

                if (col < g_gridPicker.selCols && row < g_gridPicker.selRows) {
                    // Selected cell: blue fill + white border
                    FillRect(hdc, &cell, GetSysColorBrush(COLOR_HIGHLIGHT));
                } else {
                    // Unselected: light border only
                    FrameRect(hdc, &cell, GetSysColorBrush(COLOR_BTNSHADOW));
                }
            }
        }

        // Draw label at bottom: "Rx C Table"
        RECT labelRc = {
            0,
            margin + m * cs + 4,
            rc.right,
            margin + m * cs + 4 + labelH
        };
        SetBkMode(hdc, TRANSPARENT);
        SetTextColor(hdc, GetSysColor(COLOR_BTNTEXT));
        wchar_t label[64];
        // +1 to rows because Word counts header as part of the visible rows;
        // but for markdown, selRows = data rows (header is extra). Show
        // total rows including header.
        int totalRows = g_gridPicker.selRows + 1;
        swprintf_s(label, 64, L"%d x %d Table", totalRows, g_gridPicker.selCols);
        DrawTextW(hdc, label, -1, &labelRc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

        EndPaint(h, &ps);
        return 0;
    }
    case WM_MOUSEMOVE: {
        int x = GET_X_LPARAM(lp);
        int y = GET_Y_LPARAM(lp);
        int cs = g_gridPicker.cell;
        int margin = g_gridPicker.margin;
        int col = (x - margin) / cs + 1;
        int row = (y - margin) / cs + 1;
        if (col < 1) col = 1;
        if (row < 1) row = 1;
        if (col > TableGridPicker::kMaxCols) col = TableGridPicker::kMaxCols;
        if (row > TableGridPicker::kMaxRows) row = TableGridPicker::kMaxRows;

        // For markdown, row 0 is the header which is always included.
        // The grid shows data rows (excluding header). So the visual
        // selection maps: selRows = row (data rows), selCols = col.
        if (col != g_gridPicker.selCols || row != g_gridPicker.selRows) {
            g_gridPicker.selCols = col;
            g_gridPicker.selRows = row;
            InvalidateRect(h, nullptr, TRUE);
            UpdateWindow(h);
        }

        // Track mouse leave
        if (!g_gridPicker.tracking) {
            TRACKMOUSEEVENT tme = {};
            tme.cbSize = sizeof(tme);
            tme.dwFlags = TME_LEAVE;
            tme.hwndTrack = h;
            TrackMouseEvent(&tme);
            g_gridPicker.tracking = true;
        }
        return 0;
    }
    case WM_MOUSELEAVE: {
        g_gridPicker.tracking = false;
        // Close the popup when the mouse leaves
        DestroyWindow(h);
        g_gridPicker.hPopup = nullptr;
        return 0;
    }
    case WM_LBUTTONDOWN: {
        // User clicked: insert this table size
        int x = GET_X_LPARAM(lp);
        int y = GET_Y_LPARAM(lp);
        int cs = g_gridPicker.cell;
        int margin = g_gridPicker.margin;
        int col = (x - margin) / cs + 1;
        int row = (y - margin) / cs + 1;
        if (col < 1) col = 1;
        if (row < 1) row = 1;
        if (col > TableGridPicker::kMaxCols) col = TableGridPicker::kMaxCols;
        if (row > TableGridPicker::kMaxRows) row = TableGridPicker::kMaxRows;
        g_gridPicker.selCols = col;
        g_gridPicker.selRows = row;
        DestroyWindow(h);
        g_gridPicker.hPopup = nullptr;

        // Post a message to the parent to insert the table
        PostMessage(g_gridPicker.hParent, WM_APP + 1,
                    static_cast<WPARAM>(col),
                    static_cast<LPARAM>(row));
        return 0;
    }
    case WM_KILLFOCUS: {
        // Close if focus is lost (user clicked elsewhere or pressed Escape)
        if (g_gridPicker.hPopup) {
            DestroyWindow(h);
            g_gridPicker.hPopup = nullptr;
        }
        return 0;
    }
    case WM_KEYDOWN: {
        if (wp == VK_ESCAPE) {
            DestroyWindow(h);
            g_gridPicker.hPopup = nullptr;
            return 0;
        }
        // Keyboard parity with the mouse: arrows size, Enter commits,
        // Escape cancels. The picker is not mouse-only.
        if (wp == VK_LEFT || wp == VK_RIGHT ||
            wp == VK_UP || wp == VK_DOWN) {
            if (wp == VK_LEFT && g_gridPicker.selCols > 1)
                g_gridPicker.selCols--;
            if (wp == VK_RIGHT && g_gridPicker.selCols < TableGridPicker::kMaxCols)
                g_gridPicker.selCols++;
            if (wp == VK_UP && g_gridPicker.selRows > 1)
                g_gridPicker.selRows--;
            if (wp == VK_DOWN && g_gridPicker.selRows < TableGridPicker::kMaxRows)
                g_gridPicker.selRows++;
            InvalidateRect(h, nullptr, FALSE);
            return 0;
        }
        if (wp == VK_RETURN) {
            const int col = g_gridPicker.selCols;
            const int row = g_gridPicker.selRows;
            DestroyWindow(h);
            g_gridPicker.hPopup = nullptr;
            PostMessage(g_gridPicker.hParent, WM_APP + 1,
                        static_cast<WPARAM>(col),
                        static_cast<LPARAM>(row));
            return 0;
        }
        return 0;
    }
    }
    return DefWindowProc(h, msg, wp, lp);
}

static void RegisterGridPickerClass() {
    static bool registered = false;
    if (registered) return;
    WNDCLASSW wc = {};
    wc.lpfnWndProc = GridPickerProc;
    wc.hInstance = GetModuleHandle(NULL);
    wc.lpszClassName = L"MarkDownItGridPicker";
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hbrBackground = GetSysColorBrush(COLOR_BTNFACE);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    RegisterClassW(&wc);
    registered = true;
}

void AppWindow::InsertTableCmd() {
    if (!editing_) return;

    // Show the Word-style grid picker popup.
    RegisterGridPickerClass();
    g_gridPicker.hParent = hwnd_content_ ? hwnd_content_ : hwnd_;
    g_gridPicker.selCols = 3;
    g_gridPicker.selRows = 3;
    g_gridPicker.tracking = false;

    // Scale the popup from logical pixels to physical pixels so the grid
    // keeps its intended size on a high-DPI display. Paint and hit-testing
    // read these same fields.
    g_gridPicker.cell = MulDiv(TableGridPicker::kCellSize, dpi_, 96);
    g_gridPicker.margin = MulDiv(TableGridPicker::kMargin, dpi_, 96);
    g_gridPicker.labelH = MulDiv(TableGridPicker::kLabelH, dpi_, 96);
    if (g_gridPicker.cell < 4) g_gridPicker.cell = 4;
    if (g_gridPicker.margin < 2) g_gridPicker.margin = 2;
    if (g_gridPicker.labelH < 8) g_gridPicker.labelH = 8;

    int w = g_gridPicker.margin * 2 +
            g_gridPicker.cell * TableGridPicker::kMaxCols;
    int h = g_gridPicker.margin * 2 +
            g_gridPicker.cell * TableGridPicker::kMaxRows +
            g_gridPicker.labelH;

    // Use the visible Table button's screen bounds, not the document caret.
    // Accessibility provides the real position for mouse and keyboard use,
    // including ribbon scaling and a button inside a collapsed group.
    POINT pt = {0, 0};
    RECT buttonBounds = {};
    if (GetRibbonButtonRect(hwnd_, L"Table", &buttonBounds)) {
        pt.x = buttonBounds.left;
        pt.y = buttonBounds.bottom;
    } else {
        // If the provider has no button bounds, stay below the ribbon rather
        // than opening at an unrelated caret somewhere in the document.
        GetCursorPos(&pt);
        POINT ribbonBottom = {0, static_cast<LONG>(g_ribbonHeight)};
        ClientToScreen(hwnd_, &ribbonBottom);
        pt.y = ribbonBottom.y;
    }

    // Keep the whole popup on the monitor. Clamp against the work area so
    // the grid never opens off-screen or under the taskbar.
    HMONITOR mon = MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi = {};
    mi.cbSize = sizeof(mi);
    if (GetMonitorInfoW(mon, &mi)) {
        if (pt.x + w > mi.rcWork.right)  pt.x = mi.rcWork.right - w;
        if (pt.y + h > mi.rcWork.bottom) pt.y = mi.rcWork.bottom - h;
        if (pt.x < mi.rcWork.left)   pt.x = mi.rcWork.left;
        if (pt.y < mi.rcWork.top)    pt.y = mi.rcWork.top;
    }

    g_gridPicker.hPopup = CreateWindowExW(
        WS_EX_TOOLWINDOW | WS_EX_TOPMOST,
        L"MarkDownItGridPicker", L"",
        WS_POPUP | WS_VISIBLE,
        pt.x, pt.y, w, h,
        hwnd_, nullptr, GetModuleHandle(NULL), nullptr);

    SetFocus(g_gridPicker.hPopup);
    SetCapture(g_gridPicker.hPopup);
}

// Called from ContentWndProc when WM_APP+1 is received (grid picker
// sent the selected rows x cols).
void AppWindow::InsertTableFromGrid(int cols, int rows) {
    // Family 5: the insert lives in the document controller, the same
    // body the mac menu runs. The grid picker stays here.
    controller_.InsertTable(cols, rows);
}

// Shared paste path: insert a converted Excel table at the caret, on its
// own lines, undoable as one step; the caret lands in the first body cell.
// Mirrors InsertTableFromGrid's line handling.
void AppWindow::InsertPastedTableAtCaret(const std::string& table,
                                        uint32_t firstCellCaret) {
    controller_.InsertPastedTable(table, firstCellCaret);
}

// True when the caret sits inside a Markdown table. A selection counts as
// in-table when its anchor side is in a table, matching the rule the Tab
// handler uses to decide whether Tab is structural navigation.
bool AppWindow::CaretInTable() const {
    return controller_.CaretInTable();
}

// Find the table node containing the cursor offset.
// Returns nullptr if cursor is not inside a table.
static const Node* FindContainingTable(const Document& doc, uint32_t offset) {
    return tableedit::ContainingTable(doc, offset);
}

// Find the source range of a specific row in the table's source text.
// A row is one line within the table block. Also return the column
// index that the cursor is in.
TableCapabilities AppWindow::CaretTableCapabilities() const {
    return controller_.CaretTableCapabilities();
}

bool AppWindow::AddTableRow(bool below) {
    return controller_.AddTableRow(below);
}

void AppWindow::RemoveTable() {
    controller_.RemoveTable();
}

bool AppWindow::RemoveTableRow() {
    return controller_.RemoveTableRow();
}

void AppWindow::CsvAddRow(bool above) {
    controller_.InsertCsvRecord(above);
}

void AppWindow::CsvRemoveRow() {
    controller_.RemoveCsvRecord();
}

void AppWindow::CsvAddColumn(bool right) {
    controller_.AddCsvColumn(right);
}

void AppWindow::CsvRemoveColumn() {
    controller_.RemoveCsvColumn();
}

// JSON members and elements have no shell command since 2026-11-30: the
// rendered tree is a view, and a .json is edited in the source view. The
// controller bodies and the jsonedit planners behind them are kept for the
// tests; the plan records them as unreachable from either surface.

bool AppWindow::AddTableColumn(bool right) {
    return controller_.AddTableColumn(right);
}

bool AppWindow::RemoveTableColumn() {
    return controller_.RemoveTableColumn();
}

bool AppWindow::SetTableColumnAlign(TableAlignMark mark) {
    return controller_.SetTableColumnAlign(mark);
}

// Split the caret's cell in two (table guidelines section 22). Markdown has
// no syntax for a merged cell, so there is no merge to pair this with.
bool AppWindow::SplitTableCell() {
    return controller_.SplitTableCell();
}

// The whole clear formatting body lives in the document controller
// now (family 3): the shared strip-all engine for the inline markers
// and the block resets in one trail of undo entries, the same body
// the mac menu runs.
void AppWindow::ClearFormat() {
    controller_.ClearFormat();
}

// Family 2, headings and lists: the bodies live in the document
// controller now (DocumentController::SetHeading and friends), the
// same splice, undo entry and coalescing break for both ports. Keep
// these shells: the ribbon map and the key handler call them.
void AppWindow::SetHeading(int level) {
    if (!editing_) return;
    // The ribbon buttons are toggles: pressing the level's own button
    // reverts the block to a paragraph. The mac menu items apply a
    // level outright, so the resolution stays with the port that
    // knows its own chrome and the controller takes the resolved
    // level.
    FormatState fs = GetFormatState();
    controller_.SetHeading(fs.headingLevel == level ? 0 : level);
}

void AppWindow::ToggleBullets() { controller_.ToggleBullets(); }

void AppWindow::ToggleNumbering() { controller_.ToggleNumbering(); }

void AppWindow::ToggleQuote() { controller_.ToggleQuote(); }

void AppWindow::Indent() { controller_.Indent(); }

void AppWindow::Outdent() { controller_.Outdent(); }

void AppWindow::ApplyUndo(bool redo) {
    UndoEntry entry{};
    bool changed = redo ? editor_.Redo(&entry) : editor_.Undo(&entry);
    if (!changed) return;
    // The pending typing format travels with the undo history: the
    // restore through the controller brings the old pending toggles
    // back before this path touches anything else.
    controller_.RestorePendingFormat(entry, redo);
    OnBufferChanged();
    InvalidateFormatButtons();
    ForceRepaintNow();
}

void AppWindow::UndoAction() {
    if (!editing_) return;
    ApplyUndo(false);
}

void AppWindow::RedoAction() {
    if (!editing_) return;
    ApplyUndo(true);
}



void AppWindow::OnDestroy() {
    HideZoomHud();
    // The bar is an owned popup: tear its windows down before this window
    // disappears, so nothing is left pointing at a dead owner.
    find_bar_.Destroy();
    StopScrollAnimation();
    SaveWinPlacement(hwnd_);
    DestroyRibbon();
    watcher_.Stop();
    renderer_.Release();
    SafeRelease(d2d_ctx5_);
    SafeRelease(rt_);
    SafeRelease(dw_factory_);
    SafeRelease(d2d_factory_);
    PostQuitMessage(0);
}

void AppWindow::OnRibbonHeightChanged() {
    ResizeContentWindow();
    Repaint();
}

void AppWindow::RecreateRenderer() {
    renderer_.Release();
    renderer_inited_ = false;
    EnsureRenderer();
    // EnsureRenderer above re-inits because renderer_inited_ was reset first,
    // but if the release/init round-trip is skipped (inited stayed false on
    // init failure), still republish the current device context:
    // RecreateRenderTarget may have swapped d2d_ctx5_ since the last init.
    renderer_.SetD2DDeviceContext5(d2d_ctx5_);
}

void AppWindow::OpenFileDialog() {
    wchar_t buf[MAX_PATH] = {};
    OPENFILENAMEW ofn = {};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwnd_;
    ofn.lpstrFile = buf;
    ofn.nMaxFile = MAX_PATH;
    // A JSON file opens like a document: the viewer reads it as a tree,
    // read-only, the way a CSV or TSV file opens as a table (the same
    // extension list the Open dialog offers on macOS).
    ofn.lpstrFilter = L"Markdown (*.md;*.markdown;*.mmd;*.mermaid;*.svg)\0*.md;*.markdown;*.mmd;*.mermaid;*.svg\0CSV tables (*.csv;*.tsv)\0*.csv;*.tsv\0JSON (*.json)\0*.json\0All Files\0*.*\0";
    ofn.nFilterIndex = 1;
    ofn.Flags = OFN_PATHMUSTEXIST | OFN_FILEMUSTEXIST;
    ofn.lpstrTitle = L"Open Markdown File";
    if (GetOpenFileNameW(&ofn)) {
        OpenFile(buf);
    }
}

//
// Word / PDF interop (ribbon: Home tab, Office group).
//
// The conversion itself lives in src/office/: office::DocxImport reads a
// .docx package, office::DocxExport writes one, office::PdfExport renders
// one, and office::MarkdownToOfficeModel / office::OfficeModelToMarkdown
// translate between the document model and the markdown in the editor.
// These handlers only read and write files, load the editor and report what
// the conversion could not carry.
//

// UTF-8 (the office layer's string type) to UTF-16 for the Win32 dialogs.
static std::wstring OfficeUtf8ToWide(const std::string& text) {
    if (text.empty()) return std::wstring();
    int needed = MultiByteToWideChar(CP_UTF8, 0, text.data(),
        static_cast<int>(text.size()), nullptr, 0);
    if (needed <= 0) return std::wstring();
    std::wstring wide(static_cast<size_t>(needed), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(),
        static_cast<int>(text.size()), wide.data(), needed);
    return wide;
}

// Read a whole file into a string. False when it cannot be opened.
static bool ReadAllBytes(const std::wstring& path, std::string& out) {
    std::ifstream f(path.c_str(), std::ios::binary);
    if (!f.is_open()) return false;
    std::stringstream ss;
    ss << f.rdbuf();
    out = ss.str();
    return true;
}

// Write a produced file the way DoSave writes the markdown source: a temp
// file beside the target, then an atomic replace. The save dialog has
// already asked before an existing file is replaced (OFN_OVERWRITEPROMPT),
// and only that dialog can name the target, so an export never writes over
// the document it was made from.
static bool WriteExportBytes(const std::wstring& path, const std::string& bytes) {
    std::wstring tempPath = path + L".mdtmp";
    FILE* fp = nullptr;
    if (_wfopen_s(&fp, tempPath.c_str(), L"wb") != 0 || !fp) return false;
    if (fwrite(bytes.data(), 1, bytes.size(), fp) != bytes.size()) {
        fclose(fp);
        DeleteFileW(tempPath.c_str());
        return false;
    }
    fflush(fp);
    fclose(fp);
    if (!MoveFileExW(tempPath.c_str(), path.c_str(),
                     MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(tempPath.c_str());
        return false;
    }
    return true;
}

// Everything the export has to drop is listed before the save dialog, with a
// way out. False when the user backs out. Nothing to report means no dialog.
static bool ConfirmExportLoss(HWND owner, const wchar_t* caption,
                              const office::CompatReport& report) {
    const std::string notes = office::CompatNotesText(report);
    if (notes.empty()) return true;
    std::wstring message = L"The export will lose some content.\n\n"
                           L"These features have no form in the file:\n\n";
    message += OfficeUtf8ToWide(notes);
    return MessageBoxW(owner, message.c_str(), caption,
                       MB_OKCANCEL | MB_ICONQUESTION) == IDOK;
}

// Import a Word .docx package as markdown in the editor. The dialog takes
// .docx; a legacy .doc or an encrypted package reaches the importer and its
// error message says so instead of crashing.
void AppWindow::ImportWordDocx() {
    wchar_t buf[MAX_PATH] = {};
    OPENFILENAMEW ofn = {};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwnd_;
    ofn.lpstrFile = buf;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrFilter = L"Word documents (*.docx)\0*.docx\0All Files\0*.*\0";
    ofn.nFilterIndex = 1;
    ofn.Flags = OFN_PATHMUSTEXIST | OFN_FILEMUSTEXIST;
    ofn.lpstrTitle = L"Import Word (.docx)";
    if (!GetOpenFileNameW(&ofn)) return;

    const wchar_t* const caption = L"MarkDownIt - Import Word (.docx)";
    const std::wstring path = buf;

    std::string bytes;
    if (!ReadAllBytes(path, bytes)) {
        MessageBoxW(hwnd_, L"Could not read the selected file.", caption,
                    MB_ICONWARNING);
        return;
    }

    // The shared pipeline: empty, unreadable, legacy .doc and encrypted
    // packages all fail here with the importer's own description of the
    // file. The report gains everything markdown has no form for.
    const office::ImportResult imported = office::ImportWordBytes(bytes);
    if (!imported.ok) {
        MessageBoxW(hwnd_, OfficeUtf8ToWide(imported.message).c_str(), caption,
                    MB_ICONWARNING);
        return;
    }
    const std::string& markdown = imported.markdown;

    // Same load path as a document read from disk. The markdown has no file
    // of its own yet: untitled and dirty, so Save asks for a name and
    // closing asks whether to save.
    if (editing_) SetEdit(false);
    LoadDocumentText(markdown, std::wstring());
    MarkDirty();

    const std::wstring notes =
        OfficeUtf8ToWide(office::CompatNotesText(imported.report));
    if (!notes.empty()) {
        std::wstring message = L"The document was imported with these "
                               L"compatibility notes:\n\n";
        message += notes;
        MessageBoxW(hwnd_, message.c_str(), caption, MB_ICONINFORMATION);
    }
}

// Export the current document as Word .docx. The save dialog is always in
// the way, so the markdown source is never overwritten by an export.
void AppWindow::ExportWordDocx() {
    // Danish caption, same words as the ribbon label. The e-acute is
    // written as the wide escape L"\x00e9" (U+00E9), so this source
    // file stays plain ASCII: the build has no /utf-8 flag, and a raw
    // UTF-8 byte in a wide literal would be read in the ANSI codepage.
    const wchar_t* const caption = L"MarkDownIt - Eksport" L"\x00e9" L"r Word (.docx)";

    if (welcome_mode_) {
        MessageBoxW(hwnd_, L"No document is open. Open a markdown file first.",
                    caption, MB_ICONWARNING);
        return;
    }
    // The document's markdown is the buffer content, the same text Save
    // writes (see DoSave).
    const std::string markdown = buffer_.Text();
    if (markdown.empty()) {
        MessageBoxW(hwnd_, L"The document is empty. Nothing to export.",
                    caption, MB_ICONWARNING);
        return;
    }

    std::string template_bytes;
    const int template_choice = MessageBoxW(
        hwnd_,
        L"Do you want to use a Word file as the template for this export?\n\n"
        L"A template supplies styles, page setup, headers and footers. Its body text is not copied.",
        L"Use a Word template?", MB_YESNOCANCEL | MB_ICONQUESTION | MB_DEFBUTTON2);
    if (template_choice == IDCANCEL) return;
    if (template_choice == IDYES) {
        wchar_t template_path[MAX_PATH] = {};
        OPENFILENAMEW open = {};
        open.lStructSize = sizeof(open);
        open.hwndOwner = hwnd_;
        open.lpstrFile = template_path;
        open.nMaxFile = MAX_PATH;
        open.lpstrFilter = L"Word documents and templates (*.docx;*.dotx)\0*.docx;*.dotx\0All Files\0*.*\0";
        open.nFilterIndex = 1;
        open.Flags = OFN_PATHMUSTEXIST | OFN_FILEMUSTEXIST;
        open.lpstrTitle = L"Choose Word Template";
        if (!GetOpenFileNameW(&open)) return;
        if (!ReadAllBytes(template_path, template_bytes)) {
            MessageBoxW(hwnd_, L"Could not read the selected Word template.",
                        caption, MB_ICONWARNING);
            return;
        }
    }

    const office::ExportResult made =
        office::ExportWordBytes(markdown, template_bytes);
    if (!made.ok) {
        MessageBoxW(hwnd_, OfficeUtf8ToWide(made.message).c_str(), caption,
                    MB_ICONWARNING);
        return;
    }
    // Everything the conversion had to drop is shown before anything
    // lands on disk, so the user can back out first (the mac window asks
    // the same way).
    if (!ConfirmExportLoss(hwnd_, caption, made.report)) return;

    // The save dialog is the only way an export target is chosen, so an
    // export never writes over the markdown document it was made from, and
    // the dialog itself (OFN_OVERWRITEPROMPT) asks before replacing a file.
    const std::wstring path = ExportSaveDialog(
        L"Word documents (*.docx)\0*.docx\0All Files\0*.*\0", L"docx",
        ExportDefaultName(L".docx"));
    if (path.empty()) return;  // cancelled

    if (!WriteExportBytes(path, made.bytes)) {
        MessageBoxW(hwnd_, L"Could not write the file. The export was not saved.",
                    caption, MB_ICONWARNING);
        return;
    }

    if (!made.report.warnings.empty()) {
        MessageBoxW(hwnd_, OfficeUtf8ToWide(office::ExportDoneText(
                        WideToUtf8(path), 0, made.report)).c_str(),
                    caption, MB_ICONINFORMATION);
    }
}

// Export the current document as PDF, the whole document, and report the
// page count the exporter returns.
void AppWindow::ExportPdf() {
    const wchar_t* const caption = L"MarkDownIt - Eksport" L"\x00e9" L"r PDF";

    if (welcome_mode_) {
        MessageBoxW(hwnd_, L"No document is open. Open a markdown file first.",
                    caption, MB_ICONWARNING);
        return;
    }
    const std::string markdown = buffer_.Text();
    if (markdown.empty()) {
        MessageBoxW(hwnd_, L"The document is empty. Nothing to export.",
                    caption, MB_ICONWARNING);
        return;
    }

    // The whole document: the model carries the page setup.
    office::PdfExportOptions options;
    options.all_pages = true;
    options.first_page = 1;
    options.last_page = 0;

    const office::ExportResult made = office::ExportPdfBytes(markdown, options);
    if (!made.ok) {
        MessageBoxW(hwnd_, OfficeUtf8ToWide(made.message).c_str(), caption,
                    MB_ICONWARNING);
        return;
    }
    if (!ConfirmExportLoss(hwnd_, caption, made.report)) return;

    // Same contract as the Word export: the dialog names the target.
    const std::wstring path = ExportSaveDialog(
        L"PDF documents (*.pdf)\0*.pdf\0All Files\0*.*\0", L"pdf",
        ExportDefaultName(L".pdf"));
    if (path.empty()) return;  // cancelled

    if (!WriteExportBytes(path, made.bytes)) {
        MessageBoxW(hwnd_, L"Could not write the file. The export was not saved.",
                    caption, MB_ICONWARNING);
        return;
    }

    MessageBoxW(hwnd_, OfficeUtf8ToWide(office::ExportDoneText(
                    WideToUtf8(path), made.pageCount, made.report)).c_str(),
                caption, MB_ICONINFORMATION);
}

// Copy the current .json document to the clipboard as pretty-printed
// text, then open jsoneditoronline.org in the default browser: the
// command only acts when commandstate.h's needsJson gate is already
// on (a .json document), so it needs no further welcome-mode or
// empty-document check of its own.
void AppWindow::OpenInJsonEditor() {
    const std::string payload = controller_.JsonEditorPayload();
    if (payload.empty()) return;

    if (json::ShouldWarnBeforeJsonEditorCopy(payload.size())) {
        const int result = MessageBoxW(hwnd_,
            L"This document is large. Copying it to the clipboard and "
            L"opening jsoneditoronline.org may be slow in the browser.\n\n"
            L"Continue anyway?",
            L"MarkDownIt - Open in JSON Editor Online",
            MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2);
        if (result != IDYES) return;
    }

    ClipboardCopy(hwnd_, payload);
    ShellExecuteW(hwnd_, L"open", L"https://jsoneditoronline.org/",
                  nullptr, nullptr, SW_SHOWNORMAL);
}

// Apply a new zoom factor with a stable anchor: the document point
// under the mouse cursor (or the viewport center when the cursor is
// elsewhere) stays at the same screen position. All layout measures
// scale linearly with zoom, so a doc point at scrollY_ + anchorY sits
// at (scrollY_ + anchorY) * newZoom/oldZoom after the change; solve
// for the scroll offset that puts it back under the anchor.
void AppWindow::ApplyZoom(float newZoom, float focusYdip, float focusXdip) {
    float oldZoom = renderer_.GetZoom();
    renderer_.SetZoom(newZoom);  // clamps to kMinZoom..kMaxZoom
    const float newZoomClamped = renderer_.GetZoom();
    if (newZoomClamped == oldZoom) return;

    // Persist the new factor as a global view setting (see OnCreate):
    // the last zoom used is restored on the next launch, and all
    // documents in this session share it. ResetZoom() persists 1.0,
    // so a reset stays at 100% after a restart too.
    settings_.zoomFactor = renderer_.GetZoom();
    SaveSettings(settings_);

    // The focus point comes from the caller: the pointer for a wheel
    // gesture, the viewport centre for a button or a keyboard shortcut.
    // Probing the cursor here instead made a ribbon click anchor on an
    // arbitrary point whenever the mouse happened to be over the text.
    const float anchorY = focusYdip;
    const float anchorX = focusXdip;

    // Stop any in-flight scroll animation so it cannot fight the jump.
    StopScrollAnimation();

    // Re-create the text formats at the new zoom so Measure and Render
    // agree; clear zoom-dependent caches (metrics, hit-test rects, SVG).
    RecreateRenderer();
    layout_cache_.Clear();
    renderer_.ClearSvgCache();

    if (oldZoom > 0.001f) {
        const float k = newZoomClamped / oldZoom;
        // Same formula the zoom guide gives, applied per axis:
        // t' = a - s'((a - t) / s), written to keep the factor explicit.
        scrollY_ = (scrollY_ + anchorY) * k - anchorY;
        scrollX_ = (scrollX_ + anchorX) * k - anchorX;
        if (scrollX_ < 0.0f) scrollX_ = 0.0f;
    }

    // Re-measure at the new zoom so the clamp below uses the new total
    // height; UpdateScrollInfo clamps scrollY_ into [0, maxScroll].
    if (renderer_inited_ && dw_factory_ && rt_) {
        D2D1_SIZE_F size = rt_->GetSize();
        if (source_view_) {
            totalH_ =
                renderer_.MeasureSourceView(buffer_.Text(), size.width, 0.0f);
        } else {
            totalH_ = renderer_.Measure(doc_, size.width, 0.0f);
        }
    }
    UpdateScrollInfo();
    ShowZoomHud(oldZoom, newZoomClamped);
    Repaint();

    // Re-query the zoom buttons. Without this they keep whatever enabled
    // state they were given at startup, so they stay live at the maximum
    // and enabled below the minimum.
    if (g_pRibbonFramework) {
        g_pRibbonFramework->InvalidateUICommand(IDC_CMD_ZOOMIN,
            UI_INVALIDATIONS_PROPERTY, &UI_PKEY_Enabled);
        g_pRibbonFramework->InvalidateUICommand(IDC_CMD_ZOOMOUT,
            UI_INVALIDATIONS_PROPERTY, &UI_PKEY_Enabled);
    }
}

// Viewport centre, in content-window DIPs. A button or keyboard zoom uses
// this as its focus point; a wheel gesture uses the pointer instead.
static float CenterYDip(ID2D1RenderTarget* rt) {
    if (!rt) return 0.0f;
    return rt->GetSize().height * 0.5f;
}
static float CenterXDip(ID2D1RenderTarget* rt) {
    if (!rt) return 0.0f;
    return rt->GetSize().width * 0.5f;
}

void AppWindow::ZoomIn() {
    ApplyZoom(zoom::Step(renderer_.GetZoom(), true),
              CenterYDip(rt_), CenterXDip(rt_));
    // The button at the end of the range stands down (zoom guide).
    InvalidateCommandStates();
}

void AppWindow::ZoomOut() {
    ApplyZoom(zoom::Step(renderer_.GetZoom(), false),
              CenterYDip(rt_), CenterXDip(rt_));
    InvalidateCommandStates();
}

void AppWindow::ResetZoom() {
    Perform(settingsui::Apply(settings_, settingsui::SettingId::Zoom, 0),
            settingsui::SettingId::Zoom);
    InvalidateCommandStates();
}

bool AppWindow::CanZoomIn() const {
    return renderer_.GetZoom() < renderer_.kMaxZoom - 1e-4f;
}

bool AppWindow::CanZoomOut() const {
    return renderer_.GetZoom() > renderer_.kMinZoom + 1e-4f;
}

bool AppWindow::IsWrapEnabled() const {
    return renderer_.Wrap();
}

float AppWindow::ViewHeightDip() {
    // The content viewport height in DIP (what the renderer shows of
    // the document column).
    if (rt_) return rt_->GetSize().height;
    return static_cast<float>(clientH_);
}

// The appearance methods.
//
// ToggleThemeMode is what the ribbon button and the keyboard shortcut
// land in. A toggle has two states, so it moves between Light and Dark;
// System is a settings choice rather than a toggle stop, which is also
// what stops the button from lying about the third state.
void AppWindow::ToggleThemeMode() {
    const auto mode = appearance_ == theme::Appearance::Dark
        ? theme::ThemeMode::Light : theme::ThemeMode::Dark;
    Perform(settingsui::Apply(settings_, settingsui::SettingId::Theme,
                              static_cast<int>(mode)),
            settingsui::SettingId::Theme);
}

void AppWindow::SetThemeMode(theme::ThemeMode mode) {
    const theme::Appearance before = appearance_;
    theme_mode_ = mode;
    appearance_ =
        theme::ResolveAppearance(theme_mode_, platform::SystemPrefersDark());
    const theme::SwitchPlan plan = theme::PlanForSwitch(before, appearance_);
    // The choice is a setting, not document state: it persists, and it
    // never sets the dirty flag or adds an undo entry.
    settings_.themeMode = static_cast<int>(theme_mode_);
    SaveSettings(settings_);
    // The ribbon's Dark Mode button draws its pressed state from the
    // appearance this call just resolved; without the invalidation the
    // button kept the state it was built with.
    if (g_pRibbonFramework)
        g_pRibbonFramework->InvalidateUICommand(IDC_CMD_THEME,
            UI_INVALIDATIONS_PROPERTY, &UI_PKEY_BooleanValue);
    // The process-wide frame mode has to move before the window repaints,
    // or the ribbon's parent still erases with the old brush.
    ApplyPreferredAppMode(theme_mode_);
    ApplyAppearance();
    if (plan.repaint) Repaint();
}

// Pushes the resolved appearance into everything that draws.
void AppWindow::ApplyAppearance() {
    page_palette_ = PaletteFor(ActiveMarkdownStyle(), appearance_);
    renderer_.SetTheme(page_palette_);
    // The home screen is branded, not token-based, so it takes its own
    // record from the same appearance.
    welcome_.SetPalette(platform::WelcomePaletteFor(appearance_));
        welcome_.SetDark(theme::IsDark(appearance_));
    // The every-switch path: the outline pane follows the page, which in
    // dark means the page colour rather than the chrome palette's warm
    // grey.
    {
        outline_.ApplyChromePalette(
            SidePanePaletteFor(appearance_, ActiveMarkdownStyle()));
        if (outline_.IsCreated()) {
            InvalidateRect(outline_.Handle(), nullptr, TRUE);
        }
    }
    // SVG scenes cache the branch they were read with.
    renderer_.ClearSvgCache();
    ApplyNativeTheme();
    if (hwnd_content_) InvalidateRect(hwnd_content_, nullptr, TRUE);
}

// The native half: frame, scrollbars, window background and the ribbon.
// High contrast wins over the palette, because a fixed set of colours
// must not override the theme a user chose for accessibility.
void AppWindow::ApplyNativeTheme() {
    if (!hwnd_) return;
    const bool dark = appearance_ == theme::Appearance::Dark &&
                      !HighContrastActive();
    BOOL flag = dark ? TRUE : FALSE;
    // 20 is the attribute from 20H1 on; 19 is the one 1809 to 19H2 answer.
    if (FAILED(DwmSetWindowAttribute(hwnd_, 20, &flag, sizeof(flag)))) {
        DwmSetWindowAttribute(hwnd_, 19, &flag, sizeof(flag));
    }
    const wchar_t* scrollbars = dark ? L"DarkMode_Explorer" : L"Explorer";
    SetWindowTheme(hwnd_, scrollbars, nullptr);
    if (hwnd_content_) SetWindowTheme(hwnd_content_, scrollbars, nullptr);
    const HBRUSH background =
        dark ? static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH))
             : GetSysColorBrush(COLOR_WINDOW);
    SetClassLongPtrW(hwnd_, GCLP_HBRBACKGROUND,
                     reinterpret_cast<LONG_PTR>(background));
    SetRibbonDarkMode(dark);
    InvalidateRect(hwnd_, nullptr, TRUE);
}

// The live adoption path: the OS changed its appearance. An explicit
// Light or Dark choice is not overridden by it, per the reference
// guide's section 22.2.
void AppWindow::OnSystemThemeChanged() {
    if (theme_mode_ != theme::ThemeMode::System) return;
    const theme::Appearance before = appearance_;
    appearance_ =
        theme::ResolveAppearance(theme_mode_, platform::SystemPrefersDark());
    if (before == appearance_) return;
    ApplyPreferredAppMode(theme_mode_);
    ApplyAppearance();
    Repaint();
}

void AppWindow::ToggleOutline() {
    if (!outline_.IsCreated()) return;
    Perform(settingsui::Apply(settings_, settingsui::SettingId::Outline,
                              settings_.outlineVisible ? 0 : 1),
            settingsui::SettingId::Outline);
}

void AppWindow::SetOutlinePreference(bool visible) {
    settings_.outlineVisible = visible;
    const bool show = visible && !outline_items_.empty();
    if (!outline_.IsCreated()) return;
    if (show) {
        outline_.SetItems(outline_items_);
        UpdateOutlineActive();
    }
    ShowWindow(outline_.Handle(), show ? SW_SHOW : SW_HIDE);
    ResizeContentWindow();
    UpdateScrollInfo();
    if (g_pRibbonFramework)
        g_pRibbonFramework->InvalidateUICommand(IDC_CMD_OUTLINE,
            UI_INVALIDATIONS_PROPERTY, &UI_PKEY_BooleanValue);
}

bool AppWindow::IsOutlineVisible() const {
    return outline_.IsCreated() && outline_.IsVisible();
}

// The line-number preference is edited in Settings and applied by Perform.
void AppWindow::NavigateToHeading(uint32_t offset) {
    // The OpenLink anchor precedent (walk + BlockForOffset +
    // StartSpring), composed into the outline jump. Both modes scroll
    // with spring toward the heading; edit mode also lands the caret
    // at the heading text, view mode only highlights the pane row.
    const int idx = ItemIndexForOffset(outline_items_, offset);
    if (editing_) {
        sel_.Collapse({offset});
        if (hwnd_content_) SetFocus(hwnd_content_);
        UpdateCaretPosition();
        // The click may have come from the pane; return focus to the
        // document so typing resumes there.
        return;
    }
    int blkIdx = layout_cache_.BlockForOffset(offset);
    if (blkIdx < 0) return;
    const auto& blocks = layout_cache_.Blocks();
    // 15% of the viewport from the top: the heading sits near the top,
    // not glued to the edge (spec: jump leaves context visible).
    float viewH = static_cast<float>(clientH_);
    if (rt_) viewH = rt_->GetSize().height;
    float target = blocks[blkIdx].y - viewH * 0.15f;
    if (target < 0.0f) target = 0.0f;
    // View mode has no caret: mark the clicked row at once for instant
    // feedback; the spring settles with the heading at 15% of the
    // viewport, where the scroll-follow probe keeps it highlighted.
    outline_.SetActive(idx);
    StartSpring(target);
}

void AppWindow::UpdateOutlineActive() {
    // Edit mode: the caret's section is the active heading while the
    // caret is what the user works on. Once the caret has been
    // scrolled out of view, reading takes over and the viewport probe
    // drives the highlight like in view mode (caret returns to view,
    // caret rule resumes).
    if (editing_) {
        float cx = 0.f, cy = 0.f, chh = 0.f;
        const bool caretVisible =
            layout_cache_.OffsetToCaretRect(sel_.active.offset,
                                            &cx, &cy, &chh)
            && cy >= scrollY_ - 1.f
            && (cy + chh) <= scrollY_ + ViewHeightDip() + 1.f;
        if (qa_active_) {
            char line[128];
            snprintf(line, sizeof(line),
                     "qa outline sync: caretVisible=%d scroll=%.0f",
                     caretVisible ? 1 : 0, scrollY_);
            QALogLine(line);
        }
        // (ViewHeightDip: the DIP height of the content viewport.)
        if (caretVisible) {
            int idx = ItemIndexForOffset(outline_items_, sel_.active.offset);
            // A caret above the first heading belongs to the first
            // section, the way the viewport probe reads the same
            // position and the mac pane shows it; without this the
            // highlight vanished whenever the caret sat in the
            // document's opening lines.
            if (idx < 0 && !outline_items_.empty()) idx = 0;
            if (outline_.Active() != idx) outline_.SetActive(idx);
            return;
        }
        UpdateOutlineActiveFromView();
        return;
    }
    // View mode: no caret exists, the viewport owns the highlight.
    UpdateOutlineActiveFromView();
}

void AppWindow::UpdateOutlineActiveFromView() {
    // View-mode highlight: the heading whose section owns the reading
    // line, 25% down the viewport, is the one being read. Runs on
    // every scroll change (UpdateScrollInfo funnels all scroll paths)
    // and on load/toggle; in edit mode it runs once the caret has been
    // scrolled out of view, when reading takes over (UpdateOutlineActive
    // sends only that case here).
    if (!outline_.IsCreated() || !outline_.IsVisible()) return;
    if (welcome_mode_) return;
    float viewH = static_cast<float>(clientH_);
    if (rt_) viewH = rt_->GetSize().height;
    const float probeY = scrollY_ + viewH * 0.25f;
    // The last heading at or above the reading line owns it.
    const auto& blocks = layout_cache_.Blocks();
    uint32_t ownerOffset = 0;
    bool haveOwner = false;
    for (size_t b = 0; b < blocks.size(); ++b) {
        if (blocks[b].y > probeY) break;
        const Node& n = doc_.nodes[blocks[b].nodeIndex];
        if (n.block == BlockKind::Heading) {
            ownerOffset = n.contentOffset;
            haveOwner = true;
        }
    }
    if (!haveOwner) {
        // Above the first heading: no section is being read.
        if (qa_active_) {
            char line[128];
            snprintf(line, sizeof(line),
                     "qa outline probe: no owner (probeY=%.0f)", probeY);
            QALogLine(line);
        }
        if (outline_.Active() != -1) outline_.SetActive(-1);
        return;
    }
    const int idx = ItemIndexForOffset(outline_items_, ownerOffset);
    if (qa_active_) {
        char line[128];
        snprintf(line, sizeof(line),
                 "qa outline probe: idx=%d ownerOffset=%u probeY=%.0f", idx,
                 (unsigned)ownerOffset, probeY);
        QALogLine(line);
    }
    if (idx >= 0 && outline_.Active() != idx) {
        outline_.SetActive(idx);
        // Keep the highlighted row inside the pane's own viewport.
        outline_.ScrollIntoView(idx);
    }
}

void AppWindow::ToggleWrap() {
    renderer_.SetWrap(!renderer_.Wrap());
    UpdateRibbonWrapState(renderer_.Wrap());
    UpdateScrollInfo();
    Repaint();
}

void AppWindow::SelectAll() {

    // Progressive selection tiers when the caret sits in a table cell
    // (plan 19): cell, then row, then whole table, then whole document.
    // The run escalates only while the caret has not moved between
    // presses; the tier resets when any other key or click intervenes.
    if (sel_.active.offset != last_selectall_caret_) {
        last_selectall_tier_ = 0;
    }
    // Source view shows the Markdown text, not rendered cells, so the
    // cell/row/table escalation has nothing to select there. Ctrl+A is
    // the whole buffer on screen, in one press. The escalation itself is
    // the shared NextTableSelectionTier, the one the mac window calls.
    if (!source_view_) {
        const TableSelectionTier step = NextTableSelectionTier(
            doc_, buffer_.Text(), sel_.active.offset, last_selectall_tier_);
        if (step.tier != 0) {
            last_selectall_tier_ = step.tier;
            sel_.anchor = {step.start};
            sel_.active = {step.end};
            last_selectall_caret_ = step.end;
            if (editing_) UpdateCaretPosition();
            Repaint();
            return;
        }
    }
    last_selectall_tier_ = 0;
    last_selectall_caret_ = sel_.active.offset;

    sel_.anchor = {0};
    sel_.active = {static_cast<uint32_t>(buffer_.Length())};
    if (!editing_) InvalidateMarkerToggleUI();
    if (editing_) UpdateCaretPosition();
    Repaint();
}

// Context menu command IDs (must not conflict with ribbon IDs 10000+).
#define CM_UNDO     2001
#define CM_REDO     2002
#define CM_CUT      2003
#define CM_COPY     2004
#define CM_COPYFORMATTED 2016
#define CM_PASTE    2005
#define CM_SELALL   2006
#define CM_BOLD     2007
#define CM_ITALIC   2008
#define CM_CODE     2009
#define CM_EDIT     2010
#define CM_FIND     2011
#define CM_WRAP     2012
#define CM_ZOOMIN   2013
#define CM_ZOOMOUT  2014
#define CM_DELTABLE 2015

void AppWindow::ShowContextMenu(int screenX, int screenY) {
    HMENU hMenu = CreatePopupMenu();

    if (editing_) {
        // ── Edit mode menu ──
        bool canUndo = undo_stack_.CanUndo();
        bool canRedo = undo_stack_.CanRedo();
        bool hasSel  = !sel_.Empty();

        AppendMenuW(hMenu, MF_STRING | (canUndo ? 0 : MF_GRAYED),
            CM_UNDO, L"Undo\tCtrl+Z");
        AppendMenuW(hMenu, MF_STRING | (canRedo ? 0 : MF_GRAYED),
            CM_REDO, L"Redo\tCtrl+Y");
        AppendMenuW(hMenu, MF_SEPARATOR, 0, nullptr);

        AppendMenuW(hMenu, MF_STRING | (hasSel ? 0 : MF_GRAYED),
            CM_CUT, L"Cut\tCtrl+X");
        AppendMenuW(hMenu, MF_STRING | (hasSel ? 0 : MF_GRAYED),
            CM_COPY, L"Copy\tCtrl+C");
        AppendMenuW(hMenu, MF_STRING | (hasSel ? 0 : MF_GRAYED),
            CM_COPYFORMATTED, L"Copy with Formatting\tCtrl+Shift+C");
        AppendMenuW(hMenu, MF_STRING,
            CM_PASTE, L"Paste\tCtrl+V");
        AppendMenuW(hMenu, MF_STRING, CM_SELALL, L"Select All\tCtrl+A");
        AppendMenuW(hMenu, MF_SEPARATOR, 0, nullptr);

        AppendMenuW(hMenu, MF_STRING, CM_BOLD,   L"Bold\tCtrl+B");
        AppendMenuW(hMenu, MF_STRING, CM_ITALIC, L"Italic\tCtrl+I");
        AppendMenuW(hMenu, MF_STRING, CM_CODE,   L"Code\tCtrl+`");
        AppendMenuW(hMenu, MF_SEPARATOR, 0, nullptr);

        if (IsOffsetInTable(doc_, sel_.active.offset)) {
            AppendMenuW(hMenu, MF_SEPARATOR, 0, nullptr);
            AppendMenuW(hMenu, MF_STRING, CM_DELTABLE, L"Delete Table");
        }
        AppendMenuW(hMenu, MF_STRING, CM_EDIT,
            L"Switch to View Mode\tCtrl+E");
    } else {
        // ── View mode menu ──
        bool hasSel = !sel_.Empty();

        AppendMenuW(hMenu, MF_STRING | (hasSel ? 0 : MF_GRAYED),
            CM_COPY, L"Copy\tCtrl+C");
        AppendMenuW(hMenu, MF_STRING | (hasSel ? 0 : MF_GRAYED),
            CM_COPYFORMATTED, L"Copy with Formatting\tCtrl+Shift+C");
        // Cut and paste are offered here as well as in edit mode: both
        // switch to edit mode, since neither has a caret to work from in
        // view mode. Cut stays greyed with no selection, like the spec
        // requires for an empty selection.
        AppendMenuW(hMenu, MF_STRING | (hasSel ? 0 : MF_GRAYED),
            CM_CUT, L"Cut\tCtrl+X");
        AppendMenuW(hMenu, MF_STRING, CM_PASTE, L"Paste\tCtrl+V");
        AppendMenuW(hMenu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(hMenu, MF_STRING, CM_SELALL, L"Select All\tCtrl+A");
        AppendMenuW(hMenu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(hMenu, MF_STRING,
            CM_EDIT, L"Switch to Edit Mode\tCtrl+E");
    }

    // Common items for both modes.
    AppendMenuW(hMenu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(hMenu, MF_STRING, CM_WRAP,    L"Toggle Word Wrap");
    AppendMenuW(hMenu, MF_STRING, CM_ZOOMIN,  L"Zoom In\tCtrl++");
    AppendMenuW(hMenu, MF_STRING, CM_ZOOMOUT, L"Zoom Out\tCtrl+-");

    int cmd = TrackPopupMenu(hMenu,
        TPM_RIGHTBUTTON | TPM_RETURNCMD | TPM_LEFTALIGN | TPM_TOPALIGN,
        screenX, screenY, 0, hwnd_, nullptr);

    DestroyMenu(hMenu);

    // Dispatch the selected command.
    switch (cmd) {
    case CM_UNDO:    ApplyUndo(false); break;
    case CM_REDO:    ApplyUndo(true); break;
    case CM_CUT:
        if (!sel_.Empty() && editing_) {
            // Same rule as Ctrl+X: cut is editing, and a menu command
            // must not switch modes by itself.
            std::string sel_text = SelectionForClipboard();
            if (ClipboardCut(hwnd_content_, sel_text)) {
                // A CSV cell selection is one splice inside one field.
                if (controller_.InTableDocument())
                    controller_.DeleteCsvSelection();
                else
                    editor_.DeleteSelection();
                OnBufferChanged();
            }
        }
        break;
    case CM_COPY:
        if (!sel_.Empty()) {
            uint32_t s = sel_.Start(), len = sel_.Length();
            std::string sel_text = SelectionForClipboard();
            ClipboardCopy(hwnd_content_, sel_text);
        }
        break;
    case CM_COPYFORMATTED:
        if (!sel_.Empty()) {
            const std::string& source = buffer_.Text();
            const uint32_t start = std::min<uint32_t>(
                sel_.Start(), static_cast<uint32_t>(source.size()));
            const uint32_t end = std::min<uint32_t>(
                start + sel_.Length(), static_cast<uint32_t>(source.size()));
            ClipboardCopyFormatted(hwnd_content_, SelectionForClipboard(),
                                   source.substr(start, end - start),
                                   MarkdownSelectionToHtml(doc_, start, end));
        }
        break;
    case CM_PASTE: {
        // Paste is editing: a read-only document stays untouched, and the
        // menu command must not switch modes by itself.
        if (!editing_) break;
        std::string rawText;
        std::string text = ClipboardPasteRaw(hwnd_content_, &rawText);
        // A CSV paste is records, not markdown text: the shared planner
        // quotes each field and writes one record per line.
        if (controller_.InTableDocument()) {
            if (!rawText.empty() && controller_.PasteCsvText(rawText)) {
                pending_run_active_ = false;
                OnBufferChanged();
            }
            break;
        }
        // Same in-cell paste rule as Ctrl+V: strip row syntax. The
        // selection's anchor side decides, matching CaretInTable().
        if (!text.empty() && CaretInTable())
            text = SanitizePasteForTableCell(text);
        if (!text.empty() && !CaretInTable()) {
            // Excel rows become a table (§40) in one paste.
            std::string table;
            uint32_t cellCaret = 0;
            if (TabSeparatedToMarkdownTable(rawText, &table, &cellCaret)) {
                InsertPastedTableAtCaret(table, cellCaret);
                break;
            }
        }
        if (!text.empty()) {
            pending_run_active_ = false;
            pending_run_suffix_bytes_ = 0;
            editor_.InsertText(text);
            OnBufferChanged();
        }
        break;
    }
    case CM_DELTABLE: RemoveTable(); break;
    case CM_SELALL:  SelectAll(); break;
    case CM_BOLD:   ToggleBold();  break;
    case CM_ITALIC: ToggleItalic(); break;
    case CM_CODE:   ToggleCode();  break;
    case CM_EDIT:   ToggleEdit();  break;
    case CM_WRAP:   ToggleWrap(); break;
    case CM_ZOOMIN: ZoomIn(); break;
    case CM_ZOOMOUT: ZoomOut();  break;
    }
}

void AppWindow::ShowAbout() {
    MessageBoxW(hwnd_,
        L"MarkDownIt - Native Windows Markdown Viewer\n"
        L"Built with C++, Direct2D, and DirectWrite.\n"
        L"No Electron, no .NET runtime.\n\n"
        L"Drag a .md file onto the window or use Open.\n"
        L"F5 to reload, mouse wheel to scroll.",
        L"About MarkDownIt", MB_OK | MB_ICONINFORMATION);
}

void AppWindow::ShowSettings() {
    if (hwnd_content_) PostMessageW(hwnd_content_, WM_USER + 3, 0, 0);
}

std::string AppWindow::Version() const {
    return platform::WindowsAppVersion();
}

void AppWindow::Perform(unsigned effects, settingsui::SettingId id) {
    if (effects & settingsui::kSave) SaveSettings(settings_);
    if (effects & settingsui::kTheme) {
        SetThemeMode(theme::ThemeModeFromInt(settings_.themeMode));
    }
    if (effects & settingsui::kContentWidth) {
        SetContentWidthMode(settings_.contentWidthMode);
    }
    if (effects & settingsui::kOutline) {
        SetOutlinePreference(settings_.outlineVisible);
    }
    if (effects & settingsui::kLineNumbers) {
        renderer_.SetDocumentLineNumbers(settings_.documentLineNumbers);
        UpdateScrollInfo();
        Repaint();
    }
    if (effects & settingsui::kZoom) {
        ApplyZoom(renderer_.kDefaultZoom, CenterYDip(rt_), CenterXDip(rt_));
    }
    if (effects & settingsui::kFileAssociation) {
        FileAssociationKind kind = FileAssociationKind::Markdown;
        switch (id) {
        case settingsui::SettingId::DefaultReader:
            settings_.fileAssoc = true;
            SaveSettings(settings_);
            break;
        case settingsui::SettingId::DefaultSvgReader:
            kind = FileAssociationKind::Svg;
            break;
        case settingsui::SettingId::DefaultMermaidReader:
            kind = FileAssociationKind::Mermaid;
            break;
        case settingsui::SettingId::DefaultJsonReader:
            kind = FileAssociationKind::Json;
            break;
        case settingsui::SettingId::DefaultCsvReader:
            kind = FileAssociationKind::Csv;
            break;
        default:
            return;
        }
        wchar_t exePath[MAX_PATH] = {};
        GetModuleFileNameW(hinst_, exePath, MAX_PATH);
        RegisterFileAssociation(exePath, kind);
    }
    if (effects & settingsui::kClearRecent) {
        settings_.recentFiles.clear();
        SaveSettings(settings_);
        welcome_.SetRecentFiles(settings_.recentFiles);
        Repaint();
    }
    if (effects & settingsui::kOpenUrl) {
        (void)platform::OpenExternalUrl(settingsui::Url(id));
    }
    if (g_pRibbonFramework) InvalidateCommandStates();
}

//
// Settings (Fil menu)
//

void AppWindow::SetContentWidthMode(int mode) {
    if (mode < 0 || mode > 3) mode = 0;
    settings_.contentWidthMode = mode;
    renderer_.SetContentWidthMode(mode);
    SaveSettings(settings_);
    layout_cache_.Clear();
    renderer_.ClearSvgCache();
    if (hwnd_content_) PostMessage(hwnd_content_, WM_USER + 1, 0, 0);
}

//
// Main window WndProc.
// Handles WM_SIZE, WM_DROPFILES, WM_DESTROY, WM_DPICHANGED.
// Does NOT handle WM_PAINT (validated by DefWindowProc, ribbon paints NC).
//
LRESULT AppWindow::WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    // The print contract's build message arrives here from its own
    // thread: answer on this thread, inside this loop, so every layout
    // walk stays where the renderer lives. A registered message, so no
    // WM_ range can collide with it.
    if (print_winrt::HandleWindowMessage(hwnd, msg, wp, lp)) return 0;
    switch (msg) {
        case WM_CREATE:    OnCreate(hwnd);   return 0;
        case WM_DROPFILES: OnDropFiles(hwnd, (HDROP)wp); return 0;
        case WM_MOVE: {
            // Debounce-save window placement when the window is moved.
            SetTimer(hwnd_, 5, 500, nullptr);
            return 0;
        }
        case WM_SIZE: {
            int w = LOWORD(lp), h = HIWORD(lp);
            OnSize(hwnd, w, h);
            return 0;
        }
        case WM_SETTINGCHANGE: {
            // The OS appearance is one of the settings that arrives this
            // way. Only "ImmersiveColorSet" matters here; anything else
            // (a font change, a locale change) is not ours to act on.
            if (lp && std::wcscmp(reinterpret_cast<LPCWSTR>(lp),
                                  L"ImmersiveColorSet") == 0) {
                OnSystemThemeChanged();
            }
            return 0;
        }
        case WM_DPICHANGED: {
            UpdateDpi();
            // RecreateRenderer resets renderer_inited_ before re-init;
            // EnsureRenderer alone would early-return and leave the
            // renderer destroyed (blank content until a zoom change).
            RecreateRenderer();
            RECT* rc = (RECT*)lp;
            SetWindowPos(hwnd, nullptr, rc->left, rc->top,
                rc->right - rc->left, rc->bottom - rc->top,
                SWP_NOZORDER | SWP_NOACTIVATE);
            ResizeContentWindow();
            Repaint();
            diag::TraceFmt("WM_DPICHANGED dpi=%d findvis=%d", dpi_,
                           find_bar_.IsVisible() ? 1 : 0);
            return 0;
        }
        case WM_TIMER:
            if (wp == kQATimerId) {
                QAAdvance();
            } else if (wp == 1) {
                KillTimer(hwnd_, 1);
                ResizeContentWindow();
                Repaint();
            } else if (wp == 3) {
                // Open file from command line after init is complete.
                KillTimer(hwnd_, 3);
                ProcessPendingFile();
            } else if (wp == 5) {
                // Debounced window placement save after resize.
                KillTimer(hwnd_, 5);
                SaveWinPlacement(hwnd_);
            }
            return 0;
        case FileWatcher::WM_USER_RELOAD: OnFileChangedOnDisk(); return 0;
        case WM_ERASEBKGND: {
            // Fill the client so any uncovered band, for example while the
            // find strip re-docks after a monitor or DPI switch, reads as
            // chrome instead of as a black hole. WS_CLIPCHILDREN keeps the
            // fill out of the children's areas.
            HDC dc = reinterpret_cast<HDC>(wp);
            RECT rc = {};
            GetClientRect(hwnd, &rc);
            FillRect(dc, &rc, GetSysColorBrush(COLOR_BTNFACE));
            return 1;
        }
        case WM_CLOSE:      OnClose();        return 0;
        case WM_DESTROY:   OnDestroy();  return 0;
        case WM_PAINT: {
            // The main window owns no visuals of its own, the ribbon and
            // the content child paint themselves, but it still paints the
            // chrome fill above so uncovered bands never show black.
            PAINTSTRUCT ps = {};
            HDC dc = BeginPaint(hwnd, &ps);
            if (dc) {
                RECT rc = {};
                GetClientRect(hwnd, &rc);
                FillRect(dc, &rc, GetSysColorBrush(COLOR_BTNFACE));
            }
            EndPaint(hwnd, &ps);
            return 0;
        }
        default: return DefWindowProcW(hwnd, msg, wp, lp);
    }
}

//
// Content child window WndProc.
// Handles WM_PAINT, WM_VSCROLL, WM_MOUSEWHEEL, WM_KEYDOWN, WM_SIZE.
//
LRESULT AppWindow::ContentWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_DESTROY:
            if (svg_animation_timer_) {
                KillTimer(hwnd, svg_animation_timer_);
                svg_animation_timer_ = 0;
                svg_animation_started_ = 0;
            }
            HideZoomHud();
            return 0;
        case WM_APP + 1: {
            // Grid table picker sent col (wParam) and row (lParam).
            ReleaseCapture();
            InsertTableFromGrid(static_cast<int>(wp),
                                static_cast<int>(lp));
            return 0;
        }
        case WM_PAINT:     OnContentPaint(hwnd); return 0;
        case WM_ERASEBKGND: return 1; // D2D handles all painting
        case WM_LBUTTONDOWN: {
            int x = GET_X_LPARAM(lp);
            int y = GET_Y_LPARAM(lp);
            OnLButtonDown(hwnd, x, y);
            return 0;
        }
        case WM_LBUTTONDBLCLK: {
            int x = GET_X_LPARAM(lp);
            int y = GET_Y_LPARAM(lp);
            OnLButtonDblClk(hwnd, x, y);
            return 0;
        }
        case WM_MOUSEMOVE: {
            int x = GET_X_LPARAM(lp);
            int y = GET_Y_LPARAM(lp);
            OnMouseMove(hwnd, x, y);
            return 0;
        }
        case WM_CAPTURECHANGED:
        case WM_CANCELMODE:
            margin_selecting_ = false;
            margin_anchor_block_ = -1;
            word_dragging_ = false;
            paragraph_dragging_ = false;
            selection_dragging_ = false;
            text_drag_candidate_ = false;
            text_dragging_ = false;
            text_drag_start_ = 0;
            text_drag_length_ = 0;
            paragraph_anchor_block_ = -1;
            return 0;
        case WM_LBUTTONUP:   OnLButtonUp(hwnd);   return 0;
        case WM_CONTEXTMENU: {
            int x = GET_X_LPARAM(lp);
            int y = GET_Y_LPARAM(lp);
            ShowContextMenu(x, y);
            return 0;
        }
        case WM_IME_COMPOSITION:
            OnImeComposition(lp);
            return 0;
        case WM_IME_ENDCOMPOSITION:
            OnImeEndComposition();
            return 0;
        case WM_CHAR:        OnChar(hwnd, static_cast<wchar_t>(wp)); return 0;
        case WM_SETFOCUS:  OnSetFocus(hwnd);  return 0;
        case WM_KILLFOCUS: OnKillFocus(hwnd); return 0;
        case WM_VSCROLL:    OnContentVScroll(hwnd, (int)LOWORD(wp), (int)HIWORD(wp)); return 0;
        case WM_HSCROLL:    OnContentHScroll(hwnd, (int)LOWORD(wp), (int)HIWORD(wp)); return 0;
        case WM_MOUSEWHEEL: {
            int delta = GET_WHEEL_DELTA_WPARAM(wp);
            // Ctrl+wheel zooms instead of scrolling; ApplyZoom anchors on
            // the point under the cursor. Deltas accumulate in
            // wheel_zoom_acc_ so precision trackpads (small deltas) also
            // step once per 120 WHEEL_DELTA notch. Returns early: no
            // scrolling path runs for the same event.
            if (GET_KEYSTATE_WPARAM(wp) & MK_CONTROL) {
                // WM_MOUSEWHEEL packs the cursor position in screen
                // coordinates; the zoom has to keep whatever content point
                // sits under it in the same place on screen.
                float focusX = CenterXDip(rt_);
                float focusY = CenterYDip(rt_);
                POINT pt = {};
                if (hwnd_content_ && GetCursorPos(&pt)) {
                    ScreenToClient(hwnd_content_, &pt);
                    RECT rc = {};
                    GetClientRect(hwnd_content_, &rc);
                    if (pt.x >= 0 && pt.y >= 0 &&
                        pt.x < rc.right && pt.y < rc.bottom) {
                        // Every layout measure is in DIPs, so the anchor
                        // must be too. At 150% scaling the raw client
                        // pixels overshoot and the point under the cursor
                        // drifts away from where it was.
                        const float dip = 96.0f / static_cast<float>(dpi_);
                        focusX = static_cast<float>(pt.x) * dip;
                        focusY = static_cast<float>(pt.y) * dip;
                    }
                }
                wheel_zoom_acc_ += static_cast<float>(delta);
                while (wheel_zoom_acc_ >= WHEEL_DELTA) {
                    ApplyZoom(zoom::Step(renderer_.GetZoom(), true),
                              focusY, focusX);
                    wheel_zoom_acc_ -= WHEEL_DELTA;
                }
                while (wheel_zoom_acc_ <= -WHEEL_DELTA) {
                    ApplyZoom(zoom::Step(renderer_.GetZoom(), false),
                              focusY, focusX);
                    wheel_zoom_acc_ += WHEEL_DELTA;
                }
                return 0;
            }
            wheel_zoom_acc_ = 0.0f;
            // Shift+wheel scrolls sideways. The guide asks for this where
            // horizontal scrolling exists, which it now does at high zoom.
            // Natural direction is preserved: shift+wheel down still moves
            // content down, it just moves the window right.
            if (GET_KEYSTATE_WPARAM(wp) & MK_SHIFT) {
                // One notch moves as far as it does vertically (it was 3 px).
                float shift = -static_cast<float>(delta) /
                              static_cast<float>(WHEEL_DELTA) * WHEEL_STEP_PX;
                scrollX_ += shift;
                if (scrollX_ < 0.0f) scrollX_ = 0.0f;
                UpdateScrollInfo();
                RepaintScroll();
                UpdateCaretPosition();
                return 0;
            }
            OnContentMouseWheel(hwnd, delta);
            return 0;
        }
        case WM_MOUSEHWHEEL: {
            // Trackpads and tilt wheels send this directly instead of
            // synthesizing shift+WM_MOUSEWHEEL. Positive delta means the
            // content moves right, same convention as GET_WHEEL_DELTA_WPARAM
            // on WM_MOUSEWHEEL, so the step reuses the same scaling.
            int delta = GET_WHEEL_DELTA_WPARAM(wp);
            float shift = static_cast<float>(delta) /
                          static_cast<float>(WHEEL_DELTA) * WHEEL_STEP_PX;
            scrollX_ += shift;
            if (scrollX_ < 0.0f) scrollX_ = 0.0f;
            UpdateScrollInfo();
            RepaintScroll();
            UpdateCaretPosition();
            return 0;
        }
        case WM_KEYDOWN:
            OnKeyDown(hwnd, wp, lp);
            return 0;
        case WM_SIZE: {
            int w = LOWORD(lp), h = HIWORD(lp);
            OnContentSize(hwnd, w, h);
            return 0;
        }
        case WM_TIMER:
            if (wp == kZoomHudTimerId) {
                const auto now = GetTickCount64();
                if (!zoom_hud_.Tick(now)) {
                    HideZoomHud();
                    // Tick retires active state first, so explicitly clear
                    // the last painted frame even after a delayed timer.
                    Repaint();
                } else if (zoom_hud_.Opacity(now) != zoom_hud_painted_opacity_) {
                    // The steady hold needs no document measure or render.
                    Repaint();
                }
            } else if (wp == 7) {
                KillTimer(hwnd, 7);
                if (editing_) {
                    if (GetFocus() != hwnd) SetFocus(hwnd);
                    UpdateCaretPosition();
                    if (has_focus_ && !caret_visible_) EnsureCaretVisible();
                }
            } else if (wp == 8) {
                // The painted caret's blink phase (the system's interval).
                BlinkPaintedCaret();
            } else if (wp == 9) {
                if (source_view_ || !controller_.fileFormat().isSvg ||
                    !has_focus_ || IsIconic(hwnd_) || IsIconic(hwnd_content_)) {
                    if (svg_animation_timer_) {
                        KillTimer(hwnd, 9);
                        svg_animation_timer_ = 0;
                        svg_animation_started_ = 0;
                    }
                } else {
                    const ULONGLONG now = GetTickCount64();
                    const double elapsed = svg_animation_started_ == 0
                        ? 0.0
                        : static_cast<double>(now - svg_animation_started_) / 1000.0;
                    renderer_.TickSvgAnimation(elapsed);
                    Repaint();
                }
            } else if (wp == 4) {
                OnScrollTick();
            } else if (wp == 2) {
                // Reparse debounce timer for large documents
                // (armed by ScheduleReparse at >= 100 KB).
                KillTimer(hwnd_content_, 2);
                reparse_timer_ = 0;
                OnReparseTimer();
            }
            return 0;
        case WM_USER + 1: {  // Deferred settings change (width, etc.)
            diag::Trace("WM_USER+1 enter");
            // Invalidations moved to timer 6 (see SetContentWidthMode);
            // only scroll + repaint remain here.
            UpdateScrollInfo();
            diag::Trace("WM_USER+1 scroll info updated");
            RedrawWindow(hwnd_content_, nullptr, nullptr,
                RDW_INVALIDATE | RDW_UPDATENOW | RDW_ERASE);
            diag::Trace("WM_USER+1 repaint done");
            return 0;
        }
        case WM_USER + 3: {  // Open after the Ribbon closes.
            SettingsWindowWin::Show(
                hwnd_, this, appearance_ == theme::Appearance::Dark);
            return 0;
        }
        default: return DefWindowProcW(hwnd, msg, wp, lp);
    }
}

LRESULT CALLBACK AppWindow::WndProcThunk(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    AppWindow* self = nullptr;
    if (msg == WM_CREATE) {
        CREATESTRUCTW* cs = (CREATESTRUCTW*)lp;
        self = (AppWindow*)cs->lpCreateParams;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)self);
    } else {
        self = (AppWindow*)GetWindowLongPtrW(hwnd, GWLP_USERDATA);
    }
    if (self) return self->WndProc(hwnd, msg, wp, lp);
    return DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT CALLBACK AppWindow::ContentWndProcThunk(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    AppWindow* self = nullptr;
    if (msg == WM_CREATE) {
        CREATESTRUCTW* cs = (CREATESTRUCTW*)lp;
        self = (AppWindow*)cs->lpCreateParams;
        // Content window also stores a pointer to the AppWindow.
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)self);
    } else {
        self = (AppWindow*)GetWindowLongPtrW(hwnd, GWLP_USERDATA);
    }
    if (self) return self->ContentWndProc(hwnd, msg, wp, lp);
    return DefWindowProcW(hwnd, msg, wp, lp);
}
