// The line-number setting for the normal document view: one shared
// field, and one rule for what a store's read means.
//
// The two stores are native (HKCU\Software\MarkDownIt on Windows, the
// JSON file on macOS), so both pass their read through StoredFlag and
// ResolveStoredFlag: absent means the default, a stored value is used as
// stored. These tests hold that rule, and the struct's own default, to
// the owner's decision: line numbers in the rendered document are off
// unless the reader asks for them.

#include "settings.h"

#include "gtest_lite.h"

// A fresh settings struct, which is what a machine with no settings block
// at all reads: the feature is off.
TEST(Settings, DocumentLineNumbersDefaultOff) {
    const AppSettings settings;
    EXPECT_FALSE(settings.documentLineNumbers);
}

// The read when the store has no value: the default stands, which is off.
// Both stores build this answer from a StoredFlag with present false, so
// an old registry key or an old settings.json cannot switch it on.
TEST(Settings, AnAbsentValueReadsAsTheDefault) {
    const StoredFlag absent;
    EXPECT_FALSE(absent.present);
    EXPECT_FALSE(ResolveStoredFlag(absent, false));

    // The rule is the fallback's, not a hard coded false: a default-on
    // setting asked the same way still reads as on.
    EXPECT_TRUE(ResolveStoredFlag(absent, true));
}

// A stored one is the reader's choice, and it reads as on.
TEST(Settings, AStoredOnReadsAsOn) {
    StoredFlag stored;
    stored.present = true;
    stored.value = true;
    EXPECT_TRUE(ResolveStoredFlag(stored, false));
}

// A stored zero stays off, even where the fallback would be on: a value
// the user stored always beats the default.
TEST(Settings, AStoredOffBeatsTheDefault) {
    StoredFlag stored;
    stored.present = true;
    stored.value = false;
    EXPECT_FALSE(ResolveStoredFlag(stored, true));
}

// The usage-statistics choice: the View item was removed on 2026-11-30 and
// the setting lives in the settings surface only. The checkbox reads and
// writes `AppSettings::analyticsEnabled`, whose default is on (the owner's
// opt-in), and a stored off still beats that default.
TEST(Settings, NormalizeRepairsValuesFromAnyStore) {
    AppSettings settings;
    settings.contentWidthMode = 9;
    settings.themeMode = -1;
    settings.zoomFactor = 99.0f;
    settings.printScale = -4.0f;
    settings.outlineWidthDip = 4.0f;

    NormalizeSettings(settings);

    EXPECT_TRUE(settings.contentWidthMode == 0);
    EXPECT_TRUE(settings.themeMode ==
                static_cast<int>(theme::kDefaultThemeMode));
    EXPECT_TRUE(settings.zoomFactor == zoom::kMaxZoom);
    EXPECT_TRUE(settings.printScale == 0.5f);
    EXPECT_TRUE(settings.outlineWidthDip == 140.0f);
}

TEST(Settings, TheAnalyticsChoiceIsStoredAndDefaultsOn) {
    const AppSettings settings;
    EXPECT_TRUE(settings.analyticsEnabled);

    StoredFlag stored;
    stored.present = true;
    stored.value = false;
    EXPECT_FALSE(ResolveStoredFlag(stored, settings.analyticsEnabled));

    stored.value = true;
    EXPECT_TRUE(ResolveStoredFlag(stored, settings.analyticsEnabled));
}
