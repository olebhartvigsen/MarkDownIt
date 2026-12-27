#include "settingsmodel.h"

#include <algorithm>
#include <cmath>

namespace settingsui {

namespace {

constexpr Row kRows[] = {
    {SettingId::DefaultReader, Category::General, Kind::Button,
     "Markdown files", "Open .md and .markdown files with MarkDownIt.",
     "Set as Default"},
    {SettingId::DefaultSvgReader, Category::General, Kind::Button,
     "SVG files", "Open .svg files with MarkDownIt.", "Set as Default"},
    {SettingId::DefaultMermaidReader, Category::General, Kind::Button,
     "Mermaid files", "Open .mmd and .mermaid files with MarkDownIt.",
     "Set as Default"},
    {SettingId::DefaultJsonReader, Category::General, Kind::Button,
     "JSON files", "Open .json files with MarkDownIt.", "Set as Default"},
    {SettingId::DefaultCsvReader, Category::General, Kind::Button,
     "CSV files", "Open .csv files with MarkDownIt.", "Set as Default"},
    {SettingId::ClearRecent, Category::General, Kind::Button,
     "Recent files", "Clears the list on the start page.", "Clear"},
    {SettingId::Theme, Category::Appearance, Kind::Choice,
     "Theme", "", ""},
    {SettingId::ContentWidth, Category::Appearance, Kind::Choice,
     "Content width", "", ""},
    {SettingId::Outline, Category::Documents, Kind::Switch,
     "Show the outline pane", "", ""},
    {SettingId::LineNumbers, Category::Documents, Kind::Switch,
     "Show line numbers in the document",
     "The source view always shows them.", ""},
    {SettingId::Zoom, Category::Documents, Kind::Button,
     "Zoom", "", "Reset to 100%"},
    {SettingId::Analytics, Category::Privacy, Kind::Switch,
     "Send anonymous usage statistics",
     "Sends one event at launch. Nothing about your documents.", ""},
    {SettingId::PrivacyPolicy, Category::Privacy, Kind::Button,
     "Privacy policy", "", "Open"},
    {SettingId::Version, Category::About, Kind::Info,
     "MarkDownIt", "", ""},
    {SettingId::Copyright, Category::About, Kind::Info,
     "Copyright",
     "Copyright (c) 2026 Ole Hartvigsen. MIT License.", ""},
    {SettingId::SourceCode, Category::About, Kind::Button,
     "Source code", "", "Open"},
    {SettingId::Licence, Category::About, Kind::Button,
     "License", "", "Open"},
    {SettingId::ReportIssue, Category::About, Kind::Button,
     "Report an issue", "", "Open"},
    {SettingId::ThirdParty, Category::About, Kind::Button,
     "Third-party components",
     "md4c, miniz, pugixml, pdfio, Cascadia Mono, Selawik", "Open"},
};

bool VisibleOn(Port port, SettingId id) {
    if (id == SettingId::ContentWidth) return port == Port::Windows;
    return true;
}

}  // namespace

std::vector<Category> Categories() {
    return {Category::General, Category::Appearance, Category::Documents,
            Category::Privacy, Category::About};
}

const char* Title(Category category) {
    switch (category) {
    case Category::General: return "General";
    case Category::Appearance: return "Appearance";
    case Category::Documents: return "Documents";
    case Category::Privacy: return "Privacy";
    case Category::About: return "About";
    }
    return "";
}

std::vector<Row> Rows(Port port, Category category) {
    std::vector<Row> rows;
    for (const Row& row : kRows) {
        if (row.category == category && VisibleOn(port, row.id)) {
            rows.push_back(row);
        }
    }
    return rows;
}

std::vector<const char*> Choices(SettingId id) {
    switch (id) {
    case SettingId::Theme:
        return {"System", "Light", "Dark"};
    case SettingId::ContentWidth:
        return {"Standard (800)", "960", "1600", "Full width"};
    default:
        return {};
    }
}

const char* Url(SettingId id) {
    switch (id) {
    case SettingId::PrivacyPolicy:
        return "https://github.com/olebhartvigsen/MarkDownIt/"
               "blob/main/PRIVACY.md";
    case SettingId::SourceCode:
        return "https://github.com/olebhartvigsen/MarkDownIt";
    case SettingId::Licence:
        return "https://github.com/olebhartvigsen/MarkDownIt/"
               "blob/main/LICENSE";
    case SettingId::ReportIssue:
        return "https://github.com/olebhartvigsen/MarkDownIt/issues/new";
    case SettingId::ThirdParty:
        return "https://github.com/olebhartvigsen/MarkDownIt/"
               "tree/main/third_party";
    default:
        return "";
    }
}

int Value(const AppSettings& settings, SettingId id) {
    switch (id) {
    case SettingId::Theme:
        return settings.themeMode;
    case SettingId::ContentWidth:
        return settings.contentWidthMode;
    case SettingId::Outline:
        return settings.outlineVisible ? 1 : 0;
    case SettingId::LineNumbers:
        return settings.documentLineNumbers ? 1 : 0;
    case SettingId::Zoom:
        return static_cast<int>(std::lround(settings.zoomFactor * 100.0f));
    case SettingId::Analytics:
        return settings.analyticsEnabled ? 1 : 0;
    default:
        return 0;
    }
}

unsigned Apply(AppSettings& settings, SettingId id, int value) {
    switch (id) {
    case SettingId::Theme:
        settings.themeMode = std::clamp(value, 0, 2);
        return kSave | kTheme;
    case SettingId::ContentWidth:
        settings.contentWidthMode = std::clamp(value, 0, 3);
        return kSave | kContentWidth;
    case SettingId::Outline:
        settings.outlineVisible = value != 0;
        return kSave | kOutline;
    case SettingId::LineNumbers:
        settings.documentLineNumbers = value != 0;
        return kSave | kLineNumbers;
    case SettingId::Zoom:
        settings.zoomFactor = zoom::kDefaultZoom;
        return kSave | kZoom;
    case SettingId::Analytics:
        settings.analyticsEnabled = value != 0;
        return kSave;
    case SettingId::DefaultReader:
    case SettingId::DefaultSvgReader:
    case SettingId::DefaultMermaidReader:
    case SettingId::DefaultJsonReader:
    case SettingId::DefaultCsvReader:
        return kFileAssociation;
    case SettingId::ClearRecent:
        return kClearRecent;
    case SettingId::PrivacyPolicy:
    case SettingId::SourceCode:
    case SettingId::Licence:
    case SettingId::ReportIssue:
    case SettingId::ThirdParty:
        return kOpenUrl;
    case SettingId::Version:
    case SettingId::Copyright:
        return kNone;
    }
    return kNone;
}

}  // namespace settingsui
