# MarkDownIt 0.2.3

This release repairs the download path and brings the current Windows and macOS
builds into one release.

## New

- Paste as Markdown for AI answers and other copied Markdown.
- Copy with Formatting, with a rich HTML copy for Word and mail clients and a plain text fallback.
- Syntax highlighting for common fenced code languages.
- A two-pane Settings window on Windows and macOS.
- A macOS arm64 app bundle alongside the Windows installers.

## Improvements

- Better caret placement and keyboard behavior while editing.
- More complete native SVG rendering and interaction.
- More reliable Mermaid layout and labels.
- Word and PDF exports now have a realistic AI-document regression test that checks text, a table, a formula and a link with independent readers.

## Packaging

- Windows x64 and Arm64: MSI and MSIX.
- macOS arm64: zip with `MarkDownIt.app` and a first-run note.

The direct MSI and MSIX files are not signed. The Microsoft Store re-signs an
MSIX during certification, but GitHub downloads and the MSI can show a warning.
The macOS app is ad hoc signed and not notarized, so follow the included
first-run note.

## Privacy

MarkDownIt does not upload document contents or paths. Anonymous usage statistics
are on by default and can be turned off in Settings > Privacy. See `PRIVACY.md`.
