#pragma once
#include <cstdint>
#include <string>

struct Document;

#ifdef _WIN32
#include <windows.h>
#else
// Forward-declare for non-Windows test compilation.
typedef void* HWND;
#endif

// Custom clipboard format name for lossless markdown copy/paste.
extern const char* kMarkdownFormatName;

// Copy the selection to the clipboard in two formats:
// 1. Custom "MarkDownIt Markdown" format (raw UTF-8 markdown)
// 2. CF_UNICODETEXT (same markdown, as wide string)
bool ClipboardCopy(HWND hwnd, const std::string& utf8);

// The public plain-text flavor of Copy with Formatting. Raw Markdown is
// required because web editors receive text/plain and cannot read the private
// MarkDownIt flavor. The visible text is the fallback for an empty source range.
std::string FormattedClipboardPlainText(const std::string& visibleText,
                                        const std::string& markdown);

// Copy the selection with an HTML representation for rich-text consumers.
// The public text flavor is Markdown for browser editors, while HTML/RTF keep
// formatting for Word and other rich-text consumers. Existing Copy continues
// to publish the visible text in its normal text flavor.
bool ClipboardCopyFormatted(HWND hwnd, const std::string& text,
                            const std::string& markdown,
                            const std::string& html);

// Cut: copy then return the selected range so the caller can delete it.
// Returns the selected text, or empty if nothing selected.
bool ClipboardCut(HWND hwnd, const std::string& utf8);

// Paste: read CF_UNICODETEXT only, normalize line endings and escape Markdown.
// Ignore custom formats, HTML, RTF and objects, even if no text is available.
// Returns text for insertion, or empty for a no-op.
std::string ClipboardPaste(HWND hwnd);

// Paste for structural conversion: returns the escaped text for insertion
// and the raw unescaped text (tabs and quotes intact) via rawOut, so an
// Excel-style payload can be converted before escaping is applied.
std::string ClipboardPasteRaw(HWND hwnd, std::string* rawOut);

// Removes control bytes from clipboard text. Tabs survive as text; LF survives
// only when keepNewlines is true.
std::string FilterClipboardControlChars(const std::string& text,
                                        bool keepNewlines);

// Read normalized plain text without escaping Markdown. This is the explicit
// Paste as Markdown path; normal Paste continues to use ClipboardPasteRaw.
std::string ClipboardPasteMarkdown(HWND hwnd);

// Render the selected source range as an HTML fragment. The source range is
// intersected with parsed inline spans, so hidden Markdown delimiters are not
// copied into the result. Selection positions are UTF-8 byte offsets.
std::string MarkdownSelectionToHtml(const Document& document,
                                    uint32_t start, uint32_t end);

// The CF_HTML byte payload used by Windows. The public helper is shared so its
// offsets and fragment markers are checked on every runner.
std::string HtmlClipboardPayload(const std::string& fragment);

// Convert a simple HTML fragment to Markdown.
// Handles: headings, bold, italic, code, links, lists, blockquotes.
// Anything else degrades to plain text.
std::string HtmlToMarkdown(const std::string& html);

// Escape markdown metacharacters in plain text so a pasted
// asterisk does not become emphasis.
std::string EscapeMarkdown(const std::string& text);

// Line ending normalizers shared by the platform stores. The Windows
// clipboard and the mac pasteboard ride them in opposite directions.
std::string NormalizeToCrlf(const std::string& text);
std::string NormalizeToLf(const std::string& text);
