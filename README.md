# MarkDownIt

MarkDownIt is a native Markdown viewer and editor for Windows and macOS. One
codebase provides a Win32 app with Direct2D/DirectWrite and a macOS app with
Core Graphics/Core Text. There is no Electron shell, .NET runtime, account or
cloud document service.

## What it does

- Opens Markdown and edits it in a rendered view while keeping plain Markdown on disk.
- Provides source view, find and replace, outline navigation, undo and redo, tables, zoom and line numbers.
- Opens `.csv` files as read-only tables and `.json` files as a structured, read-only tree.
- Imports Word `.docx`, and exports Word and PDF.
- Draws flowchart, pie, sequence, Gantt and state Mermaid diagrams locally.
- Highlights fenced code for JSON, C/C++, C#, Java, JavaScript/TypeScript, Python, shell, PowerShell and SQL.
- Offers explicit Paste as Markdown and Copy with Formatting commands for AI-generated text.
- Works with local files and remote images. Remote image URLs are fetched by the platform image service.

Syntax limitations are reported in the app or in the relevant reference guides.

## Download

Get the latest Windows MSI or MSIX and the macOS arm64 app bundle from the
[releases page](https://github.com/olebhartvigsen/MarkDownIt/releases/latest).
The macOS bundle is ad hoc signed and not notarized. It includes a first-run
note.

## Privacy

MarkDownIt sends no document contents, file path or file title. At launch it can
send one anonymous `app_start` event to Aptabase. This is enabled by default and
can be turned off in Settings > Privacy. See [PRIVACY.md](PRIVACY.md).

## Build

MarkDownIt needs CMake 3.20 or later. Windows uses Visual Studio 2022 and the
Windows 10 SDK. macOS uses CMake and the Xcode toolchain on Apple Silicon.

Windows:

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
```

macOS:

```bash
cmake -S . -B build-mac -DCMAKE_BUILD_TYPE=Release
cmake --build build-mac --target MarkDownItMac
```

## Mermaid

Mermaid fences are parsed and drawn by MarkDownIt itself. There is no browser or
JavaScript engine. Supported kinds are flowcharts, pie charts, sequence diagrams,
Gantt charts and a flat subset of state diagrams. Unsupported syntax falls back
to a source block.

## License

MIT. See [LICENSE](LICENSE).
