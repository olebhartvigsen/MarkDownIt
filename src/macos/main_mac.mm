// The macOS entry point.
//
// The Windows build has a wWinMain that creates the app and shows a
// window. This one has a standard NSApplication, an application
// delegate and a window, and the file the user opened comes either from
// the command line or from the Finder.

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

#import <AppKit/AppKit.h>
#import <QuartzCore/QuartzCore.h>
#import <CoreServices/CoreServices.h>
#import <Foundation/Foundation.h>
#include <dispatch/dispatch.h>

#include "app_mac.h"
#include "content_nsview_mac.h"
#include "outline_nsview_mac.h"
#include "outline_pane_mac.h"
#include "print_mac.h"
#include "document_renderer.h"
#include "layout/print_pages.h"
#include "content_view_mac.h"
#include "outline.h"
#import "settings_window_mac.h"
#include "system_theme_mac.h"
#include "navigation.h"
#include "pdf_ocr_mac.h"
#include "clipboard_mac.h"
#include "json.h"
#include <sstream>

#include "formatting.h"
#include "commandstate.h"
#include "commands.h"
#import "format_bar_mac.h"
#include "office/docx_export.h"
#include "office/docx_import.h"
#include "office/markdown_bridge.h"
#include "office/office_session.h"
#include "office/pdf_export.h"
#include "office/pdf_import.h"
#include "welcome_screen.h"
#include "findbar_mac.h"
#include "menu_mac.h"
#include "toolbar_mac.h"
#include "filewatch_mac.h"
#include "zoom_hud_mac.h"
#include "table_picker_mac.h"
#include "telemetry_mac.h"
#include "settingsmodel.h"

namespace platform {

bool SystemPrefersDark() {
    // The application's effective appearance: the system's while no
    // override is set, and the override once one is. Asking the drawing
    // context answered for Aqua outside a draw pass.
    return AppAppearance() == theme::Appearance::Dark;
}

// Opens a URL in the user's browser. The caller has checked the
// scheme; this only performs the handoff.
bool OpenExternalUrl(const std::string& url) {
    if (url.empty()) return false;
    NSString* text = [NSString stringWithUTF8String:url.c_str()];
    if (text == nil) return false;
    NSURL* url_target = [NSURL URLWithString:text];
    if (url_target == nil) return false;
    return [[NSWorkspace sharedWorkspace] openURL:url_target] ? true
                                                             : false;
}

}  // namespace platform
#include "crash_trace_mac.h"
#include "fonts_mac.h"
#include "settings_mac.h"
#include "zoommodel.h"

// The window and the app.
//
// The delegate owns the app object, the window and the content view. It
// implements the AppKit selectors, which the menu items and the command
// strip are wired to.
@interface MdAppDelegate
    : NSObject <NSApplicationDelegate, NSWindowDelegate,
                NSMenuDelegate> {
    std::unique_ptr<platform::App> app_;
    // Owned by app_; this is a non-owning observer.
    platform::ContentView* content_;
    // The window content, which holds the command strip, the find bar
    // and the document.
    NSStackView* container_;
    // The native toolbar, the standard mac command surface. The
    // Windows window keeps its ribbon; this window follows the
    // system's own window design.
    MdToolbarController* toolbar_;

    // The outline pane and the view that draws it.
    std::unique_ptr<platform::OutlinePane> outlinePane_;
    MdOutlineView* outlineView_;
    NSScrollView* outlineScroll_;
    // The window material the pane sits on.
    NSVisualEffectView* backdrop_;
    NSSplitView* splitView_;
    // What the reader chose for the pane, and what the window actually
    // shows. A page without headings has nothing to list, so the pane
    // stands down for it while the reader's choice stands (outline
    // spec 2).
    bool outlinePreferred_;
    bool outlineVisible_;
    // Whether the open document has headings at all.
    bool outlineHasHeadings_;
    // The file watch: the page's path, the poll that reads the disk, and
    // what the disk said when this window last read or wrote the file.
    NSTimer* fileWatchTimer_;
    std::string fileWatchPath_;
    // The document this process was started with. The QA walk opens
    // other files along the way (the SVG fixtures among them), so
    // reopening "the current file" later reopens whatever ran last, not
    // the page the walk is about.
    std::string launchedDocumentPath_;
    watch::Tracker fileWatch_;
    platform::MacSettings settings_;
    NSWindow* window_;
    // Set when windowWillClose saved the frame, so the terminate path
    // does not read a window that AppKit has already taken down.
    BOOL windowFrameSaved_;
    // One deferred layout pass per resize is enough.
    BOOL settlePending_;
    NSScrollView* scrollView_;
    // The document pane: the scroll view and the format bar above it.
    // The bar belongs to the page, so the outline keeps its full
    // height and the strip never spans the window like a second
    // toolbar.
    MdFormatBar* formatBar_;
    NSView* documentPane_;
    // Whether the bar is on screen. The window is laid out by frames
    // (the split view's panes, the stack's rows, the clip's width), so
    // the bar is placed the same way instead of asking Auto Layout to
    // own one strip of a window that is otherwise frame driven.
    BOOL formatBarShown_;
    MdContentView* view_;
    float zoom_;
    // The overlay that says what the zoom level is while it changes.
    MdZoomHud* zoomHud_;
    // Set while the app resets the level itself, so the overlay stays
    // quiet: it is there for the reader's own changes, not for ours.
    BOOL quietZoom_;
    bool sourceView_;
    // Whether the text is wrapped.
    bool wrap_;
    // The width mode of the text column.
    int contentWidthMode_;
    // The find bar's height, which follows its visibility.
    NSLayoutConstraint* findBarHeightConstraint_;
    // The Settings window, made the first time the menu asks for it.
    std::unique_ptr<settingsui::SettingsHost> settingsHost_;
    MacSettingsWindow* settingsWindow_;
    // Set while the lines-on state holds the stored line-number setting
    // on, so the walk puts the default back before the next state draws.
    BOOL qaLineNumbersOn_;
}
- (instancetype)init;
- (void)OpenPath:(const std::string&)path;
- (void)showRecents:(id)sender;
// The outline's active heading: the caret's section, or the reading
// line when followViewport is set.
- (void)outlineActiveRefresh:(BOOL)followViewport;
// A live scroll of the document, including a scrollbar drag.
- (void)documentScrollDidLiveScroll:(NSNotification*)notification;
// The system share sheet for the current document.
- (void)shareDocument:(id)sender;
// The QA walk: the states the launch smoke photographs.
- (void)runQAStates:(NSString*)list;
- (void)qaStep:(NSArray<NSString*>*)states at:(NSUInteger)index;
- (void)applyQAState:(NSString*)state;
// Puts the stored document line-number setting back after lines-on, which
// keeps it on for its own frame only.
- (void)qaRestoreLineNumbers;
// The one place the delegate's source-view flag moves.
- (void)setSourceView:(BOOL)on;
- (void)qaScrollToHeading:(int)index drop:(float)drop;
- (void)qaKeysRun:(const char*)label;
- (void)qaNavMatrix:(const char*)label;
- (void)qaKeyPress:(unsigned short)keyCode
          function:(unichar)functionKey
             flags:(NSEventModifierFlags)flags;
- (void)qaScrollToTop;
// The file watch: the poll, the answer to a change, and the reload that
// keeps the reader's place.
- (void)startFileWatch:(const std::string&)path;
- (void)stopFileWatch;
- (void)fileWatchTick:(NSTimer*)timer;
- (void)reloadKeepingPlace;

// The menu commands, as AppKit selectors.
- (void)newDocument:(id)sender;
- (void)findNext:(id)sender;
- (void)findPrevious:(id)sender;
- (void)openRecentItem:(id)sender;
- (void)clearOpenRecentMenu:(id)sender;
- (void)showHelp:(id)sender;
- (void)openDocument:(id)sender;
- (void)reloadDocument:(id)sender;
- (void)openSettings:(id)sender;
- (void)findDocument:(id)sender;
- (void)replaceInDocument:(id)sender;
- (void)saveDocument:(id)sender;
- (void)printDocument:(id)sender;
- (void)saveDocumentAs:(id)sender;
- (void)closeDocument:(id)sender;
- (void)importWord:(id)sender;
- (void)importPdf:(id)sender;
- (void)exportWord:(id)sender;
- (void)exportPdf:(id)sender;
- (void)openInJsonEditor:(id)sender;
- (void)undo:(id)sender;
- (void)redo:(id)sender;
- (void)cut:(id)sender;
- (void)copy:(id)sender;
- (void)copyWithFormatting:(id)sender;
- (void)paste:(id)sender;
- (void)pasteAsMarkdown:(id)sender;
- (void)selectAll:(id)sender;
- (void)zoomIn:(id)sender;
- (void)zoomOut:(id)sender;
- (void)zoomReset:(id)sender;
// The find bar's layout hook: its height and the focus follow its
// visibility.
- (void)syncFindBarLayout:(BOOL)visible;
// The bar is a function of the document's mode: on while the page can
// be edited, gone while it is read.
- (void)applyFormatBarVisible:(BOOL)editing;
- (void)formatBarSync;
// The facts every command answers from (commandstate.h): the document
// half from the shared controller, the window half from here. The menu
// bar, the toolbar and the format bar all read this one context.
- (commands::Context)commandContext;
// Whether the command behind an action can act now. AppKit's own items
// (full screen, the window and help menus, the system's services) carry
// no command row and keep their default.
- (BOOL)canRunAction:(SEL)action context:(commands::Context)context;
// Revalidates every command item in the menu bar against the one command
// state, so a shortcut never waits for someone to open its menu.
- (void)refreshCommandMenu:(NSMenu*)menu context:(commands::Context)context;
// The checkmark an item carries: the shared mark for the mode commands,
// the caret's format state for the document marks, -1 for an item that
// is not a mark at all.
- (NSInteger)markForAction:(SEL)action
                   context:(const commands::Context&)context;
// Points every command item at this delegate: the responder chain resolves
// undo: to the window, whose own undo manager is empty.
- (void)adoptCommandItems:(NSMenu*)menu;
// The standard editing commands a focused text field owns first.
- (BOOL)forwardToTextEditor:(SEL)action;
// The zoom landed somewhere, so the saved value follows.
- (void)zoomDidChange:(float)factor;
// The same, without the overlay: for a reset the app makes itself.
- (void)setZoom:(float)factor quietly:(BOOL)quiet;
- (void)toggleSourceView:(id)sender;
- (void)toggleOutline:(id)sender;
- (void)toggleWrap:(id)sender;
- (void)toggleTheme:(id)sender;
- (void)applyThemeMode;
- (void)toggleBold:(id)sender;
- (void)toggleStrike:(id)sender;
- (void)setHeading:(int)level;
- (void)setHeading1:(id)sender;
- (void)setHeading2:(id)sender;
- (void)setHeading3:(id)sender;
- (void)setHeading4:(id)sender;
- (void)setHeading5:(id)sender;
- (void)setHeading6:(id)sender;
- (void)setBodyText:(id)sender;
- (void)toggleBullets:(id)sender;
- (void)toggleNumbering:(id)sender;
- (void)toggleQuote:(id)sender;
- (void)indentBlock:(id)sender;
- (void)outdentBlock:(id)sender;
- (void)insertTable:(id)sender;
- (void)insertTableFromPickerCols:(int)cols rows:(int)rows;
- (void)addRowAbove:(id)sender;
- (void)addRowBelow:(id)sender;
- (void)removeRow:(id)sender;
- (void)csvAddRowAbove:(id)sender;
- (void)csvAddRowBelow:(id)sender;
- (void)csvRemoveRow:(id)sender;
- (void)csvAddColumnLeft:(id)sender;
- (void)csvAddColumnRight:(id)sender;
- (void)csvRemoveColumn:(id)sender;
- (void)addColumnLeft:(id)sender;
- (void)addColumnRight:(id)sender;
- (void)removeColumn:(id)sender;
- (void)splitCell:(id)sender;
- (void)alignLeft:(id)sender;
- (void)alignCenter:(id)sender;
- (void)alignRight:(id)sender;
- (void)toggleItalic:(id)sender;
- (void)toggleCode:(id)sender;
- (void)toggleLink:(id)sender;
- (void)toggleMark:(id)sender;
- (void)clearFormat:(id)sender;
- (AppSettings&)settingsForHost;
- (std::string)settingsVersion;
- (void)performSettingsEffects:(unsigned)effects
                     settingId:(settingsui::SettingId)setting;
@end

class MacSettingsHostAdapter final : public settingsui::SettingsHost {
public:
    explicit MacSettingsHostAdapter(MdAppDelegate* app) : app_(app) {}

    AppSettings& Settings() override { return [app_ settingsForHost]; }
    std::string Version() const override { return [app_ settingsVersion]; }
    void Perform(unsigned effects, settingsui::SettingId id) override {
        [app_ performSettingsEffects:effects settingId:id];
    }

private:
    __unsafe_unretained MdAppDelegate* app_;
};

// The OCR seam for the PDF import: the shared importer asks about a
// page with no text, and Vision answers (Danish included; the
// shared side never links Vision itself).
static std::string OcrPdfPage(void* data, const std::string& path,
                              std::size_t page_index) {
    (void)data;
    return platform::RecognizePdfPage(path, page_index);
}

// Counts the refreshes the scroll path asks for, so a dead wiring and a
// stale probe cannot look the same in the trace (diag only).

@implementation MdAppDelegate

- (instancetype)init {
    self = [super init];
    if (self) {
        app_ = std::make_unique<platform::App>();
        app_->SetContentView(std::make_unique<platform::ContentView>(app_.get()));
        content_ = app_->contentView();
        settingsHost_ = std::make_unique<MacSettingsHostAdapter>(self);
        zoom_ = zoom::kDefaultZoom;
        sourceView_ = false;
        wrap_ = true;
        // The pane fits the window with a margin on the mac; the
        // width modes belong to the Windows build.
        contentWidthMode_ = 3;
        windowFrameSaved_ = NO;
    }
    return self;
}

- (void)dealloc {
    // The app object owns the content view, so both go with app_.
}

// ---------------------------------------------------------------------------
// The application life cycle
// ---------------------------------------------------------------------------

- (void)applicationWillFinishLaunching:(NSNotification*)notification {
    (void)notification;
    platform::TraceMac("willFinishLaunching enter");
    // The settings are read before anything else, because a document
    // handed over by the Finder arrives BEFORE didFinishLaunching: the
    // open path adds the file to the recent list and saves. Reading the
    // settings after that point saved the defaults, and an empty recent
    // list, on top of what the reader already had. One double click in
    // the Finder emptied the list that way.
    settings_.Load();
    // The document line numbers are a stored setting, so the frame gets
    // it before the first document is laid out. Off is the default.
    content_->SetDocumentLineNumbers(
        settings_.settings().documentLineNumbers);

    // The one app_start event of this launch. The setting is read now,
    // because this is the last point before the window exists where nothing
    // else can have moved it, and the send itself runs on a detached thread,
    // so the launch never waits on the network.
    app_->TrackAppStart(settings_.settings().analyticsEnabled);
}

- (void)applicationDidFinishLaunching:(NSNotification*)notification {
    (void)notification;

    platform::TraceMac("didFinishLaunching enter");
    // The bundled fonts come first: everything laid out after this
    // line, the welcome screen included, measures with them.
    platform::RegisterBundledFonts();
    // A document handed over by the Finder is already open here, and a
    // document opens at 100%: the stored level belongs to the window
    // that comes up on the recents page instead.
    if (app_->filePath().empty()) {
        zoom_ = zoom::Clamp(settings_.settings().zoomFactor);
    } else {
        zoom_ = zoom::kDefaultZoom;
    }
    // The saved value follows the level on screen, so the file never
    // claims a level the reader is not looking at.
    settings_.settings().zoomFactor = zoom_;
    // The pane always fits the window with the margin the padding
    // leaves, the way the rest of the window sizes on the mac. The
    // width modes belong to the Windows build, so the stored value
    // is not consulted here.
    contentWidthMode_ = 3;
    content_->SetContentWidthMode(contentWidthMode_);
    content_->SetZoom(zoom_);

    // The window. A document based app would use NSWindowController, but
    // this app has a single window, so the delegate owns it.
    // The window opens where it was left. A window that has never been
    // placed opens in the middle of the screen.
    NSRect frame;
    const AppSettings& stored = settings_.settings();
    if (stored.windowFrameWidth > 0.0f && stored.windowFrameHeight > 0.0f) {
        frame = NSMakeRect(stored.windowFrameX, stored.windowFrameY,
                           stored.windowFrameWidth, stored.windowFrameHeight);
    } else {
        frame = [self centeredFrame];
    }
    window_ = [[NSWindow alloc]
        initWithContentRect:frame
                  styleMask:(NSWindowStyleMaskTitled | NSWindowStyleMaskClosable |
                             NSWindowStyleMaskResizable | NSWindowStyleMaskMiniaturizable)
                    backing:NSBackingStoreBuffered
                      defer:NO];
    // The delegate takes the files that are dropped on the window, and
    // it is asked before the window closes with unsaved changes.
    [window_ setDelegate:self];
    [window_ setTitle:@"MarkDownIt"];
    // The window wears the standard title bar; the document name
    // goes on it through refreshWindowTitle, with the file icon.
    [window_ setMinSize:NSMakeSize(480, 320)];
    // The delegate owns the window for the whole run. The last-window
    // close path calls applicationWillTerminate after the window has
    // closed, and the frame save there must not touch a released
    // window. The settings window already opts out of the default.
    [window_ setReleasedWhenClosed:NO];
    // The window is tabbable and keeps the tab bar visible even with
    // one document, so the bar is a stable part of the window instead
    // of appearing only when a second window joins the group.
    [window_ setTabbingMode:NSWindowTabbingModePreferred];
    [window_ setTabbingIdentifier:@"MarkDownItDocument"];
    // The window takes its appearance from the app, which takes it from
    // the OS unless the user pinned Light or Dark (applyThemeMode below,
    // before the first frame). The document palette is resolved from
    // that appearance through the shared tokens, so the chrome and the
    // page belong to the same mode.

    // The content view goes in a scroll view, so the document scrolls
    // when it is longer than the window.
    view_ = [[MdContentView alloc] initWithContent:content_ app:app_.get()];
    // The view applies the zoom (the wheel, a pinch and the menu all
    // go through it, so the anchor point stays put), and the window
    // keeps and saves what it landed on.
    __weak id weakZoomSelf = self;
    [view_ setZoomChangedHandler:^(float factor) {
        [weakZoomSelf zoomDidChange:factor];
    }];
    scrollView_ = [[NSScrollView alloc] initWithFrame:frame];
    // The stack and split view resize their children; keep the scroll
    // host sizing with them so a wide window cannot leave the text at
    // its launch width.
    [scrollView_ setAutoresizingMask:NSViewWidthSizable |
                                    NSViewHeightSizable];
    [scrollView_ setHasVerticalScroller:YES];
    // The horizontal axis is for the nowrap lines a wide zoomed column
    // produces (zoom guideline 4).
    [scrollView_ setHasHorizontalScroller:YES];
    [scrollView_ setAutohidesScrollers:YES];
    [scrollView_ setDocumentView:view_];

    // The outline pane sits to the left of the document, in a split
    // view, so the reader can drag the divider between them.
    outlinePane_ = std::make_unique<platform::OutlinePane>();
    outlineView_ = [[MdOutlineView alloc] initWithPane:outlinePane_.get()];
    outlineVisible_ = settings_.settings().outlineVisible;

    // The pane scrolls on its own, so a long table of contents stays
    // reachable whatever the window height (outline spec 16).
    outlineScroll_ =
        [[NSScrollView alloc] initWithFrame:NSMakeRect(0, 0, 220, 400)];
    [outlineScroll_ setDocumentView:outlineView_];
    [outlineScroll_ setHasVerticalScroller:YES];
    [outlineScroll_ setAutohidesScrollers:YES];
    [outlineScroll_ setDrawsBackground:NO];
    [outlineView_ setAutoresizingMask:NSViewWidthSizable];
    [outlineScroll_ setAutoresizingMask:NSViewWidthSizable |
                                        NSViewHeightSizable];
    // The pane sits on the window's sidebar material: the vibrancy
    // below supplies the backdrop, the system supplies the selection
    // and label colours, and the pane paints no paper of its own, the
    // way a sidebar does it.
    backdrop_ = [[NSVisualEffectView alloc]
        initWithFrame:NSMakeRect(0, 0, 220, 400)];
    [backdrop_ setMaterial:NSVisualEffectMaterialSidebar];
    [backdrop_ setBlendingMode:NSVisualEffectBlendingModeBehindWindow];
    [backdrop_ setState:NSVisualEffectStateFollowsWindowActiveState];
    [backdrop_ setHidden:!outlineVisible_];

    // The pane borrows the document of the app and reads it again
    // after every reparse.
    outlinePane_->SetDocument(&app_->GetDocument());
    outlinePane_->SetChromePalette(
        platform::SidebarPaletteForAppearance([view_ effectiveAppearance]));
    // The palette belongs to the appearance, so a switch refreshes the
    // outline pane beside the document too. Wired here, after the pane
    // exists: with the handler wired early, the first palette resolve
    // (which happens during view setup) reached a still nil pane, and
    // the launch smoke caught the crash.
    // Locals, so the block does not capture self: the handler lives on
    // the content view, and a self capture would make the two keep
    // each other alive.
    platform::OutlinePane* themePane = outlinePane_.get();
    NSView* themePaneView = outlineView_;
    __weak MdContentView* themeContentView = view_;
    [view_ setThemeChangedHandler:^{
        if (themePane) {
            themePane->SetChromePalette(
                platform::SidebarPaletteForAppearance(
                    [themeContentView effectiveAppearance]));
            [themePaneView setNeedsDisplay:YES];
        }
    }];
    app_->SetDocumentChangedHandler([self] {
        // The window carries the edited dot while there are changes.
        [window_ setDocumentEdited:YES];
        [self outlinePaneRefresh];
        // The toolbar follows the document: undo and redo depend on
        // what is pending, and the buttons mirror it.
        [self toolbarSync];
    });

    // The shared command bodies end in reparse and redraw: the On*
    // twins of the headings and lists family each ran this pair by
    // hand before the controller took the bodies, so the controller's
    // completion notification runs it now (documentcontroller.h,
    // family 2).
    app_->controller().SetDocumentChangedHandler([self] {
        app_->OnTextChanged();
        [view_ setNeedsDisplay:YES];
    });

    // The toolbar reads the command states again from the selection,
    // the way the menu bar revalidates around the caret.
    app_->SetSelectionChangedHandler([self] {
        [self toolbarSync];
        // The active heading follows the caret, and the pane scrolls
        // it into view when the caret enters another section (outline
        // spec 6 and 6.1).
        [self outlineActiveRefresh:NO];
    });

    // A click on a heading puts the caret there and scrolls it into
    // view. The pane never touches the document itself.
    outlinePane_->SetNavigateCallback([self](uint32_t offset) {
        app_->SetCaret(offset);
        content_->ScrollToOffset(offset);
        // The document takes the keyboard back after the jump, so
        // typing resumes in the editor (outline spec 7).
        [window_ makeFirstResponder:view_];
        [view_ setNeedsDisplay:YES];
    });

    // Scrolling moves the highlight when the caret is out of view,
    // so reading through a long document keeps the pane in step
    // (outline spec 19).
    content_->SetScrollChangedHandler([self](bool programmatic) {
        // A reader's scroll follows the reading line even while the
        // caret is still on screen; an app-driven jump keeps the
        // caret's section. The refresh runs whether or not the pane is
        // on screen: the visibility flag can lag the pane, and the row
        // it holds is what the reader sees the moment the pane returns.
        [self outlineActiveRefresh:!programmatic];
    });
    // `scrollWheel:` is not the only path: dragging the scroller and a
    // trackpad glide go straight through the scroll view. Observe it
    // here as well, so the outline is refreshed for every reader
    // scroll and not only for the wheel override.
    [[NSNotificationCenter defaultCenter]
        addObserver:self
           selector:@selector(documentScrollDidLiveScroll:)
               name:NSScrollViewDidLiveScrollNotification
             object:scrollView_];

    // The find bar sits at the bottom of the window, the one strip
    // position the find spec names. It is in the layout from the
    // start, hidden until it is used.
    //
    // The height read here is zero, because the bar starts hidden, so
    // the constraint is kept and the bar pushes its real height
    // through the callback below when it comes and goes.
    NSView* findBarView = (__bridge NSView*)app_->findBar().view();
    [findBarView setTranslatesAutoresizingMaskIntoConstraints:NO];
    findBarHeightConstraint_ =
        [findBarView.heightAnchor
            constraintEqualToConstant:app_->findBar().Height()];
    [findBarHeightConstraint_ setActive:YES];
    __weak id weakSelf = self;
    app_->SetFindVisibilityCallback([weakSelf](bool visible) {
        [weakSelf syncFindBarLayout:visible];
    });

    splitView_ = [[NSSplitView alloc] initWithFrame:frame];
    [splitView_ setAutoresizingMask:NSViewWidthSizable |
                                    NSViewHeightSizable];
    [splitView_ setVertical:YES];
    [splitView_ setDividerStyle:NSSplitViewDividerStyleThin];
    [backdrop_ setAutoresizingMask:NSViewWidthSizable |
                                   NSViewHeightSizable];
    [backdrop_ addSubview:outlineScroll_];
    [splitView_ addSubview:backdrop_];
    // The format bar rides above the page inside the document pane,
    // so the outline keeps its full height and the strip stays over
    // the text it acts on.
    documentPane_ = [[NSView alloc] initWithFrame:frame];
    [documentPane_ setAutoresizingMask:NSViewWidthSizable |
                                       NSViewHeightSizable];
    formatBar_ = [[MdFormatBar alloc] initWithFrame:NSZeroRect];
    [formatBar_ setAutoresizingMask:NSViewNotSizable];
    [formatBar_ setHidden:YES];
    [documentPane_ addSubview:formatBar_];
    // The pane places both children itself, in the same pass that
    // places the pane. An autoresizing mask on either child would move
    // it a second time, in a direction of its own.
    [scrollView_ setAutoresizingMask:NSViewNotSizable];
    [documentPane_ addSubview:scrollView_];
    [splitView_ addSubview:documentPane_];
    // The document takes every point the outline does not need. Without
    // this priority the split view can grow the sidebar with a wide
    // window and leave the document at its old width.
    [splitView_ setHoldingPriority:NSLayoutPriorityDefaultHigh
                    forSubviewAtIndex:0];
    [splitView_ setHoldingPriority:NSLayoutPriorityDefaultLow
                    forSubviewAtIndex:1];
    // The place of the divider is the width of the pane, because the
    // pane is the first of the two.
    [splitView_ setPosition:settings_.settings().outlineWidthDip
               ofDividerAtIndex:0];
    // The pane is on screen from the first frame, so the flag follows
    // the screen rather than the saved value, which defaults to hidden.
    // A flag that disagreed made the first click on Hide Outline show a
    // pane that was already there.
    outlinePreferred_ = true;
    outlineVisible_ = true;
    [backdrop_ setHidden:NO];

    container_ = [[NSStackView alloc] initWithFrame:frame];
    [container_ setAutoresizingMask:NSViewWidthSizable |
                                    NSViewHeightSizable];
    [container_ setOrientation:NSUserInterfaceLayoutOrientationVertical];
    [container_ setDistribution:NSStackViewDistributionFill];
    // The rows take the window's width, not their own natural one.
    [container_ setAlignment:NSLayoutAttributeLeading];

    // The native toolbar goes with the window: one standard row of
    // commands in the title bar, with system symbols, the way the
    // macOS guidelines ask for.
    toolbar_ = [MdToolbarController controllerWithHost:self];
    [window_ setToolbar:[toolbar_ toolbar]];
    [container_ addArrangedSubview:splitView_];
    // The strip is the last row of the stack, so it docks at the
    // bottom of the window (find spec: one strip at the bottom).
    [container_ addArrangedSubview:findBarView];

    // The stack arranges its rows top to bottom and does not stretch
    // them across the window: an arranged view without a width
    // constraint keeps the width it was created with, so a grown window
    // left the document column at the old frame with a strip beside it.
    // Both rows are pinned to the window's edges.
    for (NSView* row in @[ splitView_, findBarView ]) {
        [row.leadingAnchor
            constraintEqualToAnchor:container_.leadingAnchor].active = YES;
        [row.trailingAnchor
            constraintEqualToAnchor:container_.trailingAnchor].active = YES;
    }

    // The zoom overlay floats above the rows: it is a plain subview of
    // the stack, not one of its arranged rows, so it does not take part
    // in the layout of the page. It sits centred at the top, clear of
    // the text a reader is zooming towards.
    zoomHud_ = [[MdZoomHud alloc] initWithFrame:NSZeroRect];
    [zoomHud_ setTranslatesAutoresizingMaskIntoConstraints:NO];
    [container_ addSubview:zoomHud_];
    [NSLayoutConstraint activateConstraints:@[
        [[zoomHud_ centerXAnchor]
            constraintEqualToAnchor:[container_ centerXAnchor]],
        [[zoomHud_ topAnchor]
            constraintEqualToAnchor:[container_ topAnchor]
                           constant:18.0],
    ]];

    [window_ setContentView:container_];
    // Before the first frame: resolve the stored mode (or the
    // MARKDOWNIT_THEME override) so the window never flashes the wrong
    // appearance on launch.
    [self applyThemeMode];
    [window_ makeKeyAndOrderFront:nil];
    // A preferred window still starts with the tab bar hidden when it
    // is the only window in its group. The explicit toggle makes the
    // bar visible for the first document too, unless the user hid it on
    // a previous run. The View menu carries the same toggle, so a one
    // document window can hide the bar without losing the document.
    NSWindowTabGroup* tabGroup = [window_ tabGroup];
    const BOOL tabBarHidden =
        [[NSUserDefaults standardUserDefaults]
            boolForKey:@"MarkDownItTabBarHidden"];
    if (!tabBarHidden && tabGroup && ![tabGroup isTabBarVisible]) {
        [window_ toggleTabBar:nil];
    }
    // The window is up, so the toolbar is built; the commands start
    // in the state the document is in.
    [self toolbarSync];
    // The document view takes the keyboard from the start, so typing
    // reaches the edit controller without a click first.
    [window_ makeFirstResponder:view_];
    platform::TraceMac("the window is on screen");

    // The delegate takes the files that are dropped on the window.
    [window_ registerForDraggedTypes:@[NSPasteboardTypeFileURL]];

    // Without a file the welcome screen takes the place of the
    // document. A file handed over by the Finder arrives before this
    // window exists, so it is already open here: the screen would bury
    // the document behind a list of recent ones.
    if (app_->filePath().empty()) {
        [self showWelcomeScreen];
        platform::TraceMac("the welcome screen is up");
    } else {
        [self hideWelcomeScreen];
        [self refreshWindowTitle:app_->filePath()];
        [self applyOutlineHeads];
        [view_ setNeedsDisplay:YES];
    }
    platform::TraceMac("launch: file=%s welcome=%d zoom=%.0f",
                  app_->filePath().c_str(), app_->WelcomeMode() ? 1 : 0,
                  static_cast<double>(content_->zoom() * 100.0f));

    // F5 in the document asks the window to reload the file, because
    // the window asks the user before the changes are thrown away.
    //
    // The window and the app both live for the whole run of the
    // program, and the handler is cleared when the app goes away.
    MdAppDelegate* delegate = self;
    app_->SetReloadHandler([delegate] {
        [delegate OnReload];
    });
    app_->SetOpenFileHandler([delegate](const std::string& path) {
        [delegate OpenPath:path];
    });
    // The button on the welcome screen opens the panel, which the
    // window owns.
    app_->SetOpenPanelHandler([delegate] {
        [delegate OnOpen];
    });
    // The other action on the home screen starts a document; the window
    // owns the unsaved-changes question and the title.
    app_->SetNewDocumentHandler([delegate] {
        [delegate OnNewDocument];
    });

    // The menu bar. The items find their command through the responder
    // chain, which ends at this delegate.
    NSMenu* menu = platform::BuildMainMenu();
    [NSApp setMainMenu:menu];
    [self adoptCommandItems:menu];
    [NSApp activateIgnoringOtherApps:YES];

    // A file on the command line opens straight away.
    NSArray* arguments = [[NSProcessInfo processInfo] arguments];
    for (NSUInteger i = 1; i < arguments.count; ++i) {
        NSString* argument = arguments[i];
        if ([argument hasPrefix:@"-"]) continue;
        launchedDocumentPath_ = [argument UTF8String];
        [self OpenPath:launchedDocumentPath_];
        break;
    }

    // The close smoke: close the window the way a person does, so the
    // last-window terminate path is exercised in CI. A signal would
    // never run windowWillClose or applicationWillTerminate.
    const char* closeSmoke = getenv("MARKDOWNIT_CLOSE_SMOKE");
    if (closeSmoke && *closeSmoke) {
        dispatch_after(
            dispatch_time(DISPATCH_TIME_NOW, (int64_t)(2.0 * NSEC_PER_SEC)),
            dispatch_get_main_queue(), ^{
                [window_ performClose:nil];
            });
        return;
    }

    // The QA walk: with MARKDOWNIT_QA_STATES set, the app steps
    // through the named states and announces each one in the launch
    // trace. A watcher outside the app photographs the window on every
    // announcement, so a CI run carries pictures of the real states
    // without driving the UI: no accessibility permission, nothing to
    // click. Without the variable, none of this runs.
    const char* qaStates = getenv("MARKDOWNIT_QA_STATES");
    if (qaStates && *qaStates) {
        [self runQAStates:[NSString stringWithUTF8String:qaStates]];
    }
}

// The QA walk, one state per step. Each state is applied, announced
// in the launch trace, and left on the screen for a beat so the
// watcher can capture it; the app then moves on by itself and quits at
// the end, so a run needs no input at all.
- (void)runQAStates:(NSString*)list {
    NSArray<NSString*>* states = [list componentsSeparatedByString:@","];
    // A beat before the first state, with the window brought forward:
    // without it the first picture raced the window onto the screen and
    // showed the desktop behind it.
    [window_ makeKeyAndOrderFront:nil];
    dispatch_after(
        dispatch_time(DISPATCH_TIME_NOW, (int64_t)(2.0 * NSEC_PER_SEC)),
        dispatch_get_main_queue(), ^{
            [self qaStep:states at:0];
        });
}

- (void)qaStep:(NSArray<NSString*>*)states at:(NSUInteger)index {
    if (index >= states.count) {
        [self qaRestoreLineNumbers];
        platform::TraceMac("qa states done");
        // The shared state edits the document on purpose; its edits
        // belong to the capture alone. The walk has no hands for the
        // discard prompt, so the document is left marked clean before
        // the app terminates, the way the keys states exit.
        app_->MarkClean();
        [window_ setDocumentEdited:NO];
        // One more beat for the last capture, then the walk is over.
        dispatch_after(
            dispatch_time(DISPATCH_TIME_NOW, (int64_t)(4 * NSEC_PER_SEC)),
            dispatch_get_main_queue(), ^{
                [NSApp terminate:nil];
            });
        return;
    }
    // The lines-on state keeps the stored setting on for its own frame.
    // Every other state keeps the default off, so the walk puts the
    // stored value back before it applies the next one.
    if (![states[index] isEqualToString:@"lines-on"]) {
        [self qaRestoreLineNumbers];
    }
    [self applyQAState:states[index]];
    // A blinking caret is a coin toss in a still picture; park it so
    // every capture is in the same phase on both platforms.
    [view_ qaParkCaret];
    // The document pane in screen pixels with a top-left origin, the
    // same reporting the Windows walk does: the capture is cropped to
    // this rectangle so the platforms are compared over the part they
    // share. The backing scale keeps the numbers in capture pixels on
    // a retina display too.
    NSRect paneOnScreen;
    CGFloat scale;
    if ([states[index] hasPrefix:@"settings-"] && settingsWindow_) {
        NSWindow* settings = [settingsWindow_ window];
        NSView* client = [settings contentView];
        NSRect clientInWindow = [client convertRect:[client bounds] toView:nil];
        paneOnScreen = [settings convertRectToScreen:clientInWindow];
        scale = [settings backingScaleFactor];
    } else {
        NSRect paneInWindow = [scrollView_ convertRect:[scrollView_ bounds]
                                                toView:nil];
        paneOnScreen = [window_ convertRectToScreen:paneInWindow];
        scale = window_.backingScaleFactor;
    }
    const CGFloat screenHeight =
        NSHeight([[[NSScreen screens] firstObject] frame]);
    NSString* line = [NSString stringWithFormat:
        @"qa state ready: %@ rect=%d,%d,%d,%d",
        states[index],
        (int)lround(NSMinX(paneOnScreen) * scale),
        (int)lround((screenHeight - NSMaxY(paneOnScreen)) * scale),
        (int)lround(NSWidth(paneOnScreen) * scale),
        (int)lround(NSHeight(paneOnScreen) * scale)];
    platform::TraceMac([line UTF8String]);
    dispatch_after(
        dispatch_time(DISPATCH_TIME_NOW, (int64_t)(5 * NSEC_PER_SEC)),
        dispatch_get_main_queue(), ^{
            [self qaStep:states at:index + 1];
        });
}

// The lines-on state leaves the stored setting on for its own frame. The
// walk puts the default back before any other state is applied, so no
// other capture inherits it. The value goes through the store, the read
// and the renderer the way the state that turned it on did.
- (void)qaRestoreLineNumbers {
    if (!qaLineNumbersOn_) return;
    qaLineNumbersOn_ = NO;
    settings_.settings().documentLineNumbers = false;
    settings_.Save();
    settings_.Load();
    if (content_) {
        content_->SetDocumentLineNumbers(
            settings_.settings().documentLineNumbers);
    }
    [view_ setNeedsDisplay:YES];
}

- (void)applyQAState:(NSString*)state {
    // A settings capture owns the screen until the next named state.
    // Hide it before returning to document-frame captures.
    if (![state hasPrefix:@"settings-"] && settingsWindow_) {
        [[settingsWindow_ window] orderOut:nil];
    }
    // Every frame the comparison tool reads after the wheel state has to
    // share one leading on both platforms. The wheel state posts its
    // command-wheel events and the queue may deliver one, some or none
    // of them before the next state runs, so those frames are pinned to
    // the document's default zoom instead of inheriting whatever the
    // wheel left behind.
    static NSString* const kComparedFrames[] = {
        @"find", @"edit", @"outline", @"source", @"lower", @"end", @"tail",
        @"lines-on",
        @"shared", @"csv-pinned", @"csv-find", @"json-tree", @"json-find",
        @"csv-edit", @"json-edit", @"json-return",
        @"dark", @"settings-general", @"settings-appearance",
        @"settings-documents", @"settings-privacy", @"settings-about",
        @"settings-dark",
        @"diagram-sequence", @"diagram-gantt", @"diagram-pie",
        @"diagram-state", @"diagram-pie-uneven", @"diagram-pie-many"};
    for (NSString* pinned : kComparedFrames) {
        if ([state isEqualToString:pinned]) {
            [self setZoom:zoom::kDefaultZoom quietly:YES];
            break;
        }
    }
    if ([state isEqualToString:@"doc"]) {
        // The document opened at launch; the state is the picture of
        // it as it lands. The bar reports itself here, so the walk can
        // assert that reading a document carries no strip.
        [self toolbarSync];
        platform::TraceMac("qa format bar view: shown=%d",
                           (formatBar_ && ![formatBar_ isHidden]) ? 1 : 0);
    } else if ([state isEqualToString:@"find"]) {
        app_->ShowFind(FindBarMode::Find);
        // A live query, so the picture carries the match highlighting
        // and the count, not just an empty bar.
        app_->findBar().model().SetSearchText(L"list");
        app_->RefreshFindResults(false);
        // The mac find bar rides over the pane and the document lands
        // lower under it, while the Windows bar sits in the ribbon and
        // the page stands still. Scroll back to the top so both
        // captures show the same part of the page with the live query.
        content_->SetScrollOffset(0.0f);
        NSClipView* clip = [scrollView_ contentView];
        [clip scrollToPoint:NSMakePoint(0.0f, 0.0f)];
        [scrollView_ reflectScrolledClipView:clip];
    } else if ([state isEqualToString:@"edit"]) {
        app_->SetEditing(true);
        // The mac window has no ribbon tabs, so there is no page to
        // switch here; both walks show the state their app opens on.
        [window_ makeFirstResponder:view_];
        // Land at the top of the document, the way the Windows walk
        // arrives: its caret rule leaves the view there, so the two
        // pictures show the same part of the page. Both the core's
        // offset and the scroller take the position; setting only the
        // scroller left the drawing where the caret reveal had put it.
        content_->SetScrollOffset(0.0f);
        NSClipView* clip = [scrollView_ contentView];
        [clip scrollToPoint:NSMakePoint(0.0, 0.0)];
        [scrollView_ reflectScrolledClipView:clip];
        [self toolbarSync];
        // The format bar takes its height from the page, and this walk
        // compares the page: give the window that height back, so the
        // page keeps the size the other platform's page has. Without it
        // a state anchored at the foot of the document clamps its
        // scroll to a different place and frames other content.
        if (formatBarShown_) {
            NSSize contentSize = [[window_ contentView] bounds].size;
            contentSize.height += [MdFormatBar barHeight];
            [window_ setContentSize:contentSize];
            [self layoutDocumentForWindow];
        }
        [self outlineActiveRefresh:NO];
        [view_ setNeedsDisplay:YES];
    } else if ([state isEqualToString:@"format-bar"]) {
        // The strip belongs to the editable page: it carries the same
        // controls the menu does, and its state comes from the caret.
        app_->SetEditing(true);
        [window_ makeFirstResponder:view_];
        app_->SetCaret(0);
        [self toolbarSync];
        [window_ layoutIfNeeded];
        const FormatState fs = app_->controller().GetFormatState();
        // Every control sends its selector through the responder chain,
        // the path a menu item with no target takes. If any of them
        // answers nobody, the bar carries a dead button, so the walk
        // resolves them all here rather than after a click.
        NSArray<NSString*>* barActions = @[
            @"toggleBold:", @"toggleItalic:", @"toggleStrike:", @"toggleCode:",
            @"toggleLink:", @"insertTable:", @"clearFormat:",
            @"toggleBullets:", @"toggleNumbering:", @"toggleQuote:",
            @"setBodyText:", @"setHeading1:", @"setHeading2:", @"setHeading3:",
            @"setHeading4:", @"setHeading5:", @"setHeading6:"
        ];
        BOOL chain = YES;
        for (NSString* name in barActions) {
            if (![NSApp targetForAction:NSSelectorFromString(name)]) chain = NO;
        }
        platform::TraceMac(
            "qa format bar edit: shown=%d height=%.0f chain=%d style=%d bold=%d "
            "italic=%d strike=%d code=%d bullets=%d numbering=%d quote=%d",
            (formatBar_ && ![formatBar_ isHidden]) ? 1 : 0,
            formatBar_ ? (double)NSHeight([formatBar_ frame]) : 0.0,
            chain ? 1 : 0,
            fs.headingLevel, fs.bold ? 1 : 0, fs.italic ? 1 : 0,
            fs.strike ? 1 : 0, fs.code ? 1 : 0, fs.inBullets ? 1 : 0,
            fs.inNumbering ? 1 : 0, fs.inQuote ? 1 : 0);
        [view_ setNeedsDisplay:YES];
    } else if ([state isEqualToString:@"outline"]) {
        [self applyOutlineVisible:YES];
        [self outlineActiveRefresh:NO];
    } else if ([state hasPrefix:@"settings-"]) {
        [self OnOpenSettings];
        settingsui::Category category = settingsui::Category::General;
        if ([state isEqualToString:@"settings-appearance"] ||
            [state isEqualToString:@"settings-dark"]) {
            category = settingsui::Category::Appearance;
        } else if ([state isEqualToString:@"settings-documents"]) {
            category = settingsui::Category::Documents;
        } else if ([state isEqualToString:@"settings-privacy"]) {
            category = settingsui::Category::Privacy;
        } else if ([state isEqualToString:@"settings-about"]) {
            category = settingsui::Category::About;
        }
        [settingsWindow_ selectCategory:category];
        NSAppearance* appearance =
            [state isEqualToString:@"settings-dark"]
            ? [NSAppearance appearanceNamed:NSAppearanceNameDarkAqua]
            : nil;
        [[settingsWindow_ window] setAppearance:appearance];
        [[settingsWindow_ window] display];
    } else if ([state isEqualToString:@"click-scroll"]) {
        // The reader's sequence: wheel the page down, then click where
        // the text is. The caret belongs where the click landed.
        if (app_->WelcomeMode()) [self hideWelcomeScreen];
        [window_ makeKeyAndOrderFront:nil];
        [window_ makeFirstResponder:view_];
        app_->SetEditing(true);
        app_->SetCaret(0);

        NSScrollView* scroll = [view_ enclosingScrollView];
        NSClipView* clip = [scroll contentView];
        [clip scrollToPoint:NSMakePoint(0.0, 420.0)];
        [scroll reflectScrolledClipView:clip];
        const float scrollBefore = content_->scrollOffset();

        // The click a reader makes: the middle of the visible page, not
        // a point in the document that the wheel scrolled past.
        const CGFloat clipHeight = [clip bounds].size.height;
        const NSPoint inView =
            NSMakePoint(static_cast<CGFloat>(view_.bounds.size.width * 0.5f),
                        static_cast<CGFloat>(scrollBefore + clipHeight * 0.5f));
        const NSPoint inWindow = [view_ convertPoint:inView toView:nil];
        NSEvent* click = [NSEvent mouseEventWithType:NSEventTypeLeftMouseDown
                                            location:inWindow
                                       modifierFlags:0
                                           timestamp:0
                                        windowNumber:[window_ windowNumber]
                                             context:nil
                                         eventNumber:0
                                          clickCount:1
                                            pressure:1.0];
        [view_ mouseDown:click];
        const uint32_t caret = app_->selection().active.offset;
        const uint32_t direct = content_->HitTestPoint(
            static_cast<float>(inView.x), static_cast<float>(inView.y));
        const uint32_t scrolled = content_->HitTestPoint(
            static_cast<float>(inView.x),
            static_cast<float>(inView.y + scrollBefore));
        platform::TraceMac(
            "qa click-scroll: scroll=%.0f flipped=%d clickViewY=%.0f "
            "windowY=%.0f caret=%u direct=%u scrolled=%u scrollAfter=%.0f",
            static_cast<double>(scrollBefore),
            [view_ isFlipped] ? 1 : 0,
            static_cast<double>(inView.y),
            static_cast<double>([[window_ contentView] convertPoint:inWindow
                                                           fromView:nil].y),
            caret, direct, scrolled, static_cast<double>(content_->scrollOffset()));
        app_->SetEditing(false);
    } else if ([state isEqualToString:@"keys-source"]) {
        // The three everyday actions, in the raw view. This runs last
        // in the walk, because it types a character into the buffer.
        if (app_->WelcomeMode()) [self hideWelcomeScreen];
        // The document has to hold the keyboard, as it does when the
        // reader works in it: the settings state leaves another window
        // in front, and a caret is only drawn in the key window.
        if (settingsWindow_) {
            [settingsWindow_ close];
            settingsWindow_ = nil;
        }
        [window_ makeKeyAndOrderFront:nil];
        [window_ makeFirstResponder:view_];
        NSString* dir = [[window_ representedFilename]
            stringByDeletingLastPathComponent];
        if ([dir length] > 0) {
            [self OpenPath:std::string(
                [[dir stringByAppendingPathComponent:@"layout-showcase.md"]
                    UTF8String])];
        }
        if (!sourceView_) [self OnToggleSourceView];
        [self qaKeysRun:"source"];
    } else if ([state isEqualToString:@"keys-doc"]) {
        // The same three actions in the rendered view, for comparison.
        // The document is opened again, so the two runs start alike.
        [window_ makeKeyAndOrderFront:nil];
        [window_ makeFirstResponder:view_];
        NSString* dir = [[window_ representedFilename]
            stringByDeletingLastPathComponent];
        if ([dir length] > 0) {
            [self OpenPath:std::string(
                [[dir stringByAppendingPathComponent:@"layout-showcase.md"]
                    UTF8String])];
        }
        if (sourceView_) [self OnToggleSourceView];
        [self qaKeysRun:"doc"];
    } else if ([state isEqualToString:@"nav"]) {
        // The navigation matrix, in edit mode, in both views (port
        // alignment, AC-02). The reader reports dead keys while
        // editing, and the earlier key runs could not see it: they
        // press Right, Down, Down and Up once each from a single
        // paragraph. This state presses every type once from the same
        // anchor and names the ones that answered nothing.
        [window_ makeKeyAndOrderFront:nil];
        [window_ makeFirstResponder:view_];
        NSString* dir = [[window_ representedFilename]
            stringByDeletingLastPathComponent];
        if ([dir length] > 0) {
            app_->MarkClean();
            [window_ setDocumentEdited:NO];
            [self OpenPath:std::string(
                [[dir stringByAppendingPathComponent:@"layout-showcase.md"]
                    UTF8String])];
        }
        if (sourceView_) [self OnToggleSourceView];
        // The reader's own way in: a search was open, so its field held
        // the keyboard, and then Edit is pressed. The mode comes on
        // through the command the toolbar switch and the menu carry.
        if (!app_->Editing()) {
            if (!app_->WelcomeMode()) {
                app_->ShowFind(FindBarMode::Find);
                [self syncFindBarLayout:YES];
                app_->findBar().FocusSearchField();
            }
            [self editMode:nil];
        }
        NSString* responder =
            NSStringFromClass([[window_ firstResponder] class]);
        platform::TraceMac("qa nav focus: responder=%s holds=%d",
                           responder ? [responder UTF8String] : "nil",
                           [window_ firstResponder] == view_ ? 1 : 0);
        app_->HideFind();
        [self syncFindBarLayout:NO];
        if ([window_ firstResponder] != view_) {
            // The matrix measures the moves, not the focus; a state
            // that ran earlier may still hold another responder.
            [window_ makeFirstResponder:view_];
        }
        [self qaNavMatrix:"doc"];
        if (!sourceView_) [self OnToggleSourceView];
        [self qaNavMatrix:"source"];
        if (sourceView_) [self OnToggleSourceView];
    } else if ([state isEqualToString:@"shared"]) {
        // The shared walk, one capture state per new visible feature
        // (plan, capture parity): the same command sequence the
        // Windows walk drives, through the command paths the menu and
        // the toolbar carry, so the capture compares the shared
        // controller and the two command walks end to end. A line
        // typed below the showcase's first table, the typed words
        // bolded, the "A table" heading moved one level up and a row
        // inserted under the table's own last row.
        [window_ makeKeyAndOrderFront:nil];
        [window_ makeFirstResponder:view_];
        NSString* dir = [[window_ representedFilename]
            stringByDeletingLastPathComponent];
        if ([dir length] > 0) {
            // The state opens the showcase itself, so it is robust
            // wherever the walk lists it, and it starts from the
            // document every capture expects.
            app_->MarkClean();
            [window_ setDocumentEdited:NO];
            [self OpenPath:std::string(
                [[dir stringByAppendingPathComponent:@"layout-showcase.md"]
                    UTF8String])];
        }
        if (sourceView_) [self OnToggleSourceView];
        if (!app_->Editing()) [self OnToggleEditMode];
        const std::string words("A line the shared walk typed");
        const std::string text(app_->buffer().Text());
        const size_t third = text.find("| Third");
        const size_t rowEnd = (third == std::string::npos)
            ? std::string::npos : text.find('\n', third);
        const size_t headAt = text.find("### A table");
        if (third != std::string::npos &&
                rowEnd != std::string::npos &&
                headAt != std::string::npos) {
            const uint32_t typedAt =
                static_cast<uint32_t>(rowEnd + 1);
            // Type the line right below the table, through the view
            // the reader types in.
            app_->SetSelection(typedAt, typedAt);
            [view_ insertText:
                [NSString stringWithUTF8String:words.c_str()]];
            // Bold them through the menu's own command.
            app_->SetSelection(typedAt,
                               typedAt + static_cast<uint32_t>(
                                             words.size()));
            [self OnToggleBold];
            // The heading the table sits under, one level up. The
            // showcase spells it level 3, so level 2 applies on both
            // sides: the Windows ribbon is the side that toggles, and
            // it resolves only when the current level equals the
            // pressed one.
            app_->SetCaret(static_cast<uint32_t>(headAt + 3));
            [self OnHeading:2];
            // A row under the table's own last row. The offsets above
            // moved, so the row is found again in the fresh text.
            const size_t thirdAfter =
                app_->buffer().Text().find("| Third");
            if (thirdAfter != std::string::npos) {
                app_->SetCaret(static_cast<uint32_t>(thirdAfter + 2));
                [self OnAddTableRow:YES];
            }
            // Leave the pane without a selection band.
            app_->SetCaret(typedAt);
            [view_ caretMoved];
            platform::TraceMac(
                "qa shared: bytes=%zu caret=%u editing=%d",
                app_->buffer().Text().size(),
                app_->selection().active.offset,
                app_->Editing() ? 1 : 0);
        } else {
            platform::TraceMac("qa shared: showcase anchors missing");
        }
        [self qaScrollToHeading:3 drop:24.0f];
    } else if ([state isEqualToString:@"cmd-z"]) {
        // Command-Z through three routes, because they are not the same code:
        // NSApp's dispatch (what the run loop does with a real press), the
        // menu's own key equivalent match, and the window's dispatch. The walk
        // types a line before each, so a route that does nothing shows as a
        // buffer that kept its words.
        [window_ makeKeyAndOrderFront:nil];
        [window_ makeFirstResponder:view_];
        NSString* dir = [[window_ representedFilename]
            stringByDeletingLastPathComponent];
        if ([dir length] > 0) {
            app_->MarkClean();
            [window_ setDocumentEdited:NO];
            [self OpenPath:std::string(
                [[dir stringByAppendingPathComponent:@"layout-showcase.md"]
                    UTF8String])];
        }
        if (sourceView_) [self OnToggleSourceView];
        if (!app_->Editing()) [self OnToggleEditMode];
        const std::string text(app_->buffer().Text());
        const size_t at = text.find("One document with every");
        const uint32_t typedAt =
            static_cast<uint32_t>(at == std::string::npos ? 0 : at + 7);
        app_->SetSelection(typedAt, typedAt);

        NSString* z = @"z";
        NSEvent* cmdZ = [NSEvent keyEventWithType:NSEventTypeKeyDown
                                         location:NSZeroPoint
                                    modifierFlags:NSEventModifierFlagCommand
                                        timestamp:0
                                     windowNumber:[window_ windowNumber]
                                          context:nil
                                       characters:z
                      charactersIgnoringModifiers:z
                                        isARepeat:NO
                                          keyCode:6];

        const size_t before = app_->buffer().Text().size();
        [view_ insertText:@"aaa"];
        const size_t t1 = app_->buffer().Text().size();
        [NSApp sendEvent:cmdZ];
        const size_t a1 = app_->buffer().Text().size();

        app_->SetCaret(static_cast<uint32_t>(t1 - 3));
        [view_ insertText:@"bbb"];
        const size_t t2 = app_->buffer().Text().size();
        const BOOL menuTook = [[NSApp mainMenu] performKeyEquivalent:cmdZ];
        const size_t a2 = app_->buffer().Text().size();
        (void)menuTook;

        app_->SetCaret(static_cast<uint32_t>(t2 - 3));
        [view_ insertText:@"ccc"];
        const size_t t3 = app_->buffer().Text().size();
        [window_ sendEvent:cmdZ];
        const size_t a3 = app_->buffer().Text().size();

        // A fourth line, undone by the action itself: the command body and
        // the keyboard path are different halves of the same shortcut, and
        // one of them answering while the other stays quiet says which half.
        app_->SetCaret(static_cast<uint32_t>(t3 - 3));
        [view_ insertText:@"ddd"];
        const size_t t4 = app_->buffer().Text().size();
        [self undo:nil];
        const size_t a4 = app_->buffer().Text().size();

        NSMenuItem* undoItem = [[[[NSApp mainMenu] itemWithTitle:@"Edit"]
            submenu] itemWithTitle:@"Undo"];
        const bool hasTarget =
            [NSApp targetForAction:@selector(undo:) to:nil from:nil] != nil;
        NSResponder* target = [NSApp targetForAction:@selector(undo:)
                                                   to:nil
                                                 from:nil];
        platform::TraceMac(
            "qa cmd-z: before=%zu t1=%zu a1=%zu t2=%zu a2=%zu t3=%zu "
            "a3=%zu t4=%zu a4=%zu key=%s mask=%lu enabled=%d valid=%d "
            "canUndo=%d target=%d targetClass=%s active=%d keywin=%d "
            "editing=%d",
            before, t1, a1, t2, a2, t3, a3, t4, a4,
            undoItem ? [[undoItem keyEquivalent] UTF8String] : "(none)",
            undoItem ? (unsigned long)[undoItem keyEquivalentModifierMask]
                     : 0UL,
            undoItem ? ([undoItem isEnabled] ? 1 : 0) : -1,
            undoItem ? ([self validateMenuItem:undoItem] ? 1 : 0) : -1,
            app_->undo().CanUndo() ? 1 : 0, hasTarget ? 1 : 0,
            target ? [[[target class] description] UTF8String] : "(none)",
            [NSApp isActive] ? 1 : 0, [window_ isKeyWindow] ? 1 : 0,
            app_->Editing() ? 1 : 0);
        [view_ setNeedsDisplay:YES];
    } else if ([state isEqualToString:@"welcome-scrolled"]) {
        // The reader scrolls a page sideways, then asks for the recents
        // page. It has to fit the window and start at its own origin.
        //
        // The clip is put where a sideways scroll leaves it. The clip's
        // own scrolling does not clamp (its callers do), so this is the
        // state itself, not a guess about a font metric.
        // A standalone SVG keeps its intrinsic size, so a wide diagram
        // is a page wider than the window: the reader scrolls right.
        NSString* dir = [[window_ representedFilename]
            stringByDeletingLastPathComponent];
        if ([dir length] > 0) {
            [self OpenPath:std::string(
                [[dir stringByAppendingPathComponent:@"wide-diagram.svg"]
                    UTF8String])];
        }
        NSClipView* clip = [[view_ enclosingScrollView] contentView];
        [view_ syncFrameToContent];
        [view_ scrollToDocumentPoint:NSMakePoint(240.0, 0.0)];
        platform::TraceMac(
            "qa welcome-scrolled: before offset=%.0f frame=%.0f clip=%.0f",
            (double)[clip bounds].origin.x, (double)NSWidth([view_ frame]),
            (double)NSWidth([clip bounds]));
        [self showRecents:nil];
        platform::TraceMac(
            "qa welcome-scrolled: after offset=%.0f frame=%.0f clip=%.0f",
            (double)[clip bounds].origin.x, (double)NSWidth([view_ frame]),
            (double)NSWidth([clip bounds]));
        [view_ setNeedsDisplay:YES];
    } else if ([state isEqualToString:@"source"]) {
        // The raw markdown view: the renderer lays the buffer out as
        // one monospace block, its own drawing path, and its line-number
        // column is always on. The trace logs how many source lines it
        // numbers, the twin of the Windows state's line.
        if (!sourceView_) [self OnToggleSourceView];
        size_t lines = 1;
        for (const char c : app_->buffer().Text()) {
            if (c == '\n') ++lines;
        }
        platform::TraceMac("qa source: lines=%zu", lines);
    } else if ([state isEqualToString:@"lines-on"]) {
        // The rendered page with the shared line-number column on,
        // reached the way the reader reaches it: the stored value is
        // written, read back through the same load the app runs at
        // launch, and only then drawn. The state keeps the setting for
        // its own frame alone; qaStep puts the stored default back
        // before the next one. The walk logs how many source lines the
        // column numbered, so a column that stopped drawing fails on the
        // count, the way the source state's count does.
        if (sourceView_) [self OnToggleSourceView];
        [self qaScrollToTop];
        settings_.settings().documentLineNumbers = true;
        settings_.Save();
        settings_.Load();
        qaLineNumbersOn_ = YES;
        content_->SetDocumentLineNumbers(
            settings_.settings().documentLineNumbers);
        [view_ setNeedsDisplay:YES];
        platform::TraceMac("qa lines-on: lines=%u",
                           content_->LineNumbersDrawn());
    } else if ([state isEqualToString:@"lower"]) {
        // The lower half of the page: the tasks, the quote, the table
        // and the code block, which the states above cannot reach. The
        // source state leaves the raw view on, so the picture goes
        // back to the rendered page first; the jump anchors to a
        // heading's own offset a fixed drop below the top, so both
        // platforms frame the same content even though their bars and
        // metrics differ a little.
        if (sourceView_) [self OnToggleSourceView];
        [self qaScrollToHeading:2 drop:96.0f];
    } else if ([state isEqualToString:@"end"]) {
        // The foot of the page: the small headings, the break and the
        // diagram.
        if (sourceView_) [self OnToggleSourceView];
        [self qaScrollToHeading:5 drop:96.0f];
    } else if ([state isEqualToString:@"tail"]) {
        // The foot the guideline review added: the deep nesting, the
        // long unbroken tokens and the wide table, anchored close so
        // the frame holds them all.
        if (sourceView_) [self OnToggleSourceView];
        [self qaScrollToHeading:8 drop:24.0f];
    } else if ([state isEqualToString:@"tail2"]) {
        // The rest of the tail: the long code block, which is taller
        // than one frame.
        if (sourceView_) [self OnToggleSourceView];
        [self qaScrollToHeading:10 drop:24.0f];
    } else if ([state isEqualToString:@"narrow"]) {
        // The page at a narrow window: the padding slides down and the
        // column follows the pane.
        if (sourceView_) [self OnToggleSourceView];
        [window_ setContentSize:NSMakeSize(500.0, 720.0)];
        [window_ center];
        [self qaScrollToTop];
        [view_ setNeedsDisplay:YES];
    } else if ([state isEqualToString:@"wide"]) {
        // The page in the widest window the screen takes: the column
        // follows it with the theme padding as the only margin.
        if (sourceView_) [self OnToggleSourceView];
        [window_ setContentSize:NSMakeSize(1024.0, 720.0)];
        [window_ center];
        [self qaScrollToTop];
        [view_ setNeedsDisplay:YES];
    } else if ([state isEqualToString:@"svg"]) {
        // The reader's own sequence: a page with headings first, so the
        // pane is up, and then a picture, which has to stand it down.
        NSString* dir = [[window_ representedFilename]
            stringByDeletingLastPathComponent];
        if ([dir length] > 0) {
            [self OpenPath:std::string(
                [[dir stringByAppendingPathComponent:@"layout-showcase.md"]
                    UTF8String])];
            platform::TraceMac(
                "qa svg: markdown headings=%d visible=%d hidden=%d document=%.0f",
                outlineHasHeadings_ ? 1 : 0, outlineVisible_ ? 1 : 0,
                [backdrop_ isHidden] ? 1 : 0, (double)NSWidth([view_ frame]));
            [self OpenPath:std::string(
                [[dir stringByAppendingPathComponent:@"diagram.svg"]
                    UTF8String])];
            platform::TraceMac(
                "qa svg: picture headings=%d visible=%d hidden=%d document=%.0f "
                "height=%.0f",
                outlineHasHeadings_ ? 1 : 0, outlineVisible_ ? 1 : 0,
                [backdrop_ isHidden] ? 1 : 0, (double)NSWidth([view_ frame]),
                (double)content_->DocumentHeight());
        }
        [view_ setNeedsDisplay:YES];
    } else if ([state isEqualToString:@"svg-fresh"]) {
        // A second picture, opened as the very first document: the
        // reference for the swap state below.
        NSString* dir = [[window_ representedFilename]
            stringByDeletingLastPathComponent];
        if ([dir length] > 0) {
            [self OpenPath:std::string(
                [[dir stringByAppendingPathComponent:@"two-boxes.svg"]
                    UTF8String])];
            platform::TraceMac("qa svg: fresh file=%s height=%.0f",
                          [[[window_ representedFilename] lastPathComponent]
                              UTF8String],
                          (double)content_->DocumentHeight());
        }
        [view_ setNeedsDisplay:YES];
    } else if ([state isEqualToString:@"svg-drawio"]) {
        // A draw.io export: every label sits in a <switch> as an HTML
        // foreignObject plus a <text> fallback, and the file ends with a
        // switch whose empty branch says "Text is not SVG".
        NSString* dir = [[window_ representedFilename]
            stringByDeletingLastPathComponent];
        if ([dir length] > 0) {
            [self OpenPath:std::string(
                [[dir stringByAppendingPathComponent:@"ai-components.svg"]
                    UTF8String])];
            // The picture is 1820x1033 points and the window is smaller in
            // both directions, so the walk drops the level until the whole
            // drawing fits: the capture is then comparable with a browser's.
            const NSRect windowVisible =
                [[view_ enclosingScrollView] documentVisibleRect];
            const float fitX = (windowVisible.size.width - 32.0f) / 1820.0f;
            const float fitY = (windowVisible.size.height - 32.0f) / 1033.0f;
            const float fit = fitX < fitY ? fitX : fitY;
            [self setZoom:(fit > 0.1f ? fit : 0.1f) quietly:YES];
            [zoomHud_ hideNow];
            const NSRect clip = [[view_ enclosingScrollView] documentVisibleRect];
            platform::TraceMac("qa svg: drawio file=%s height=%.0f width=%.0f "
                          "zoom=%.3f visible=%.0f,%.0f,%.0f,%.0f",
                          [[[window_ representedFilename] lastPathComponent]
                              UTF8String],
                          (double)content_->DocumentHeight(),
                          (double)content_->ContentWidth(),
                          (double)zoom_,
                          (double)clip.origin.x, (double)clip.origin.y,
                          (double)clip.size.width, (double)clip.size.height);
        }
    } else if ([state isEqualToString:@"svg-drawio-100"]) {
        // The same drawing at 100%, which is the only level at which the
        // labels can be compared with a browser's glyph for glyph.
        NSString* dir = [[window_ representedFilename]
            stringByDeletingLastPathComponent];
        if ([dir length] > 0) {
            [self OpenPath:std::string(
                [[dir stringByAppendingPathComponent:@"ai-components.svg"]
                    UTF8String])];
            NSScrollView* scroll = [view_ enclosingScrollView];
            NSClipView* clip = [scroll contentView];
            [clip scrollToPoint:NSMakePoint(150.0, 470.0)];
            [scroll reflectScrolledClipView:clip];
            platform::TraceMac("qa svg: drawio100 height=%.0f width=%.0f zoom=%.3f "
                          "visible=%.0f,%.0f,%.0f,%.0f",
                          (double)content_->DocumentHeight(),
                          (double)content_->ContentWidth(),
                          (double)zoom_,
                          (double)clip.documentVisibleRect.origin.x,
                          (double)clip.documentVisibleRect.origin.y,
                          (double)clip.documentVisibleRect.size.width,
                          (double)clip.documentVisibleRect.size.height);
        }
    } else if ([state isEqualToString:@"svg-swap"]) {
        // One picture, then another. Only the second may show.
        NSString* dir = [[window_ representedFilename]
            stringByDeletingLastPathComponent];
        if ([dir length] > 0) {
            [self OpenPath:std::string(
                [[dir stringByAppendingPathComponent:@"diagram.svg"]
                    UTF8String])];
            [self OpenPath:std::string(
                [[dir stringByAppendingPathComponent:@"two-boxes.svg"]
                    UTF8String])];
            platform::TraceMac("qa svg: swap file=%s height=%.0f",
                          [[[window_ representedFilename] lastPathComponent]
                              UTF8String],
                          (double)content_->DocumentHeight());
        }
        [view_ setNeedsDisplay:YES];
    } else if ([state isEqualToString:@"no-headings"]) {
        // A page with no headings: the pane has nothing to list, so it
        // stands down and the diagram takes the width.
        // The pane is asked for first, so the hide that follows can
        // only come from the document and not from the walk's order.
        [self applyOutlineVisible:YES];
        platform::TraceMac(
            "qa no-headings: before headings=%d visible=%d document=%.0f",
            outlineHasHeadings_ ? 1 : 0, outlineVisible_ ? 1 : 0,
            (double)NSWidth([view_ frame]));

        NSString* dir = [[window_ representedFilename]
            stringByDeletingLastPathComponent];
        if ([dir length] > 0) {
            NSString* path =
                [dir stringByAppendingPathComponent:@"no-headings.md"];
            [self OpenPath:std::string([path UTF8String])];
        }
        NSClipView* clip = [scrollView_ contentView];
        platform::TraceMac(
            "qa no-headings: after headings=%d visible=%d document=%.0f clip=%.0f",
            outlineHasHeadings_ ? 1 : 0, outlineVisible_ ? 1 : 0,
            (double)NSWidth([view_ frame]),
            clip ? (double)NSWidth([clip bounds]) : 0.0);
        [view_ setNeedsDisplay:YES];
    } else if ([state isEqualToString:@"mark"]) {
        // A selection sweeps up the blank beside the words. The mark must
        // land on the words: the stored anchor, and the wash the renderer
        // paints, both stop at the drawn characters.
        NSString* dir = [[window_ representedFilename]
            stringByDeletingLastPathComponent];
        if ([dir length] > 0) {
            [self OpenPath:std::string(
                [[dir stringByAppendingPathComponent:@"mark-space.md"]
                    UTF8String])];
        }
        // The clip reads the renderer's layout, and the open only marked
        // the view dirty, so paint once before any range is clipped.
        [view_ display];
        app_->SetEditing(true);
        app_->markers().Clear();
        // "text with spaces " with its trailing space, at bytes 0 to 17,
        // then " leading" with its leading one, at bytes 23 to 31.
        app_->SetSelection(0, 17);
        app_->ToggleMarkSelection();
        app_->SetSelection(23, 31);
        app_->ToggleMarkSelection();
        // A code span: its chip is wider than the glyphs and painted over
        // the global wash layer, so the mark must be painted again above
        // the chip, or it is invisible and the chip looks like the mark.
        app_->SetSelection(48, 56);
        app_->ToggleMarkSelection();
        // Drop the selection, so the capture shows the marks and not the
        // blue selection band over them.
        app_->SetSelection(0, 0);
        const std::vector<TextMarker>& marks = app_->markers().Markers();
        for (const TextMarker& mark : marks) {
            platform::TraceMac("qa mark: exact=\"%s\" start=%u end=%u",
                          mark.exact.c_str(), mark.start, mark.end);
        }
        platform::TraceMac("qa mark: markers=%zu", marks.size());
        [view_ setNeedsDisplay:YES];
    } else if ([state isEqualToString:@"zoom-hud"]) {
        // The overlay a reader sees while zooming: it names the level,
        // and it is up when the picture is taken. The level is put back
        // to 100% first, so the assertion reads 110% whatever the state
        // before it left behind.
        [self setZoom:zoom::kDefaultZoom quietly:YES];
        [zoomHud_ hideNow];
        [self setZoom:zoom::Step(zoom_, true)];
        const NSRect inWindow = [zoomHud_ convertRect:[zoomHud_ bounds]
                                               toView:nil];
        platform::TraceMac("qa zoom-hud: percent=%.0f showing=%d "
                      "hidden=%d alpha=%.2f frame=%.0f,%.0f,%.0f,%.0f",
                      (double)(zoom_ * 100.0f),
                      [zoomHud_ isShowing] ? 1 : 0,
                      [zoomHud_ isHidden] ? 1 : 0,
                      (double)[zoomHud_ alphaValue],
                      (double)inWindow.origin.x, (double)inWindow.origin.y,
                      (double)inWindow.size.width,
                      (double)inWindow.size.height);
    } else if ([state isEqualToString:@"zoom-hud-dark"]) {
        // The same overlay in a dark window: the material follows the
        // appearance, so the pill goes dark and the digits light.
        [self setZoom:zoom::kDefaultZoom quietly:YES];
        [zoomHud_ hideNow];
        [self setZoom:zoom::Step(zoom_, true)];
        const NSRect inWindow = [zoomHud_ convertRect:[zoomHud_ bounds]
                                               toView:nil];
        platform::TraceMac("qa zoom-hud: dark percent=%.0f showing=%d "
                      "hidden=%d alpha=%.2f frame=%.0f,%.0f,%.0f,%.0f",
                      (double)(zoom_ * 100.0f),
                      [zoomHud_ isShowing] ? 1 : 0,
                      [zoomHud_ isHidden] ? 1 : 0,
                      (double)[zoomHud_ alphaValue],
                      (double)inWindow.origin.x, (double)inWindow.origin.y,
                      (double)inWindow.size.width,
                      (double)inWindow.size.height);
    } else if ([state isEqualToString:@"zoom-hud-clear"]) {
        // Back to the level the walk started at, then take the overlay
        // down: the rest of the walk reads the page at its normal size.
        [self setZoom:zoom::kDefaultZoom];
        [zoomHud_ hideNow];
        platform::TraceMac("qa zoom-hud: cleared showing=%d",
                      [zoomHud_ isShowing] ? 1 : 0);
    } else if ([state isEqualToString:@"zoom-reopen"]) {
        // A document opens at 100%, whatever the page in front of it was
        // being read at, and the reset does not flash the overlay.
        [self setZoom:zoom::Step(zoom::Step(zoom::kDefaultZoom, true), true)];
        const int before = zoom::Percent(zoom_);
        [zoomHud_ hideNow];
        NSString* dir = [[window_ representedFilename]
            stringByDeletingLastPathComponent];
        if ([dir length] > 0) {
            [self OpenPath:std::string(
                [[dir stringByAppendingPathComponent:@"layout-showcase.md"]
                    UTF8String])];
        }
        platform::TraceMac("qa zoom-reopen: before=%d after=%d showing=%d",
                      before, zoom::Percent(zoom_),
                      [zoomHud_ isShowing] ? 1 : 0);
    } else if ([state isEqualToString:@"csv-pinned"]) {
        // Excel's frozen first row: a data file scrolled past its header,
        // so the picture shows the header standing at the pane's top edge
        // with the body going under it. The state opens its own file, so
        // it is robust wherever the walk lists it; the shared state
        // before it leaves the document edited, and a walk has no hands
        // for the discard prompt, so the edit is dropped first.
        app_->MarkClean();
        [window_ setDocumentEdited:NO];
        NSString* dir = [[window_ representedFilename]
            stringByDeletingLastPathComponent];
        if ([dir length] > 0) {
            [self OpenPath:std::string(
                [[dir stringByAppendingPathComponent:@"table-long.csv"]
                    UTF8String])];
        }
        [view_ syncFrameToContent];
        [view_ scrollToDocumentPoint:NSMakePoint(0.0, 260.0)];
        // A programmatic scroll lands on a later run loop pass, and the frame
        // that proves the pin is the one drawn after it. Spin the loop until
        // the scroll has landed, then draw and report: the walk photographs
        // this state a moment later, so the picture has to hold the band
        // already.
        [[NSRunLoop currentRunLoop]
            runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.4]];
        [view_ setNeedsDisplay:YES];
        [window_ display];
        platform::TraceMac(
            "qa csv-pinned: scroll=%.0f editing=%d band=%.0f nodes=%zu %s %s",
            (double)[[[view_ enclosingScrollView] contentView]
                        bounds].origin.y,
            app_->Editing() ? 1 : 0,
            (double)[view_ qaPinnedHeaderHeight],
            app_->GetDocument().nodes.size(),
            [[view_ qaPinnedProbe] UTF8String],
            [[view_ qaBlockList] UTF8String]);
    } else if ([state isEqualToString:@"json-tree"] ||
               [state isEqualToString:@"json-find"]) {
        // A .json tree with one node folded, the twin of the Windows
        // states: json-tree photographs the tree and its disclosure
        // marks, json-find the search that must not count the folded
        // subtree. Both open their own file.
        app_->MarkClean();
        [window_ setDocumentEdited:NO];
        NSString* jsonDir = [[window_ representedFilename]
            stringByDeletingLastPathComponent];
        if ([jsonDir length] > 0) {
            [self OpenPath:std::string(
                [[jsonDir stringByAppendingPathComponent:@"json-tree.json"]
                    UTF8String])];
        }
        [view_ syncFrameToContent];
        // Set, not flip: json-find follows json-tree in the same walk.
        app_->SetJsonNodeCollapsed("/hosts", true);
        if ([state isEqualToString:@"json-find"]) {
            app_->ShowFind(FindBarMode::Find);
            app_->findBar().model().SetSearchText(L"Viborg");
            app_->RefreshFindResults(false);
        }
        content_->SetScrollOffset(0.0f);
        NSClipView* jsonClip = [scrollView_ contentView];
        [jsonClip scrollToPoint:NSMakePoint(0.0f, 0.0f)];
        [scrollView_ reflectScrolledClipView:jsonClip];
        [view_ setNeedsDisplay:YES];
        platform::TraceMac("qa %s: matches=%zu rows=%zu visible=%d",
                           [state UTF8String],
                           app_->findBar().model().state().MatchCount(),
                           app_->GetDocument().nodes.size(),
                           app_->findBar().IsVisible() ? 1 : 0);
    } else if ([state isEqualToString:@"csv-find"]) {
        // Find inside a table document, the twin of the Windows state: a
        // word that is plainly in a cell, with the bar open and the match
        // count in the trace. The state opens its own file, so it does not
        // depend on what the walk left behind.
        app_->MarkClean();
        [window_ setDocumentEdited:NO];
        NSString* dir = [[window_ representedFilename]
            stringByDeletingLastPathComponent];
        if ([dir length] > 0) {
            [self OpenPath:std::string(
                [[dir stringByAppendingPathComponent:@"table-long.csv"]
                    UTF8String])];
        }
        [view_ syncFrameToContent];
        app_->ShowFind(FindBarMode::Find);
        app_->findBar().model().SetSearchText(L"Copenhagen");
        app_->RefreshFindResults(false);
        // The match is near the top of the page; land the frame there so
        // both captures photograph the same rows.
        content_->SetScrollOffset(0.0f);
        NSClipView* clip = [scrollView_ contentView];
        [clip scrollToPoint:NSMakePoint(0.0f, 0.0f)];
        [scrollView_ reflectScrolledClipView:clip];
        [view_ setNeedsDisplay:YES];
        // The row numbers the CSV table carries: the count and the first
        // and last source line, the twin of the Windows state's trace.
        size_t rows = 0;
        uint32_t firstLine = 0;
        uint32_t lastLine = 0;
        for (const Node& node : app_->GetDocument().nodes) {
            if (node.block != BlockKind::Table) continue;
            rows = node.rows.size();
            if (!node.rows.empty()) {
                firstLine = node.rows.front().sourceLine;
                lastLine = node.rows.back().sourceLine;
            }
            break;
        }
        platform::TraceMac("qa csv-find: matches=%zu visible=%d rows=%zu "
                           "first=%u last=%u",
                           app_->findBar().model().state().MatchCount(),
                           app_->findBar().IsVisible() ? 1 : 0, rows,
                           firstLine, lastLine);
    } else if ([state isEqualToString:@"csv-edit"] ||
               [state isEqualToString:@"json-edit"]) {
        // The pixels of an edit in progress (plan 2026-11-29, section 7.2),
        // the twin of the Windows states. Each opens its own file and sets
        // its own mode, and the trace carries a count on either side of the
        // edit, so a state whose edit stopped happening fails the smoke on
        // the numbers instead of passing as a quiet frame.
        app_->MarkClean();
        [window_ setDocumentEdited:NO];
        // The find state before this one in the walk leaves its bar over the
        // page on a query that names nothing here.
        app_->HideFind();
        [self syncFindBarLayout:NO];
        NSString* dir = [[window_ representedFilename]
            stringByDeletingLastPathComponent];
        NSString* file = [state isEqualToString:@"json-edit"]
                             ? @"json-tree.json"
                             : @"table-long.csv";
        if ([dir length] > 0) {
            [self OpenPath:std::string(
                [[dir stringByAppendingPathComponent:file] UTF8String])];
        }
        [window_ makeKeyAndOrderFront:nil];
        [window_ makeFirstResponder:view_];
        // The state sets its own mode, so the frame never depends on what
        // the state before it left behind: reading first, then the edit
        // toggle, which is the way a reader lands here. A .json enters its
        // source view from the mode hook, in both directions.
        if (app_->Editing()) [self OnToggleEditMode];
        if (!app_->Editing()) [self OnToggleEditMode];
        if ([state isEqualToString:@"json-edit"]) {
            // The edit happens in the source view (owner decision,
            // 2026-11-30): entering edit mode put the .json here, and the
            // typed characters are plain bytes into the file. The frame
            // photographs that view, and the logged growth is the buffer's,
            // so a state whose edit stopped happening logs a zero delta.
            const std::string& body = app_->buffer().Text();
            const size_t at = body.find("\"Odense\"");
            const uint32_t caret = static_cast<uint32_t>(
                at == std::string::npos ? 1 : at + 7);
            const size_t bytesBefore = app_->buffer().Length();
            app_->SetCaret(caret);
            app_->controller().InsertSourceText("zz");
            platform::TraceMac("qa json-edit: chars=%zu rows=%zu bytes=%zu->%zu",
                               app_->buffer().Length() - bytesBefore,
                               app_->GetDocument().nodes.size(),
                               bytesBefore, app_->buffer().Length());
        } else {
            // The caret goes to the end of a named cell's text: row 2 (the
            // record whose first field is "Office 02"), column 1, the city.
            // The logged count is the cell's own growth, so a state whose
            // edit stopped happening logs zero and fails the smoke.
            size_t rows = 0;
            uint32_t caret = 0;
            size_t cellBefore = 0;
            for (const Node& node : app_->GetDocument().nodes) {
                if (node.block != BlockKind::Table) continue;
                rows = node.rows.size();
                if (node.rows.size() > 2 && node.rows[2].cells.size() > 1) {
                    const TableCell& cell = node.rows[2].cells[1];
                    caret = cell.srcEnd;
                    cellBefore = cell.text.size();
                }
                break;
            }
            app_->SetCaret(caret);
            app_->controller().InsertTableCellText("zz");
            size_t cellAfter = cellBefore;
            for (const Node& node : app_->GetDocument().nodes) {
                if (node.block != BlockKind::Table) continue;
                if (node.rows.size() > 2 && node.rows[2].cells.size() > 1) {
                    cellAfter = node.rows[2].cells[1].text.size();
                }
                break;
            }
            const size_t typed = cellAfter > cellBefore ? cellAfter - cellBefore : 0;
            platform::TraceMac("qa csv-edit: chars=%zu rows=%zu cell=%zu->%zu",
                               typed, rows, cellBefore, cellAfter);
        }
        content_->SetScrollOffset(0.0f);
        NSClipView* clip = [scrollView_ contentView];
        [clip scrollToPoint:NSMakePoint(0.0f, 0.0f)];
        [scrollView_ reflectScrolledClipView:clip];
        [view_ setNeedsDisplay:YES];
    } else if ([state isEqualToString:@"json-return"]) {
        // The JSON page in both directions, the regression of 2026-11-30:
        // the tree while reading, the source view while editing, and the
        // tree again when edit mode leaves, the twin of the Windows state.
        // The trace carries the view flag at each of the three moments, so a
        // source view that outlives the mode fails on the numbers; the frame
        // is the tree it returned to.
        app_->MarkClean();
        [window_ setDocumentEdited:NO];
        NSString* dir = [[window_ representedFilename]
            stringByDeletingLastPathComponent];
        if ([dir length] > 0) {
            [self OpenPath:std::string(
                [[dir stringByAppendingPathComponent:@"json-tree.json"]
                    UTF8String])];
        }
        if (app_->Editing()) [self OnToggleEditMode];
        size_t rows = 0;
        for (const Node& node : app_->GetDocument().nodes) {
            if (node.block == BlockKind::JsonRow) ++rows;
        }
        const int view = sourceView_ ? 1 : 0;
        [self OnToggleEditMode];
        const int edit = sourceView_ ? 1 : 0;
        [self OnToggleEditMode];
        const int back = sourceView_ ? 1 : 0;
        [view_ syncFrameToContent];
        [self layoutDocumentForWindow];
        [self qaScrollToTop];
        [view_ setNeedsDisplay:YES];
        platform::TraceMac("qa json-return: rows=%zu view=%d edit=%d back=%d",
                           rows, view, edit, back);
    } else if ([state isEqualToString:@"diagram-sequence"] ||
               [state isEqualToString:@"diagram-gantt"] ||
               [state isEqualToString:@"diagram-pie"] ||
               [state isEqualToString:@"diagram-state"] ||
               [state isEqualToString:@"diagram-pie-uneven"] ||
               [state isEqualToString:@"diagram-pie-many"]) {
        // One state per diagram kind, plus the two pie shapes the percent
        // labels have to survive (four uneven slices, and more slices than
        // the twelve colour palette), each on a page that holds that
        // diagram and nothing else, the same pages the Windows walk opens.
        // They sit outside tests/fixtures/parity, so the layout dump
        // goldens do not move, and a page with one block keeps the frame
        // honest: if a painter stops drawing, the picture below its
        // heading is empty.
        if (sourceView_) [self OnToggleSourceView];
        if (app_->Editing()) [self OnToggleEditMode];
        NSString* dir = [[window_ representedFilename]
            stringByDeletingLastPathComponent];
        NSString* file = @"diagram-sequence.md";
        if ([state isEqualToString:@"diagram-gantt"]) {
            file = @"diagram-gantt.md";
        } else if ([state isEqualToString:@"diagram-pie"]) {
            file = @"diagram-pie.md";
        } else if ([state isEqualToString:@"diagram-state"]) {
            file = @"diagram-state.md";
        } else if ([state isEqualToString:@"diagram-pie-uneven"]) {
            file = @"diagram-pie-uneven.md";
        } else if ([state isEqualToString:@"diagram-pie-many"]) {
            file = @"diagram-pie-many.md";
        }
        if ([dir length] > 0) {
            app_->MarkClean();
            [window_ setDocumentEdited:NO];
            [self OpenPath:std::string(
                [[dir stringByAppendingPathComponent:file] UTF8String])];
        }
        [view_ syncFrameToContent];
        [self layoutDocumentForWindow];
        [self qaScrollToTop];
        [view_ setNeedsDisplay:YES];
        [window_ display];
        platform::TraceMac("qa %s: headings=%zu scroll=%.0f",
                           [state UTF8String],
                           CollectHeadings(app_->GetDocument()).size(),
                           (double)content_->scrollOffset());
    } else if ([state isEqualToString:@"print-pages"]) {
        // Pagination without a printer: the fixed A4 page, the same numbers
        // the Windows walk reports, and, when the walk names a file, the
        // pages as a PDF anyone can look at.
        layout::PrintPage page;
        platform::DocumentRenderer& renderer = content_->MutableRenderer();
        std::shared_ptr<const layout::DocumentLayout> laid =
            renderer.PrintLayout(app_->GetDocument(), page.ContentWidth());
        const std::vector<layout::PrintBand> bands =
            laid ? layout::PaginateDocument(*laid, page)
                 : std::vector<layout::PrintBand>();
        size_t items1 = 0;
        size_t items2 = 0;
        if (laid && !bands.empty()) {
            items1 = layout::SliceForBand(laid->list, bands[0]).items.size();
            if (bands.size() > 1) {
                items2 = layout::SliceForBand(laid->list, bands[1]).items.size();
            }
        }
        int wrote = 0;
        const char* pdfPath = getenv("MARKDOWNIT_QA_PDF");
        if (pdfPath && *pdfPath) {
            int written = 0;
            wrote = print_mac::WritePdf(pdfPath, renderer,
                                        app_->GetDocument(), page, &written) &&
                            written == (int)bands.size()
                        ? 1
                        : 0;
        }
        platform::TraceMac(
            "qa print-pages: pages=%d items1=%zu items2=%zu top2=%.1f "
            "width=%.1f height=%.1f wrote=%d",
            (int)bands.size(), items1, items2,
            bands.size() > 1 ? (double)bands[1].top : 0.0,
            (double)page.ContentWidth(), (double)page.ContentHeight(), wrote);
        [view_ setNeedsDisplay:YES];
    } else if ([state isEqualToString:@"print-file"]) {
        // The printer's own pagination, written to a file and weighed: AppKit
        // cuts the pages exactly as it would for paper, so a page that comes
        // out blank here is blank on the printer too. The ink counts are what
        // a page looks like, not what the layout thinks it holds.
        print_mac::PrintFileReport report;
        const char* path = getenv("MARKDOWNIT_QA_PRINT_PDF");
        bool wrote = false;
        if (path && *path) {
            wrote = print_mac::PrintToFile(path, content_->MutableRenderer(),
                                           app_->GetDocument(), "MarkDownIt",
                                           &report);
        }
        platform::TraceMac(
            "qa print-file: pages=%d ink1=%d ink2=%d ink3=%d wrote=%d",
            report.pages, report.ink[0], report.ink[1], report.ink[2],
            wrote ? 1 : 0);
        [view_ setNeedsDisplay:YES];
    } else if ([state isEqualToString:@"print-panel"]) {
        // The panel the Print command puts on screen, for the camera. A panel
        // that never appears is exactly the bug a trace cannot show, so the
        // state reports who answers the action and then asks for the panel;
        // it takes the sheet down again before the walk moves on, because the
        // walk would otherwise end underneath it.
        NSMenuItem* printItem = nil;
        NSMenu* file = [[[NSApp mainMenu] itemWithTitle:@"File"] submenu];
        for (NSMenuItem* candidate in [file itemArray]) {
            if ([candidate action] == @selector(printDocument:)) {
                printItem = candidate;
            }
        }
        id target = [NSApp targetForAction:@selector(printDocument:)
                                        to:nil
                                      from:nil];
        platform::TraceMac(
            "qa print-panel: item=%d enabled=%d target=%s active=%d",
            printItem ? 1 : 0,
            printItem ? ([printItem isEnabled] ? 1 : 0) : -1,
            target ? [[[target class] description] UTF8String] : "(none)",
            [NSApp isActive] ? 1 : 0);
        // The command answers with a sheet and the call that starts it does
        // not return until the sheet does, so it is started from the next turn
        // of the run loop: the walk has to return for the camera to see it,
        // and the sheet is taken down before the walk moves on.
        dispatch_async(dispatch_get_main_queue(), ^{
            [self printDocument:nil];
        });
        dispatch_after(
            dispatch_time(DISPATCH_TIME_NOW, (int64_t)(4 * NSEC_PER_SEC)),
            dispatch_get_main_queue(), ^{
                NSWindow* sheet = [window_ attachedSheet];
                if (sheet) {
                    [window_ endSheet:sheet returnCode:NSModalResponseCancel];
                }
            });
    } else if ([state isEqualToString:@"welcome"]) {
        // The screen without a document, reached the way the toolbar
        // reaches it. The walk has opened the fixture, so the recent
        // list has a card to show.
        [self showRecents:nil];
        NSMutableString* items = [NSMutableString string];
        for (NSToolbarItem* item in [[window_ toolbar] items]) {
            if ([items length] > 0) [items appendString:@","];
            [items appendString:[item itemIdentifier]];
            if ([[item itemIdentifier] isEqualToString:@"MdRecent"]) {
                [items appendFormat:@"(on=%d)", [item isEnabled] ? 1 : 0];
            }
        }
        platform::TraceMac("qa welcome: mode=%d toolbar=%s",
                      app_->WelcomeMode() ? 1 : 0, [items UTF8String]);
        [view_ setNeedsDisplay:YES];
    } else if ([state isEqualToString:@"welcome-click"]) {
        // The reader's sequence: press a recent card, move the hand a few
        // points while the button is still down, then release. The press
        // opens a document, and the movement belongs to the press, not to
        // the document it opened: nothing may be selected by it.
        [self showRecents:nil];
        [view_ setNeedsDisplay:YES];
        const int cards = content_->WelcomeCardCount();
        const platform::Rect card =
            cards > 0 ? content_->WelcomeCardRect(0) : platform::Rect{};
        NSPoint inView = NSMakePoint(
            static_cast<CGFloat>(card.x + card.width * 0.5f),
            static_cast<CGFloat>(card.y + card.height * 0.5f));
        NSPoint inWindow = [view_ convertPoint:inView toView:nil];
        NSEvent* press = [NSEvent mouseEventWithType:NSEventTypeLeftMouseDown
                                            location:inWindow
                                       modifierFlags:0
                                           timestamp:0
                                        windowNumber:[window_ windowNumber]
                                             context:nil
                                         eventNumber:0
                                          clickCount:1
                                            pressure:1.0];
        [view_ mouseDown:press];
        const bool opened = !app_->WelcomeMode();
        const bool emptyAfterPress = app_->selection().Empty();
        NSEvent* drag = [NSEvent mouseEventWithType:NSEventTypeLeftMouseDragged
                                           location:NSMakePoint(inWindow.x,
                                                                inWindow.y + 6.0)
                                      modifierFlags:0
                                          timestamp:0
                                       windowNumber:[window_ windowNumber]
                                            context:nil
                                        eventNumber:0
                                         clickCount:1
                                           pressure:1.0];
        [view_ mouseDragged:drag];
        const bool emptyAfterDrag = app_->selection().Empty();
        NSEvent* release = [NSEvent mouseEventWithType:NSEventTypeLeftMouseUp
                                              location:NSMakePoint(inWindow.x,
                                                                   inWindow.y + 6.0)
                                         modifierFlags:0
                                             timestamp:0
                                          windowNumber:[window_ windowNumber]
                                               context:nil
                                           eventNumber:0
                                            clickCount:1
                                              pressure:1.0];
        [view_ mouseUp:release];
        platform::TraceMac(
            "qa welcome-click: cards=%d opened=%d emptyAfterPress=%d "
            "emptyAfterDrag=%d emptyAfterRelease=%d",
            cards, opened ? 1 : 0, emptyAfterPress ? 1 : 0,
            emptyAfterDrag ? 1 : 0, app_->selection().Empty() ? 1 : 0);
        // The states after this one expect the fixture, so open it again.
        NSString* dir = [[window_ representedFilename]
            stringByDeletingLastPathComponent];
        if ([dir length] > 0) {
            [self OpenPath:std::string(
                [[dir stringByAppendingPathComponent:@"layout-showcase.md"]
                    UTF8String])];
        }
        [view_ setNeedsDisplay:YES];
    } else if ([state isEqualToString:@"wheel"]) {
        // Injected events wait in the queue until the app dequeues them,
        // and this state runs inside a dispatch of its own, so the queue
        // is drained by hand after every batch.
        void (^pump)(void) = ^{
            for (int guard = 0; guard < 200; ++guard) {
                NSEvent* next = [NSApp
                    nextEventMatchingMask:NSEventMaskAny
                                untilDate:[NSDate distantPast]
                                   inMode:NSDefaultRunLoopMode
                                  dequeue:YES];
                if (!next) break;
                [NSApp sendEvent:next];
            }
        };

        // Real wheel events posted to the session, so AppKit routes them
        // the way it routes a hand on a mouse. The trace carries where
        // the document lands and whether the command wheel zoomed.
        [window_ makeKeyAndOrderFront:nil];
        [NSApp activateIgnoringOtherApps:YES];
        pump();

        NSClipView* clip = [scrollView_ contentView];
        NSRect home = [clip bounds];
        home.origin = NSMakePoint(0.0, 0.0);
        [clip scrollToPoint:home.origin];
        [scrollView_ reflectScrolledClipView:clip];
        const CGFloat startClip = [clip bounds].origin.y;
        [self outlineActiveRefresh:YES];
        pump();
        platform::TraceMac("qa wheel: outline before row=%d probe=%u clip=%.1f",
                      outlinePane_->ActiveVisibleRow(),
                      content_->ViewportProbeOffset(), startClip);

        NSRect frame = [window_ frame];
        const CGFloat cx = NSMidX(frame);
        const CGFloat cy = NSMidY(frame);
        CGPoint screenPoint = CGPointMake(cx, CGDisplayPixelsHigh(0) - cy);
        CGWarpMouseCursorPosition(screenPoint);

        // A notched mouse wheel reports lines; a trackpad reports pixels.
        // Both are posted, because both should pan the document.
        struct Batch { int32_t unit; int32_t amount; const char* label; };
        const Batch batches[] = {
            {kCGScrollEventUnitPixel, -600, "pixels"},
            {kCGScrollEventUnitPixel, -600, "pixels again"},
        };
        for (const Batch& batch : batches) {
            for (int k = 0; k < 5; ++k) {
                CGEventRef ev = CGEventCreateScrollWheelEvent(
                    NULL, static_cast<CGScrollEventUnit>(batch.unit), 1,
                    batch.amount);
                CGEventSetLocation(ev, screenPoint);
                CGEventPost(kCGHIDEventTap, ev);
                CFRelease(ev);
                pump();
            }
        }

        // A sideways tilt of the wheel, which standard apps pan with.
        for (int k = 0; k < 5; ++k) {
            CGEventRef ev = CGEventCreateScrollWheelEvent(
                NULL, kCGScrollEventUnitPixel, 2, 0, -40);
            CGEventSetLocation(ev, screenPoint);
            CGEventPost(kCGHIDEventTap, ev);
            CFRelease(ev);
            pump();
        }

        // The command wheel is ours: it must zoom and must not scroll.
        const CGFloat docBefore = [view_ frame].size.height;
        for (int k = 0; k < 5; ++k) {
            CGEventRef ev = CGEventCreateScrollWheelEvent(
                NULL, kCGScrollEventUnitPixel, 1, -40);
            CGEventSetFlags(ev, kCGEventFlagMaskCommand);
            CGEventSetLocation(ev, screenPoint);
            CGEventPost(kCGHIDEventTap, ev);
            CFRelease(ev);
            pump();
        }
        platform::TraceMac("qa wheel: start=%.1f end=%.1f x=%.1f doc=%.1f->%.1f",
                      startClip, [clip bounds].origin.y, [clip bounds].origin.x,
                      docBefore, [view_ frame].size.height);
        platform::TraceMac("qa wheel: outline after row=%d probe=%u clip=%.1f",
                      outlinePane_->ActiveVisibleRow(),
                      content_->ViewportProbeOffset(),
                      [clip bounds].origin.y);
        [view_ setNeedsDisplay:YES];
    } else if ([state isEqualToString:@"no-outline"]) {
        // The pane closed at the top of the page: the text should take
        // the width the pane held.
        NSClipView* clip = [scrollView_ contentView];
        if (clip) {
            [clip scrollToPoint:NSMakePoint(0.0, 0.0)];
            [scrollView_ reflectScrolledClipView:clip];
        }
        [self outlineActiveRefresh:NO];
        platform::TraceMac("qa no-outline: before pane=%.0f document=%.0f",
                      (double)NSWidth([backdrop_ frame]),
                      (double)NSWidth([view_ frame]));
        [self applyOutlineVisible:NO];
        platform::TraceMac("qa no-outline: after pane=%.0f document=%.0f clip=%.0f",
                      (double)NSWidth([backdrop_ frame]),
                      (double)NSWidth([view_ frame]),
                      (double)NSWidth([clip bounds]));
        [view_ setNeedsDisplay:YES];
    } else if ([state isEqualToString:@"grow"]) {
        // The reader's report: the pane is closed, and then the
        // window grows. The text has to take the new frame, so the
        // trace records every frame the width could come from.
        if (sourceView_) [self OnToggleSourceView];
        [self applyOutlineVisible:NO];
        // Start from a narrow window, so the growth is a real one and
        // not the 1024 frame the wide state left behind.
        [window_ setContentSize:NSMakeSize(640.0, 720.0)];
        [window_ center];
        [self windowDidResize:nil];
        [self qaScrollToTop];
        platform::TraceMac(
            "qa grow: before win=%.0f container=%.0f split=%.0f "
            "scroll=%.0f clip=%.0f contentSize=%.0f document=%.0f "
            "content=%.0f",
            (double)NSWidth([[window_ contentView] bounds]),
            (double)NSWidth([container_ bounds]),
            (double)NSWidth([splitView_ frame]),
            (double)NSWidth([scrollView_ frame]),
            (double)NSWidth([[scrollView_ contentView] bounds]),
            (double)[scrollView_ contentSize].width,
            (double)NSWidth([view_ frame]),
            (double)content_->ContentWidth());
        [window_ setContentSize:NSMakeSize(1024.0, 720.0)];
        [window_ center];
        platform::TraceMac(
            "qa grow: first win=%.0f container=%.0f split=%.0f "
            "scroll=%.0f clip=%.0f contentSize=%.0f document=%.0f "
            "content=%.0f",
            (double)NSWidth([[window_ contentView] bounds]),
            (double)NSWidth([container_ bounds]),
            (double)NSWidth([splitView_ frame]),
            (double)NSWidth([scrollView_ frame]),
            (double)NSWidth([[scrollView_ contentView] bounds]),
            (double)[scrollView_ contentSize].width,
            (double)NSWidth([view_ frame]),
            (double)content_->ContentWidth());
        // A second pass on the settled frames: if this one has the
        // right width, the first pass read a frame AppKit had not
        // resized yet.
        [self windowDidResize:nil];
        platform::TraceMac(
            "qa grow: second win=%.0f container=%.0f split=%.0f "
            "scroll=%.0f clip=%.0f contentSize=%.0f document=%.0f "
            "content=%.0f",
            (double)NSWidth([[window_ contentView] bounds]),
            (double)NSWidth([container_ bounds]),
            (double)NSWidth([splitView_ frame]),
            (double)NSWidth([scrollView_ frame]),
            (double)NSWidth([[scrollView_ contentView] bounds]),
            (double)[scrollView_ contentSize].width,
            (double)NSWidth([view_ frame]),
            (double)content_->ContentWidth());
        // AppKit's own layout pass, after ours: the width the text
        // kept has to survive it, which is exactly what the reader
        // saw fail when the frame grew.
        [container_ layoutSubtreeIfNeeded];
        platform::TraceMac(
            "qa grow: settled win=%.0f container=%.0f split=%.0f "
            "scroll=%.0f clip=%.0f contentSize=%.0f document=%.0f "
            "content=%.0f",
            (double)NSWidth([[window_ contentView] bounds]),
            (double)NSWidth([container_ bounds]),
            (double)NSWidth([splitView_ frame]),
            (double)NSWidth([scrollView_ frame]),
            (double)NSWidth([[scrollView_ contentView] bounds]),
            (double)[scrollView_ contentSize].width,
            (double)NSWidth([view_ frame]),
            (double)content_->ContentWidth());
        [view_ setNeedsDisplay:YES];
    } else if ([state isEqualToString:@"welcome-dark"]) {
        // The home screen at night: the cards and the band from the dark
        // set, which is its own record rather than a document token.
        [self showRecents:nil];
        [self qaScrollToTop];
        window_.appearance =
            [NSAppearance appearanceNamed:NSAppearanceNameDarkAqua];
        [view_ setNeedsDisplay:YES];
        [view_ layoutSubtreeIfNeeded];
        [window_ displayIfNeeded];
        [view_ display];
        [CATransaction flush];
    } else if ([state isEqualToString:@"dark"]) {
        if (sourceView_) [self OnToggleSourceView];
        // The walk reaches this state from the welcome screen
        // (welcome-scrolled ran just before), and the picture is meant to
        // show the page's head. Reopen the fixture first, or the capture
        // is the welcome page in a dark window and pairs with nothing.
        const std::string walkDocument = !launchedDocumentPath_.empty()
                                             ? launchedDocumentPath_
                                             : app_->filePath();
        if (!walkDocument.empty()) {
            [self OpenPath:walkDocument];
        }
        // The top of the page in the dark appearance, so the picture
        // shows the page's head the way the doc state does. The size
        // comes back first: the narrow and wide states resize the
        // window, and the pictures after them want the standard frame.
        [window_ setContentSize:[self centeredFrame].size];
        [window_ center];
        [self qaScrollToTop];
        window_.appearance =
            [NSAppearance appearanceNamed:NSAppearanceNameDarkAqua];
        [self toolbarSync];
        [view_ setNeedsDisplay:YES];
        // The appearance change lays the page out again, and that pass
        // keeps the caret in view, so a scroll set before it lands where
        // the earlier states left the caret. The scroll therefore comes
        // after the appearance, and once more after the flush.
        [view_ layoutSubtreeIfNeeded];
        [self qaScrollToTop];
        // The screenshot is taken as soon as the state announces itself,
        // and an appearance change redraws on the next display pass. Work
        // the layout and the pixels through now, or the capture keeps the
        // frame from before the switch.
        [window_ displayIfNeeded];
        [view_ displayIfNeeded];
        [view_ display];
        // The view is layer-backed, and a display pass only marks the
        // layer: the window server still has the old pixels until the
        // transaction commits, which is after the screenshot.
        [CATransaction flush];
        [self qaScrollToTop];
        [view_ setNeedsDisplay:YES];
        [view_ display];
        [CATransaction flush];
    }
}

// The QA walk's scroll, anchored to a heading: the offset comes from
// the same outline data the pane shows, and the fixed drop puts the
// heading just below the top of the frame, so the two platforms frame
// the same content even when their bars and metrics differ a little.
// Reports what the three everyday actions do right now: an arrow run,
// a vertical step and one typed character, plus where the view scrolled
// to when the caret went to the end. The QA walk runs it in both modes
// so the two can be compared line by line.
// Sends one key press through the view, so the QA walk exercises the
// routing the keyboard uses (keyDown: -> interpretKeyEvents: -> the
// command selector), not just the command behind it.
- (void)qaKeyPress:(unsigned short)keyCode function:(unichar)functionKey {
    [self qaKeyPress:keyCode function:functionKey flags:0];
}

// The same press with modifiers: Shift selects, Option moves by word and
// Command reaches the line and the document edges on this platform.
- (void)qaKeyPress:(unsigned short)keyCode
          function:(unichar)functionKey
             flags:(NSEventModifierFlags)flags {
    NSString* characters = [NSString stringWithCharacters:&functionKey length:1];
    // The flags a real arrow carries, and the window's own dispatch, so
    // the event travels the responder chain the way a key press does.
    NSEvent* event = [NSEvent keyEventWithType:NSEventTypeKeyDown
                                      location:NSZeroPoint
                                 modifierFlags:(flags |
                                                NSEventModifierFlagNumericPad |
                                                NSEventModifierFlagFunction)
                                     timestamp:0
                                  windowNumber:[window_ windowNumber]
                                       context:nil
                                    characters:characters
                   charactersIgnoringModifiers:characters
                                     isARepeat:NO
                                       keyCode:keyCode];
    [window_ sendEvent:event];
}

// Every navigation type the keyboard carries, one press each, from the
// same anchor: the arrows, the word moves, the vertical moves, the line
// and document edges, and the page keys. A type that answers with the
// offset it started from is a dead key.
//
// The earlier key runs press Right, Down, Down and Up once each from one
// paragraph, so a type that answers nothing anywhere else went unseen.
// This walks the whole matrix in the mode the reader edits in, in both
// views, and names the types that did not move.
- (void)qaNavMatrix:(const char*)label {
    if (!app_ || !content_ || app_->WelcomeMode()) return;

    const std::string& text = app_->buffer().Text();
    size_t at = text.find("Quoted text keeps the bar");
    if (at == std::string::npos) at = text.find("One document with every");
    if (at == std::string::npos) at = 0;
    // Mid-paragraph, so the line edges have somewhere to go, and with a
    // block above and below it, so neither vertical move is at a wall.
    const uint32_t anchor = content_->NormalizeToRenderedCaret(
        static_cast<uint32_t>(at) + 7);

    struct Probe {
        const char* name;
        unsigned short code;
        unichar function;
        NSEventModifierFlags flags;
    };
    const Probe probes[] = {
        {"n_r", 124, NSRightArrowFunctionKey, 0},
        {"n_l", 123, NSLeftArrowFunctionKey, 0},
        {"n_sr", 124, NSRightArrowFunctionKey, NSEventModifierFlagShift},
        {"n_wr", 124, NSRightArrowFunctionKey, NSEventModifierFlagOption},
        {"n_wl", 123, NSLeftArrowFunctionKey, NSEventModifierFlagOption},
        {"n_dn", 125, NSDownArrowFunctionKey, 0},
        {"n_up", 126, NSUpArrowFunctionKey, 0},
        {"n_sdn", 125, NSDownArrowFunctionKey, NSEventModifierFlagShift},
        {"n_lr", 124, NSRightArrowFunctionKey, NSEventModifierFlagCommand},
        {"n_ll", 123, NSLeftArrowFunctionKey, NSEventModifierFlagCommand},
        {"n_de", 125, NSDownArrowFunctionKey, NSEventModifierFlagCommand},
        {"n_ds", 126, NSUpArrowFunctionKey, NSEventModifierFlagCommand},
        {"n_pdn", 121, NSPageDownFunctionKey, 0},
        {"n_pup", 116, NSPageUpFunctionKey, 0},
        {"n_hm", 115, NSHomeFunctionKey, 0},
        {"n_en", 119, NSEndFunctionKey, 0},
    };

    std::string line;
    int dead = 0;
    for (const Probe& probe : probes) {
        app_->SetCaret(anchor);
        [view_ caretMoved];
        [self qaKeyPress:probe.code function:probe.function flags:probe.flags];
        const uint32_t after = app_->selection().active.offset;
        if (after == anchor) {
            ++dead;
            line += " nva_dead_";
            line += probe.name;
            line += "=1";
        }
        line += " ";
        line += probe.name;
        line += "=";
        line += std::to_string(after);
    }
    platform::TraceMac("qa nav %s: anchor=%u editing=%d dead=%d%s", label,
                       anchor, app_->Editing() ? 1 : 0, dead, line.c_str());

    // The caret's own place inside its line. A line whose measurement the
    // engine no longer holds answers every offset with the line's start,
    // so a click mid-line put the caret at the line's beginning and no
    // key could move it further in. The inset from the line's start is
    // the invariant that catches it, and the model offsets above cannot.
    // The anchor sits where the two views agree on a paragraph, which is
    // not the same place inside a line: the source view wraps the buffer
    // by column, so the anchor can be the first byte of a wrapped line
    // there. The probe steps forward until the offset is inside a line,
    // which is the case it is about.
    uint32_t midLine = anchor;
    for (int step = 0; step < 8 && midLine + 10 < app_->sourceText().size();
         ++step) {
        if (content_->LineBoundary(midLine, false) != midLine) break;
        midLine += 10;
    }
    app_->SetCaret(midLine);
    float caretX = 0.0f, caretY = 0.0f, caretW = 0.0f, caretH = 0.0f;
    float lineX = 0.0f, lineY = 0.0f, lineW = 0.0f, lineH = 0.0f;
    const bool caretRect = content_->OffsetToRect(midLine, &caretX, &caretY,
                                                 &caretW, &caretH);
    const uint32_t lineStart = content_->LineBoundary(midLine, false);
    const bool lineRect = content_->OffsetToRect(lineStart, &lineX, &lineY,
                                                &lineW, &lineH);
    // The neighbours of the anchor, so a view whose offsets all answer the
    // line's start shows it in the same line of the log.
    float n1X = 0.0f, n1Y = 0.0f, n1W = 0.0f, n1H = 0.0f;
    float n3X = 0.0f, n3Y = 0.0f, n3W = 0.0f, n3H = 0.0f;
    content_->OffsetToRect(midLine + 1, &n1X, &n1Y, &n1W, &n1H);
    content_->OffsetToRect(midLine + 3, &n3X, &n3Y, &n3W, &n3H);
    platform::TraceMac("qa nav caret %s: ok=%d at=%u line=%u x=%.1f "
                       "line_x=%.1f inset=%.1f x1=%.1f x3=%.1f",
                       label, (caretRect && lineRect) ? 1 : 0, midLine, lineStart,
                       static_cast<double>(caretX),
                       static_cast<double>(lineX),
                       static_cast<double>(caretX - lineX),
                       static_cast<double>(n1X), static_cast<double>(n3X));

    // The walk leaves the document as it found it: a caret, no
    // selection, nothing to save, nothing to undo.
    app_->SetCaret(anchor);
    [view_ caretMoved];
    app_->MarkClean();
    [window_ setDocumentEdited:NO];
}

- (void)qaKeysRun:(const char*)label {
    const std::string& text = app_->buffer().Text();
    // The first paragraph of the showcase: nothing hidden in front of it,
    // so the raw and the rendered caret start from the same byte and the
    // two views' moves can be compared.
    uint32_t start =
        static_cast<uint32_t>(text.find("One document with every"));
    if (start == std::string::npos) start = 0;
    // The rendered view hides Markdown syntax, so a raw offset may sit
    // inside bytes that are not drawn; the caret goes to the nearest
    // drawn position, the same normalisation the click path uses.
    const uint32_t norm = content_->NormalizeToRenderedCaret(start);
    // The reader navigates in edit mode, and entering it relayouts the
    // page, so the mode comes first and the caret after it. The mode is
    // flipped through the command the toolbar button and the menu use,
    // not by reaching into the app, so a focus or caret fault in that
    // path shows up here.
    const bool wasEditing = app_->Editing();
    if (!wasEditing) [self OnToggleEditMode];
    app_->SetCaret(norm);
    const uint32_t caretBefore = app_->selection().active.offset;
    {
        const std::vector<platform::LaidOutBlock>& blocks = content_->renderer().blocks();
        platform::TraceMac("qa keys start: raw=%u norm=%u blocks=%zu lines=%zu",
                      start, norm, blocks.size(),
                      blocks.empty() ? 0 : blocks.front().lines.size());
        // The block the caret is in: in the rendered view the first
        // block on the page is not the one the keys are measured on.
        size_t caretBlock = 0;
        for (size_t i = 0; i < blocks.size(); ++i) {
            if (blocks[i].visToSrc.empty()) continue;
            const uint32_t first = blocks[i].visToSrc.front();
            const uint32_t last = blocks[i].visToSrc.back();
            if (norm >= first && norm <= last + 1) {
                caretBlock = i;
                break;
            }
        }
        for (size_t i = caretBlock; i < blocks.size() && i < caretBlock + 1; ++i) {
            const platform::LaidOutBlock& b = blocks[i];
            platform::TraceMac("qa keys block: index=%zu x=%.1f y=%.1f w=%.1f "
                          "h=%.1f map=%zu lines=%zu src=%u..%u",
                          caretBlock, (double)b.x, (double)b.y,
                          (double)b.width, (double)b.height,
                          b.visToSrc.size(), b.lines.size(),
                          b.visToSrc.empty() ? 0 : b.visToSrc.front(),
                          b.visToSrc.empty() ? 0 : b.visToSrc.back());
            for (size_t j = 0; j < b.lines.size() && j < 4; ++j) {
                const platform::TextLine& line = b.lines[j];
                size_t bytes = 0;
                for (const platform::GlyphRun& run : line.runs) bytes += run.text.size();
                platform::TraceMac("qa keys line %zu: w=%.1f h=%.1f bytes=%zu runs=%zu",
                              j, (double)line.width, (double)line.height, bytes,
                              line.runs.size());
            }
        }
    }
    float cx = 0.0f, cy = 0.0f, cw = 0.0f, ch = 0.0f;
    const bool hasRect = content_->OffsetToRect(caretBefore, &cx, &cy, &cw, &ch);
    NSString* responderName =
        NSStringFromClass([[window_ firstResponder] class]);
    platform::TraceMac("qa keys focus: responder=%s editing=%d caret_visible=%d",
                  responderName ? [responderName UTF8String] : "nil",
                  app_->Editing() ? 1 : 0,
                  content_->caretVisible() ? 1 : 0);
    platform::TraceMac(
        "qa keys rect: ok=%d x=%.1f y=%.1f w=%.1f h=%.1f line_end=%u "
        "next_line=%u",
        hasRect ? 1 : 0, (double)cx, (double)cy, (double)cw, (double)ch,
        content_->LineBoundary(caretBefore, true),
        content_->HitTestPoint(cx, cy + ch + 1.0f));
    // Five right presses and one down, as key events.
    for (int i = 0; i < 5; ++i) {
        [self qaKeyPress:124 function:NSRightArrowFunctionKey];
    }
    const uint32_t afterRight = app_->selection().active.offset;
    [self qaKeyPress:125 function:NSDownArrowFunctionKey];
    const uint32_t afterDown = app_->selection().active.offset;
    [self qaKeyPress:125 function:NSDownArrowFunctionKey];
    const uint32_t afterDown2 = app_->selection().active.offset;
    [self qaKeyPress:126 function:NSUpArrowFunctionKey];
    const uint32_t afterUp = app_->selection().active.offset;
    const uint32_t lengthBefore = static_cast<uint32_t>(text.size());
    // Typing, the way the reader types.
    [view_ insertText:@"Z"];
    const uint32_t lengthAfter = static_cast<uint32_t>(app_->buffer().Text().size());
    const uint32_t afterTyping = app_->selection().active.offset;
    app_->SetCaret(lengthAfter);
    [view_ caretMoved];
    platform::TraceMac(
        "qa keys %s: editing=%d caret=%u right=%u down=%u down2=%u up=%u "
        "typed_len=%u->%u caret_after_type=%u scroll=%.0f height=%.0f "
        "view=%.0f",
        label, app_->Editing() ? 1 : 0, caretBefore, afterRight, afterDown,
        afterDown2, afterUp,
        lengthBefore, lengthAfter, afterTyping,
        (double)content_->scrollOffset(), (double)content_->DocumentHeight(),
        (double)content_->viewHeight());
    // One character was typed; take it back so the walk's later
    // captures see the document they expect, and leave it clean so the
    // next state may open another file without a prompt.
    // A walk down the page: the caret must keep moving and the view
    // must follow it, or the keys look dead below the fold.
    app_->SetCaret(norm);
    [view_ caretMoved];
    for (int i = 0; i < 10; ++i) {
        [self qaKeyPress:125 function:NSDownArrowFunctionKey];
        platform::TraceMac("qa keys walk %s %d: caret=%u scroll=%.0f",
                      label, i,
                      app_->selection().active.offset,
                      (double)content_->scrollOffset());
    }
    app_->Undo();
    if (app_->Editing() != wasEditing) [self OnToggleEditMode];
    app_->MarkClean();
    [window_ setDocumentEdited:NO];
    app_->SetCaret(start);
    [view_ caretMoved];
}

- (void)qaScrollToHeading:(int)index drop:(float)drop {
    const std::vector<OutlineItem> items =
        CollectHeadings(app_->GetDocument());
    if (index < 0 || index >= static_cast<int>(items.size())) return;
    content_->ScrollToOffsetPlaced(items[index].offset, drop);
    [self outlineActiveRefresh:NO];
    [view_ setNeedsDisplay:YES];
}

// The top of the page, on the core's offset and the scroller together,
// the way the edit state lands there.
- (void)qaScrollToTop {
    content_->SetScrollOffset(0.0f);
    NSClipView* clip = [scrollView_ contentView];
    [clip scrollToPoint:NSMakePoint(0.0, 0.0)];
    [scrollView_ reflectScrolledClipView:clip];
    [self outlineActiveRefresh:NO];
    [view_ setNeedsDisplay:YES];
}

// The frame of a window in the middle of the screen.
- (NSRect)centeredFrame {
    const NSSize size = NSMakeSize(1000, 760);
    const NSRect screen = [[NSScreen mainScreen] visibleFrame];
    return NSMakeRect(screen.origin.x + (screen.size.width - size.width) / 2.0,
                      screen.origin.y + (screen.size.height - size.height) / 2.0,
                      size.width, size.height);
}

// The window remembers where it was, so it opens there next time.
- (void)saveWindowFrame {
    const NSRect frame = [window_ frame];
    AppSettings& stored = settings_.settings();
    stored.windowFrameX = static_cast<float>(frame.origin.x);
    stored.windowFrameY = static_cast<float>(frame.origin.y);
    stored.windowFrameWidth = static_cast<float>(frame.size.width);
    stored.windowFrameHeight = static_cast<float>(frame.size.height);
    settings_.Save();
}

- (BOOL)application:(NSApplication*)application
            openFile:(NSString*)filename {
    (void)application;
    platform::TraceMac("apple event: open file");
    [self OpenPath:[filename UTF8String]];
    return YES;
}

- (NSDragOperation)draggingEntered:(id<NSDraggingInfo>)sender {
    (void)sender;
    return NSDragOperationCopy;
}

- (BOOL)performDragOperation:(id<NSDraggingInfo>)sender {
    platform::TraceMac("drag: drop");
    NSPasteboard* pasteboard = [sender draggingPasteboard];
    NSArray<NSURL*>* urls =
        [pasteboard readObjectsForClasses:@[[NSURL class]]
                                 options:@{NSPasteboardURLReadingFileURLsOnlyKey:
                                               @YES}];
    for (NSURL* url in urls) {
        if (!url.isFileURL) continue;
        [self OpenPath:[url.path UTF8String]];
        break;
    }
    return YES;
}

- (BOOL)applicationShouldTerminateAfterLastWindowClosed:(NSApplication*)sender {
    (void)sender;
    return YES;
}

// The window asks before it closes with unsaved changes, and a Quit
// asks the same question.
- (BOOL)windowShouldClose:(NSWindow*)sender {
    (void)sender;
    return [self confirmDiscardChanges];
}

// The window is still alive here, so this is the safe place to read
// its frame. The terminate path can run after the close, and it skips
// the save once this one has happened.
- (void)windowWillClose:(NSNotification*)notification {
    (void)notification;
    // No poll after the window is gone: the timer would fire into a page
    // that is no longer on screen.
    [self stopFileWatch];
    [self saveWindowFrame];
    windowFrameSaved_ = YES;
    // Remember the user's tab bar choice while the tab group still
    // exists. The next launch must not force the bar back into a window
    // where the user hid it with a single document.
    NSWindowTabGroup* group = [window_ tabGroup];
    if (group) {
        [[NSUserDefaults standardUserDefaults]
            setBool:![group isTabBarVisible]
             forKey:@"MarkDownItTabBarHidden"];
    }
}

// A live resize always lays out at the new width. The clip view
// usually posts its own change, but AppKit can coalesce it during a
// drag; the explicit path keeps the text column following the window.
// The stack view does not promise to stretch an arranged split view
// across the window. Settle both panes here, using the width the
// container actually has, so a wide window cannot leave the document at
// the frame it launched with.
- (void)fitContentPanesToWindow {
    if (!container_ || !splitView_ || !scrollView_) return;

    NSRect splitFrame = [splitView_ frame];
    const CGFloat containerWidth = [container_ bounds].size.width;
    if (splitFrame.size.width != containerWidth) {
        splitFrame.size.width = containerWidth;
        [splitView_ setFrame:splitFrame];
    }
    [splitView_ adjustSubviews];

    const CGFloat outlineWidth =
        outlineVisible_ ? [backdrop_ frame].size.width : 0.0;
    const CGFloat divider =
        outlineVisible_ ? [splitView_ dividerThickness] : 0.0;
    CGFloat documentWidth = splitFrame.size.width - outlineWidth - divider;
    if (documentWidth < 1.0) documentWidth = splitFrame.size.width;

    // The document sits beside the pane, or at the window's edge when
    // the pane is closed. Placing it here, rather than trusting the
    // split view's own arrangement, keeps the text full width for the
    // whole session and not only for the frame that closed the pane.
    const CGFloat documentX = outlineVisible_ ? outlineWidth + divider : 0.0;
    NSRect paneFrame = [documentPane_ frame];
    if (paneFrame.origin.x != documentX ||
        paneFrame.size.width != documentWidth) {
        paneFrame.origin.x = documentX;
        paneFrame.size.width = documentWidth;
        [documentPane_ setFrame:paneFrame];
    }
    // The pane's height is the split view's own answer, read after it
    // arranged its subviews: writing it from the split view's frame
    // here reads a frame one pass behind when a row appears under the
    // window (the find bar), and the page would hang out of the top of
    // its pane for that pass.
    const CGFloat documentHeight = [documentPane_ frame].size.height;
    // Inside the pane: the format bar across the top while the page can
    // be edited, the page under it. The pane is not flipped, so the bar
    // takes the far edge.
    const CGFloat barHeight =
        formatBarShown_ ? [MdFormatBar barHeight] : 0.0;
    if (barHeight > 0.0) {
        [formatBar_ setFrame:NSMakeRect(0.0, documentHeight - barHeight,
                                        documentWidth, barHeight)];
    }
    const NSRect scrollFrame =
        NSMakeRect(0.0, 0.0, documentWidth, documentHeight - barHeight);
    if (!NSEqualRects([scrollView_ frame], scrollFrame)) {
        [scrollView_ setFrame:scrollFrame];
    }
    [scrollView_ tile];
}

- (void)windowDidResize:(NSNotification*)notification {
    (void)notification;
    [self layoutDocumentForWindow];
    // A live resize can hand out frames that are one pass behind: the
    // clip still reports the width from before the drag, the text is
    // laid out for it, and nothing else asks for another pass. The
    // deferred pass runs on the settled frames, so a closed pane can
    // never leave the column at the width it had before the drag.
    [self scheduleSettleLayout];
}

// The layout the resize needs: the panes, then the text at the
// viewport's width.
- (void)layoutDocumentForWindow {
    if (!scrollView_ || !content_) return;
    // The stack and split view have their own layout pass. Settle it
    // before reading the clip width, or a fast live resize can hand the
    // content the previous frame and leave the text at that old width.
    [container_ layoutSubtreeIfNeeded];
    [self fitContentPanesToWindow];
    NSClipView* clip = [scrollView_ contentView];
    if (!clip) return;
    const NSRect clipBounds = [clip bounds];
    // `trim` the scrollbars through contentSize; the clip's frame can
    // still be one layout pass behind during a live resize.
    const NSSize viewport = [scrollView_ contentSize];
    const CGFloat layoutWidth = viewport.width > 0.0
        ? viewport.width
        : clipBounds.size.width;
    const CGFloat layoutHeight = viewport.height > 0.0
        ? viewport.height
        : clipBounds.size.height;
    content_->SetSize(static_cast<float>(layoutWidth),
                      static_cast<float>(layoutHeight));
    content_->SetScrollOffset(static_cast<float>(clipBounds.origin.y));
    content_->NotifyScrollChanged(false);
    [self outlineLayout];
}

// One pass after AppKit's own layout, on the frames the window ended
// with. The flag coalesces a drag's many notifications into one pass.
- (void)scheduleSettleLayout {
    if (settlePending_) return;
    settlePending_ = YES;
    __weak id weakSelf = self;
    dispatch_async(dispatch_get_main_queue(), ^{
        id strongSelf = weakSelf;
        if (!strongSelf) return;
        [strongSelf settleLayout];
    });
}

- (void)settleLayout {
    settlePending_ = NO;
    [self layoutDocumentForWindow];
}

// A live resize can coalesce the intermediate frame notifications. The
// end callback lays the column out once more against the settled pane,
// so a wider window never keeps the launch-width column.
- (void)windowDidEndLiveResize:(NSNotification*)notification {
    [self windowDidResize:notification];
}

- (NSApplicationTerminateReply)applicationShouldTerminate:
    (NSApplication*)sender {
    (void)sender;
    if (![self confirmDiscardChanges]) return NSTerminateCancel;
    return NSTerminateNow;
}

- (void)applicationWillTerminate:(NSNotification*)notification {
    // The handlers point at this object, so they go away with it.
    app_->SetReloadHandler(nullptr);
    app_->SetOpenFileHandler(nullptr);
    (void)notification;
    settings_.settings().zoomFactor = zoom_;
    // A closed window saved its frame in windowWillClose. Reading it
    // here after the close was the crash.
    if (!windowFrameSaved_) {
        [self saveWindowFrame];
    }
    settings_.Save();
}

// The title bar a document app wears: the display name as the title
// and the file itself as the represented file, which gives the title
// its icon and its path popup, and the edited dot off until the next
// change.
- (void)refreshWindowTitle:(const std::string&)path {
    if (path.empty()) {
        // The home screen is the app; a document that was never saved is
        // "Untitled", the name the system gives one.
        [window_ setTitle:app_->WelcomeMode() ? @"MarkDownIt" : @"Untitled"];
        [window_ setSubtitle:@""];
        [window_ setRepresentedFilename:@""];
    } else {
        NSString* full = [NSString stringWithUTF8String:path.c_str()];
        // The document name is the title, the way document windows
        // do it; the app name lives in the menu bar. The folder shows
        // as the subtitle, shortened with the system's own '~'.
        [window_ setTitle:[full lastPathComponent]];
        [window_ setSubtitle:
            [[full stringByDeletingLastPathComponent]
                stringByAbbreviatingWithTildeInPath]];
        [window_ setRepresentedFilename:full];
    }
    [window_ setDocumentEdited:NO];
}

// Opens a file, and reports a failure to the user.
- (void)OpenPath:(const std::string&)path {
    platform::TraceMac("open: %s", path.c_str());
    [self hideWelcomeScreen];
    if (path.empty()) return;

    if (!app_->OpenFile(path)) {
        [self reportError:@"The file could not be opened."];
        return;
    }

    // A document always opens at 100%. The level is a reading tool for
    // the page in front of the reader, not a property of the app: a file
    // opened at 300% from the last session would greet them with a page
    // three times its size, and a second document would inherit
    // whatever the first one happened to be read at. Quietly, because
    // the level did not change by hand.
    [self setZoom:zoom::kDefaultZoom quietly:YES];

    settings_.AddRecentFile(path);
    settings_.Save();

    // The page now belongs to that file, so the disk is read for it.
    [self startFileWatch:path];

    // A .json opens as its tree. Its view follows the mode, so a source
    // view left on by an earlier document does not survive the open; the
    // controller owns that rule and this is where the delegate applies it
    // on load, as OnToggleEditMode does on a mode change (owner rule,
    // 2026-11-30).
    [self setSourceView:app_->controller().SourceViewForMode(sourceView_)];

    [self refreshWindowTitle:path];
    // A page without headings stands the pane down, and one with
    // headings brings it back as the reader left it.
    [self applyOutlineHeads];
    [view_ setNeedsDisplay:YES];
    platform::TraceMac("open: done");
}

// ---------------------------------------------------------------------------
// The menu actions, as AppKit selectors
// ---------------------------------------------------------------------------

- (void)newDocument:(id)sender { (void)sender; [self OnNewDocument]; }
- (void)openDocument:(id)sender { (void)sender; [self OnOpen]; }
// The way back to the recent documents, from the toolbar and from the
// View menu. Home is the page with no document in it, so it leaves the
// open document the way Open and Close do, and asks the same question
// first: unsaved changes are saved, discarded or the trip is called off.
// The Windows window has asked here since the list was a separate view
// (ShowRecentDocuments); this side did not, so typing into a new
// document and pressing Home dropped the text without a word.
- (void)showRecents:(id)sender {
    (void)sender;
    // Already home: there is nothing to leave and nothing to ask.
    if (!app_->WelcomeMode() && ![self confirmDiscardChanges]) return;
    [self showWelcomeScreen];
    // The screen takes the keyboard, so a card is a click away.
    [window_ makeFirstResponder:view_];
}
- (void)reloadDocument:(id)sender { (void)sender; [self OnReload]; }
- (void)openSettings:(id)sender { (void)sender; [self OnOpenSettings]; }
- (void)findNext:(id)sender { (void)sender; [self OnFindNext]; }
- (void)findPrevious:(id)sender { (void)sender; [self OnFindPrevious]; }
- (void)openRecentItem:(id)sender {
    NSMenuItem* item = (NSMenuItem*)sender;
    NSString* path = [item representedObject];
    if (![path isKindOfClass:[NSString class]]) return;
    if (![self confirmDiscardChanges]) return;
    [self OpenPath:std::string([path UTF8String])];
}
- (void)clearOpenRecentMenu:(id)sender {
    (void)sender;
    const unsigned effects = settingsui::Apply(
        settings_.settings(), settingsui::SettingId::ClearRecent, 0);
    [self performSettingsEffects:effects
                       settingId:settingsui::SettingId::ClearRecent];
}
- (void)showHelp:(id)sender {
    (void)sender;
    // The project page carries the readme and the guides.
    [[NSWorkspace sharedWorkspace]
        openURL:[NSURL URLWithString:@"https://github.com/olebhartvigsen/MarkDownIt"]];
}
- (void)saveDocument:(id)sender { (void)sender; [self OnSave]; }
- (void)saveDocumentAs:(id)sender { (void)sender; [self OnSaveAs]; }
// File > Print. The page model and the cut are shared
// (src/layout/print_pages.h); print_mac owns the panel and Core Graphics.
- (void)printDocument:(id)sender {
    (void)sender;
    if (!app_ || app_->WelcomeMode()) return;
    std::string title = app_->filePath();
    const size_t slash = title.find_last_of("/\\");
    if (slash != std::string::npos) title = title.substr(slash + 1);
    if (title.empty()) title = "MarkDownIt";
    print_mac::PrintDocument(window_, content_->MutableRenderer(),
                             app_->GetDocument(), title);
}
- (void)shareDocument:(id)sender {
    (void)sender;
    if (!app_ || app_->WelcomeMode()) return;

    // Share the file when there is one, the buffer text when the
    // document is still untitled.
    NSMutableArray* items = [NSMutableArray array];
    if (!app_->filePath().empty()) {
        NSString* path =
            [NSString stringWithUTF8String:app_->filePath().c_str()];
        if (path) [items addObject:[NSURL fileURLWithPath:path]];
    } else {
        NSString* text =
            [NSString stringWithUTF8String:app_->sourceText().c_str()];
        if (text) [items addObject:text];
    }
    if ([items count] == 0) return;

    NSSharingServicePicker* picker =
        [[NSSharingServicePicker alloc] initWithItems:items];
    NSView* anchor = container_ ?: view_;
    const NSRect bounds = [anchor bounds];
    // The picker hangs from the top trailing corner, where the share
    // item lands in the toolbar.
    const NSRect rect = NSMakeRect(NSMaxX(bounds) - 24.0,
                                   NSMaxY(bounds) - 8.0, 1.0, 1.0);
    [picker showRelativeToRect:rect
                        ofView:anchor
                preferredEdge:NSRectEdgeMinY];
}
- (void)closeDocument:(id)sender { (void)sender; [self OnClose]; }
- (void)importWord:(id)sender { (void)sender; [self OnImportWord]; }
- (void)importPdf:(id)sender { (void)sender; [self OnImportPdf]; }
- (void)exportWord:(id)sender { (void)sender; [self OnExportWord]; }
- (void)exportPdf:(id)sender { (void)sender; [self OnExportPdf]; }
- (void)openInJsonEditor:(id)sender { (void)sender; [self OnOpenInJsonEditor]; }
- (void)findDocument:(id)sender { (void)sender; [self OnFind]; }
- (void)replaceInDocument:(id)sender { (void)sender; [self OnReplace]; }
// The Edit menu sends the standard selectors, so a focused text field
// handles its own undo and clipboard before the document ever sees the
// command (spec AC-01). The document paths answer here.
- (void)undo:(id)sender {
    (void)sender;
    NSResponder* first = [window_ firstResponder];
    if ([first isKindOfClass:[NSTextView class]]) {
        [[(NSTextView*)first undoManager] undo];
        return;
    }
    [self OnUndo];
}
- (void)redo:(id)sender {
    (void)sender;
    NSResponder* first = [window_ firstResponder];
    if ([first isKindOfClass:[NSTextView class]]) {
        [[(NSTextView*)first undoManager] redo];
        return;
    }
    [self OnRedo];
}
- (void)cut:(id)sender {
    (void)sender;
    if ([self forwardToTextEditor:@selector(cut:)]) return;
    [self OnCut];
}
- (void)copy:(id)sender {
    (void)sender;
    if ([self forwardToTextEditor:@selector(copy:)]) return;
    [self OnCopy];
}
- (void)copyWithFormatting:(id)sender {
    (void)sender;
    app_->CopyToClipboardWithFormatting();
}
- (void)paste:(id)sender {
    (void)sender;
    if ([self forwardToTextEditor:@selector(paste:)]) return;
    [self OnPaste];
}
- (void)pasteAsMarkdown:(id)sender {
    (void)sender;
    app_->PasteMarkdownFromClipboard();
    [view_ documentEdited];
}
- (void)selectAll:(id)sender {
    (void)sender;
    if ([self forwardToTextEditor:@selector(selectAll:)]) return;
    [self OnSelectAll];
}
- (void)zoomIn:(id)sender { (void)sender; [self OnZoomIn]; }
- (void)zoomOut:(id)sender { (void)sender; [self OnZoomOut]; }
- (void)zoomReset:(id)sender { (void)sender; [self OnZoomReset]; }
- (void)toggleSourceView:(id)sender {
    (void)sender;
    [self OnToggleSourceView];
    // The menu checkmark and the toolbar follow the switch at once.
    [self toolbarSync];
}
- (void)toggleOutline:(id)sender {
    (void)sender;
    [self OnToggleOutline];
    [self toolbarSync];
}
- (void)toggleWrap:(id)sender {
    (void)sender;
    [self OnToggleWrap];
    [self toolbarSync];
}
// The appearance. The system is adopted by default; choosing Light or
// Dark pins the app and survives a restart, and the item is the same
// two-state toggle the ribbon button offers. System itself is a
// settings choice, because a checkbox cannot honestly show three.
- (void)toggleTheme:(id)sender {
    (void)sender;
    const bool dark = platform::AppAppearance() == theme::Appearance::Dark;
    const unsigned effects = settingsui::Apply(
        settings_.settings(), settingsui::SettingId::Theme,
        static_cast<int>(dark ? theme::ThemeMode::Light
                              : theme::ThemeMode::Dark));
    [self performSettingsEffects:effects
                       settingId:settingsui::SettingId::Theme];
}

// Pushes the stored mode into AppKit. Nil is the only value that hands
// control back to the system: setting a window's appearance to nil after
// a concrete one was written does not clear it, so the application
// object owns the override.
- (void)applyThemeMode {
    const theme::ThemeMode mode = theme::StartupThemeMode(
        theme::ThemeModeFromInt(settings_.settings().themeMode));
    NSAppearance* wanted = nil;
    if (mode == theme::ThemeMode::Light) {
        wanted = [NSAppearance appearanceNamed:NSAppearanceNameAqua];
    } else if (mode == theme::ThemeMode::Dark) {
        wanted = [NSAppearance appearanceNamed:NSAppearanceNameDarkAqua];
    }
    NSApp.appearance = wanted;
    // The content view re-resolves through viewDidChangeEffectiveAppearance,
    // so this only has to ask for the frame that follows the change.
    [view_ setNeedsDisplay:YES];
    [window_ setViewsNeedDisplay:YES];
}
// The View menu's tab bar command; the native tab bar keeps its own
// hide button as well.
- (void)toggleTabBar:(id)sender {
    [window_ toggleTabBar:sender];
    NSWindowTabGroup* group = [window_ tabGroup];
    [[NSUserDefaults standardUserDefaults]
        setBool:(group ? ![group isTabBarVisible] : NO)
         forKey:@"MarkDownItTabBarHidden"];
}
- (void)toggleBold:(id)sender { (void)sender; [self OnToggleBold]; }
- (void)toggleStrike:(id)sender { (void)sender; [self OnToggleStrike]; }
- (void)setHeading:(int)level { [self OnHeading:level]; }

// The heading levels, as the selectors the menu items carry.
- (void)setHeading1:(id)sender { (void)sender; [self OnHeading:1]; }
- (void)setHeading2:(id)sender { (void)sender; [self OnHeading:2]; }
- (void)setHeading3:(id)sender { (void)sender; [self OnHeading:3]; }
- (void)setHeading4:(id)sender { (void)sender; [self OnHeading:4]; }
- (void)setHeading5:(id)sender { (void)sender; [self OnHeading:5]; }
- (void)setHeading6:(id)sender { (void)sender; [self OnHeading:6]; }
// The style the bar names for body text: the heading markers come off
// and the rest of the line stays as it is.
- (void)setBodyText:(id)sender { (void)sender; [self OnHeading:0]; }
- (void)toggleBullets:(id)sender { (void)sender; [self OnToggleBullets]; }
- (void)toggleNumbering:(id)sender { (void)sender; [self OnToggleNumbering]; }
- (void)toggleQuote:(id)sender { (void)sender; [self OnToggleQuote]; }
- (void)indentBlock:(id)sender { (void)sender; [self OnIndent]; }
- (void)outdentBlock:(id)sender { (void)sender; [self OnOutdent]; }
- (void)insertTable:(id)sender { (void)sender; [self OnInsertTable]; }

// The Insert Table item greys out while the caret is inside a table;
// there is already one (table guidelines 54 and 58).
// The Open Recent menu fills itself when it opens. The recent list
// is the same one the welcome screen shows, so the menu and the screen
// can never disagree.
- (void)menuNeedsUpdate:(NSMenu*)menu {
    if (![[menu title] isEqualToString:@"Open Recent"]) return;
    [menu removeAllItems];

    const std::vector<std::string>& recent = settings_.recentFiles();
    if (recent.empty()) {
        NSMenuItem* none = [[NSMenuItem alloc]
            initWithTitle:@"No Recent Documents"
                   action:nil
            keyEquivalent:@""];
        [none setEnabled:NO];
        [menu addItem:none];
        return;
    }
    for (const std::string& path : recent) {
        NSString* full = [NSString stringWithUTF8String:path.c_str()];
        NSMenuItem* item = [[NSMenuItem alloc]
            initWithTitle:[full lastPathComponent]
                   action:@selector(openRecentItem:)
            keyEquivalent:@""];
        [item setRepresentedObject:full];
        [item setToolTip:full];
        [menu addItem:item];
    }
    [menu addItem:[NSMenuItem separatorItem]];
    NSMenuItem* clear = [[NSMenuItem alloc]
        initWithTitle:@"Clear Menu"
               action:@selector(clearOpenRecentMenu:)
        keyEquivalent:@""];
    [menu addItem:clear];
}

- (commands::Context)commandContext {
    commands::Context context = commands::FromDocument(app_->controller());
    context.welcome = app_->WelcomeMode();
    // The window half of the state marks. Each field is the value the
    // toggle writes, so a checkmark cannot outlive its switch.
    context.sourceView = sourceView_;
    context.wrap = wrap_;
    context.outlineVisible = outlineVisible_;
    context.darkMode = platform::AppAppearance() == theme::Appearance::Dark;
    context.lineNumbers = settings_.settings().documentLineNumbers;
    context.findHasQuery = app_->findBar().model().state().HasQuery();
    // The zoom stops at both ends of its range, and the button that
    // cannot step any further stands down (zoom guide).
    context.canZoomIn = zoom::Step(zoom_, true) > zoom_ + 1e-4f;
    context.canZoomOut = zoom::Step(zoom_, false) < zoom_ - 1e-4f;
    return context;
}

- (BOOL)canRunAction:(SEL)action context:(commands::Context)context {
    const commands::CommandSpec* spec = commands::FindBySelector(
        [NSStringFromSelector(action) UTF8String]);
    if (!spec) return YES;
    return commands::Enabled(spec->id, context) ? YES : NO;
}

// AppKit validates a menu when it is opened, and a key equivalent is matched
// against the state the item carried from the last validation. Undo was greyed
// when the menu was built, before anything had been typed, and Command-Z stayed
// dead afterwards: the toolbar button beside it worked because a toolbar item
// is not gated that way. Every command item is revalidated here instead, on the
// same context the toolbar reads, so the two cannot disagree.
- (void)refreshCommandMenu:(NSMenu*)menu context:(commands::Context)context {
    if (!menu) return;
    for (NSMenuItem* item in [menu itemArray]) {
        if (NSMenu* sub = [item submenu]) {
            [self refreshCommandMenu:sub context:context];
            continue;
        }
        SEL action = [item action];
        if (!action || [item isSeparatorItem] || [item isHidden]) continue;
        [item setEnabled:[self canRunAction:action context:context]];
        // The mode marks only. The document marks (bold, a heading) need
        // the caret's format state, and this runs on every selection
        // change; GetFormatState here would tax each caret move. The
        // menu asks for those when it opens, in validateMenuItem.
        if (const commands::CommandSpec* spec = commands::FindBySelector(
                [NSStringFromSelector(action) UTF8String])) {
            const commands::Mark mark = commands::Checked(spec->id, context);
            if (mark != commands::Mark::None) {
                [item setState:(mark == commands::Mark::On
                                    ? NSControlStateValueOn
                                    : NSControlStateValueOff)];
            }
        }
    }
}

// The menu items name their command, and the command's target is this
// delegate. A nil target would be resolved through the responder chain, which
// answers undo: with the window: the window has an undo manager of its own, it
// is empty, and the shortcut does nothing while the toolbar button beside it
// works (the toolbar has always set its host as the target).
- (void)adoptCommandItems:(NSMenu*)menu {
    if (!menu) return;
    for (NSMenuItem* item in [menu itemArray]) {
        if (NSMenu* sub = [item submenu]) {
            [self adoptCommandItems:sub];
            continue;
        }
        SEL action = [item action];
        if (!action) continue;
        if (commands::FindBySelector(
                [NSStringFromSelector(action) UTF8String])) {
            [item setTarget:self];
        }
    }
}

// The find bar and the source view are text fields with their own undo
// manager and pasteboard, and they keep the standard editing commands first
// (text spec AC-01).
- (BOOL)forwardToTextEditor:(SEL)action {
    NSResponder* first = [window_ firstResponder];
    if ([first isKindOfClass:[NSTextView class]] &&
        [first respondsToSelector:action]) {
        [first performSelector:action withObject:nil];
        return YES;
    }
    return NO;
}

- (BOOL)validateMenuItem:(NSMenuItem*)item {
    SEL action = [item action];
    const commands::Context context = [self commandContext];
    if (action == @selector(toggleFullScreen:)) {
        // The system's own wording: the same item enters and exits
        // full screen, so its title follows the window.
        [item setTitle:([window_ styleMask] & NSWindowStyleMaskFullScreen)
                           ? @"Exit Full Screen"
                           : @"Enter Full Screen"];
        return YES;
    }
    if (action == @selector(toggleTabBar:)) {
        NSWindowTabGroup* group = [window_ tabGroup];
        [item setTitle:((group && [group isTabBarVisible])
                            ? @"Hide Tab Bar"
                            : @"Show Tab Bar")];
        return [self canRunAction:action context:context];
    }
    // Every mark comes from the same two answers the commands themselves
    // read: the shared window facts (commands::Checked) and the caret's
    // format state. Source View, Wrap Text and the three stored
    // preferences were missing here, so their items never showed the
    // state the window was in.
    const NSInteger mark = [self markForAction:action context:context];
    if (mark >= 0) [item setState:(NSControlStateValue)mark];
    return [self canRunAction:action context:context];
}

// The checkmark for one item. -1 means the command is an action, not a
// mode, and the item keeps whatever state it had.
- (NSInteger)markForAction:(SEL)action
                   context:(const commands::Context&)context {
    const commands::CommandSpec* spec =
        commands::FindBySelector([NSStringFromSelector(action) UTF8String]);
    if (!spec) return -1;
    const commands::Mark mark = commands::Checked(spec->id, context);
    if (mark == commands::Mark::On) return NSControlStateValueOn;
    if (mark == commands::Mark::Off) return NSControlStateValueOff;
    // The document marks. The format state is the controller's answer,
    // the same one the Windows ribbon reads for its pressed buttons.
    if (spec->id == commands::CommandId::Mark) {
        return app_->SelectionHasMarker() ? NSControlStateValueOn
                                          : NSControlStateValueOff;
    }
    switch (spec->id) {
    case commands::CommandId::Bold:
        return app_->FormatButtonOn("**") ? NSControlStateValueOn
                                          : NSControlStateValueOff;
    case commands::CommandId::Italic:
        return app_->FormatButtonOn("*") ? NSControlStateValueOn
                                         : NSControlStateValueOff;
    case commands::CommandId::Strike:
        return app_->FormatButtonOn("~~") ? NSControlStateValueOn
                                          : NSControlStateValueOff;
    case commands::CommandId::Code:
        // The `</>` command stands for the block as well as for the
        // inline mark: inside a code block it is the block's own toggle,
        // so its item is checked there the same way the bar's segment is
        // pressed.
        return (app_->FormatButtonOn("`") ||
                commands::BlockOf(context) == commands::BarBlock::Code)
                   ? NSControlStateValueOn
                   : NSControlStateValueOff;
    case commands::CommandId::BodyText:
    case commands::CommandId::Heading1:
    case commands::CommandId::Heading2:
    case commands::CommandId::Heading3:
    case commands::CommandId::Heading4:
    case commands::CommandId::Heading5:
    case commands::CommandId::Heading6:
    case commands::CommandId::Bullets:
    case commands::CommandId::Numbering:
    case commands::CommandId::Quote: {
        const FormatState fs = app_->controller().GetFormatState();
        bool on = false;
        switch (spec->id) {
        case commands::CommandId::BodyText:   on = fs.headingLevel == 0; break;
        case commands::CommandId::Heading1:   on = fs.headingLevel == 1; break;
        case commands::CommandId::Heading2:   on = fs.headingLevel == 2; break;
        case commands::CommandId::Heading3:   on = fs.headingLevel == 3; break;
        case commands::CommandId::Heading4:   on = fs.headingLevel == 4; break;
        case commands::CommandId::Heading5:   on = fs.headingLevel == 5; break;
        case commands::CommandId::Heading6:   on = fs.headingLevel == 6; break;
        case commands::CommandId::Bullets:    on = fs.inBullets;   break;
        case commands::CommandId::Numbering:  on = fs.inNumbering; break;
        case commands::CommandId::Quote:      on = fs.inQuote;     break;
        default: break;
        }
        return on ? NSControlStateValueOn : NSControlStateValueOff;
    }
    default:
        return -1;
    }
}
- (void)addRowAbove:(id)sender { (void)sender; [self OnAddTableRow:NO]; }
- (void)addRowBelow:(id)sender { (void)sender; [self OnAddTableRow:YES]; }
- (void)removeRow:(id)sender { (void)sender; [self OnRemoveTableRow]; }
- (void)csvAddRowAbove:(id)sender { (void)sender; [self OnCsvAddRow:NO]; }
- (void)csvAddRowBelow:(id)sender { (void)sender; [self OnCsvAddRow:YES]; }
- (void)csvRemoveRow:(id)sender { (void)sender; [self OnCsvRemoveRow]; }
- (void)csvAddColumnLeft:(id)sender { (void)sender; [self OnCsvAddColumn:NO]; }
- (void)csvAddColumnRight:(id)sender { (void)sender; [self OnCsvAddColumn:YES]; }
- (void)csvRemoveColumn:(id)sender { (void)sender; [self OnCsvRemoveColumn]; }
- (void)addColumnLeft:(id)sender { (void)sender; [self OnAddTableColumn:NO]; }
- (void)addColumnRight:(id)sender { (void)sender; [self OnAddTableColumn:YES]; }
- (void)removeColumn:(id)sender { (void)sender; [self OnRemoveTableColumn]; }
- (void)removeTable:(id)sender { (void)sender; [self OnRemoveTable]; }
- (void)splitCell:(id)sender { (void)sender; [self OnSplitTableCell]; }
- (void)alignLeft:(id)sender { (void)sender; [self OnAlignTableColumn:1]; }
- (void)alignCenter:(id)sender { (void)sender; [self OnAlignTableColumn:2]; }
- (void)alignRight:(id)sender { (void)sender; [self OnAlignTableColumn:3]; }
- (void)toggleItalic:(id)sender { (void)sender; [self OnToggleItalic]; }
- (void)toggleCode:(id)sender { (void)sender; [self OnToggleCode]; }
- (void)toggleLink:(id)sender { (void)sender; [self OnToggleLink]; }
- (void)toggleMark:(id)sender { (void)sender; [self OnToggleMark]; }
- (void)clearFormat:(id)sender { (void)sender; [self OnClearFormat]; }
- (void)editMode:(id)sender {
    (void)sender;
    [self OnToggleEditMode];
    [self toolbarSync];
}

// ---------------------------------------------------------------------------
// The commands
// ---------------------------------------------------------------------------

- (void)OnNewDocument {
    if (![self confirmDiscardChanges]) return;
    app_->NewDocument();
    // A new document is a page to write on: the window shows it, the
    // caret is in it and the format strip is up, the way the Windows
    // window opens one. The home screen is where documents are picked,
    // not where a new one is written.
    [self stopFileWatch];
    [self hideWelcomeScreen];
    [self setZoom:zoom::kDefaultZoom quietly:YES];
    [self refreshWindowTitle:std::string()];
    [self applyOutlineHeads];
    [view_ setNeedsDisplay:YES];
    [window_ makeFirstResponder:view_];
    [self toolbarSync];
}

// Shows the welcome screen, which takes the place of the document when
// no file is open.
- (void)showWelcomeScreen {
    // The find bar belongs to a document, and this page has none: a
    // search field over the recent files searches nothing.
    app_->HideFind();
    [self syncFindBarLayout:NO];
    // The overlay belongs to the page that was zoomed, so it goes with
    // the document rather than hanging over the recents page. Only on
    // the way in: this screen is shown again on every relayout while it
    // is up, and hiding each time would take a fresh overlay with it.
    if (!app_->WelcomeMode()) {
        [zoomHud_ hideNow];
    }
    app_->SetWelcomeMode(true);
    content_->SetWelcomeFiles(settings_.recentFilesWithPreview());
    // The recents page is one viewport. A document that was scrolled
    // sideways leaves the document view wider than the clip, and the
    // page would be drawn shifted left, clipped, with a scroller under
    // it. Put the frame back to the viewport and the origin back to 0.
    [view_ syncFrameToContent];
    // The screen is a page of recent files, with no headings of its
    // own, so the pane stands down here too and the cards take the
    // width.
    outlineHasHeadings_ = false;
    [self applyOutlineState];
    // The strip's document commands have nothing to act on here.
    [self toolbarSync];
}

// Hides the welcome screen, because a document is open now.
- (void)hideWelcomeScreen {
    app_->SetWelcomeMode(false);
    // The document is open again, so its own size takes over.
    [view_ syncFrameToContent];
    [self toolbarSync];
}

- (void)OnOpen {
    if (![self confirmDiscardChanges]) return;
    NSOpenPanel* panel = [NSOpenPanel openPanel];
    [panel setAllowsMultipleSelection:NO];
    [panel setCanChooseDirectories:NO];
    // A standalone SVG is a page image, and the renderer draws it as
    // one, so it can be opened like a document.
    // A CSV or TSV file is a table document: the table view reads it.
    // A JSON file is a data document: the tree view reads it.
    [panel setAllowedFileTypes:@[@"md", @"markdown", @"mdown", @"mkd",
                                 @"mmd", @"mermaid", @"svg", @"csv",
                                 @"tsv", @"tab", @"json"]];
    if ([panel runModal] != NSModalResponseOK) return;
    [self OpenPath:[[panel URL] path].UTF8String];
}

- (void)OnSave {
    [self saveCurrentDocument];
}

// A .json body that no longer parses is refused with the parser's own
// error, line and column included (decision D4). The window stays open and
// the edit stays in the buffer, so the reader can repair it: the promise is
// that MarkDownIt never writes a broken .json over a good file.
- (BOOL)refuseUnsavableDocument {
    std::string refusal;
    if (app_->controller().CanSave(&refusal)) return NO;
    NSAlert* alert = [[NSAlert alloc] init];
    alert.messageText = @"Save refused";
    alert.informativeText =
        [NSString stringWithUTF8String:refusal.c_str()];
    [alert addButtonWithTitle:@"OK"];
    [alert runModal];
    return YES;
}

// Saves the document, and says whether it worked.
- (BOOL)saveCurrentDocument {
    if (app_->filePath().empty()) {
        return [self saveDocumentAs];
    }
    if ([self refuseUnsavableDocument]) return NO;
    if (![self writeToPath:app_->filePath()]) return NO;
    app_->MarkClean();
    [window_ setDocumentEdited:NO];
    // The file on disk is the one this window just wrote.
    fileWatch_.Remember(CurrentFileStamp(app_->filePath()));
    return YES;
}

// Asks what to do with the changes, and says whether the document may
// be replaced.
//
// The user can save the changes, throw them away, or cancel the
// command that asked.
- (BOOL)confirmDiscardChanges {
    if (!app_->IsDirty()) return YES;

    NSAlert* alert = [[NSAlert alloc] init];
    alert.messageText = @"Save the changes before you continue?";
    alert.informativeText = @"The changes are not on the disk yet.";
    [alert addButtonWithTitle:@"Save"];
    [alert addButtonWithTitle:@"Discard"];
    [alert addButtonWithTitle:@"Cancel"];

    const NSModalResponse answer = [alert runModal];
    if (answer == NSAlertFirstButtonReturn) return [self saveCurrentDocument];
    if (answer == NSAlertSecondButtonReturn) {
        // The changes are gone, so nothing asks a second time when the
        // window closes or the app quits right after.
        app_->MarkClean();
        [window_ setDocumentEdited:NO];
        return YES;
    }
    return NO;
}

- (void)OnSaveAs {
    [self saveDocumentAs];
}

// Saves the document under a new name, and says whether it worked.
- (BOOL)saveDocumentAs {
    if ([self refuseUnsavableDocument]) return NO;
    NSSavePanel* panel = [NSSavePanel savePanel];
    [panel setAllowedFileTypes:@[@"md", @"markdown"]];
    [panel setNameFieldStringValue:@"Untitled.md"];
    if ([panel runModal] != NSModalResponseOK) return NO;

    const std::string path = [[panel URL] path].UTF8String;
    if (![self writeToPath:path]) return NO;

    // The document has a new identity, so the marker sidecar follows
    // it and the marks on screen stay with the document (highlighting
    // guide 12.7 and 37).
    app_->AdoptSavedPath(path);

    app_->MarkClean();
    settings_.AddRecentFile(path);
    settings_.Save();
    // A document that was untitled has a file now, so the watch starts.
    [self startFileWatch:path];
    [self refreshWindowTitle:path];
    return YES;
}

- (void)OnImportWord {
    NSOpenPanel* panel = [NSOpenPanel openPanel];
    [panel setAllowsMultipleSelection:NO];
    [panel setCanChooseDirectories:NO];
    // Word files arrive as .docx packages, and a legacy .doc is
    // offered too so the importer can say what it is instead of
    // the panel filtering the file away (office spec, Word
    // import).
    [panel setAllowedFileTypes:@[@"docx", @"doc"]];
    if ([panel runModal] != NSModalResponseOK) return;

    const std::string path = [[panel URL] path].UTF8String;
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        [self reportError:@"The file could not be read."];
        return;
    }
    std::ostringstream contents;
    contents << file.rdbuf();
    const std::string bytes = contents.str();

    // The shared pipeline names what is wrong (a legacy .doc, a damaged
    // package) and the message goes out with it (office spec, general
    // requirements).
    const office::ImportResult imported = office::ImportWordBytes(bytes);
    if (!imported.ok) {
        [self reportError:[NSString stringWithUTF8String:
                                        imported.message.c_str()]];
        return;
    }
    const office::CompatReport& report = imported.report;

    // The document becomes the markdown of the Word file. It has no
    // file of its own yet: untitled and dirty, so Save asks for a name
    // and closing asks whether to save.
    app_->AdoptImportedText(imported.markdown);
    [self refreshWindowTitle:std::string()];
    [window_ setDocumentEdited:YES];
    [self hideWelcomeScreen];
    [view_ setNeedsDisplay:YES];

    // The report gains everything markdown has no form for, and it is
    // shown the way the Windows build shows it.
    NSString* notes = [self compatNotesText:report];
    if ([notes length] > 0) {
        [self reportInfo:[NSString stringWithFormat:
            @"The document was imported with these compatibility notes:"
            @"\n\n%@", notes]];
    }
}

- (void)OnImportPdf {
    NSOpenPanel* panel = [NSOpenPanel openPanel];
    [panel setAllowsMultipleSelection:NO];
    [panel setCanChooseDirectories:NO];
    [panel setAllowedFileTypes:@[@"pdf"]];
    if ([panel runModal] != NSModalResponseOK) return;

    const std::string path = [[panel URL] path].UTF8String;

    office::PdfImportOptions options;
    // Scanned pages go through Vision, so a page without text is read
    // instead of being skipped (office spec, PDF import).
    options.ocr = OcrPdfPage;

    office::DocModel model;
    office::CompatReport report;
    std::string error;
    bool imported = office::PdfImport(path, options, model, report, error);

    if (!imported && error.find("password") != std::string::npos) {
        // The password is asked for before the file is opened (office
        // spec, PDF import).
        NSAlert* ask = [[NSAlert alloc] init];
        ask.messageText = @"The PDF is password-protected.";
        ask.informativeText = @"Give the password to open it.";
        NSSecureTextField* field = [[NSSecureTextField alloc]
            initWithFrame:NSMakeRect(0, 0, 260, 24)];
        ask.accessoryView = field;
        [ask addButtonWithTitle:@"Open"];
        [ask addButtonWithTitle:@"Cancel"];
        if ([ask runModal] != NSAlertFirstButtonReturn) return;
        const char* typed = field.stringValue.UTF8String;
        options.password = typed != nullptr ? typed : "";
        imported = office::PdfImport(path, options, model, report, error);
    }

    if (!imported) {
        NSString* text = @"The PDF could not be read.";
        if (!error.empty()) {
            text = [NSString stringWithFormat:@"%@\n\n%s", text,
                                              error.c_str()];
        }
        [self reportError:text];
        return;
    }

    // The document becomes the markdown of the PDF. It has no file of
    // its own yet: untitled and dirty, the same contract the Word
    // import has.
    const std::string markdown = office::OfficeModelToMarkdown(model, report);
    app_->AdoptImportedText(markdown);
    [self refreshWindowTitle:std::string()];
    [window_ setDocumentEdited:YES];
    [self hideWelcomeScreen];
    [view_ setNeedsDisplay:YES];

    NSString* notes = [self compatNotesText:report];
    if ([notes length] > 0) {
        [self reportInfo:[NSString stringWithFormat:
            @"The document was imported with these compatibility notes:"
            @"\n\n%@", notes]];
    }
}

- (void)OnExportWord {
    [self exportOfficeDocument:false];
}

- (void)OnExportPdf {
    [self exportOfficeDocument:true];
}

// Copy the current .json document to the clipboard as pretty-printed
// text, then open jsoneditoronline.org in the default browser. The
// command only acts when commandstate.h's needsJson gate is already
// on (a .json document), the same contract the Windows build follows.
- (void)OnOpenInJsonEditor {
    const std::string payload = app_->controller().JsonEditorPayload();
    if (payload.empty()) return;

    if (json::ShouldWarnBeforeJsonEditorCopy(payload.size())) {
        NSAlert* alert = [[NSAlert alloc] init];
        alert.messageText = @"Open in JSON Editor Online";
        alert.informativeText =
            @"This document is large. Copying it to the clipboard and "
            @"opening jsoneditoronline.org may be slow in the browser.\n\n"
            @"Continue anyway?";
        [alert addButtonWithTitle:@"Continue"];
        [alert addButtonWithTitle:@"Cancel"];
        if ([alert runModal] != NSAlertFirstButtonReturn) return;
    }

    platform::Clipboard clipboard;
    clipboard.SetText(payload);
    platform::OpenExternalUrl("https://jsoneditoronline.org/");
}

// Writes the document as a Word file or as a PDF. The whole document
// is exported: the model carries the page setup, the same contract the
// Windows build has.
- (void)exportOfficeDocument:(bool)asPdf {
    if (app_->WelcomeMode()) {
        [self reportError:@"No document is open. Open a markdown file first."];
        return;
    }
    if (app_->sourceText().empty()) {
        [self reportError:@"The document is empty. Nothing to export."];
        return;
    }

    std::string template_bytes;
    if (!asPdf) {
        NSAlert* templateAlert = [[NSAlert alloc] init];
        templateAlert.messageText = @"Use a Word file as a template?";
        templateAlert.informativeText =
            @"The template supplies styles, page setup, headers and footers. "
            @"Its body text is not copied.";
        [templateAlert addButtonWithTitle:@"Choose Word Template"];
        [templateAlert addButtonWithTitle:@"Standard Export"];
        [templateAlert addButtonWithTitle:@"Cancel"];
        const NSModalResponse answer = [templateAlert runModal];
        if (answer == NSAlertThirdButtonReturn) return;
        if (answer == NSAlertFirstButtonReturn) {
            NSOpenPanel* open = [NSOpenPanel openPanel];
            [open setAllowedFileTypes:@[@"docx", @"dotx"]];
            open.canChooseFiles = YES;
            open.canChooseDirectories = NO;
            open.allowsMultipleSelection = NO;
            open.message = @"Choose a Word document or template";
            if ([open runModal] != NSModalResponseOK) return;
            NSData* data = [NSData dataWithContentsOfURL:[open URL]];
            if (!data) {
                [self reportError:@"Could not read the selected Word template."];
                return;
            }
            template_bytes.assign(static_cast<const char*>([data bytes]),
                                  static_cast<std::size_t>([data length]));
        }
    }

    // The PDF scope (office spec, PDF export): the whole document,
    // a page range or the marked area. The Word export keeps the
    // whole document, the same contract the Windows build has.
    bool exportSelection = false;
    office::PdfExportOptions options;
    if (asPdf) {
        NSAlert* scope = [[NSAlert alloc] init];
        scope.messageText = @"What should the PDF hold?";
        [scope addButtonWithTitle:@"Whole document"];
        [scope addButtonWithTitle:@"Page range\u2026"];
        const bool hasSelection = !app_->selection().Empty();
        if (hasSelection) {
            [scope addButtonWithTitle:@"Selection"];
        }
        [scope addButtonWithTitle:@"Cancel"];
        const NSModalResponse answer = [scope runModal];
        if (answer == NSAlertFirstButtonReturn) {
            options.all_pages = true;
        } else if (answer == NSAlertSecondButtonReturn) {
            options.all_pages = false;
            options.first_page = 1;
            options.last_page = 0;
            NSTextField* firstField = [[NSTextField alloc]
                initWithFrame:NSMakeRect(0, 0, 90, 24)];
            firstField.stringValue = @"1";
            NSTextField* lastField = [[NSTextField alloc]
                initWithFrame:NSMakeRect(100, 0, 90, 24)];
            lastField.placeholderString = @"last";
            NSView* box = [[NSView alloc]
                initWithFrame:NSMakeRect(0, 0, 200, 28)];
            [box addSubview:firstField];
            [box addSubview:lastField];
            NSAlert* range = [[NSAlert alloc] init];
            range.messageText = @"Which pages?";
            range.informativeText =
                @"The first and the last page, counting from one.";
            range.accessoryView = box;
            [range addButtonWithTitle:@"Export"];
            [range addButtonWithTitle:@"Cancel"];
            if ([range runModal] != NSAlertFirstButtonReturn) return;
            if ([firstField intValue] > 0) {
                options.first_page = [firstField intValue];
            }
            if ([lastField intValue] > 0) {
                options.last_page = [lastField intValue];
            }
        } else if (hasSelection &&
                   answer == NSAlertThirdButtonReturn) {
            exportSelection = true;
        } else {
            return;
        }
    }

    // Protection (office spec, PDF export): an optional password pair
    // with the print, copy and change flags, applied through the PDF
    // standard security handler.
    if (asPdf) {
        NSAlert* protect = [[NSAlert alloc] init];
        protect.messageText = @"Protect the PDF?";
        protect.informativeText =
            @"A user password opens the file, an owner password guards "
            @"the permissions.";
        NSView* box = [[NSView alloc]
            initWithFrame:NSMakeRect(0, 0, 260, 140)];
        NSSecureTextField* userField = [[NSSecureTextField alloc]
            initWithFrame:NSMakeRect(0, 112, 260, 24)];
        userField.placeholderString = @"User password (to open)";
        NSSecureTextField* ownerField = [[NSSecureTextField alloc]
            initWithFrame:NSMakeRect(0, 84, 260, 24)];
        ownerField.placeholderString = @"Owner password";
        NSButton* printBox = [NSButton checkboxWithTitle:@"Allow printing"
                                                  target:nil action:nil];
        printBox.frame = NSMakeRect(0, 58, 260, 20);
        printBox.state = NSControlStateValueOn;
        NSButton* copyBox = [NSButton checkboxWithTitle:@"Allow copying"
                                                 target:nil action:nil];
        copyBox.frame = NSMakeRect(0, 36, 260, 20);
        copyBox.state = NSControlStateValueOn;
        NSButton* modifyBox = [NSButton checkboxWithTitle:@"Allow changes"
                                                   target:nil action:nil];
        modifyBox.frame = NSMakeRect(0, 14, 260, 20);
        modifyBox.state = NSControlStateValueOn;
        [box addSubview:userField];
        [box addSubview:ownerField];
        [box addSubview:printBox];
        [box addSubview:copyBox];
        [box addSubview:modifyBox];
        protect.accessoryView = box;
        [protect addButtonWithTitle:@"Protect"];
        [protect addButtonWithTitle:@"No protection"];
        if ([protect runModal] == NSAlertFirstButtonReturn) {
            const char* owner_text = ownerField.stringValue.UTF8String;
            if (owner_text == nullptr || *owner_text == '\0') {
                [self reportError:@"The owner password is needed to protect "
                                    @"the PDF."];
                return;
            }
            options.encrypt = true;
            options.owner_password = owner_text;
            const char* user_text = userField.stringValue.UTF8String;
            options.user_password = user_text != nullptr ? user_text : "";
            options.allow_printing = printBox.state == NSControlStateValueOn;
            options.allow_copying = copyBox.state == NSControlStateValueOn;
            options.allow_modifying = modifyBox.state == NSControlStateValueOn;
        }
    }

    // The marked area exports the selection's own markdown, so the
    // file holds the text the user marked and nothing else.
    std::string source = app_->sourceText();
    if (exportSelection) {
        source = app_->SelectedText();
        if (source.empty()) {
            [self reportError:
                @"The selection is empty. Nothing to export."];
            return;
        }
    }

    const office::ExportResult made =
        asPdf ? office::ExportPdfBytes(source, options)
              : office::ExportWordBytes(source, template_bytes);
    if (!made.ok) {
        [self reportError:[NSString stringWithUTF8String:
                                        made.message.c_str()]];
        return;
    }
    const std::string& bytes = made.bytes;
    const office::CompatReport& report = made.report;

    // Everything the model conversion and the writer had to drop
    // is shown before anything lands on disk (office spec,
    // general requirements), so the user can back out first.
    NSString* exportNotes = [self compatNotesText:report];
    if ([exportNotes length] > 0) {
        NSAlert* alert = [[NSAlert alloc] init];
        alert.messageText = @"The export will lose some content.";
        alert.informativeText = [NSString stringWithFormat:
            @"These features have no form in the file:\n\n%@",
            exportNotes];
        [alert addButtonWithTitle:@"Export"];
        [alert addButtonWithTitle:@"Cancel"];
        if ([alert runModal] != NSAlertFirstButtonReturn) return;
    }

    NSSavePanel* panel = [NSSavePanel savePanel];
    [panel setAllowedFileTypes:asPdf ? @[@"pdf"] : @[@"docx"]];
    [panel setNameFieldStringValue:asPdf ? @"Untitled.pdf" : @"Untitled.docx"];
    if ([panel runModal] != NSModalResponseOK) return;

    const std::string path = [[panel URL] path].UTF8String;
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    if (!file) {
        [self reportError:@"Could not write the file. The export was not saved."];
        return;
    }
    file.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    file.close();

    // The PDF export reports the page count, and both exports report
    // what they dropped or approximated (office spec, the compatibility
    // report clause). A Word export is silent when nothing was dropped.
    if (asPdf || !report.warnings.empty()) {
        [self reportInfo:[NSString stringWithUTF8String:
            office::ExportDoneText(path, asPdf ? made.pageCount : 0,
                                   report).c_str()]];
    }
}

- (void)OnClose {
    // The window asks for the changes itself, so the question is asked
    // in one place.
    [window_ close];
}

// The find bar came on or went off screen. The height constraint is
// pushed here, because the bar reads zero while it is hidden, and the
// document takes the focus back when the bar closes.
- (void)syncFindBarLayout:(BOOL)visible {
    findBarHeightConstraint_.constant = app_->findBar().Height();
    // The document area changes with the bar, and the find code scrolls
    // the match into view right after this, so the layout is settled
    // first.
    [window_ layoutIfNeeded];
    // The split view has resized its pane; the pane places the page and
    // the format bar, and that placement is this pass. Without it the
    // page keeps the height it had before the bar appeared and hangs
    // out of its pane.
    [self layoutDocumentForWindow];
    if (!visible) {
        [window_ makeFirstResponder:view_];
    }
}

- (void)applyFormatBarVisible:(BOOL)editing {
    if (!formatBar_) return;
    const BOOL shown = editing ? YES : NO;
    if (formatBarShown_ == shown) return;
    formatBarShown_ = shown;
    [formatBar_ setHidden:shown ? NO : YES];
    // The strip takes its height from the page and gives it back, so
    // the page is measured again in the same pass the mode flips. The
    // caret is placed after this returns, on the new page.
    [self layoutDocumentForWindow];
}

- (void)formatBarSync {
    if (!formatBar_) return;
    const commands::Context context = [self commandContext];
    // The bar's controls are the markdown commands, so they follow the
    // same answer the Format menu gives: greyed inside a fence, in a
    // diagram document, and in view mode. The bar itself stays on
    // screen while the page can be edited (disable, never hide), so a
    // reader sees that the controls are there and stand down.
    const BOOL markdown =
        commands::Enabled(commands::CommandId::Bold, context) ? YES : NO;
    [formatBar_ setBarEnabled:markdown];
    // The table button is Insert Table: it stands down inside a table,
    // where a second table may not go.
    [formatBar_ setTableButtonEnabled:
        (markdown &&
         commands::Enabled(commands::CommandId::InsertTable, context))
            ? YES
            : NO];
    // The style popup and the pressed marks follow the caret even while
    // the controls cannot act: they describe the document, they do not
    // decide what a press would do. The block the caret sits in is the
    // shared answer, so the popup reads Code inside a fence and Table or
    // JSON over a document the bar cannot format, and the `</>` segment
    // is live there because the code toggle can leave the block.
    [formatBar_ updateWithFormatState:app_->controller().GetFormatState()
                              inTable:context.inTable ? YES : NO
                             barBlock:commands::BlockOf(context)
                           codeToggle:commands::Enabled(
                                          commands::CommandId::Code, context)
                                          ? YES
                                          : NO];
}

- (void)OnFind {
    app_->ShowFind(FindBarMode::Find);
}

- (void)OnReplace {
    app_->ShowFind(FindBarMode::FindReplace);
}

- (void)OnUndo {
    app_->Undo();
    // An undo is an edit: the restored selection must come back into
    // view, the way the Windows window scrolls the caret after undo.
    [view_ documentEdited];
}

- (void)OnRedo {
    app_->Redo();
    [view_ documentEdited];
}

- (void)OnCut {
    app_->CutToClipboard();
    [view_ setNeedsDisplay:YES];
}

- (void)OnCopy {
    app_->CopyToClipboard();
}

- (void)OnPaste {
    // The paste pipeline is the app's: plain text, LF endings, inside a
    // cell the structural sanitizing, and tab separated rows become a
    // table.
    app_->PasteFromClipboard();
    [view_ documentEdited];
}

- (void)OnSelectAll {
    app_->SelectAll();
    [view_ setNeedsDisplay:YES];
}

- (void)OnZoomIn {
    [self setZoom:zoom::Step(zoom_, true)];
}

- (void)OnZoomOut {
    [self setZoom:zoom::Step(zoom_, false)];
}

- (void)OnZoomReset {
    const unsigned effects = settingsui::Apply(
        settings_.settings(), settingsui::SettingId::Zoom, 0);
    [self performSettingsEffects:effects
                       settingId:settingsui::SettingId::Zoom];
}

- (void)OnToggleSourceView {
    // A .json tree is a view, so leaving its source view means leaving edit
    // mode and going back to the read-only tree (owner decision,
    // 2026-11-30). The mode hook is the one that moves this flag, so it is
    // asked first; it turns the view off on its way.
    if (sourceView_ && app_->Editing() &&
        app_->controller().EditsInSourceView()) {
        [self OnToggleEditMode];
        return;
    }
    [self setSourceView:!sourceView_];
}

// The one place the source view moves on this port: the toggle, the mode
// hook and a document open all end here, so all three refresh the same
// things (the app's flag, the content view, the find scope and the bar).
- (void)setSourceView:(BOOL)on {
    if (sourceView_ == on) return;
    sourceView_ = on;
    // The app needs the flag too: it decides what a copy carries
    // (spec C2) and which bytes the find scope accepts.
    app_->SetSourceView(sourceView_);
    // The view really switches the drawing now: the renderer lays
    // the raw buffer out as one monospace block, every byte on
    // screen, so Find matches raw bytes the way the Windows view
    // does (find guide 4).
    content_->SetSourceMode(sourceView_);
    if (sourceView_) {
        [view_ stopSvgAnimation];
    } else if (app_->IsStandaloneSvg()) {
        [view_ startSvgAnimation];
    }
    [view_ setNeedsDisplay:YES];
    if (app_->findBar().IsVisible()) {
        app_->RefreshFindResults(false);
    }
    [self toolbarSync];
}

- (void)OnReload {
    if (app_->filePath().empty()) {
        return;
    }
    if (app_->IsDirty()) {
        // The changes are thrown away, so the user is asked first.
        NSAlert* alert = [[NSAlert alloc] init];
        alert.messageText = @"Reload the file and lose the changes?";
        [alert addButtonWithTitle:@"Reload"];
        [alert addButtonWithTitle:@"Cancel"];
        if ([alert runModal] != NSAlertFirstButtonReturn) {
            return;
        }
    }
    if (!app_->ReloadFile()) {
        [self reportError:@"The file could not be read."];
    }
    // The page is the disk's now, so that stamp is not news.
    if (!app_->filePath().empty()) {
        fileWatch_.Remember(CurrentFileStamp(app_->filePath()));
    }
    [self applyOutlineHeads];
    [view_ setNeedsDisplay:YES];
}

// ---------------------------------------------------------------------------
// The file watch
// ---------------------------------------------------------------------------

// Watches the file the page came from. The window polls it on a timer, the
// way the Windows window polls it on its own thread, and the shared policy
// decides what a difference means (filewatch_model.h): nothing for our own
// write, a reload when the page is clean, a question when it is not.
- (void)startFileWatch:(const std::string&)path {
    [self stopFileWatch];
    if (path.empty()) return;
    fileWatchPath_ = path;
    fileWatch_.Remember(CurrentFileStamp(path));
    fileWatchTimer_ =
        [NSTimer scheduledTimerWithTimeInterval:0.5
                                        target:self
                                      selector:@selector(fileWatchTick:)
                                      userInfo:nil
                                       repeats:YES];
    // The system may stretch the timer while the app is in the background:
    // the page is not on screen then, so a late poll costs nothing.
    [fileWatchTimer_ setTolerance:0.1];
}

- (void)stopFileWatch {
    if (fileWatchTimer_) {
        [fileWatchTimer_ invalidate];
        fileWatchTimer_ = nil;
    }
    fileWatchPath_.clear();
    fileWatch_.Forget();
}

- (void)fileWatchTick:(NSTimer*)timer {
    (void)timer;
    if (fileWatchPath_.empty() || !app_) return;
    const watch::Stamp now = CurrentFileStamp(fileWatchPath_);
    switch (fileWatch_.Observe(now, app_->IsDirty())) {
        case watch::Change::None:
            return;
        case watch::Change::Ask: {
            // Reading the disk again would throw the edits away, so the
            // reader answers. Keeping the page is the default, because
            // that is the answer that loses nothing.
            NSAlert* alert = [[NSAlert alloc] init];
            alert.messageText = @"The file has changed on disk.";
            alert.informativeText =
                @"Reading it again replaces the page you are editing, and "
                @"the changes in this window are not saved yet.";
            [alert addButtonWithTitle:@"Keep My Changes"];
            [alert addButtonWithTitle:@"Read It Again"];
            // Either answer settles this change: reloading reads it, and
            // keeping the page means the reader has seen the news.
            fileWatch_.Accept(now);
            if ([alert runModal] != NSAlertSecondButtonReturn) return;
            break;
        }
        case watch::Change::Reload:
            fileWatch_.Accept(now);
            break;
    }
    [self reloadKeepingPlace];
}

// Reads the file again and puts the reader back: the caret where it was and
// the page under it. The mode stays where the reader put it, because an
// external change is not a reason to take the caret away from the writer.
- (void)reloadKeepingPlace {
    if (fileWatchPath_.empty() || !app_) return;

    const uint32_t caret = app_->selection().active.offset;
    NSClipView* clip = [scrollView_ contentView];
    const NSPoint scroll = clip ? [clip bounds].origin : NSZeroPoint;

    if (!app_->ReloadFromDisk()) {
        [self reportError:@"The file could not be read."];
        return;
    }
    app_->MarkClean();
    [window_ setDocumentEdited:NO];

    // The caret goes back where it was, clamped to the text that arrived.
    const uint32_t length = static_cast<uint32_t>(app_->sourceText().size());
    app_->SetCaret(caret > length ? length : caret);

    // The caret may have asked for a scroll of its own; the reader's page
    // wins, because that is where they were looking.
    if (NSClipView* after = [scrollView_ contentView]) {
        [after scrollToPoint:scroll];
        [scrollView_ reflectScrolledClipView:after];
    }
    [self applyOutlineHeads];
    [view_ setNeedsDisplay:YES];
    // What the disk says now is what this window shows.
    fileWatch_.Remember(CurrentFileStamp(fileWatchPath_));
}

// The steps the Find menu takes. They are the same steps the find
// bar's own buttons take, from the same place: the caret.
- (void)OnFindNext {
    app_->findBar().model().NavigateNext(app_->selection().Start());
}

- (void)OnFindPrevious {
    app_->findBar().model().NavigatePrevious(app_->selection().Start());
}

- (void)OnOpenSettings {
    // The settings are a standard window now, with the system's own
    // controls. The JSON file stays the place they live.
    if (!settingsWindow_) {
        settingsWindow_ = [[MacSettingsWindow alloc]
            initWithHost:settingsHost_.get()];
    }
    [settingsWindow_ showSettings];
}

- (void)OnSetAsDefaultFileApplicationForSetting:(settingsui::SettingId)setting {
    NSString* type = nil;
    NSString* files = nil;
    switch (setting) {
    case settingsui::SettingId::DefaultReader:
        type = @"net.daringfireball.markdown";
        files = @"Markdown";
        break;
    case settingsui::SettingId::DefaultSvgReader:
        type = @"public.svg-image";
        files = @"SVG";
        break;
    case settingsui::SettingId::DefaultMermaidReader:
        type = @"dk.olehartvigsen.mermaid-document";
        files = @"Mermaid";
        break;
    case settingsui::SettingId::DefaultJsonReader:
        type = @"public.json";
        files = @"JSON";
        break;
    case settingsui::SettingId::DefaultCsvReader:
        type = @"public.comma-separated-values-text";
        files = @"CSV";
        break;
    default:
        return;
    }

    // The bundle identifier of the running app is what the system
    // registers as the reader.
    NSString* bundleId = [[NSBundle mainBundle] bundleIdentifier];
    if (bundleId.length == 0) {
        [self reportError:
            @"The app has no bundle identifier, so it cannot become the "
            @"default application."];
        return;
    }

    // Ask Launch Services for the one file kind selected in Settings.
    const OSStatus status = LSSetDefaultRoleHandlerForContentType(
        (__bridge CFStringRef)type, kLSRolesAll,
        (__bridge CFStringRef)bundleId);
    if (status != noErr) {
        [self reportError:[NSString
            stringWithFormat:@"The system did not make MarkDownIt the "
                              @"default application for %@ files.", files]];
        return;
    }
    [self reportMessage:[NSString
        stringWithFormat:@"MarkDownIt is now the default application for "
                          @"%@ files.", files]];
}

- (void)OnToggleWrap {
    wrap_ = !wrap_;
    content_->SetWrap(wrap_);
    [self toolbarSync];
    [view_ setNeedsDisplay:YES];
}

// The outline switch reads the preference even when the current document has
// no headings, so the settings window can change what the next document shows.
- (void)applyOutlineVisible:(BOOL)visible {
    if ((visible != NO) == outlinePreferred_) return;
    const unsigned effects = settingsui::Apply(
        settings_.settings(), settingsui::SettingId::Outline,
        visible == YES ? 1 : 0);
    [self performSettingsEffects:effects
                       settingId:settingsui::SettingId::Outline];
}

- (AppSettings&)settingsForHost {
    return settings_.settings();
}

- (std::string)settingsVersion {
    return platform::MacAppVersion();
}

- (void)performSettingsEffects:(unsigned)effects
                     settingId:(settingsui::SettingId)setting {
    if (effects & settingsui::kSave) settings_.Save();
    if (effects & settingsui::kTheme) {
        [self applyThemeMode];
        [self toolbarSync];
    }
    if (effects & settingsui::kOutline) {
        outlinePreferred_ = settings_.settings().outlineVisible;
        [self applyOutlineState];
        [self toolbarSync];
    }
    if (effects & settingsui::kLineNumbers && content_) {
        content_->SetDocumentLineNumbers(
            settings_.settings().documentLineNumbers);
        [view_ setNeedsDisplay:YES];
        [self toolbarSync];
    }
    if (effects & settingsui::kZoom) {
        [self setZoom:settings_.settings().zoomFactor quietly:YES];
    }
    if (effects & settingsui::kFileAssociation) {
        [self OnSetAsDefaultFileApplicationForSetting:setting];
    }
    if (effects & settingsui::kClearRecent) {
        settings_.ClearRecentFiles();
        settings_.Save();
        if (app_->WelcomeMode()) [self showWelcomeScreen];
    }
    if (effects & settingsui::kOpenUrl) {
        (void)platform::OpenExternalUrl(settingsui::Url(setting));
    }
}

// The command behind a toolbar item, by the identifier the toolbar gave
// it. Null for an item with no command row (the sidebar toggle reads the
// pane, not a document). An if chain rather than a table: this file is
// built with ARC, and ARC keeps Objective-C objects out of structs.
static const commands::CommandSpec* ToolbarCommand(NSString* identifier) {
    if ([identifier isEqualToString:@"MdRecent"]) {
        return commands::Find(commands::CommandId::ViewRecent);
    }
    if ([identifier isEqualToString:@"MdSave"]) {
        return commands::Find(commands::CommandId::Save);
    }
    if ([identifier isEqualToString:@"MdShare"]) {
        return commands::Find(commands::CommandId::Share);
    }
    if ([identifier isEqualToString:@"MdUndo"]) {
        return commands::Find(commands::CommandId::Undo);
    }
    if ([identifier isEqualToString:@"MdRedo"]) {
        return commands::Find(commands::CommandId::Redo);
    }
    if ([identifier isEqualToString:@"MdFind"]) {
        return commands::Find(commands::CommandId::Find);
    }
    if ([identifier isEqualToString:@"MdHighlight"]) {
        return commands::Find(commands::CommandId::Mark);
    }
    if ([identifier isEqualToString:@"MdEditMode"]) {
        return commands::Find(commands::CommandId::EditToggle);
    }
    if ([identifier isEqualToString:@"MdOutline"]) {
        return commands::Find(commands::CommandId::Outline);
    }
    return nullptr;
}

// Re-reads the command states of the toolbar: the edit switch reads
// Edit or Done, and the document commands grey out when there is
// nothing for them to act on, the same edit-mode rule the menu bar
// applies.
- (void)toolbarSync {
    const commands::Context context = [self commandContext];
    // The menu bar wears the same answers: a command that a keystroke can
    // reach has to be enabled before the keystroke arrives, not when the menu
    // is opened.
    [self refreshCommandMenu:[NSApp mainMenu] context:context];
    for (NSToolbarItem* item in [[window_ toolbar] items]) {
        NSString* identifier = [item itemIdentifier];
        const commands::CommandSpec* spec = ToolbarCommand(identifier);
        if (identifier && [identifier isEqualToString:@"MdEditMode"]) {
            // The switch reads Edit or Done, and it stands down on the
            // welcome screen, where there is nothing to edit.
            NSButton* button = (NSButton*)[item view];
            if ([button isKindOfClass:[NSButton class]]) {
                [button setTitle:(app_->Editing() ? @"Done" : @"Edit")];
                if (spec) {
                    [button setEnabled:commands::Enabled(spec->id, context)
                                          ? YES : NO];
                }
            }
        } else if (identifier &&
                   [identifier isEqualToString:@"MdOutline"]) {
            // The pane switch draws the state the pane is in, not the
            // state the last press asked for.
            NSButton* button = (NSButton*)[item view];
            if ([button isKindOfClass:[NSButton class]]) {
                if (spec) {
                    [button setEnabled:commands::Enabled(spec->id, context)
                                          ? YES : NO];
                }
                [button setState:(outlineVisible_ ? NSControlStateValueOn
                                                  : NSControlStateValueOff)];
            }
        } else if (identifier &&
                   [identifier isEqualToString:@"MdHighlight"]) {
            // The marker item is a real toggle button, not a plain
            // action: its pressed state reports whether the selection
            // touches a marker, in view mode and in edit mode.
            NSButton* button = (NSButton*)[item view];
            if ([button isKindOfClass:[NSButton class]]) {
                if (spec) {
                    [button setEnabled:commands::Enabled(spec->id, context)
                                          ? YES : NO];
                }
                [button setState:(app_->SelectionHasMarker()
                                       ? NSControlStateValueOn
                                       : NSControlStateValueOff)];
            }
        } else if (spec) {
            // Every other item answers from the shared command state,
            // the same answer the menu bar and the format bar give.
            [item setEnabled:commands::Enabled(spec->id, context) ? YES : NO];
        }
    }
    // The format bar answers the same two questions the toolbar does:
    // whether the page can be edited, and what the caret holds. One
    // sync keeps the two surfaces from telling different stories.
    // The welcome screen is a page to choose from, not a page to
    // format, so it carries no strip even when the switch was left on.
    [self applyFormatBarVisible:(app_->Editing() && !app_->WelcomeMode())
                                    ? YES
                                    : NO];
    [self formatBarSync];
}

- (void)outlineLayout {
    CGFloat height = outlinePane_->ContentHeight();
    const CGFloat visibleHeight = [outlineScroll_ contentSize].height;
    if (height < visibleHeight) height = visibleHeight;
    NSRect frame = NSMakeRect(0, 0, [outlineScroll_ contentSize].width,
                              height);
    [outlineView_ setFrame:frame];
}

// The caret moved: the active heading follows it, and the pane scrolls
// it into view when another section was entered (outline spec 6.1).
//
// The caret's section owns the highlight while the reader works in
// that section. A reader's scroll takes the reading line instead,
// even while the caret is still on screen, so the pane shows where
// the reader is looking; an app-driven jump keeps the caret's section
// (outline spec 19).
- (void)documentScrollDidLiveScroll:(NSNotification*)notification {
    (void)notification;
    if (!content_ || !app_) return;
    NSClipView* clip = [scrollView_ contentView];
    if (!clip) return;
    content_->SetScrollOffset(static_cast<float>([clip bounds].origin.y));
    content_->NotifyScrollChanged(false);
}

- (void)outlineActiveRefresh:(BOOL)followViewport {
    uint32_t offset = app_->selection().Start();
    if (followViewport || !content_->CaretIsOnScreen()) {
        const uint32_t probe = content_->ViewportProbeOffset();
        if (probe != UINT32_MAX) offset = probe;
    }
    outlinePane_->SetCaretOffset(offset);
    // The row follows the reading line whether or not the pane is on
    // screen. The visibility flag can say hidden while the split view
    // still draws the pane, so a guard on it left the band on whatever
    // section it had when the pane was last touched by hand.
    const int row = outlinePane_->ActiveVisibleRow();
    if (row >= 0) {
        [outlineView_ scrollRowIntoView:row];
    }
    [outlineView_ setNeedsDisplay:YES];
}

// The document changed, so the pane reads it again. The rows are
// only rebuilt when the headings themselves changed, so editing
// body text keeps the pane's rows, its place and its state (outline
// spec 23).
- (void)outlinePaneRefresh {
    outlinePane_->SetDocument(&app_->GetDocument());
    outlinePane_->SetCaretOffset(app_->selection().Start());
    [self outlineLayout];
    if (outlinePane_->TakeListChanged()) {
        [outlineView_ refreshToolTips];
    }
    [self outlineActiveRefresh:NO];
}

// The pane the window shows: the reader's choice, and only when the
// open document has headings to list. A page without headings, a
// diagram or a picture has an empty outline, and a strip of nothing
// beside it would only take width from what is on screen.
- (void)applyOutlineState {
    const bool show = outlinePreferred_ && outlineHasHeadings_;
    if (show == outlineVisible_) {
        // The pane stays as it is, but the command's enabled state
        // follows the document either way.
        [self toolbarSync];
        return;
    }
    outlineVisible_ = show;
    [backdrop_ setHidden:!show];

    // The width is remembered, so the pane comes back the way it was
    // left, and hiding it takes the divider with it: the split pane
    // collapses to nothing, so every point the pane held goes back to
    // the text instead of leaving a strip beside it.
    if (show) {
        CGFloat width = settings_.settings().outlineWidthDip;
        if (width < 120.0) width = 120.0;
        [splitView_ setPosition:width ofDividerAtIndex:0];
        [self outlineLayout];
    } else {
        const NSRect frame = [backdrop_ frame];
        if (frame.size.width > 0.0) {
            settings_.settings().outlineWidthDip =
                static_cast<float>(frame.size.width);
        }
        [splitView_ setPosition:0.0 ofDividerAtIndex:0];
    }
    [splitView_ adjustSubviews];
    [self fitContentPanesToWindow];

    // The viewport changed width, so the document measures itself again
    // for the new line length. The reflow is ours, not a reader's
    // scroll, so the outline keeps the caret's section while it lands
    // (outline spec 16).
    NSClipView* clip = [scrollView_ contentView];
    if (clip && content_) {
        const NSRect clipBounds = [clip bounds];
        content_->SetSize(static_cast<float>(clipBounds.size.width),
                          static_cast<float>(clipBounds.size.height));
        content_->SetScrollOffset(static_cast<float>(clipBounds.origin.y));
        content_->NotifyScrollChanged(true);
    }

    [self toolbarSync];
    [view_ setNeedsDisplay:YES];
}

// A document given to the window decides whether the pane is shown at
// all. The rule is read here, when a file is displayed, and not while
// it is edited: the pane would otherwise come and go under the
// reader's hands as headings are typed, and take the line length with
// it.
- (void)applyOutlineHeads {
    // The Finder can hand a file over before the window exists, so the
    // panes come first here and the rule is read again once they are
    // built.
    if (!outlinePane_ || !splitView_ || !scrollView_ || !backdrop_) return;
    outlinePane_->SetDocument(&app_->GetDocument());
    outlineHasHeadings_ = !outlinePane_->Items().empty();
    [self applyOutlineState];
}

// The reader's command: it moves the choice, and the document decides
// whether the pane can follow it.
- (void)OnToggleOutline {
    if (!outlineHasHeadings_) return;
    const unsigned effects = settingsui::Apply(
        settings_.settings(), settingsui::SettingId::Outline,
        outlinePreferred_ ? 0 : 1);
    [self performSettingsEffects:effects
                       settingId:settingsui::SettingId::Outline];
}

// Usage statistics has no View item since 2026-11-30. The owner keeps the
// choice in the settings window only: its checkbox reads and writes the
// same stored field, so the setting did not change, only the surface.

- (void)OnToggleMark {
    app_->ToggleMarkSelection();
    [self toolbarSync];
    [view_ setNeedsDisplay:YES];
}

- (void)OnToggleEditMode {
    app_->ToggleEditing();
    // A .json document is edited in the source view and read as its tree
    // (owner decision, 2026-11-30). The controller owns the rule, the view
    // belongs to this delegate, so it is applied here once and in both
    // directions: entering edit mode enters the bytes, leaving it goes back
    // to the tree. A kind that keeps its view as the reader left it is
    // answered unchanged by the same call.
    [self setSourceView:app_->controller().SourceViewForMode(sourceView_)];
    // Entering edit mode has to leave the reader able to type. The
    // command can arrive from a control that holds the keyboard (the
    // toolbar switch, a menu item, an open find field), and then every
    // key press goes to that control: the arrows never reach the page,
    // which reads as dead navigation while editing. Handing the
    // keyboard back here also restores the caret, because the mode hook
    // only draws it while the document view is first responder.
    if (app_->Editing()) {
        [window_ makeFirstResponder:view_];
        [view_ editingModeChanged:YES];
    }
    [self toolbarSync];
    [view_ setNeedsDisplay:YES];
}

- (void)OnClearFormat {
    // The body lives in the document controller (family 3); its
    // completion notification runs OnTextChanged from inside.
    app_->ClearFormat();
    [self toolbarSync];
    [view_ setNeedsDisplay:YES];
}

- (void)OnToggleStrike {
    // The shared controller body (family 3): the strip-all shortcut
    // is behind ClearFormat only, on both ports.
    app_->controller().ToggleStrike();
    [view_ setNeedsDisplay:YES];
}

// Family 2, headings and lists, lives in the shared document
// controller now (documentcontroller.h): these twins hand the call
// over, and the controller's completion notification runs the
// reparse and the redraw the twins used to do by hand.
- (void)OnHeading:(int)level {
    // The mac menu items apply a level outright; the Windows ribbon
    // is the side that toggles.
    app_->controller().SetHeading(level);
}

- (void)OnToggleBullets {
    app_->controller().ToggleBullets();
}

- (void)OnToggleNumbering {
    app_->controller().ToggleNumbering();
}

- (void)OnToggleQuote {
    app_->controller().ToggleQuote();
}

- (void)OnInsertTable {
    // The same Word-style grid picker the Windows build opens. The
    // Windows picker hangs below its Table button; the mac has no
    // Table button on the toolbar, so the picker opens below the
    // pointer. The guideline forbids following the document caret,
    // and this never does.
    const NSPoint point = [NSEvent mouseLocation];

    __weak MdAppDelegate* weakSelf = self;
    [MdTablePicker presentBelowAnchor:point
                             onCommit:^(int cols, int rows) {
        MdAppDelegate* strongSelf = weakSelf;
        if (!strongSelf) return;
        [strongSelf insertTableFromPickerCols:cols rows:rows];
    }];
}

- (void)insertTableFromPickerCols:(int)cols rows:(int)rows {
    app_->InsertTable(cols, rows);
    [view_ setNeedsDisplay:YES];
}

- (void)OnAddTableRow:(BOOL)below {
    app_->AddTableRow(below ? true : false);
    [view_ setNeedsDisplay:YES];
}

- (void)OnCsvAddRow:(BOOL)above {
    app_->CsvAddRow(above ? true : false);
    [view_ setNeedsDisplay:YES];
}

- (void)OnCsvRemoveRow {
    app_->CsvRemoveRow();
    [view_ setNeedsDisplay:YES];
}

- (void)OnCsvAddColumn:(BOOL)right {
    app_->CsvAddColumn(right ? true : false);
    [view_ setNeedsDisplay:YES];
}

- (void)OnCsvRemoveColumn {
    app_->CsvRemoveColumn();
    [view_ setNeedsDisplay:YES];
}

// The JSON member, element and rename handlers left on 2026-11-30 with
// the JSON menu: the rendered tree is a view, and a .json is edited in the
// source view, where the shared byte bodies run.

- (void)OnRemoveTableRow {
    app_->RemoveTableRow();
    [view_ setNeedsDisplay:YES];
}

- (void)OnAddTableColumn:(BOOL)right {
    app_->AddTableColumn(right ? true : false);
    [view_ setNeedsDisplay:YES];
}

- (void)OnRemoveTableColumn {
    app_->RemoveTableColumn();
    [view_ setNeedsDisplay:YES];
}

- (void)OnSplitTableCell {
    app_->SplitTableCell();
    [view_ setNeedsDisplay:YES];
}

- (void)OnAlignTableColumn:(int)mark {
    app_->AlignTableColumn(mark);
    [view_ setNeedsDisplay:YES];
}

- (void)OnRemoveTable {
    app_->RemoveTable();
    [self toolbarSync];
    [view_ setNeedsDisplay:YES];
}

- (void)OnIndent {
    app_->controller().Indent();
}

- (void)OnOutdent {
    app_->controller().Outdent();
}

- (void)OnToggleBold {
    app_->ToggleBold();
    [view_ setNeedsDisplay:YES];
    [self toolbarSync];
}

- (void)OnToggleItalic {
    app_->ToggleItalic();
    [view_ setNeedsDisplay:YES];
    [self toolbarSync];
}

- (void)OnToggleCode {
    // The shared controller body (family 3), fenced whole line
    // branch included: the mac menu item gains the code block shape
    // instead of carrying a second body.
    app_->controller().ToggleCode();
    [view_ setNeedsDisplay:YES];
}

// Cmd+K opens the link dialog. The document only changes when there is
// a selection and the destination is not empty; a cancel, an empty
// destination or no selection changes nothing (text guide, links on a
// selection).
- (void)OnToggleLink {
    const bool hadSelection = !app_->selection().Empty();

    NSAlert* alert = [[NSAlert alloc] init];
    [alert setMessageText:@"Insert Link"];
    [alert setInformativeText:@"The destination of the link."];
    [alert addButtonWithTitle:@"Insert"];
    [alert addButtonWithTitle:@"Cancel"];

    NSTextField* urlField =
        [[NSTextField alloc] initWithFrame:NSMakeRect(0, 0, 264, 24)];
    // A selection that is exactly a link shows its destination, so the
    // dialog edits the link instead of retyping it (guide rule 6).
    std::string existing;
    if (LinkDestinationAt(app_->buffer(), app_->selection(), &existing) &&
        !existing.empty()) {
        [urlField setStringValue:[NSString stringWithUTF8String:existing.c_str()]];
    }
    [alert setAccessoryView:urlField];

    [alert beginSheetModalForWindow:window_
                  completionHandler:^(NSModalResponse response) {
        const char* entered = [[urlField stringValue] UTF8String];
        const std::string url = entered ? entered : "";
        if (response != NSAlertFirstButtonReturn || url.empty() ||
            !hadSelection) {
            return;
        }
        // The alert is the port's dialog; the insert is the shared
        // controller body (family 3), whose completion notification
        // runs OnTextChanged.
        app_->controller().ToggleInlineLink(url);
        [view_ setNeedsDisplay:YES];
    }];
}

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------

// Writes the document to the given path.
- (BOOL)writeToPath:(const std::string&)path {
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    if (!file) {
        [self reportError:@"The file could not be saved."];
        return NO;
    }
    const std::string text = app_->TextForSaving();
    file.write(text.data(), static_cast<std::streamsize>(text.size()));
    file.close();
    return YES;
}

// Sets the zoom factor, and stores it for the next launch.
// The zoom goes through the view, which keeps the anchor point where
// it was (zoom guideline 1.3 and 2.3).
- (void)setZoom:(float)factor {
    [view_ zoomTo:factor];
}

- (void)setZoom:(float)factor quietly:(BOOL)quiet {
    quietZoom_ = quiet;
    [view_ zoomTo:factor];
    quietZoom_ = NO;
}

// The zoom landed somewhere: the window keeps the value, so the next
// settings write saves it.
- (void)zoomDidChange:(float)factor {
    zoom_ = factor;
    settings_.settings().zoomFactor = factor;
    if (quietZoom_) return;
    [zoomHud_ showPercent:(NSInteger)lroundf(factor * 100.0f)];
}

// Shows an error to the user.
// Says that something worked.
- (void)reportMessage:(NSString*)message {
    NSAlert* alert = [[NSAlert alloc] init];
    [alert setMessageText:message];
    [alert addButtonWithTitle:@"OK"];
    [alert runModal];
}

- (void)reportError:(NSString*)message {
    NSAlert* alert = [[NSAlert alloc] init];
    [alert setMessageText:message];
    [alert addButtonWithTitle:@"OK"];
    [alert runModal];
}

// Reports what an office operation did.
- (void)reportInfo:(NSString*)message {
    NSAlert* alert = [[NSAlert alloc] init];
    [alert setMessageText:message];
    [alert addButtonWithTitle:@"OK"];
    [alert runModal];
}

// The compatibility report as alert text: one "- feature: detail" line
// per dropped or approximated feature. Empty when there was nothing to
// report.
- (NSString*)compatNotesText:(const office::CompatReport&)report {
    return [NSString stringWithUTF8String:
                         office::CompatNotesText(report).c_str()];
}

@end

// The program entry point.
//
// The app does not own a nib, so the delegate is created here and the
// application is run with it.
int main(int argc, const char* argv[]) {
    (void)argc;
    (void)argv;

    @autoreleasepool {
        // The breadcrumbs name each stage of the start-up, so a launch
        // that dies before the window appears can be read back from
        // ~/Library/Logs/MarkDownIt/crash_trace.log.
        platform::TraceMac("main enter");
        // A crash writes its backtrace to the same log, so the next
        // report names the code that faulted.
        platform::InstallCrashHandler();

        NSApplication* application = [NSApplication sharedApplication];
        [application setActivationPolicy:NSApplicationActivationPolicyRegular];

        MdAppDelegate* delegate = [[MdAppDelegate alloc] init];
        [application setDelegate:delegate];
        platform::TraceMac("the delegate is assigned and the run loop starts");
        [application run];
    }
    return 0;
}
