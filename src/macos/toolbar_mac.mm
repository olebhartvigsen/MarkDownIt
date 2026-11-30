// The native toolbar at the top of the mac window.
//
// See toolbar_mac.h for why the mac build carries a toolbar instead of
// a ribbon. The items are deliberately few: Save, Undo, Redo, Find and
// Highlight at the leading edge, then the edit-mode switch and the
// outline toggle at the trailing edge, the arrangement document
// windows use. Everything else lives in the menu bar.
//
// Most items are system symbols, drawn by AppKit, so the toolbar
// follows the system appearance, the user's accent colour and the
// accessibility settings without any colour of our own. Save is the
// exception: SF Symbols has no classic diskette, so it is a small
// template outline drawn in the same ink. The one text button, the
// edit-mode switch, uses the standard toolbar button shape: the
// guidelines name editing as the kind of action a symbol does not
// represent well.

#import "toolbar_mac.h"

static NSString* const kIdRecent = @"MdRecent";
static NSString* const kIdSave = @"MdSave";
static NSString* const kIdShare = @"MdShare";
static NSString* const kIdUndo = @"MdUndo";
static NSString* const kIdRedo = @"MdRedo";
static NSString* const kIdFind = @"MdFind";
static NSString* const kIdHighlight = @"MdHighlight";
static NSString* const kIdEditMode = @"MdEditMode";
static NSString* const kIdOutline = @"MdOutline";

@implementation MdToolbarController {
    id _host;
    NSToolbar* _toolbar;
}

+ (instancetype)controllerWithHost:(id)host {
    MdToolbarController* controller = [[MdToolbarController alloc] init];
    if (controller) controller->_host = host;
    return controller;
}

- (instancetype)init {
    self = [super init];
    if (!self) return nil;
        // The identifier moves with the set of default items: AppKit
    // restores a saved configuration by identifier, and an older save
    // would keep the window without the new button for good.
    _toolbar =
        [[NSToolbar alloc] initWithIdentifier:@"MarkDownItMainToolbar2"];
    [_toolbar setDelegate:self];
    // Symbols alone, the way the system's own windows keep the
    // toolbar quiet; the labels stay for the overflow menu, the
    // customization palette and VoiceOver.
    [_toolbar setDisplayMode:NSToolbarDisplayModeIconOnly];
    [_toolbar setAllowsUserCustomization:YES];
    [_toolbar setAutosavesConfiguration:YES];
    return self;
}

- (NSToolbar*)toolbar {
    return _toolbar;
}

+ (NSArray<NSString*>*)defaultItemIdentifiers {
    return @[ kIdRecent, kIdSave, kIdShare, kIdUndo, kIdRedo, kIdFind,
              kIdHighlight, NSToolbarFlexibleSpaceItemIdentifier, kIdEditMode,
              kIdOutline ];
}

- (NSArray<NSToolbarItemIdentifier>*)toolbarDefaultItemIdentifiers:
    (NSToolbar*)toolbar {
    (void)toolbar;
    return [MdToolbarController defaultItemIdentifiers];
}

- (NSArray<NSToolbarItemIdentifier>*)toolbarAllowedItemIdentifiers:
    (NSToolbar*)toolbar {
    (void)toolbar;
    NSMutableArray* allowed = [NSMutableArray
        arrayWithArray:[MdToolbarController defaultItemIdentifiers]];
    [allowed addObject:NSToolbarSpaceItemIdentifier];
    return allowed;
}

// One symbol item on the standard toolbar button, wired to the host.
- (NSToolbarItem*)itemWithIdentifier:(NSString*)identifier
                              symbol:(NSString*)symbol
                               label:(NSString*)label
                                 tip:(NSString*)tip
                              action:(SEL)action {
    NSToolbarItem* item =
        [[NSToolbarItem alloc] initWithItemIdentifier:identifier];
    NSImage* image = [NSImage imageWithSystemSymbolName:symbol
                               accessibilityDescription:label];
    if (image) [item setImage:image];
    [item setBordered:YES];
    [item setLabel:label];
    [item setPaletteLabel:label];
    [item setToolTip:tip];
    [item setTarget:_host];
    [item setAction:action];
    // The window delegate sets the states in its toolbarSync, so
    // AppKit must not second-guess them.
    [item setAutovalidates:NO];
    return item;
}

// Save wears the checkmark the HIG lists for the action, from the system
// set. The diskette was drawn by hand and read as a dark blob at 18 points
// next to the other symbols.
- (NSToolbarItem*)saveItem {
    NSToolbarItem* item =
        [[NSToolbarItem alloc] initWithItemIdentifier:kIdSave];
    NSImage* image = [NSImage imageWithSystemSymbolName:@"checkmark"
                               accessibilityDescription:@"Save"];
    if (image) [item setImage:image];
    [item setBordered:YES];
    [item setLabel:@"Save"];
    [item setPaletteLabel:@"Save"];
    [item setToolTip:@"Save the document"];
    [item setTarget:_host];
    [item setAction:@selector(saveDocument:)];
    [item setAutovalidates:NO];
    return item;
}

// The edit-mode switch reads Edit while reading and Done while the
// document is being edited, the pair macOS apps use for the same
// switch. The window delegate swaps the word in its toolbarSync.
- (NSToolbarItem*)editModeItem {
    NSToolbarItem* item =
        [[NSToolbarItem alloc] initWithItemIdentifier:kIdEditMode];
    NSButton* button = [NSButton buttonWithTitle:@"Edit"
                                          target:_host
                                          action:@selector(editMode:)];
    [button setBezelStyle:NSBezelStyleTexturedRounded];
    [item setView:button];
    [item setLabel:@"Edit Mode"];
    [item setPaletteLabel:@"Edit Mode"];
    [item setToolTip:@"Edit the document, or return to reading"];
    [item setAutovalidates:NO];
    return item;
}

// The marker command is a toggle, not a one-shot action: the button
// wears its pressed state while the selection touches a marker, the way
// the Windows ribbon's Mark button does (highlighting spec 4 and 42).
- (NSToolbarItem*)highlightItem {
    NSToolbarItem* item =
        [[NSToolbarItem alloc] initWithItemIdentifier:kIdHighlight];
    NSImage* image = [NSImage imageWithSystemSymbolName:@"highlighter"
                               accessibilityDescription:@"Highlight"];
    NSButton* button = [[NSButton alloc] initWithFrame:NSZeroRect];
    [button setButtonType:NSButtonTypeToggle];
    [button setBezelStyle:NSBezelStyleTexturedRounded];
    [button setBordered:YES];
    [button setImagePosition:NSImageOnly];
    if (image) [button setImage:image];
    [button setTarget:_host];
    [button setAction:@selector(toggleMark:)];
    [button setToolTip:@"Highlight the selection"];
    [button setAccessibilityLabel:@"Highlight"];
    [item setView:button];
    [item setLabel:@"Highlight"];
    [item setPaletteLabel:@"Highlight"];
    [item setToolTip:@"Highlight the selection"];
    [item setAutovalidates:NO];
    return item;
}

// The outline is a panel switch, so its button is a toggle and wears
// the pressed state while the pane is up, the way the View menu item
// carries its checkmark. A plain symbol button told the reader nothing.
- (NSToolbarItem*)outlineItem {
    NSToolbarItem* item =
        [[NSToolbarItem alloc] initWithItemIdentifier:kIdOutline];
    NSImage* image = [NSImage imageWithSystemSymbolName:@"sidebar.left"
                               accessibilityDescription:@"Outline"];
    NSButton* button = [[NSButton alloc] initWithFrame:NSZeroRect];
    [button setButtonType:NSButtonTypeToggle];
    [button setBezelStyle:NSBezelStyleTexturedRounded];
    [button setBordered:YES];
    [button setImagePosition:NSImageOnly];
    if (image) [button setImage:image];
    [button setTarget:_host];
    [button setAction:@selector(toggleOutline:)];
    [button setToolTip:@"Show or hide the outline"];
    [button setAccessibilityLabel:@"Outline"];
    [item setView:button];
    [item setLabel:@"Outline"];
    [item setPaletteLabel:@"Outline"];
    [item setToolTip:@"Show or hide the outline"];
    [item setAutovalidates:NO];
    return item;
}

- (NSToolbarItem*)toolbar:(NSToolbar*)toolbar
        itemForItemIdentifier:(NSToolbarItemIdentifier)itemIdentifier
    willBeInsertedIntoToolbar:(BOOL)flag {
    (void)toolbar;
    (void)flag;
    if ([itemIdentifier isEqualToString:kIdRecent]) {
        return [self itemWithIdentifier:kIdRecent
                                 symbol:@"house"
                                  label:@"Home"
                                    tip:@"Start a new document or open a recent one"
                                 action:@selector(showRecents:)];
    }
    if ([itemIdentifier isEqualToString:kIdSave]) {
        return [self saveItem];
    }
    if ([itemIdentifier isEqualToString:kIdShare]) {
        return [self itemWithIdentifier:kIdShare
                                 symbol:@"square.and.arrow.up"
                                  label:@"Share"
                                    tip:@"Share the document"
                                 action:@selector(shareDocument:)];
    }
    if ([itemIdentifier isEqualToString:kIdUndo]) {
        return [self itemWithIdentifier:kIdUndo
                                 symbol:@"arrow.uturn.backward"
                                  label:@"Undo"
                                    tip:@"Undo the last change"
                                 action:@selector(undo:)];
    }
    if ([itemIdentifier isEqualToString:kIdRedo]) {
        return [self itemWithIdentifier:kIdRedo
                                 symbol:@"arrow.uturn.forward"
                                  label:@"Redo"
                                    tip:@"Redo the last undone change"
                                 action:@selector(redo:)];
    }
    if ([itemIdentifier isEqualToString:kIdFind]) {
        return [self itemWithIdentifier:kIdFind
                                 symbol:@"magnifyingglass"
                                  label:@"Find"
                                    tip:@"Find in the document"
                                 action:@selector(findDocument:)];
    }
    if ([itemIdentifier isEqualToString:kIdHighlight]) {
        return [self highlightItem];
    }
    if ([itemIdentifier isEqualToString:kIdOutline]) {
        return [self outlineItem];
    }
    if ([itemIdentifier isEqualToString:kIdEditMode]) {
        return [self editModeItem];
    }
    return nil;
}

@end