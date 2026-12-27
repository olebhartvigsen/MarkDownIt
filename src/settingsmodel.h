#pragma once

#include <string>
#include <vector>

#include "settings.h"

namespace settingsui {

enum class Port { Windows, Mac };
enum class Category { General, Appearance, Documents, Privacy, About };
enum class SettingId {
    DefaultReader,
    DefaultSvgReader,
    DefaultMermaidReader,
    DefaultJsonReader,
    DefaultCsvReader,
    ClearRecent,
    Theme,
    ContentWidth,
    Outline,
    LineNumbers,
    Zoom,
    Analytics,
    PrivacyPolicy,
    Version,
    Copyright,
    SourceCode,
    Licence,
    ReportIssue,
    ThirdParty,
};
enum class Kind { Switch, Choice, Button, Info };

struct Row {
    SettingId id;
    Category category;
    Kind kind;
    const char* label;
    const char* help;
    const char* button;
};

enum Effect : unsigned {
    kNone = 0,
    kSave = 1,
    kTheme = 2,
    kContentWidth = 4,
    kOutline = 8,
    kLineNumbers = 16,
    kZoom = 32,
    kFileAssociation = 128,
    kClearRecent = 256,
    kOpenUrl = 512,
};

std::vector<Category> Categories();
const char* Title(Category category);
std::vector<Row> Rows(Port port, Category category);
std::vector<const char*> Choices(SettingId id);
int Value(const AppSettings& settings, SettingId id);
unsigned Apply(AppSettings& settings, SettingId id, int value);
const char* Url(SettingId id);

class SettingsHost {
public:
    virtual ~SettingsHost() = default;
    virtual AppSettings& Settings() = 0;
    virtual std::string Version() const = 0;
    virtual void Perform(unsigned effects, SettingId id) = 0;
};

}  // namespace settingsui
