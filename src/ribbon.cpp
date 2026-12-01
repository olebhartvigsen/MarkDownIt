#include "ribbon.h"
#include "crash_trace.h"
#include "app.h"
#include "commandstate.h"
#include <oleacc.h>
#include <cwchar>
#include <vector>

namespace {
bool MatchRibbonButton(IAccessible* object, VARIANT child,
                       const wchar_t* label, RECT* bounds) {
    VARIANT role = {}, state = {};
    BSTR name = nullptr;
    bool match = false;
    if (SUCCEEDED(object->get_accRole(child, &role)) && role.vt == VT_I4 &&
        (role.lVal == ROLE_SYSTEM_PUSHBUTTON ||
         role.lVal == ROLE_SYSTEM_BUTTONDROPDOWN) &&
        SUCCEEDED(object->get_accState(child, &state)) && state.vt == VT_I4 &&
        !(state.lVal & (STATE_SYSTEM_INVISIBLE | STATE_SYSTEM_OFFSCREEN)) &&
        SUCCEEDED(object->get_accName(child, &name)) && name &&
        std::wcscmp(name, label) == 0) {
        long x = 0, y = 0, width = 0, height = 0;
        if (SUCCEEDED(object->accLocation(&x, &y, &width, &height, child)) &&
            width > 0 && height > 0) {
            *bounds = {x, y, x + width, y + height};
            match = true;
        }
    }
    SysFreeString(name);
    VariantClear(&state);
    VariantClear(&role);
    return match;
}

bool FindRibbonButton(IAccessible* object, const wchar_t* label,
                      RECT* bounds, int depth, int* budget) {
    if (depth > 24 || --*budget < 0) return false;
    VARIANT self = {};
    self.vt = VT_I4;
    self.lVal = CHILDID_SELF;
    if (MatchRibbonButton(object, self, label, bounds)) return true;
    long count = 0, fetched = 0;
    if (FAILED(object->get_accChildCount(&count)) || count <= 0 ||
        count > 4096) return false;
    std::vector<VARIANT> children(static_cast<size_t>(count));
    const HRESULT hr = AccessibleChildren(object, 0, count, children.data(), &fetched);
    bool found = false;
    if (SUCCEEDED(hr)) {
        for (long i = 0; i < fetched && !found && *budget > 0; ++i) {
            VARIANT& child = children[static_cast<size_t>(i)];
            if (child.vt == VT_DISPATCH && child.pdispVal) {
                IAccessible* accessible = nullptr;
                if (SUCCEEDED(child.pdispVal->QueryInterface(
                        __uuidof(IAccessible), reinterpret_cast<void**>(&accessible)))) {
                    found = FindRibbonButton(accessible, label, bounds, depth + 1, budget);
                    accessible->Release();
                }
            } else if (child.vt == VT_I4) {
                --*budget;
                found = MatchRibbonButton(object, child, label, bounds);
            }
        }
    }
    for (auto& child : children) VariantClear(&child);
    return found;
}
} // namespace

bool GetRibbonButtonRect(HWND hwnd, const wchar_t* label, RECT* bounds) {
    if (!hwnd || !label || !bounds) return false;
    IAccessible* root = nullptr;
    if (FAILED(AccessibleObjectFromWindow(hwnd, OBJID_CLIENT,
            __uuidof(IAccessible), reinterpret_cast<void**>(&root)))) return false;
    // Query current bounds rather than caching them across DPI/size changes.
    int budget = 4096;
    const bool found = FindRibbonButton(root, label, bounds, 0, &budget);
    root->Release();
    return found;
}

// Module-level globals.
IUIFramework* g_pRibbonFramework = NULL;

// The dark-mode property key the ribbon framework reads but never
// documents: a VT_BOOL at id 2004 on the framework's property store.
// Spelled out here rather than included from a header, because no SDK
// header carries it.
//
// What the flag does and does not reach.
//
// The tab strip and its captions are the framework's pixels. Nothing in
// this repository draws them: the app hands over the markup
// (src/ribbon.xml, cmdTabHome Id 10001) and, here, one boolean. The
// framework never asks the app about a tab, so no caption can be a
// command state or a theme token of ours: the QA trace of run
// 46601131443 carries no UpdateProperty for 10001 or 10002, and no
// property of any kind is queried for them.
//
// With the flag on, the framework paints the ribbon body and the
// selected tab's card at #202020 and the captions from two of its own
// entries: the selected tab's caption from a selected-tab entry, the
// others from the tab text entry. Measured in that run: selected
// #ffffff, other #efefef, a disabled button's label #b8b8b8. In light
// mode both captions are #3c3c3c, so the selected tab has a caption
// entry of its own only in dark mode. That is why a fault in it shows
// up only in dark mode, and why the Home tab (the tab the window opens
// on, so the selected one) can read grey while Format reads normal.
//
// The framework offers no property for that entry. Its documented colour
// keys are UI_PKEY_GlobalBackgroundColor, UI_PKEY_GlobalHighlightColor
// and UI_PKEY_GlobalTextColor (the Ribbon "Customizing Ribbon Colors"
// guide): HSB, global, applied to every element, and described for a
// light scheme where the text is darker than the ribbon's lightest
// shade. None of them addresses one caption, so the honest answer is the
// documented limit, not a second tab strip. references/
// night-mode-reference.md, "The ribbon in dark mode on Windows", carries
// the measurement, the limit and the fallback if a future build makes
// the caption unreadable.
#ifndef UI_PKEY_DarkModeRibbon
DEFINE_UIPROPERTYKEY(UI_PKEY_DarkModeRibbon, VT_BOOL, 2004);
#endif

void SetRibbonDarkMode(bool dark) {
    if (!g_pRibbonFramework) return;
    IPropertyStore* store = nullptr;
    // __uuidof rather than IID_PPV_ARGS: the macro lives in a header the
    // ribbon translation unit does not otherwise need.
    if (FAILED(g_pRibbonFramework->QueryInterface(
            __uuidof(IPropertyStore), reinterpret_cast<void**>(&store))) ||
        !store) {
        return;
    }
    // A VT_BOOL owns nothing, so the variant is built by hand and needs
    // no PropVariantInit/Clear pair (and no header for them).
    PROPVARIANT value = {};
    value.vt = VT_BOOL;
    value.boolVal = dark ? VARIANT_TRUE : VARIANT_FALSE;
    store->SetValue(UI_PKEY_DarkModeRibbon, value);
    store->Commit();
    store->Release();
}
IUIApplication* g_pRibbonApplication = NULL;
UINT g_ribbonHeight = 0;

//
// Framework init/destroy.
//

bool InitRibbon(HWND hWnd, AppWindow* app)
{
    HRESULT hr = CoCreateInstance(CLSID_UIRibbonFramework, NULL,
        CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&g_pRibbonFramework));
    if (FAILED(hr) || !g_pRibbonFramework)
        return false;

    hr = CRibbonApplication::CreateInstance(app, &g_pRibbonApplication);
    if (FAILED(hr) || !g_pRibbonApplication)
        return false;

    hr = g_pRibbonFramework->Initialize(hWnd, g_pRibbonApplication);
    if (FAILED(hr))
    {
        // Release both COM objects so no zombie framework keeps
        // receiving state pushes from UpdateRibbon* helpers.
        g_pRibbonFramework->Release();
        g_pRibbonFramework = NULL;
        g_pRibbonApplication->Release();
        g_pRibbonApplication = NULL;
        return false;
    }

    // MARKDOWNIT_RIBBON is the resource name in the .rc file.
    hr = g_pRibbonFramework->LoadUI(GetModuleHandle(NULL), L"MARKDOWNIT_RIBBON");
    if (FAILED(hr))
    {
        g_pRibbonFramework->Destroy();
        g_pRibbonFramework->Release();
        g_pRibbonFramework = NULL;
        g_pRibbonApplication->Release();
        g_pRibbonApplication = NULL;
        return false;
    }

    return true;
}

void DestroyRibbon()
{
    if (g_pRibbonFramework)
    {
        g_pRibbonFramework->Destroy();
        g_pRibbonFramework->Release();
        g_pRibbonFramework = NULL;
    }
    if (g_pRibbonApplication)
    {
        g_pRibbonApplication->Release();
        g_pRibbonApplication = NULL;
    }
    g_ribbonHeight = 0;
}

void UpdateRibbonWrapState(bool wrapped)
{
    if (!g_pRibbonFramework) return;
    // Set the toggle state of the Wrap command.
    PROPVARIANT var;
    PropVariantInit(&var);
    var.vt = VT_BOOL;
    var.boolVal = wrapped ? VARIANT_TRUE : VARIANT_FALSE;
    g_pRibbonFramework->SetUICommandProperty(IDC_CMD_WRAP,
        UI_PKEY_BooleanValue, var);
    PropVariantClear(&var);
}

void SetRibbonToggle(UINT cmdId, bool on)
{
    if (!g_pRibbonFramework) return;
    PROPVARIANT var;
    PropVariantInit(&var);
    var.vt = VT_BOOL;
    var.boolVal = on ? VARIANT_TRUE : VARIANT_FALSE;
    g_pRibbonFramework->SetUICommandProperty(cmdId,
        UI_PKEY_BooleanValue, var);
    PropVariantClear(&var);
}

void UpdateRibbonFormatState(const FormatState& state, bool code_block)
{
    if (!g_pRibbonFramework) return;
    SetRibbonToggle(IDC_CMD_BOLD, state.bold);
    SetRibbonToggle(IDC_CMD_ITALIC, state.italic);
    // The Code toggle stands for the block the caret sits in as well as
    // for the inline mark: inside a code block it is that block's own
    // toggle, so it draws pressed there (the mac format bar asks the same
    // question through commands::BlockOf).
    SetRibbonToggle(IDC_CMD_CODE, state.code || code_block);
    SetRibbonToggle(IDC_CMD_STRIKE, state.strike);
    SetRibbonToggle(IDC_CMD_BULLETS, state.inBullets);
    SetRibbonToggle(IDC_CMD_NUMBERING, state.inNumbering);
    SetRibbonToggle(IDC_CMD_QUOTE, state.inQuote);
    // H1/H2/H3 are not toggle buttons; they are action buttons.
    // We use the pressed state to show "current heading level"
    // via BooleanValue on toggle-style commands only.
    SetRibbonToggle(IDC_CMD_H1, state.headingLevel == 1);
    SetRibbonToggle(IDC_CMD_H2, state.headingLevel == 2);
    SetRibbonToggle(IDC_CMD_H3, state.headingLevel == 3);
}

//
// CRibbonApplication: IUIApplication implementation.
//

HRESULT CRibbonApplication::CreateInstance(AppWindow* app, IUIApplication** ppApp)
{
    if (!ppApp) return E_POINTER;
    *ppApp = NULL;
    CRibbonApplication* p = new CRibbonApplication(app);
    if (!p) return E_OUTOFMEMORY;
    *ppApp = static_cast<IUIApplication*>(p);
    return S_OK;
}

CRibbonApplication::~CRibbonApplication()
{
    if (m_pCommandHandler)
    {
        m_pCommandHandler->Release();
        m_pCommandHandler = NULL;
    }
}

STDMETHODIMP_(ULONG) CRibbonApplication::AddRef()
{
    return InterlockedIncrement(&m_cRef);
}

STDMETHODIMP_(ULONG) CRibbonApplication::Release()
{
    LONG cRef = InterlockedDecrement(&m_cRef);
    if (cRef == 0) delete this;
    return cRef;
}

STDMETHODIMP CRibbonApplication::QueryInterface(REFIID iid, void** ppv)
{
    if (!ppv) return E_POINTER;
    if (iid == __uuidof(IUnknown))
        *ppv = static_cast<IUnknown*>(this);
    else if (iid == __uuidof(IUIApplication))
        *ppv = static_cast<IUIApplication*>(this);
    else
    {
        *ppv = NULL;
        return E_NOINTERFACE;
    }
    AddRef();
    return S_OK;
}

STDMETHODIMP CRibbonApplication::OnCreateUICommand(
    UINT nCmdID, UI_COMMANDTYPE typeID,
    IUICommandHandler** ppCommandHandler)
{
    UNREFERENCED_PARAMETER(nCmdID);

    if (!m_pCommandHandler)
    {
        HRESULT hr = CRibbonCommandHandler::CreateInstance(m_pApp, &m_pCommandHandler);
        if (FAILED(hr)) return hr;
    }
    return m_pCommandHandler->QueryInterface(IID_PPV_ARGS(ppCommandHandler));
}

STDMETHODIMP CRibbonApplication::OnViewChanged(
    UINT viewId, UI_VIEWTYPE typeId,
    IUnknown* pView, UI_VIEWVERB verb, INT uReasonCode)
{
    UNREFERENCED_PARAMETER(uReasonCode);
    UNREFERENCED_PARAMETER(viewId);

    if (UI_VIEWTYPE_RIBBON != typeId)
        return E_NOTIMPL;

    switch (verb)
    {
    case UI_VIEWVERB_CREATE:
        return S_OK;

    case UI_VIEWVERB_SIZE:
    {
        // The ribbon was resized. Get its new height so the app can
        // offset its content area below the ribbon.
        IUIRibbon* pRibbon = NULL;
        HRESULT hr = pView->QueryInterface(IID_PPV_ARGS(&pRibbon));
        if (SUCCEEDED(hr))
        {
            hr = pRibbon->GetHeight(&g_ribbonHeight);
            pRibbon->Release();
            // Notify AppWindow to re-layout.
            if (m_pApp)
                m_pApp->OnRibbonHeightChanged();
        }
        return S_OK;
    }

    case UI_VIEWVERB_DESTROY:
        return S_OK;
    }
    return E_NOTIMPL;
}

STDMETHODIMP CRibbonApplication::OnDestroyUICommand(
    UINT32 nCmdID, UI_COMMANDTYPE typeID,
    IUICommandHandler* commandHandler)
{
    UNREFERENCED_PARAMETER(nCmdID);
    UNREFERENCED_PARAMETER(typeID);
    UNREFERENCED_PARAMETER(commandHandler);
    return E_NOTIMPL;
}

//
// CRibbonCommandHandler: IUICommandHandler implementation.
//

HRESULT CRibbonCommandHandler::CreateInstance(AppWindow* app, IUICommandHandler** ppHandler)
{
    if (!ppHandler) return E_POINTER;
    *ppHandler = NULL;
    CRibbonCommandHandler* p = new CRibbonCommandHandler(app);
    if (!p) return E_OUTOFMEMORY;
    *ppHandler = static_cast<IUICommandHandler*>(p);
    return S_OK;
}

STDMETHODIMP_(ULONG) CRibbonCommandHandler::AddRef()
{
    return InterlockedIncrement(&m_cRef);
}

STDMETHODIMP_(ULONG) CRibbonCommandHandler::Release()
{
    LONG cRef = InterlockedDecrement(&m_cRef);
    if (cRef == 0) delete this;
    return cRef;
}

STDMETHODIMP CRibbonCommandHandler::QueryInterface(REFIID iid, void** ppv)
{
    if (!ppv) return E_POINTER;
    if (iid == __uuidof(IUnknown))
        *ppv = static_cast<IUnknown*>(this);
    else if (iid == __uuidof(IUICommandHandler))
        *ppv = static_cast<IUICommandHandler*>(this);
    else
    {
        *ppv = NULL;
        return E_NOINTERFACE;
    }
    AddRef();
    return S_OK;
}

// Allocate a VT_LPWSTR value with CoTaskMemAlloc. The Ribbon framework frees
// UI_PKEY_Label strings through PropVariantClear, which calls CoTaskMemFree;
// SysAllocString-backed memory freed that way is an allocator mismatch with a
// 4-byte OLEAUT header offset and corrupts the heap (0xC0000374 in ntdll,
// WER 2026-09-14 09:25:05). The SDK's UIInitPropertyToString helper is not
// present in modern Windows SDK headers, so the allocation is done here.
static HRESULT SetCmdLabel(const wchar_t* label, PROPVARIANT* out)
{
    if (!out || !label) return E_POINTER;
    size_t len = wcslen(label);
    PWSTR copy = static_cast<PWSTR>(
        CoTaskMemAlloc((len + 1) * sizeof(wchar_t)));
    if (!copy) return E_OUTOFMEMORY;
    wmemcpy(copy, label, len + 1);
    out->vt = VT_LPWSTR;
    out->pwszVal = copy;
    return S_OK;
}

STDMETHODIMP CRibbonCommandHandler::UpdateProperty(
    UINT nCmdID, REFPROPERTYKEY key,
    const PROPVARIANT* ppropvarCurrentValue,
    PROPVARIANT* ppropvarNewValue)
{
    UNREFERENCED_PARAMETER(ppropvarCurrentValue);
    diag::TraceFmt("UpdateProperty enter cmd=%u", nCmdID);

    // Toggle buttons that stand for a mode: the pressed state comes from
    // commands::Checked over the same context the enabled state reads.
    // One branch for all of them, so a new toggle cannot be added to the
    // markup and forgotten here (the Dark Mode button was, and stayed
    // unpressed in both appearances).
    if (ppropvarNewValue && IsEqualPropertyKey(key, UI_PKEY_BooleanValue))
    {
        const commands::CommandSpec* spec =
            commands::FindByRibbonId(nCmdID);
        if (spec && m_pApp)
        {
            const commands::Mark mark =
                commands::Checked(spec->id, m_pApp->CommandContext());
            if (mark != commands::Mark::None)
            {
                ppropvarNewValue->vt = VT_BOOL;
                ppropvarNewValue->boolVal =
                    mark == commands::Mark::On ? VARIANT_TRUE : VARIANT_FALSE;
                return S_OK;
            }
        }
    }

    // Settings buttons (Fil menu): dynamic labels reflect current state.
    // cmdAssocMd shows "Associate .md files" or "Unassociate .md files".
    // Width entries carry a checkmark prefix on the active width, the
    // native menu idiom for a chosen item: UICC's content model for a
    // MenuGroup allows no toggle or checkbox controls, so the mark
    // rides on the label text.
    if (ppropvarNewValue && IsEqualPropertyKey(key, UI_PKEY_Label))
    {
        diag::TraceFmt("UpdateProperty label branch cmd=%u", nCmdID);
        if (nCmdID == IDC_CMD_ASSOC_MD)
        {
            diag::TraceFmt("UpdateProperty assoc label, IsMdRegistered begin");
            bool on = (m_pApp && m_pApp->IsMdRegistered());
            diag::TraceFmt("UpdateProperty assoc label done on=%d", (int)on);
            const wchar_t* lbl = on
                ? L"Unassociate .md files"
                : L"Associate .md files";
            diag::TraceFmt("assoc label SetCmdLabel begin");
            HRESULT hrAssoc = SetCmdLabel(lbl, ppropvarNewValue);
            diag::TraceFmt("assoc label alloc done hr=0x%08X",
                           (unsigned)hrAssoc);
            return hrAssoc;
        }
        static const UINT widthCmds[4] = {
            IDC_CMD_WIDTH_STD, IDC_CMD_WIDTH_960,
            IDC_CMD_WIDTH_1600, IDC_CMD_WIDTH_FULL
        };
        static const wchar_t* const widthLabels4[4] = {
            L"Standard", L"960 px", L"1600 px", L"Full Width"
        };
        for (int i = 0; i < 4; ++i) {
            if (nCmdID == widthCmds[i]) {
                int mode = m_pApp ? m_pApp->GetContentWidthMode() : 0;
                // buf lives in the loop body: lbl must not outlive it.
                // The earlier version built buf inside "if (mode == i)",
                // so lbl pointed into a dead scope by the time the
                // trace calls and SetCmdLabel ran, and the mark the
                // user was supposed to see never survived the trip.
                wchar_t buf[40];
                buf[0] = (wchar_t)0x2713;  // check mark
                buf[1] = L' ';
                wcsncpy_s(buf + 2, 38, widthLabels4[i], _TRUNCATE);
                const wchar_t* lbl =
                    (mode == i) ? buf : widthLabels4[i];
                diag::TraceFmt("UpdateProperty width label i=%d mode=%d",
                               i, mode);
                HRESULT hrWidth = SetCmdLabel(lbl, ppropvarNewValue);
                diag::TraceFmt("UpdateProperty width label done i=%d hr=0x%08X",
                               i, (unsigned)hrWidth);
                return hrWidth;
            }
        }
    }

    // Enable/disable format buttons based on edit mode.
    if (ppropvarNewValue && IsEqualPropertyKey(key, UI_PKEY_Enabled))
    {
        diag::TraceFmt("UpdateProperty enabled branch cmd=%u", nCmdID);

        // The File menu realizes its item views lazily at the first
        // open, so the startup Label invalidation (timer 6 in
        // InvalidateSettingsButtons) is dropped: no view exists to
        // mark dirty yet. This Enabled query is the witness that THIS
        // command's view exists right now, while the popup builds.
        // Seize the moment: set the marked label as the command's
        // current value, then invalidate the property (after the set,
        // a set onto a pending invalidation fails) so the label pass
        // of the same build re-asks it too. Whichever route the
        // framework honors, the checkmark rides on the active width
        // from the first menu open. A failed set is retried on the
        // next open through the pushedWidthMode tracking.
        {
            static const UINT wCmds[4] = {
                IDC_CMD_WIDTH_STD, IDC_CMD_WIDTH_960,
                IDC_CMD_WIDTH_1600, IDC_CMD_WIDTH_FULL
            };
            static const wchar_t* const wLbls[4] = {
                L"Standard", L"960 px", L"1600 px", L"Full Width"
            };
            static int pushedWidthMode[4] = { -2, -2, -2, -2 };
            const int mode = m_pApp ? m_pApp->GetContentWidthMode() : 0;
            for (int i = 0; i < 4; ++i) {
                if (nCmdID == wCmds[i] && pushedWidthMode[i] != mode) {
                    wchar_t buf[40];
                    buf[0] = (wchar_t)0x2713;  // check mark
                    buf[1] = L' ';
                    wcsncpy_s(buf + 2, 38, wLbls[i], _TRUNCATE);
                    const wchar_t* lbl = (mode == i) ? buf : wLbls[i];
                    const size_t len = wcslen(lbl);
                    wchar_t* copy = static_cast<wchar_t*>(
                        CoTaskMemAlloc((len + 1) * sizeof(wchar_t)));
                    if (copy) {
                        wcscpy_s(copy, len + 1, lbl);
                        PROPVARIANT var;
                        PropVariantInit(&var);
                        var.vt = VT_LPWSTR;
                        var.pwszVal = copy;
                        HRESULT hrSet = g_pRibbonFramework
                            ? g_pRibbonFramework->SetUICommandProperty(
                                  wCmds[i], UI_PKEY_Label, var)
                            : E_FAIL;
                        if (g_pRibbonFramework) {
                            g_pRibbonFramework->InvalidateUICommand(
                                wCmds[i], UI_INVALIDATIONS_PROPERTY,
                                &UI_PKEY_Label);
                        }
                        PropVariantClear(&var);
                        if (SUCCEEDED(hrSet)) pushedWidthMode[i] = mode;
                    }
                    break;
                }
            }
        }

        // A dropdown is not a command: the Table Tools button is live
        // while any command inside it can act, which is the same answer
        // its first item gives (inside a table the caret can act).
        if (m_pApp && nCmdID == IDC_CMD_TABLE_TOOLS) {
            const bool on = commands::Enabled(
                commands::CommandId::RemoveTable, m_pApp->CommandContext());
            ppropvarNewValue->vt = VT_BOOL;
            ppropvarNewValue->boolVal = on ? VARIANT_TRUE : VARIANT_FALSE;
            return S_OK;
        }

        // Every command the table carries answers from the shared
        // command state (commandstate.h): edit mode, the file kind
        // (.md, .mmd and .svg), the code block the caret sits in, the
        // selection, the history, the table it is in, the find query
        // and the zoom range. One rule, so this ribbon and the mac
        // menu bar cannot drift apart. Tabs, groups and the QAT carry
        // no table row and keep the framework default.
        if (m_pApp) {
            const commands::CommandSpec* spec =
                commands::FindByRibbonId(nCmdID);
            if (spec) {
                const bool on =
                    commands::Enabled(spec->id, m_pApp->CommandContext());
                ppropvarNewValue->vt = VT_BOOL;
                ppropvarNewValue->boolVal = on ? VARIANT_TRUE : VARIANT_FALSE;
                return S_OK;
            }
        }
    }

    // Formatting toggle buttons: query the caret's format state.
    if (ppropvarNewValue && IsEqualPropertyKey(key, UI_PKEY_BooleanValue))
    {
        diag::TraceFmt("UpdateProperty boolean branch cmd=%u", nCmdID);
        bool on = false;
        if (m_pApp)
        {
            diag::TraceFmt("UpdateProperty GetFormatState begin cmd=%u", nCmdID);
            FormatState fs = m_pApp->GetFormatState();
            diag::TraceFmt("UpdateProperty GetFormatState done cmd=%u", nCmdID);
            switch (nCmdID)
            {
            case IDC_CMD_EDIT:
                on = m_pApp->CommandContext().editing; break;
            case IDC_CMD_MARK:
                on = m_pApp && m_pApp->SelectionHasMarker();  break;
            case IDC_CMD_BOLD:     on = fs.bold;      break;
            case IDC_CMD_ITALIC:   on = fs.italic;    break;
            case IDC_CMD_CODE:
                // The Code toggle is the block's toggle as well: pressed
                // while the caret sits in a code block, whichever of the
                // two marks applies (one answer for both ports).
                on = fs.code ||
                     commands::BlockOf(m_pApp->CommandContext()) ==
                         commands::BarBlock::Code;
                break;
            case IDC_CMD_STRIKE:   on = fs.strike;    break;
            case IDC_CMD_BULLETS:  on = fs.inBullets;  break;
            case IDC_CMD_NUMBERING:on = fs.inNumbering;break;
            case IDC_CMD_QUOTE:    on = fs.inQuote;   break;
            case IDC_CMD_H1:       on = (fs.headingLevel == 1); break;
            case IDC_CMD_H2:       on = (fs.headingLevel == 2); break;
            case IDC_CMD_H3:       on = (fs.headingLevel == 3); break;
            default: return E_NOTIMPL;
            }
        }
        ppropvarNewValue->vt = VT_BOOL;
        ppropvarNewValue->boolVal = on ? VARIANT_TRUE : VARIANT_FALSE;
        diag::TraceFmt("boolean branch return");
        return S_OK;
    }

    diag::TraceFmt("UpdateProperty E_NOTIMPL return");
    return E_NOTIMPL;
}

STDMETHODIMP CRibbonCommandHandler::Execute(
    UINT nCmdID, UI_EXECUTIONVERB verb,
    const PROPERTYKEY* key,
    const PROPVARIANT* ppropvarValue,
    IUISimplePropertySet* pCommandExecutionProperties)
{
    diag::Trace("Execute enter");
    UNREFERENCED_PARAMETER(key);
    UNREFERENCED_PARAMETER(ppropvarValue);
    UNREFERENCED_PARAMETER(pCommandExecutionProperties);

    if (verb != UI_EXECUTIONVERB_EXECUTE || !m_pApp)
        return S_OK;

    // Dispatch to AppWindow action methods based on command ID.
    switch (nCmdID)
    {
    case IDC_CMD_NEW:     m_pApp->NewDocument();       break;
    case IDC_CMD_OPEN:    m_pApp->OpenFileDialog();    break;
    case IDC_CMD_RECENT:  m_pApp->ShowRecentDocuments(); break;
    case IDC_CMD_RELOAD:  m_pApp->Reload();            break;
    case IDC_CMD_SAVE:    m_pApp->Save();              break;
    case IDC_CMD_SAVEAS:  m_pApp->SaveAs();            break;
    case IDC_CMD_PRINT:   m_pApp->Print();             break;
    case IDC_CMD_IMPORT_DOCX: m_pApp->ImportWordDocx(); break;
    case IDC_CMD_EXPORT_DOCX: m_pApp->ExportWordDocx(); break;
    case IDC_CMD_EXPORT_PDF:  m_pApp->ExportPdf();      break;
    case IDC_CMD_OPEN_JSON_EDITOR: m_pApp->OpenInJsonEditor(); break;
    case IDC_CMD_WRAP:    m_pApp->ToggleWrap();        break;
    case IDC_CMD_OUTLINE: m_pApp->ToggleOutline();     break;
    case IDC_CMD_LINE_NUMBERS: m_pApp->ToggleLineNumbers(); break;
    case IDC_CMD_MARK:
        diag::Trace("MARKEXEC execute");
        m_pApp->ToggleMarkSelection();
        break;
    case IDC_CMD_ZOOMIN:  m_pApp->ZoomIn();            break;
    case IDC_CMD_ZOOMOUT: m_pApp->ZoomOut();           break;
    case IDC_CMD_ABOUT:   m_pApp->ShowAbout();         break;
    case IDC_CMD_BOLD:    m_pApp->ToggleBold();        break;
    case IDC_CMD_ITALIC: m_pApp->ToggleItalic();      break;
    case IDC_CMD_STRIKE:  m_pApp->ToggleStrike();      break;
    case IDC_CMD_CODE:    m_pApp->ToggleCode();        break;
    case IDC_CMD_LINK:    m_pApp->InsertLinkCmd();     break;
    case IDC_CMD_INSERT_TABLE: m_pApp->InsertTableCmd(); break;
    case IDC_CMD_ADD_ROW:     m_pApp->AddTableRow();     break;
    case IDC_CMD_ADD_ROW_ABOVE: m_pApp->AddTableRow(false); break;
    case IDC_CMD_REMOVE_ROW:  m_pApp->RemoveTableRow(); break;
    case IDC_CMD_ADD_COLUMN:  m_pApp->AddTableColumn(); break;
    case IDC_CMD_ADD_COLUMN_LEFT: m_pApp->AddTableColumn(false); break;
    case IDC_CMD_REMOVE_COLUMN: m_pApp->RemoveTableColumn(); break;
    case IDC_CMD_ALIGN_LEFT:
        m_pApp->SetTableColumnAlign(TableAlignMark::Left); break;
    case IDC_CMD_ALIGN_CENTER:
        m_pApp->SetTableColumnAlign(TableAlignMark::Center); break;
    case IDC_CMD_ALIGN_RIGHT:
        m_pApp->SetTableColumnAlign(TableAlignMark::Right); break;
    case IDC_CMD_REMOVE_TABLE: m_pApp->RemoveTable(); break;
    case IDC_CMD_SPLIT_CELL:   m_pApp->SplitTableCell(); break;
    case IDC_CMD_CSV_ADD_ROW:       m_pApp->CsvAddRow(false); break;
    case IDC_CMD_CSV_ADD_ROW_ABOVE: m_pApp->CsvAddRow(true); break;
    case IDC_CMD_CSV_REMOVE_ROW:    m_pApp->CsvRemoveRow(); break;
    case IDC_CMD_CSV_ADD_COLUMN:    m_pApp->CsvAddColumn(true); break;
    case IDC_CMD_CSV_ADD_COLUMN_LEFT: m_pApp->CsvAddColumn(false); break;
    case IDC_CMD_CSV_REMOVE_COLUMN: m_pApp->CsvRemoveColumn(); break;
    // The six JSON commands left with the JSON group on 2026-11-30: a
    // .json is edited in the source view, not in the rendered tree.
    case IDC_CMD_CLEARFORMAT: m_pApp->ClearFormat();  break;
    case IDC_CMD_H1:      m_pApp->SetHeading(1);       break;
    case IDC_CMD_H2:      m_pApp->SetHeading(2);       break;
    case IDC_CMD_H3:      m_pApp->SetHeading(3);       break;
    case IDC_CMD_BULLETS: m_pApp->ToggleBullets();     break;
    case IDC_CMD_NUMBERING: m_pApp->ToggleNumbering();break;
    case IDC_CMD_QUOTE:   m_pApp->ToggleQuote();       break;
    case IDC_CMD_INDENT:  m_pApp->Indent();            break;
    case IDC_CMD_OUTDENT: m_pApp->Outdent();           break;
    case IDC_CMD_EDIT:    m_pApp->ToggleEdit();        break;
    case IDC_CMD_SOURCE: m_pApp->ToggleSourceView();  break;
    case IDC_CMD_UNDO:    m_pApp->UndoAction();       break;
    case IDC_CMD_REDO:    m_pApp->RedoAction();       break;
    case IDC_CMD_FIND:    m_pApp->ShowFindReplace(false); break;
    case IDC_CMD_REPLACE: m_pApp->ShowFindReplace(true);  break;
    case IDC_CMD_ASSOC_MD:    m_pApp->ToggleMdAssociation();         break;
    case IDC_CMD_THEME:   m_pApp->ToggleThemeMode();   break;
    case IDC_CMD_WIDTH_STD:   diag::Trace("Execute width std");   m_pApp->SetContentWidthMode(0);        break;
    case IDC_CMD_WIDTH_960:   diag::Trace("Execute width 960");   m_pApp->SetContentWidthMode(1);        break;
    case IDC_CMD_WIDTH_1600:  diag::Trace("Execute width 1600");  m_pApp->SetContentWidthMode(2);        break;
    case IDC_CMD_WIDTH_FULL:  diag::Trace("Execute width full");  m_pApp->SetContentWidthMode(3);        break;
    }
    diag::Trace("Execute return");
    return S_OK;
}
