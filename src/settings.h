#pragma once

#include <string>
#include <vector>
#include "thememode.h"
#include "zoommodel.h"

// Persisted application settings.
//
// The Windows build keeps these in HKCU\Software\MarkDownIt. The macOS
// build keeps the SAME struct as JSON in
// ~/Library/Application Support/MarkDownIt/settings.json. The struct is
// therefore platform independent, and only the two functions that load
// and save it are platform specific.
//
// Loaded at startup, saved on change and shutdown.

struct RecentFile {
    std::wstring path;
    std::string  preview;   // first ~300 chars of content for card preview
};

// A boolean read back from a settings store: whether the store held the
// value at all, and the value it held. Both stores pass their read
// through this, so an absent value means the same default on both ports
// and neither read path can grow a rule of its own.
struct StoredFlag {
    bool present = false;
    bool value = false;
};

// The choice a store's read means: the value it held when it held one,
// and the caller's default when it did not.
inline bool ResolveStoredFlag(const StoredFlag& stored, bool fallback) {
    return stored.present ? stored.value : fallback;
}

struct AppSettings {
    // Whether .md and .markdown file extensions are registered to MarkDownIt.
    bool fileAssoc = true;

    // Anonymous usage statistics, on by default and off with one switch.
    // The app sends one app_start event per launch and nothing about a
    // document; PRIVACY.md is the payload contract and src/analytics.h
    // builds it. Turning this off stops all sending for that machine.
    bool analyticsEnabled = true;

    // Line numbers in the normal document view. The shared gutter draws
    // a number per source line there when this is on. It is OFF by
    // default, so a rendered document looks exactly as it does without
    // the feature unless the reader asks for numbers. The source view
    // has no setting: it always numbers its lines.
    bool documentLineNumbers = false;

    // Document pane width mode.
    //   0 = Standard (800 DIP, the original default)
    //   1 = 960 DIP
    //   2 = 1600 DIP
    //   3 = Full window width (no cap)
    int contentWidthMode = 0;

    // The appearance: 0 = System (the default, follows the OS), 1 =
    // Light, 2 = Dark. An explicit choice survives a restart even when
    // the OS is in the other mode; System hands control back to the OS.
    // The values are theme::ThemeMode, stored as an int so the settings
    // struct stays a plain record on both platforms.
    int themeMode = static_cast<int>(theme::kDefaultThemeMode);

    // Zoom factor for document content (1.0 = 100%, range 25%..400%,
    // constants and clamp in zoommodel.h). Zoom is a GLOBAL view
    // setting, not per-document state: every open document shares the
    // factor within a session, and the last one used is persisted here
    // so it is restored on the next launch. ResetZoom() stores 1.0.
    float zoomFactor = zoom::kDefaultZoom;

    // Print scale is independent of the window zoom. It defaults to 100%
    // and multiplies the paper metrics that read at 5/6 of the screen size.
    // Values outside 50%..200% are clamped by the settings loader.
    float printScale = 1.0f;

    // Outline pane geometry: width in DIP (clamped 140..420) and the
    // last visible state. Persistence is session state, not document
    // state: the pane re-opens as it was left.
    float outlineWidthDip = 200.0f;
    bool  outlineVisible = false;

    // Recent files (most-recent first, max 12).
    std::vector<RecentFile> recentFiles;

    // Where the window was, in points, so it opens where it was left.
    // A width of zero means the window has not been placed yet, and the
    // app puts it in the middle of the screen instead.
    float windowFrameX = 0.0f;
    float windowFrameY = 0.0f;
    float windowFrameWidth = 0.0f;
    float windowFrameHeight = 0.0f;
};

// The maximum number of recent files kept.
inline constexpr size_t kMaxRecentFiles = 12;

// Repairs values read from a settings store to the ranges the app supports.
void NormalizeSettings(AppSettings& settings);

// Add a file to the recent list (moves to front, dedupes, trims to 12).
// Reads up to 300 bytes of the file for the preview text.
void AddRecentFile(AppSettings& s, const std::wstring& path);

#ifdef _WIN32
// Load settings from the registry. Returns defaults if not found.
AppSettings LoadSettings();

// Save settings to the registry.
void SaveSettings(const AppSettings& s);
#endif  // _WIN32