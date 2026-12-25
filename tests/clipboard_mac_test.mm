#include "gtest_lite.h"
#include "macos/clipboard_mac.h"

#import <AppKit/AppKit.h>

TEST(ClipboardMac, RichCopyWritesRtfWithTheSameFormatting) {
    platform::Clipboard clipboard;
    NSPasteboard* pasteboard = [NSPasteboard generalPasteboard];
    [pasteboard clearContents];

    ASSERT_TRUE(clipboard.SetTextAndHtml(
        "Bold plan", "**Bold plan**", "<p><strong>Bold plan</strong></p>"));

    EXPECT_EQ(std::string([[pasteboard stringForType:NSPasteboardTypeString]
                           UTF8String]), "**Bold plan**");
    EXPECT_TRUE([[pasteboard types]
        containsObject:@"com.olebhartvigsen.markdownit.markdown"]);
    EXPECT_TRUE([[pasteboard types] containsObject:NSPasteboardTypeHTML]);
    EXPECT_TRUE([[pasteboard types] containsObject:NSPasteboardTypeRTF]);

    NSData* rtf = [pasteboard dataForType:NSPasteboardTypeRTF];
    ASSERT_TRUE(rtf != nil);
    NSDictionary* attributes = nil;
    NSAttributedString* rich = [[NSAttributedString alloc]
        initWithRTF:rtf documentAttributes:&attributes];
    ASSERT_TRUE(rich != nil);
    NSString* richText = [[rich string]
        stringByTrimmingCharactersInSet:[NSCharacterSet newlineCharacterSet]];
    EXPECT_EQ(std::string([richText UTF8String]), "Bold plan");

    NSFont* font = [rich attribute:NSFontAttributeName
                           atIndex:0
                    effectiveRange:nil];
    ASSERT_TRUE(font != nil);
    const NSUInteger traits =
        [[NSFontManager sharedFontManager] traitsOfFont:font];
    EXPECT_TRUE((traits & NSBoldFontMask) != 0);
}
