#pragma once

// The macOS clipboard.
//
// A thin wrapper over NSPasteboard, so the rest of the app never touches
// AppKit for clipboard work and the behaviour can be tested with a fake.

#include <string>

namespace platform {

// Reads and writes plain text on the general pasteboard.
class Clipboard {
public:
    Clipboard();
    ~Clipboard();

    // The text on the clipboard, empty when there is none.
    std::string GetText() const;

    // Puts text on the clipboard, replacing what was there.
    // Puts the text on the pasteboard and reports whether the write
    // went through (text spec C3).
    bool SetText(const std::string& text);

    // Puts raw Markdown as the public plain-text flavor, plus lossless Markdown,
    // HTML and RTF. Markdown editors read text/plain without knowing the private
    // type, while rich consumers choose HTML or RTF. Regular Copy is unchanged.
    bool SetTextAndHtml(const std::string& text,
                        const std::string& markdown,
                        const std::string& html);

    // Whether the clipboard holds text.
    bool HasText() const;
};

}  // namespace platform
