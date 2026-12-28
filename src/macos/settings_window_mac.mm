#import "settings_window_mac.h"

#include <algorithm>

#include "strings_mac.h"
#include "theme.h"

namespace {

NSString* SettingString(const char* text) {
    return [NSString stringWithUTF8String:text ? text : ""];
}

NSString* CategorySymbol(settingsui::Category category) {
    switch (category) {
    case settingsui::Category::General: return @"gearshape";
    case settingsui::Category::Appearance: return @"paintpalette";
    case settingsui::Category::Documents: return @"doc.text";
    case settingsui::Category::Privacy: return @"hand.raised";
    case settingsui::Category::About: return @"info.circle";
    }
    return @"gearshape";
}

}  // namespace

@interface MdSettingsCardView : NSView
@end

@interface MdSettingsPageView : NSView
@end

@implementation MdSettingsCardView
- (BOOL)isFlipped { return YES; }

- (void)drawRect:(NSRect)dirtyRect {
    (void)dirtyRect;
    const NSRect bounds = NSInsetRect([self bounds], 0.5, 0.5);
    NSBezierPath* path = [NSBezierPath
        bezierPathWithRoundedRect:bounds
                           xRadius:kSettingsMetrics.cardRadius
                           yRadius:kSettingsMetrics.cardRadius];
    [[NSColor controlBackgroundColor] setFill];
    [path fill];
    [[NSColor separatorColor] setStroke];
    [path setLineWidth:1.0];
    [path stroke];
}
@end


@implementation MdSettingsPageView
- (BOOL)isFlipped { return YES; }
@end

@implementation MacSettingsWindow {
    settingsui::SettingsHost* host_;
    NSSplitView* splitView_;
    NSScrollView* sidebarScroll_;
    NSTableView* sidebar_;
    NSScrollView* contentScroll_;
    settingsui::Category selectedCategory_;
    NSMutableDictionary<NSNumber*, NSControl*>* controls_;
    NSView* categoryHeader_;
    NSTextField* categoryTitle_;
    MdSettingsCardView* settingsCard_;
    NSView* firstContent_;
}

- (instancetype)initWithHost:(settingsui::SettingsHost*)host {
    NSWindow* window = [[NSWindow alloc]
        initWithContentRect:NSMakeRect(0.0, 0.0,
                                      kSettingsMetrics.windowWidth,
                                      kSettingsMetrics.windowHeight)
                  styleMask:(NSWindowStyleMaskTitled |
                             NSWindowStyleMaskClosable |
                             NSWindowStyleMaskResizable)
                    backing:NSBackingStoreBuffered
                      defer:NO];
    self = [super initWithWindow:window];
    if (!self) return nil;

    host_ = host;
    selectedCategory_ = settingsui::Category::General;
    controls_ = [[NSMutableDictionary alloc] init];
    [window setTitle:macstrings::kSettingsWindowTitle];
    [window setReleasedWhenClosed:NO];
    [window setMinSize:NSMakeSize(kSettingsMetrics.windowWidth,
                                  kSettingsMetrics.windowHeight)];
    [window setDelegate:self];

    splitView_ = [[NSSplitView alloc] initWithFrame:[[window contentView] bounds]];
    [splitView_ setVertical:YES];
    [splitView_ setDividerStyle:NSSplitViewDividerStyleThin];
    [splitView_ setDelegate:self];
    [splitView_ setAutoresizingMask:NSViewWidthSizable | NSViewHeightSizable];

    sidebarScroll_ = [[NSScrollView alloc] initWithFrame:
        NSMakeRect(0.0, 0.0, kSettingsMetrics.sidebarWidth,
                   kSettingsMetrics.windowHeight)];
    [sidebarScroll_ setBorderType:NSNoBorder];
    [sidebarScroll_ setHasVerticalScroller:YES];
    [sidebarScroll_ setAutohidesScrollers:YES];

    sidebar_ = [[NSTableView alloc] initWithFrame:
        NSMakeRect(0.0, 0.0, kSettingsMetrics.sidebarWidth,
                   kSettingsMetrics.windowHeight)];
    NSTableColumn* column = [[NSTableColumn alloc]
        initWithIdentifier:@"SettingsCategory"];
    [column setWidth:kSettingsMetrics.sidebarWidth];
    [column setMinWidth:kSettingsMetrics.sidebarWidth];
    [column setMaxWidth:kSettingsMetrics.sidebarWidth];
    [sidebar_ addTableColumn:column];
    [sidebar_ setHeaderView:nil];
    [sidebar_ setRowHeight:32.0];
    [sidebar_ setIntercellSpacing:NSMakeSize(0.0, 4.0)];
    [sidebar_ setDataSource:self];
    [sidebar_ setDelegate:self];
    [sidebar_ setSelectionHighlightStyle:
                  NSTableViewSelectionHighlightStyleRegular];
    [sidebar_ setUsesAutomaticRowHeights:NO];
    [sidebar_ setColumnAutoresizingStyle:
                  NSTableViewUniformColumnAutoresizingStyle];
    [sidebarScroll_ setDocumentView:sidebar_];

    contentScroll_ = [[NSScrollView alloc] initWithFrame:
        NSMakeRect(kSettingsMetrics.sidebarWidth, 0.0,
                   kSettingsMetrics.windowWidth - kSettingsMetrics.sidebarWidth,
                   kSettingsMetrics.windowHeight)];
    [contentScroll_ setBorderType:NSNoBorder];
    [contentScroll_ setHasVerticalScroller:YES];
    [contentScroll_ setAutohidesScrollers:YES];
    [contentScroll_ setDrawsBackground:NO];

    [splitView_ addSubview:sidebarScroll_];
    [splitView_ addSubview:contentScroll_];
    [window setContentView:splitView_];
    [splitView_ setPosition:kSettingsMetrics.sidebarWidth
         ofDividerAtIndex:0];
    [splitView_ adjustSubviews];
    [sidebar_ reloadData];
    [self rebuildContent];
    [sidebar_ selectRowIndexes:[NSIndexSet indexSetWithIndex:0]
          byExtendingSelection:NO];
    return self;
}

- (void)showSettings {
    [self selectCategory:selectedCategory_];
    if (![[self window] isVisible]) [[self window] center];
    [[self window] layoutIfNeeded];
    [splitView_ adjustSubviews];
    [self rebuildContent];
    [self showWindow:nil];
    [[self window] makeKeyAndOrderFront:nil];
    [[self window] displayIfNeeded];
}

- (void)windowDidBecomeKey:(NSNotification*)notification {
    (void)notification;
    [self rebuildContent];
}

- (NSInteger)numberOfRowsInTableView:(NSTableView*)tableView {
    (void)tableView;
    return static_cast<NSInteger>(settingsui::Categories().size());
}

- (NSView*)tableView:(NSTableView*)tableView
   viewForTableColumn:(NSTableColumn*)tableColumn
                  row:(NSInteger)row {
    (void)tableView;
    (void)tableColumn;
    const auto categories = settingsui::Categories();
    if (row < 0 || static_cast<size_t>(row) >= categories.size()) return nil;
    const settingsui::Category category = categories[static_cast<size_t>(row)];

    NSTableCellView* cell = [[NSTableCellView alloc] initWithFrame:
        NSMakeRect(0.0, 0.0, kSettingsMetrics.sidebarWidth,
                   [sidebar_ rowHeight])];
    NSStackView* stack = [[NSStackView alloc] initWithFrame:[cell bounds]];
    [stack setOrientation:NSUserInterfaceLayoutOrientationHorizontal];
    [stack setAlignment:NSLayoutAttributeCenterY];
    [stack setSpacing:8.0];
    [stack setEdgeInsets:NSEdgeInsetsMake(0.0, 12.0, 0.0, 12.0)];

    NSImageView* icon = [[NSImageView alloc] initWithFrame:NSZeroRect];
    [icon setImage:[NSImage imageWithSystemSymbolName:
                                CategorySymbol(category)
                              accessibilityDescription:nil]];
    [[icon image] setSize:NSMakeSize(16.0, 16.0)];

    NSTextField* label = [NSTextField labelWithString:
                            SettingString(settingsui::Title(category))];
    [label setFont:[NSFont systemFontOfSize:13.0
                                      weight:NSFontWeightMedium]];
    [stack addArrangedSubview:icon];
    [stack addArrangedSubview:label];
    [cell setTextField:label];
    [cell addSubview:stack];
    [stack setFrame:[cell bounds]];
    [stack setAutoresizingMask:NSViewWidthSizable | NSViewHeightSizable];
    return cell;
}

- (void)tableViewSelectionDidChange:(NSNotification*)notification {
    (void)notification;
    const auto categories = settingsui::Categories();
    const NSInteger row = [sidebar_ selectedRow];
    if (row < 0 || static_cast<size_t>(row) >= categories.size()) return;
    [self selectCategory:categories[static_cast<size_t>(row)]];
}

- (CGFloat)splitView:(NSSplitView*)splitView
constrainMinCoordinate:(CGFloat)proposedMinimumPosition
         ofSubviewAt:(NSInteger)dividerIndex {
    (void)splitView;
    (void)dividerIndex;
    (void)proposedMinimumPosition;
    return kSettingsMetrics.sidebarWidth;
}

- (CGFloat)splitView:(NSSplitView*)splitView
constrainMaxCoordinate:(CGFloat)proposedMaximumPosition
         ofSubviewAt:(NSInteger)dividerIndex {
    (void)splitView;
    (void)dividerIndex;
    (void)proposedMaximumPosition;
    return kSettingsMetrics.sidebarWidth;
}

- (void)selectCategory:(settingsui::Category)category {
    selectedCategory_ = category;
    const auto categories = settingsui::Categories();
    for (size_t i = 0; i < categories.size(); ++i) {
        if (categories[i] == category) {
            [sidebar_ selectRowIndexes:[NSIndexSet indexSetWithIndex:i]
                   byExtendingSelection:NO];
            break;
        }
    }
    [self rebuildContent];
}

- (void)selectCategoryForTesting:(settingsui::Category)category {
    [self selectCategory:category];
}

- (NSControl*)controlForSetting:(settingsui::SettingId)setting {
    return [controls_ objectForKey:@(static_cast<NSInteger>(setting))];
}

- (NSUInteger)controlCountForTesting {
    return [controls_ count];
}

- (NSUInteger)visibleSidebarRowCountForTesting {
    [sidebar_ reloadData];
    [sidebar_ layoutSubtreeIfNeeded];
    NSUInteger visible = 0;
    for (NSInteger row = 0; row < [sidebar_ numberOfRows]; ++row) {
        NSView* view = [sidebar_ viewAtColumn:0 row:row makeIfNecessary:YES];
        if (view && NSWidth([view frame]) > 1.0 &&
            NSHeight([view frame]) > 1.0) {
            ++visible;
        }
    }
    return visible;
}

- (BOOL)controlsAreRightAlignedForTesting {
    [settingsCard_ layoutSubtreeIfNeeded];
    for (NSControl* control in [controls_ allValues]) {
        NSView* row = [control superview];
        if (!row) return NO;
        const CGFloat inset = NSWidth([row bounds]) - NSMaxX([control frame]);
        if (inset > 18.0) return NO;
    }
    return YES;
}

- (BOOL)categoryTitleIsLeftAlignedForTesting {
    if (!categoryTitle_ || !categoryHeader_ || !settingsCard_) return NO;
    [categoryHeader_ layoutSubtreeIfNeeded];
    [settingsCard_ layoutSubtreeIfNeeded];
    const NSRect title = [categoryTitle_ convertRect:[categoryTitle_ bounds]
                                             toView:[categoryHeader_ superview]];
    const NSRect card = [settingsCard_ convertRect:[settingsCard_ bounds]
                                            toView:[categoryHeader_ superview]];
    return std::abs(NSMinX(title) - NSMinX(card)) <= 1.0;
}

- (BOOL)contentStartsAtTopForTesting {
    if (!firstContent_ || !contentScroll_ || !splitView_) return NO;
    [[[self window] contentView] layoutSubtreeIfNeeded];
    NSClipView* clip = [contentScroll_ contentView];
    const NSRect contentBounds = [firstContent_ bounds];
    const NSRect clipBounds = [clip bounds];
    const NSPoint contentTop = [firstContent_ convertPoint:
        NSMakePoint(NSMidX(contentBounds),
                    [firstContent_ isFlipped]
                        ? NSMinY(contentBounds) : NSMaxY(contentBounds))
                                                     toView:nil];
    const NSPoint viewportTop = [clip convertPoint:
        NSMakePoint(NSMidX(clipBounds),
                    [clip isFlipped]
                        ? NSMinY(clipBounds) : NSMaxY(clipBounds))
                                            toView:nil];
    return std::abs((viewportTop.y - contentTop.y) -
                    kSettingsMetrics.padding) <= 1.0;
}

- (BOOL)cardHasFullOuterBorderForTesting {
    if (![settingsCard_ isKindOfClass:[MdSettingsCardView class]]) return NO;
    [settingsCard_ layoutSubtreeIfNeeded];
    for (NSControl* control in [controls_ allValues]) {
        const NSRect frame = [control convertRect:[control bounds]
                                            toView:settingsCard_];
        if (!NSContainsRect([settingsCard_ bounds], frame)) return NO;
    }
    const auto rows = settingsui::Rows(settingsui::Port::Mac,
                                       selectedCategory_);
    return NSHeight([settingsCard_ bounds]) >=
        rows.size() * kSettingsMetrics.rowHeight;
}

- (BOOL)controlsDoNotOverlapForTesting {
    [[[self window] contentView] layoutSubtreeIfNeeded];
    NSMutableArray<NSValue*>* bounds = [NSMutableArray array];
    for (NSNumber* key in controls_) {
        NSControl* control = [controls_ objectForKey:key];
        const NSRect frame = [control convertRect:[control bounds] toView:nil];
        [bounds addObject:[NSValue valueWithRect:frame]];
    }
    [bounds sortUsingComparator:^NSComparisonResult(NSValue* left,
                                                    NSValue* right) {
        const CGFloat ly = NSMinY([left rectValue]);
        const CGFloat ry = NSMinY([right rectValue]);
        return ly < ry ? NSOrderedAscending :
               ly > ry ? NSOrderedDescending : NSOrderedSame;
    }];
    for (NSUInteger i = 1; i < [bounds count]; ++i) {
        const NSRect previous = [[bounds objectAtIndex:i - 1] rectValue];
        const NSRect current = [[bounds objectAtIndex:i] rectValue];
        if (NSIntersectsRect(previous, current)) return NO;
    }
    return YES;
}

- (void)rebuildContent {
    if (!host_) return;
    [controls_ removeAllObjects];

    const CGFloat availableWidth = std::max<CGFloat>(
        kSettingsMetrics.windowWidth - kSettingsMetrics.sidebarWidth,
        NSWidth([[contentScroll_ contentView] bounds]));
    const CGFloat availableHeight = std::max<CGFloat>(
        1.0, NSHeight([[contentScroll_ contentView] bounds]));
    const CGFloat pageWidth = availableWidth;
    const CGFloat contentWidth = availableWidth * 0.9;
    const CGFloat contentX = (availableWidth - contentWidth) / 2.0;
    CGFloat contentY = kSettingsMetrics.padding;
    MdSettingsPageView* page = [[MdSettingsPageView alloc] initWithFrame:
        NSMakeRect(0.0, 0.0, pageWidth, availableHeight)];
    firstContent_ = nil;

    if (selectedCategory_ == settingsui::Category::About) {
        NSImageView* icon = [NSImageView imageViewWithImage:
            [NSImage imageNamed:NSImageNameApplicationIcon]];
        [icon setImageScaling:NSImageScaleProportionallyUpOrDown];
        [icon addConstraint:[NSLayoutConstraint constraintWithItem:icon
                                                         attribute:NSLayoutAttributeWidth
                                                         relatedBy:NSLayoutRelationEqual
                                                            toItem:nil
                                                         attribute:NSLayoutAttributeNotAnAttribute
                                                        multiplier:1.0
                                                          constant:64.0]];
        [icon addConstraint:[NSLayoutConstraint constraintWithItem:icon
                                                         attribute:NSLayoutAttributeHeight
                                                         relatedBy:NSLayoutRelationEqual
                                                            toItem:nil
                                                         attribute:NSLayoutAttributeNotAnAttribute
                                                        multiplier:1.0
                                                          constant:64.0]];
        [icon setFrame:NSMakeRect((availableWidth - 64.0) / 2.0,
                                  contentY, 64.0, 64.0)];
        [page addSubview:icon];
        firstContent_ = icon;
        contentY = NSMaxY([icon frame]) + kSettingsMetrics.padding;
    }

    categoryTitle_ = [NSTextField labelWithString:
        SettingString(settingsui::Title(selectedCategory_))];
    [categoryTitle_ setFont:[NSFont systemFontOfSize:22.0
                                                weight:NSFontWeightSemibold]];
    [categoryTitle_ sizeToFit];

    categoryHeader_ = [[NSView alloc] initWithFrame:
        NSMakeRect(contentX, contentY, contentWidth,
                   std::max<CGFloat>(NSHeight([categoryTitle_ frame]), 28.0))];
    [categoryHeader_ addSubview:categoryTitle_];
    [categoryTitle_ setFrameOrigin:NSMakePoint(
        0.0, (NSHeight([categoryHeader_ bounds]) -
              NSHeight([categoryTitle_ frame])) / 2.0)];
    [page addSubview:categoryHeader_];
    if (!firstContent_) firstContent_ = categoryHeader_;
    contentY = NSMaxY([categoryHeader_ frame]) + kSettingsMetrics.padding;

    const std::vector<settingsui::Row> rows =
        settingsui::Rows(settingsui::Port::Mac, selectedCategory_);
    MdSettingsCardView* card = [[MdSettingsCardView alloc] initWithFrame:
        NSMakeRect(contentX, contentY, contentWidth,
                   std::max(kSettingsMetrics.rowHeight, 1.0f))];
    settingsCard_ = card;

    MdSettingsPageView* cardStack = [[MdSettingsPageView alloc] initWithFrame:
        NSMakeRect(0.0, 0.0, contentWidth, 1.0)];
    CGFloat rowY = 0.0;
    for (size_t i = 0; i < rows.size(); ++i) {
        if (i > 0) {
            NSBox* divider = [[NSBox alloc] initWithFrame:
                NSMakeRect(0.0, rowY, contentWidth, 1.0)];
            [divider setBoxType:NSBoxSeparator];
            [cardStack addSubview:divider];
            rowY += NSHeight([divider frame]);
        }

        NSView* row = [self viewForRow:rows[i]];
        [row setFrameSize:NSMakeSize(contentWidth, NSHeight([row frame]))];
        [row layoutSubtreeIfNeeded];
        const CGFloat rowHeight = std::max<CGFloat>(
            kSettingsMetrics.rowHeight, [row fittingSize].height);
        [row setFrame:NSMakeRect(0.0, rowY, contentWidth, rowHeight)];
        [cardStack addSubview:row];
        rowY += rowHeight;
    }
    [cardStack setFrameSize:NSMakeSize(
        contentWidth,
        std::max<CGFloat>(kSettingsMetrics.rowHeight, rowY))];
    [card setFrame:NSMakeRect(contentX, contentY,
                              contentWidth, NSHeight([cardStack frame]))];
    [card addSubview:cardStack];
    [cardStack setFrame:[card bounds]];
    [page addSubview:card];

    const CGFloat height = std::max<CGFloat>(
        availableHeight,
        NSMaxY([card frame]) + kSettingsMetrics.padding);
    [page setFrameSize:NSMakeSize(pageWidth, height)];
    [contentScroll_ setDocumentView:page];
    NSClipView* clip = [contentScroll_ contentView];
    [clip scrollToPoint:NSZeroPoint];
    [contentScroll_ reflectScrolledClipView:clip];
}

- (NSView*)viewForRow:(const settingsui::Row&)row {
    NSStackView* line = [[NSStackView alloc] initWithFrame:
        NSMakeRect(0.0, 0.0,
                   kSettingsMetrics.windowWidth -
                       kSettingsMetrics.sidebarWidth -
                       2.0 * kSettingsMetrics.padding,
                   kSettingsMetrics.rowHeight)];
    [line setOrientation:NSUserInterfaceLayoutOrientationHorizontal];
    [line setAlignment:NSLayoutAttributeCenterY];
    [line setDistribution:NSStackViewDistributionFill];
    [line setSpacing:16.0];
    [line setEdgeInsets:NSEdgeInsetsMake(12.0, 16.0, 12.0, 16.0)];

    NSStackView* text = [[NSStackView alloc] initWithFrame:
        NSMakeRect(0.0, 0.0,
                   (kSettingsMetrics.windowWidth -
                    kSettingsMetrics.sidebarWidth) * 0.55,
                   kSettingsMetrics.rowHeight)];
    [text setOrientation:NSUserInterfaceLayoutOrientationVertical];
    [text setAlignment:NSLayoutAttributeLeading];
    [text setSpacing:3.0];
    NSTextField* label = [NSTextField labelWithString:SettingString(row.label)];
    [label setFont:[NSFont systemFontOfSize:13.0
                                      weight:NSFontWeightMedium]];
    [text addArrangedSubview:label];
    if (row.help[0] && row.kind != settingsui::Kind::Info) {
        NSTextField* help = [NSTextField labelWithString:SettingString(row.help)];
        [help setTextColor:[NSColor secondaryLabelColor]];
        [help setFont:[NSFont systemFontOfSize:11.0]];
        [help setMaximumNumberOfLines:3];
        [text addArrangedSubview:help];
    }

    NSControl* control = nil;
    switch (row.kind) {
    case settingsui::Kind::Switch: {
        NSSwitch* button = [[NSSwitch alloc] initWithFrame:NSZeroRect];
        [button setTarget:self];
        [button setAction:@selector(settingChanged:)];
        control = button;
        break;
    }
    case settingsui::Kind::Choice: {
        NSPopUpButton* popup = [[NSPopUpButton alloc]
            initWithFrame:NSZeroRect pullsDown:NO];
        for (const char* choice : settingsui::Choices(row.id)) {
            [popup addItemWithTitle:SettingString(choice)];
        }
        [popup setTarget:self];
        [popup setAction:@selector(settingChanged:)];
        control = popup;
        break;
    }
    case settingsui::Kind::Button: {
        NSButton* button = [NSButton buttonWithTitle:SettingString(row.button)
                                               target:self
                                               action:@selector(settingButton:)];
        [button setBezelStyle:NSBezelStyleRounded];
        control = button;
        break;
    }
    case settingsui::Kind::Info: {
        NSString* value = row.id == settingsui::SettingId::Version
            ? [NSString stringWithFormat:@"Version %@",
                SettingString(host_->Version().c_str())]
            : SettingString(row.help);
        NSTextField* info = [NSTextField labelWithString:value];
        [info setTextColor:[NSColor secondaryLabelColor]];
        control = info;
        break;
    }
    }

    if (control) {
        [control setTag:static_cast<NSInteger>(row.id)];
        [controls_ setObject:control
                     forKey:@(static_cast<NSInteger>(row.id))];
        [self syncControl:control forSetting:row.id];
    }
    [line addArrangedSubview:text];
    if (control) {
        NSView* spacer = [[NSView alloc] initWithFrame:NSZeroRect];
        [spacer setContentHuggingPriority:NSLayoutPriorityFittingSizeCompression
                             forOrientation:NSLayoutConstraintOrientationHorizontal];
        [control setContentCompressionResistancePriority:
                     NSLayoutPriorityRequired
                                             forOrientation:
                     NSLayoutConstraintOrientationHorizontal];
        [line addArrangedSubview:spacer];
        [line addArrangedSubview:control];
    }
    [line addConstraint:[NSLayoutConstraint constraintWithItem:line
                                                     attribute:NSLayoutAttributeHeight
                                                     relatedBy:NSLayoutRelationGreaterThanOrEqual
                                                        toItem:nil
                                                     attribute:NSLayoutAttributeNotAnAttribute
                                                    multiplier:1.0
                                                      constant:kSettingsMetrics.rowHeight]];
    return line;
}

- (void)syncControl:(NSControl*)control
         forSetting:(settingsui::SettingId)setting {
    if (!host_) return;
    const int value = settingsui::Value(host_->Settings(), setting);
    if ([control isKindOfClass:[NSSwitch class]]) {
        [(NSSwitch*)control setState:value != 0 ? NSControlStateValueOn
                                                : NSControlStateValueOff];
    } else if ([control isKindOfClass:[NSPopUpButton class]]) {
        [(NSPopUpButton*)control selectItemAtIndex:value];
    }
    if (setting == settingsui::SettingId::Zoom &&
        [control isKindOfClass:[NSButton class]]) {
        [control setToolTip:[NSString stringWithFormat:@"Current zoom: %d%%",
                                                      value]];
    }
}

- (void)settingChanged:(id)sender {
    [self applySettingFrom:sender];
}

- (void)settingButton:(id)sender {
    [self applySettingFrom:sender];
}

- (void)applySettingFrom:(NSControl*)sender {
    if (!host_) return;
    const auto setting = static_cast<settingsui::SettingId>([sender tag]);
    int value = 0;
    if ([sender isKindOfClass:[NSSwitch class]]) {
        value = [(NSSwitch*)sender state] == NSControlStateValueOn ? 1 : 0;
    } else if ([sender isKindOfClass:[NSPopUpButton class]]) {
        value = static_cast<int>([(NSPopUpButton*)sender indexOfSelectedItem]);
    }
    const unsigned effects =
        settingsui::Apply(host_->Settings(), setting, value);
    host_->Perform(effects, setting);
    [self rebuildContent];
}

@end
