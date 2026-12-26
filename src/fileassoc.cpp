#include <windows.h>
#include <shlwapi.h>
#include <shlobj.h>

#include <string>

#include "fileassoc.h"

namespace {

const wchar_t* const kMarkdownExts[] = {L".md", L".markdown"};
const wchar_t* const kSvgExts[] = {L".svg"};
const wchar_t* const kMermaidExts[] = {L".mmd", L".mermaid"};
const wchar_t* const kJsonExts[] = {L".json"};
const wchar_t* const kCsvExts[] = {L".csv"};
constexpr const wchar_t* kProgId = L"MarkDownIt.md";

struct AssociationSpec {
    const wchar_t* const* extensions;
    size_t count;
};

AssociationSpec Spec(FileAssociationKind kind) {
    switch (kind) {
    case FileAssociationKind::Markdown:
        return {kMarkdownExts, 2};
    case FileAssociationKind::Svg:
        return {kSvgExts, 1};
    case FileAssociationKind::Mermaid:
        return {kMermaidExts, 2};
    case FileAssociationKind::Json:
        return {kJsonExts, 1};
    case FileAssociationKind::Csv:
        return {kCsvExts, 1};
    }
    return {};
}

bool SetStr(HKEY root, const wchar_t* sub, const wchar_t* value,
            const wchar_t* data) {
    HKEY key = nullptr;
    if (RegCreateKeyExW(root, sub, 0, nullptr, 0, KEY_SET_VALUE, nullptr,
                        &key, nullptr) != ERROR_SUCCESS) {
        return false;
    }
    const DWORD length =
        static_cast<DWORD>((wcslen(data) + 1) * sizeof(wchar_t));
    const bool ok = RegSetValueExW(
        key, value, 0, REG_SZ, reinterpret_cast<const BYTE*>(data),
        length) == ERROR_SUCCESS;
    RegCloseKey(key);
    return ok;
}

bool SetDword(HKEY root, const wchar_t* sub, const wchar_t* value,
              DWORD data) {
    HKEY key = nullptr;
    if (RegCreateKeyExW(root, sub, 0, nullptr, 0, KEY_SET_VALUE, nullptr,
                        &key, nullptr) != ERROR_SUCCESS) {
        return false;
    }
    const bool ok = RegSetValueExW(
        key, value, 0, REG_DWORD, reinterpret_cast<const BYTE*>(&data),
        sizeof(data)) == ERROR_SUCCESS;
    RegCloseKey(key);
    return ok;
}

}  // namespace

void RegisterFileAssociation(const wchar_t* exePath,
                             FileAssociationKind kind) {
    if (!exePath || !*exePath) return;

    std::wstring openCommand = L"\"";
    openCommand += exePath;
    openCommand += L"\" \"%1\"";

    std::wstring iconPath = L"\"";
    iconPath += exePath;
    iconPath += L"\",-2";

    SetStr(HKEY_CURRENT_USER, L"Software\\Classes\\MarkDownIt.md", nullptr,
           L"MarkDownIt Document");
    SetStr(HKEY_CURRENT_USER,
           L"Software\\Classes\\MarkDownIt.md\\DefaultIcon", nullptr,
           iconPath.c_str());
    SetStr(HKEY_CURRENT_USER, L"Software\\Classes\\MarkDownIt.md\\shell",
           nullptr, L"open");
    SetStr(HKEY_CURRENT_USER,
           L"Software\\Classes\\MarkDownIt.md\\shell\\open\\command",
           nullptr, openCommand.c_str());

    const AssociationSpec spec = Spec(kind);
    for (size_t i = 0; i < spec.count; ++i) {
        std::wstring extensionKey = L"Software\\Classes\\";
        extensionKey += spec.extensions[i];

        SetStr(HKEY_CURRENT_USER, extensionKey.c_str(), nullptr, kProgId);
        SetDword(HKEY_CURRENT_USER,
                 (extensionKey + L"\\OpenWithProgids").c_str(), kProgId, 0);
    }

    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
}

bool IsMdRegistered() {
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Classes\\.md", 0,
                      KEY_QUERY_VALUE, &key) != ERROR_SUCCESS) {
        return false;
    }

    wchar_t buffer[64] = {};
    DWORD size = sizeof(buffer);
    DWORD type = 0;
    bool found = false;
    if (RegQueryValueExW(key, nullptr, nullptr, &type,
                         reinterpret_cast<BYTE*>(buffer), &size) ==
            ERROR_SUCCESS &&
        type == REG_SZ) {
        found = wcscmp(buffer, kProgId) == 0;
    }
    RegCloseKey(key);
    return found;
}
