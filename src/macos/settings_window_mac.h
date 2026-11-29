// The Settings window.
//
// A macOS app keeps its preferences in a window of its own, opened
// from the app menu with Command comma. The settings themselves stay
// in the same JSON file as before; this window is the standard way to
// reach them.
#pragma once

#import <AppKit/AppKit.h>

// What the window asks the app about, and what it tells it to change.
// The app delegate conforms; the window never knows the delegate type.
@protocol MacSettingsHost <NSObject>

// Whether the outline pane is shown now.
- (BOOL)settingsOutlineVisible;

// Shows or hides the outline pane, through the same path the View
// menu command takes.
- (void)applyOutlineVisible:(BOOL)visible;

// Whether anonymous usage statistics are sent. Off means nothing
// leaves the machine.
- (BOOL)settingsAnalyticsEnabled;

// Stores the analytics choice and writes the settings file.
- (void)applyAnalyticsEnabled:(BOOL)enabled;

// Whether the normal document view draws line numbers.
- (BOOL)settingsDocumentLineNumbers;

// Stores the line-number choice and writes the settings file. The
// source view is not affected: it always numbers its lines.
- (void)applyDocumentLineNumbers:(BOOL)enabled;

@end

// The settings window controller. One instance, kept by the delegate.
@interface MacSettingsWindow : NSWindowController

- (instancetype)initWithHost:(id<MacSettingsHost>)host;

// Shows the window, centered the first time. The controls read the
// app's state every time, so they can never show something stale.
- (void)showSettings;

@end
