#pragma once

#import <AppKit/AppKit.h>

#include "settingsmodel.h"

@interface MacSettingsWindow
    : NSWindowController <NSTableViewDataSource, NSTableViewDelegate,
                         NSSplitViewDelegate, NSWindowDelegate>

- (instancetype)initWithHost:(settingsui::SettingsHost*)host;
- (void)showSettings;
- (void)selectCategory:(settingsui::Category)category;

// Small UI probes used by the macOS window test. They ask the same category
// path the sidebar uses; no special test-only view is built.
- (void)selectCategoryForTesting:(settingsui::Category)category;
- (NSControl*)controlForSetting:(settingsui::SettingId)setting;
- (NSUInteger)controlCountForTesting;
- (NSUInteger)visibleSidebarRowCountForTesting;
- (BOOL)controlsAreRightAlignedForTesting;
- (BOOL)categoryTitleIsLeftAlignedForTesting;
- (BOOL)contentStartsAtTopForTesting;
- (BOOL)controlsDoNotOverlapForTesting;
- (BOOL)cardHasFullOuterBorderForTesting;

@end
