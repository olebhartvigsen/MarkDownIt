// The macOS clipboard.
//
// The Windows build talks to the Win32 clipboard directly. This one goes
// through NSPasteboard, which is the only clipboard on macOS.
//
// The pasteboard is main thread only, so every call here asserts that it
// runs on the main thread. A background thread that wants the clipboard
// has to hop to the main thread first, which is the same rule the
// Windows build follows with its own message loop.

#include "clipboard_mac.h"

#include "clipboard.h"

#import <AppKit/AppKit.h>
#import <Foundation/Foundation.h>

#include <string>

namespace platform {

namespace {

// The general pasteboard, which is where text goes.
NSPasteboard* GeneralPasteboard() {
    return [NSPasteboard generalPasteboard];
}

// The pasteboard type that carries the raw markdown.
//
// The Windows build puts the raw markdown on the clipboard under a
// format of its own, next to the plain text, so a copy of a table keeps
// its table. The pasteboard type is the macOS version of that format.
NSString* MarkdownPasteboardType() {
    return @"com.olebhartvigsen.markdownit.markdown";
}

}  // namespace

Clipboard::Clipboard() = default;

Clipboard::~Clipboard() = default;

std::string Clipboard::GetText() const {
    NSString* text = [GeneralPasteboard() stringForType:NSPasteboardTypeString];
    if (!text) return std::string();
    return std::string([text UTF8String]);
}

bool Clipboard::SetText(const std::string& text) {
    NSPasteboard* pasteboard = GeneralPasteboard();
    [pasteboard clearContents];

    // NSString wants a nil terminated UTF-8 string. The text comes from
    // the document, which never has an interior null, but the copy is
    // cheap and the guarantee is worth having.
    NSString* value = [[NSString alloc] initWithBytes:text.data()
                                                length:text.size()
                                              encoding:NSUTF8StringEncoding];
    if (!value) return false;
    [pasteboard setString:value forType:NSPasteboardTypeString];

    // The raw markdown goes on the pasteboard under its own type as
    // well, so the copy keeps the structure the text alone would lose.
    [pasteboard setString:value forType:MarkdownPasteboardType()];
    return true;
}

bool Clipboard::SetTextAndHtml(const std::string& text,
                               const std::string& markdown,
                               const std::string& html) {
    const std::string publicText =
        FormattedClipboardPlainText(text, markdown);
    NSString* value = [[NSString alloc] initWithBytes:publicText.data()
                                                length:publicText.size()
                                              encoding:NSUTF8StringEncoding];
    NSString* markdownValue = [[NSString alloc] initWithBytes:markdown.data()
                                                        length:markdown.size()
                                                      encoding:NSUTF8StringEncoding];
    NSString* htmlValue = [[NSString alloc] initWithBytes:html.data()
                                                     length:html.size()
                                                   encoding:NSUTF8StringEncoding];
    if (!value || !markdownValue || !htmlValue) return false;

    // AppKit consumers such as Word prefer RTF on NSPasteboard. HTML alone is
    // handled by browsers and some paste destinations, but Word for Mac can
    // choose the plain string and lose the formatting. Build RTF from the same
    // HTML so plain text, HTML, RTF and our raw-Markdown fallback all describe
    // one copy operation.
    NSError* attributedError = nil;
    NSData* htmlData = [htmlValue dataUsingEncoding:NSUTF8StringEncoding];
    NSAttributedString* attributed = [[NSAttributedString alloc]
        initWithData:htmlData
             options:@{NSDocumentTypeDocumentAttribute: NSHTMLTextDocumentType,
                       NSCharacterEncodingDocumentAttribute: @(NSUTF8StringEncoding)}
  documentAttributes:nil
               error:&attributedError];
    if (!attributed || attributedError) return false;
    NSError* rtfError = nil;
    NSData* rtf = [attributed dataFromRange:NSMakeRange(0, attributed.length)
                          documentAttributes:@{NSDocumentTypeDocumentAttribute:
                                                   NSRTFTextDocumentType}
                                       error:&rtfError];
    if (!rtf || rtfError) return false;

    NSPasteboard* pasteboard = GeneralPasteboard();
    [pasteboard clearContents];
    const bool plainOk = [pasteboard setString:value
                                       forType:NSPasteboardTypeString];
    const bool markdownOk = [pasteboard setString:markdownValue
                                          forType:MarkdownPasteboardType()];
    const bool htmlOk = [pasteboard setString:htmlValue
                                      forType:NSPasteboardTypeHTML];
    const bool rtfOk = [pasteboard setData:rtf forType:NSPasteboardTypeRTF];
    return plainOk && markdownOk && htmlOk && rtfOk;
}

bool Clipboard::HasText() const {
    return [GeneralPasteboard() stringForType:NSPasteboardTypeString] != nil;
}

}  // namespace platform
