# Platform parity ledger

Which features and sources differ between the Windows and macOS ports,
and why. Three checkers read this file:

- `tools/check_parity_ledger.py` holds the table below against the
  build: a difference without a row fails, and a row that names a file
  or surface that no longer exists fails.
- `tools/check_command_coverage.py` holds the command tables against
  `src/ribbon.xml` and the mac menu and toolbar.
- `tools/check_sources_listed.py` reads the unbuilt list at the end.

## Standing differences

| Source or feature | Windows | macOS | Reason |
|---|---|---|---|
| Text layout engine (`src/textlayout_dwrite.cpp` against `src/textlayout_coretext.cpp`) | exe and tests | core and tests | One engine per platform behind `src/textlayout.h`. |
| SVG document (`src/svgdoc.cpp`) | exe and tests | not built; the document renderer paints through the shared reader `src/macos/svg_mac.cpp` | The DirectWrite SVG path is Windows side. The reader `svg_mac.cpp` is shared and lives under `src/macos/` for historical reasons. |
| Window chrome | ribbon, `src/ribbon.xml` | native menu and toolbar, `menu_mac.mm` and `toolbar_mac.mm` | The platform UI guidelines: `ribbon-menu-guidelines.md` on Windows, `macos-native-chrome.md` on macOS. |
| Document renderer (`src/document_renderer.cpp`) | built and wired: the exe draws through it and `src/renderer.cpp` is the shell around it | the mac app and the mac tests draw through it | Plan 2.2 slice 10. One body for both ports: the class names no platform graphics type, and the Windows shell keeps only the clip, the target hand off, the pinned band, the print layout and its image size cache. The one frame body is the class, so there is no renderer pair left to keep in step. |
| SVG fence rasterizer (`platform::SvgRaster`, `src/svgscene.h`) | `platform::WinSvgRaster` in `src/windows/svg_raster_win.cpp`, over the Direct2D scene `src/svgdoc.cpp` | `src/macos/svg_raster_mac.cpp` over the shared reader `src/macos/svg_mac.cpp` | Two rasterizers, one interface. The appearance remap, the cache and the link boxes are shared in the document renderer; only parsing and drawing are the platform's. |
| Image service (`platform::ImageSource`, `src/imagerender.h`) | `platform::WinImageSource` in `src/windows/image_source_win.cpp`, a blocking decode over `ImageHelper` | `src/macos/image_source_mac.h` over the asynchronous `ImageCache` | The fetch is platform-owned: the mac prefetches off the paint thread and asks for a relayout when a picture arrives, the Windows decode answers inside the call. The renderer asks one interface for a size and a bitmap. |
| QA trace (`src/qa_strings.cpp`, `src/windows/qa_trace_win.cpp`) | the renderer writes through `platform::QaTraceLine` | the document renderer formats the probe and block lines | Plan 2.2 slice 10: the strings read the shared layout records, so they live beside them. The one thing the trace adds is the log file, which is the platform's. `PinnedHeaderHeightForQA` stays on both shells. |
| Settings store | registry, `src/settings_win.cpp` | JSON under Application Support, `src/macos/settings_mac.cpp` | Platform convention. The `AppSettings` struct and the recent-files logic are shared in `src/settings.cpp`. |
| Clipboard | Win32 handles, `src/clipboard_win.cpp` | NSPasteboard, `src/macos/clipboard_mac.mm` | Platform convention. The interface, the escaping, the HTML converter and the line ending normalizers are shared in `src/clipboard.cpp`. |
| Usage telemetry transport | WinHTTP, `src/windows/telemetry_win.cpp` | `NSURLSession`, `src/macos/telemetry_mac.mm` | An HTTP stack is genuinely per platform: WinHTTP is an OS component on Windows and NSURLSession is part of Foundation on macOS, and neither builds on the other. Everything else is shared: the payload and the send (`src/analytics.*`), the one seam (`platform::TelemetrySink`, `src/platform/seams.h`), the opt-out setting and the decision to send. The OS version differs with the platform too (RtlGetVersion, because GetVersionEx lies without a manifest, against `NSProcessInfo`); the app version comes from `src/app.rc` on both. |
| File watch | a poller thread and `WM_USER_RELOAD`, `src/filewatch.cpp` | an `NSTimer` on the main run loop, `src/macos/filewatch_mac.cpp` | The poll is platform work, and the two differ in thread model. The policy that reads the stamp is shared in `src/filewatch_model.h` (`file-watch.md`), so both windows reload at the same moment and ask the same question. |
| Find bar | `src/findbar.cpp`, plus `findbar_window_test.cpp` | `src/macos/findbar_mac.mm` | A real Win32 window belongs on Windows. The navigation itself is the shared `FindBarModel` and both suites test it. |
| Legacy Mermaid entry points (`src/mermaid.cpp`, `mermaidlayout.cpp`, `diagramcache.cpp`) | Windows tests only | not built | Kept while `mermaid_legacy_test.cpp` moves to the shared engine. |
| Content width cap (`LayoutMetrics::maxContentWidth`) | applied; the shell sets the mode from its settings | the class applies it too, but the mac shell pins mode 3 (full pane), so no mac command runs the modes | `theme.h` says the mac renderer follows the pane width; `DocumentRenderer` takes the cap from the shell's mode, defaults to full pane, and centres a capped column. The width commands below stay Windows only. |
| Printing | the modern dialog first: the Windows.Graphics.Printing contract in `src/print_winrt.cpp` (dialog preview fed page by page, final job as D2D command lists), with the classic `PrintDlg` in `src/print_win.cpp` as the fallback behind `MARKDOWNIT_NO_MODERN_PRINT=1` or a contract that cannot open | `src/macos/print_mac.mm`: an `NSPrintOperation` over a page view, whose preview and Save as PDF live inside AppKit's panel | The panels, the preview sinks and the printer plumbing are platform chrome. The page model, the cut, the slice, the description-to-page rule (`PrintPageFromDescription`), the band painter (`PaintBandPage`) and the print-path PDF writer are shared (`src/layout/print_pages.*`, `src/layout/display_player.*`, `src/print_pdf.*`, `printing.md`); every layout walk stays on the window's thread, reached through the one shared build. Both ports feed a preview now: the dialogs differ in whose pane it is, AppKit's own against the system print dialog's. The interim standalone preview window `src/print_preview_win.*` was removed 2026-11-19. Both ports write the QA PDF (`MARKDOWNIT_QA_PDF`): the mac through `CGPDFContext`, Windows through the shared pdfio writer. |

| Dark appearance (`src/app.cpp`, `src/ribbon.cpp` against `src/macos/main_mac.mm`) | uxtheme ordinals, DWM frame attributes, the ribbon's undocumented property 2004, `DarkMode_Explorer` scrollbars | `NSApp.appearance`, `effectiveAppearance`, semantic colours | The mechanism is native chrome on both sides; the appearance *decision* is shared (`src/thememode.h`, `src/theme_model.h`) and the document palette is shared (`theme.h`). A window frame belongs to the OS, so this one forks by necessity, like the ribbon row above. |
| Appearance setting key | `ThemeMode` DWORD in the registry | `themeMode` in `settings.json` | The existing settings-store split; the `AppSettings` field and its meaning are shared. |

The Mermaid painters are one body for all five kinds. The pie, the state
diagram, the sequence diagram, the gantt chart and the flowchart paint through
`src/mermaid/painter.cpp` on both ports. The two Windows sequence and gantt
painters are deleted. Where those bodies disagreed with the shared painter, the
shared painter is authoritative by
decision, and the three differences are named here so a later reader does not
mistake them for drift: the sequence autonumber digits are 12 mermaid units, not
the Windows 16 DIP; the sequence activation outline is the palette activation
stroke `#666666`, not the fill colour; the gantt section titles are bold, not
regular weight.

The flowchart landed last (plan 2.2, slice 6, 2026-11-28). Its Windows body,
`Renderer::DrawMermaidBlock`, and its three helpers are deleted, and both ports
now call `platform::PaintMermaidDiagram`. The shared painter's flowchart body is
the Windows one, moved rather than replaced: the lane title, the edge and node
label boxes (the body line box at the page zoom, passed in as
`labelLineBoxEm`), the 6 point arrow head and the 220 point edge label clip are
the Windows geometry. The mac body drew those four differently, so the mac
flowchart now draws the Windows picture. The comparison found the split the
plan's own prose had denied, and this paragraph replaced the one that claimed
all five kinds were shared while the flowchart arm had never moved.

The text painters are one body as well (plan 2.2, finished 2026-11-27). Both
renderers draw through `platform::RenderTarget`, and a laid out block is a
`platform::TextLayout` handle on both ports: the caret cache no longer holds a
native layout, so `layoutcache.h` names no platform type. `platform::TextLayout`
answers the caret's own questions (`LineCount`, `LineHeightAt`,
`LineTextRange`, `HitTestPoint`, `CaretAtOffset`) in UTF-16 code units of the
block, the unit both platforms lay out in, and each block answers from its own
text object: `DWriteTextLayout` through the DirectWrite queries in
`src/textlayout_dwrite.cpp`, `CgTextLayout` from its CTLines, and the portable
block from the line records it carries, which is what the fake engine and the
tests use. `tools/check_painter_seam.py` counts the platform graphics names in
each painter: both baselines are 0 (2026-11-28), down from 127 on Windows when
the count began. Text, metrics and block layouts all reach the painter through
the seam: `TextEngine::FontBox` answers a face's own metrics, `BuildBlock`
builds a role block from a `BlockStyle`, `MeasureText` answers a label
measure, and `FontFamilies` answers the platform's list, so the renderer holds
`FontSpec` and `BlockStyle` values and no format or factory handle. The cache
itself is both editors' now: the mac renders one record per drawn block and
per table cell from its own walk and asks the shared cache in UTF-16, so the
mac editor no longer keeps a caret model of its own (plan 2.2, slice 8's
record adoption, 2026-11-28).

### Decisions that shape parity, 2026-11-28

The repo owner settled eight questions the port alignment plan had left open:
five for slices 6 to 10 on 2026-11-28, and three more the same day for the
Windows frame adoption (the wash geometry, the selection layer order and the
selection ownership). They are decisions, not options, and this table is their
record beside the code they govern. The plan's own entry (2.2, "The five owner decisions") gives
the longer reasoning.

| Decision | Ruling | Why it was asked |
|---|---|---|
| Source view text inset | 16 points, the mac `codePad`, on both ports; the source view follows the code card's padding (slice 9) | Windows borrowed the table's `cellPadX` (13) and drew at that inset, the mac drew at the column edge and wrapped at `codePad`; one shared body had to pick one number, and picking either moved one port's text and column. |
| Source view selection | The renderer paints it in one paint pass on both ports; the mac view stops painting it from `content_view_mac.mm` (slice 9) | The mac view owned the selection layer and the Windows renderer owned its own, so sharing the source view would have pulled the AppKit view into the shared painter. |
| Search and marker wash geometry | The walk's measured lines answer the highlight rectangles on both ports; `platform::DWriteRangeSource` keeps the seam but the frame no longer asks it for washes (slice 10) | DirectWrite's hit test and the walk's own lines answer slightly different rectangles for the same range, so one body had to pick one geometry and the owner picked the measured one. |
| Selection layer order | One order, the display list's: the selection goes down before the inline code pills and above an opaque card or row, so a selection covering a code span sits under the pill on both ports (slice 10) | Windows painted the selection above the pill and the mac view painted it before the frame, below the pill; either order moves one port's pixels. |
| Selection ownership | The frame owns the selection on both ports: the shell hands the range and the colour to `DocumentRenderer`, which paints it with the washes and the pills | The mac view and the Windows renderer each painted their own copy of the wash; one owner keeps the layer order in one place. |
| Words and chips raster path | The display list owns the surface and the overlays run above it, the same rule the card and the table already carry (slice 10) | Windows drew a cell through one `DrawLayout`, the mac through `DrawText` per run with its own chips; choosing either path moves pixels on the port that loses its own. |
| Caret record index space | UTF-16; the seam's caret methods already speak UTF-16, so the mac converts at the boundary rather than the cache converting (slice 8) | The mac record maps rendered UTF-8 bytes and `LayoutCache` reads UTF-16 units, and either side could have been the one to convert. |
| Offset rectangles for centred and right-aligned cells | Prove first: a test compares the two models' rectangles for centred and right-aligned cells and must be green before the record adoption lands; if it cannot be green, report the measured difference instead of adopting on trust (slice 8) | The two models agreed on plain and left-aligned text and nobody had compared an aligned cell, where a centred header cell's caret would expose a wrong rectangle. |

The proof, `DocumentRenderer.CaretRectsAgreeForAlignedCells` (2026-11-28), compared
the two models and found a difference: the mac `OffsetToRect` added no alignment
offset, so a centred or right-aligned cell's caret sat at the cell's left edge
while its glyphs were painted aligned. A 100 point column with an 8 point line
measured 46 points of difference for centre and 92 for right. The mac model now
places the line with the cell's `ColumnAlign`, the rule the painter and the
range rectangles already used, and the test is green. The shared model needed
no change.

The source view's geometry is one rule now: `SourceViewInset` and
`SourceViewTextWidth` in `src/blocktext.h`. Windows's inset moved from 13 to
16 and the mac's text moved from the column edge to 16 points inside it, so the
source view's pixels move once on each port by decision. Both ports now produce
the same caret record: the mac builds one `BlockLayout` per drawn block and per
table cell from its walk and hands the shared cache its UTF-16 map, so the
source view's caret, the hits and the selection all read one model. The entry
itself is built by one function, `caret::Record` in `src/caretrecords.h`, and
the class fills it in the append pass (`SetCaretRecords` lets a shell hand in
its own), so the record shape is not a mac spelling either (2026-11-28).

## Decisions that shape parity, 2026-11-29

The repo owner answered the three open questions of the editable CSV and JSON
plan (`.hermes/plans/completed/2026-11-29_170614-editable-csv-and-json.md`) on this date.
They are decisions, not options, and two of the three are parity rulings, so
they are recorded here beside the code they govern.

| Decision | Ruling (the owner's wording) | Where it lives |
|---|---|---|
| D6 The editable source view | "the SOURCE VIEW MUST BE EDITABLE ON BOTH PLATFORMS. The mac has no editable source view today, so this is a real new feature on mac, not a parity tweak: the same shared editing model, one implementation, both shells." | One route and two bodies in `src/documentcontroller.*`: `RouteForTextInput` answers what a keystroke does, and `InsertSourceText`, `DeleteSourceText` and `InsertReturn` are the byte bodies. Both shells (`src/app.cpp`, `src/macos/app_mac.cpp`) ask the route, so there is no second mac editor and no standing difference for the source view. `tests/source_view_typing_test.cpp` runs on both runners. |
| D7 Return in a CSV cell | "Return in a CSV cell is REFUSED. Keep today's behaviour and make sure a test says so, including the multi line quoted cell, which stays readable but not typable." | `DocumentController::InsertReturn`; the row `CsvEdit.ReturnIsRefusedInACellAndAQuotedBreakStaysReadable` runs on both runners. |
| D9 A new JSON member's place | "a new JSON member is placed AFTER THE LAST member, which is what the code does today; record it as decided rather than assumed." | `jsonedit::AddToList`'s append, built in slice 6. Placement is a decision, so a later change to sorted order is a decision to reopen, not a cleanup. |
| D11 A bare key's saved spelling | "keep what the code does, the file is written as valid JSON with quoted keys." A bare key is accepted on the way in (D10) and canonicalised on the way out. | `json::Parse`'s bare-key tolerance plus the pretty body; a save writes quoted keys on both ports. |
| D12 A line break in a CSV cell | Paste and the source view remain the only ways in; no Ctrl+Enter and no cell editor. | `DocumentController::InsertReturn` refuses Return; `csvedit::PasteLines` and the source view are the two entry points, both shared. |
| D13 A JSON value kind picker | Decided against: typing already covers the seven kinds and a picker would add a surface to maintain. | No picker. When the add commands existed they wrote `null` and the caret named the value. Both the picker and the add commands are gone since 2026-11-30, when JSON editing moved to the source view. |

## Decision that reverses L4, 2026-11-30

The owner reversed the JSON menu decision in one sentence: "the JSON rendered
view stays a view; if the reader chooses to edit a JSON file, the editing
takes place in the JSON SOURCE VIEW, not in the rendered tree. And therefore
the JSON menu is removed."

The shared answer is one predicate and one route, both in
`src/documentcontroller.*`:

- `DocumentController::EditsInSourceView` is true for a `.json` kind; both
  mode switches (`AppWindow::SetEdit`, `mdAppDelegate -OnToggleEditMode`)
  ask it and put the document in the source view.
- `DocumentController::RouteForTextInput` answers `kNone` for a `.json`
  while the rendered tree is on screen, so the tree has no text body at all.
  `kSource` is the answer in the source view.

The ribbon group and the mac menu are gone, with `JsonAddMember`,
`JsonRemoveMember`, `JsonAddElement`, `JsonRemoveElement`, `JsonRenameKey`
and `JsonFold`. The fold marks on the tree are the tree's own click target,
not a command. There is no standing platform difference left in this area,
so this section is a decision record, not a ledger row.

The file watch needs no parity row for the new kinds: the policy in
`src/filewatch_model.h` reads the buffer's dirty flag and not the file kind, so a
CSV or JSON edit asks the same question a markdown edit asks. The row that pins
it, `FileWatch.AnUnsavedCsvOrJsonEditAsksLikeAMarkdownEdit` in
`tests/filewatch_model_test.cpp`, runs on both runners: an unsaved cell edit and
an unsaved value edit each ask, and a saved one reloads.

## Hit targets that exist only on screen

One rule governs every target that exists only as pixels drawn from the
document: a table's column filter button, a JSON fold mark, a link inside a
diagram. Such a target is live only while the document is the thing on
screen. `commands::DocumentHitTargetsLive` (`src/commandstate.h`) is that
rule, and both click paths ask it before they run a document hit test:
`AppWindow::OnLButtonDown` (`src/app.cpp`) and `-mouseDown:` in
`src/macos/content_view_mac.mm`. It answers false on the welcome screen,
which holds no document even when the shell still has one loaded behind it,
and in the Windows source view, which replaces the rendered page with the
bytes.

The mac window keeps the buffer when the reader goes home, so a CSV or a
JSON file stays loaded behind the recent files. Before this rule,
`-mouseDown:` ran the welcome buttons and cards and then fell through to the
diagram links, the JSON fold marks and the table filter buttons, so a press
on an empty part of the home screen could open a filter menu for a table
that was not drawn. The welcome branch now ends the press, and each target
it owns asks the same predicate. The Windows branch already returned, and
its home screen normally clears the buffer, but the QA `welcome-dark` state
puts the screen over a loaded document, so its fold mark and filter button
guards ask the predicate too and the rule does not depend on which state
one shell happens to keep.

A target added to either click path later obeys this rule instead of copying
its neighbour: if the control is not drawn, the hit test must not run, and
`DocumentHitTargetsLive` is where that answer is kept.

## Commands: ribbon to mac menu

Every command the ribbon offers and the selector that carries it out
on the mac side. `tools/check_command_coverage.py` walks this table
against `src/ribbon.xml`, `menu_mac.mm` and `toolbar_mac.mm`. A new
ribbon command needs a row here or a row in the next section.

| Ribbon command | mac selector |
|---|---|
| cmdAbout | orderFrontStandardAboutPanel |
| cmdAddColumn | addColumnRight |
| cmdAddColumnLeft | addColumnLeft |
| cmdAddRow | addRowBelow |
| cmdAddRowAbove | addRowAbove |
| cmdCsvAddRow | csvAddRowBelow |
| cmdCsvAddRowAbove | csvAddRowAbove |
| cmdCsvAddColumn | csvAddColumnRight |
| cmdCsvAddColumnLeft | csvAddColumnLeft |
| cmdCsvRemoveColumn | csvRemoveColumn |
| cmdCsvRemoveRow | csvRemoveRow |
| cmdAlignCenter | alignCenter |
| cmdAlignLeft | alignLeft |
| cmdAlignRight | alignRight |
| cmdAssocMd | setAsDefaultReader |
| cmdBold | toggleBold |
| cmdBullets | toggleBullets |
| cmdClearFormat | clearFormat |
| cmdCode | toggleCode |
| cmdEditToggle | editMode |
| cmdExportDocx | exportWord |
| cmdExportPdf | exportPdf |
| cmdFind | findDocument |
| cmdHeading1 | setHeading1 |
| cmdHeading2 | setHeading2 |
| cmdHeading3 | setHeading3 |
| cmdImportDocx | importWord |
| cmdOpenInJsonEditor | openInJsonEditor |
| cmdIndent | indentBlock |
| cmdInsertTable | insertTable |
| cmdItalic | toggleItalic |
| cmdLink | toggleLink |
| cmdLineNumbers | toggleLineNumbers |
| cmdMark | toggleMark |
| cmdNew | newDocument |
| cmdNumbering | toggleNumbering |
| cmdOpen | openDocument |
| cmdOutdent | outdentBlock |
| cmdOutline | toggleOutline |
| cmdQuote | toggleQuote |
| cmdRecent | showRecents |
| cmdRedo | redo |
| cmdPrint | printDocument |
| cmdReload | reloadDocument |
| cmdRemoveColumn | removeColumn |
| cmdRemoveRow | removeRow |
| cmdRemoveTable | removeTable |
| cmdReplace | replaceInDocument |
| cmdSave | saveDocument |
| cmdSaveAs | saveDocumentAs |
| cmdSplitCell | splitCell |
| cmdStrike | toggleStrike |
| cmdTheme | toggleTheme |
| cmdUndo | undo |
| cmdViewSource | toggleSourceView |
| cmdWrap | toggleWrap |
| cmdZoomIn | zoomIn |
| cmdZoomOut | zoomOut |

`cmdLineNumbers` is the preference command the mac carries twice: Windows
has no settings dialog, so it is a ribbon toggle in the View group there,
while macOS has both the View-menu item and the checkbox in the settings
window. Both mac surfaces edit the same stored field, so they cannot
disagree, and the two ports store it as one shared field.

Usage statistics left the command table on 2026-11-30. The owner removed
the View item from both surfaces and kept the choice in the settings
surface; the mac settings window checkbox reads and writes the same stored
field (`analyticsEnabled`, the `AnalyticsEnabled` REG value and the JSON
bool). Windows has no settings window, so the value is read at launch and
there is no in-app surface to change it there; this is a gap the owner's
instruction assumed away, recorded here rather than invented.

## Commands without a mac counterpart

| Ribbon command | Reason |
|---|---|
| cmdWidthStandard | The mac renderer follows the pane width on purpose, see the width cap row above. The width modes live in `src/document_renderer.cpp` but no mac command runs them. |
| cmdWidth960 | Same as cmdWidthStandard. |
| cmdWidth1600 | Same as cmdWidthStandard. |
| cmdWidthFull | Same as cmdWidthStandard. |

## Mac commands without a ribbon counterpart

The mac menu is allowed to carry platform items. Every one of them is
listed here with its reason, so the set stays deliberate.

| mac selector | Reason |
|---|---|
| openSettings | The Windows app keeps the settings dialog under the File menu (`app.cpp`); the mac carries it in the application menu per platform convention. |
| closeDocument | The Windows frame closes through the title bar; the mac menu needs the item per the platform menu convention. |
| copy | Keyboard and context menu carry it on Windows; the mac menu convention lists it. |
| cut | Same as copy. |
| paste | Same as copy. |
| selectAll | Same as copy. |
| findNext | Part of the shared find bar on Windows; a menu item on macOS per platform convention. |
| findPrevious | Same as findNext. |
| importPdf | The Office bridge offers PDF import on macOS; the ribbon does not expose it yet. Promote with a row change when it does. |
| showHelp | No help system is shipped on Windows yet. |
| shareDocument | Share is a platform service with no Windows twin in this app. |
| toggleTabBar | The mac window has a tab bar setting with no Windows twin; the Windows frame uses the ribbon. |
| setBodyText | The Windows ribbon sets a heading but never takes one off, so the command has no ribbon twin. The mac format bar's style popup names Body Text directly, and the Blocks menu carries it. Give Windows a row when the ribbon grows one. |
| setHeading4 | The Windows ribbon offers levels 1 to 3; the mac menu and the format bar offer the six levels markdown has. Levels 4 to 6 stay reachable on Windows through Ctrl+4 to Ctrl+6, and the mac menu now gives them Cmd+4 to Cmd+6. |
| setHeading5 | Same as setHeading4. |
| setHeading6 | Same as setHeading4. |
| zoomReset | The Windows zoom resets through the width or zoom commands. |

## Deliberate wording and shortcut differences

`references/menu-review.md` confirms these as surface choices. They are
rows here so a later reader does not treat them as drift and "fix" one
side.

| Difference | Windows | macOS | Reason |
|---|---|---|---|
| Application menu | About and Set as Default Reader sit in the File menu | About, Settings, Set as Default Reader, Services, Hide, Hide Others, Show All and Quit sit in the MarkDownIt menu | The mac application menu is the platform's own, and its items stay in their standard places. |
| Shortcut modifier | Control | Command | The platform's own modifier, with the same letters, on every command that has a key on both sides. |
| Code | Ctrl+backtick | no key | Cmd+backtick is AppKit's window cycling, and taking it would break a system shortcut. The command is in the Format menu on both ports. |
| Zoom keys | Ctrl and plus, Ctrl and minus, Ctrl+0 for Actual Size, plus the keypad twins | Cmd and plus (also Cmd and equals), Cmd and minus, Cmd+0 | The same three commands under the platform modifier, each key a row of the command table (`src/commands.h`) and an alias for its keypad twin. No shell spells a zoom key out. |
| Find Next and Find Previous | buttons in the find bar | Edit > Find menu items with Cmd+G and Cmd+Shift+G | The Windows find bar is where the query is typed, so the steps live there. |
| Ribbon captions | Table, H1 to H3, Bullets, Numbering | Insert Table…, Heading 1 to 3, Bulleted List, Numbered List | The ribbon group label carries the missing word and the buttons are narrow; the mac menu has no group label above the item. |
| Home | Home tab > Documents | View > Home | Each window puts the way back to the recent page where its own chrome expects it. |
| Quick Access Toolbar | Save, Undo and Redo repeat on the QAT | the toolbar carries its own buttons | The ribbon guideline pairs a QAT with the ribbon; the mac toolbar is the equivalent surface. |
| Office submenu | four items flat in the File menu | File > Office submenu | The ribbon menu has the room; the mac File menu groups them by source. |

## The mac format bar

The mac window carries a format bar over the editable page
(`src/macos/format_bar_mac.mm`), described in macos-native-chrome.md.
It is chrome, not a command surface of its own: every control sends a
row of `src/commands.h` through the responder chain, and the Windows
ribbon in `ribbon.xml` keeps its own grouping of the same rows. The
shared side is the command table and `GetFormatState()`; nothing in the
bar decides what a command means.

## Tests built on one platform

The suites the Windows and macOS test exes do not share, and why.
tools/check_test_inventory.py compares the two `--list` outputs and
fails on a suite that exists on one side only without a row here. A
row whose pattern matches nothing on its platform is stale and fails.

| Test | Platform | Reason |
|---|---|---|
| FindBarWindow.* | windows | A real Win32 window test. The navigation itself is covered by the shared FindBarModel suite on both runners. |
| SvgDocReference.* | windows | The DirectWrite SVG scene is Windows only, see the svgdoc row above. |
| SvgDocTransform.* | windows | Same as SvgDocReference. |
| MermaidLegacy.* | windows | Kept while the legacy entry points migrate, see the legacy row above. |
| ClipboardPaste.* | windows | The paste priority rules of the Win32 clipboard, driven through a real window with forged custom formats. The shared markdown escaping and line endings have their own portable tests on both runners. |
| EmptyListMapping.DirectWritePlaceholderHasOneClickableCaret | windows | The DirectWrite caret landing rule of the Windows engine. The Core Text engine has its own TextEngineMac suite. |
| RendererWin.* | windows | The Windows renderer's selection wash twin driven through the walk engine seam with fake D2D and DWrite shims, so the real SDK surface stays in the test. The shared rect rule itself is portable and cross-checked from the mac side by DocumentRenderer reading the same walk records, plus the shared suites below. |
| ClearInlineFormatting.* | macos | The clear formatting tests run on macOS only today, although the Windows side carries the command. Move the file into the shared suite in plan Batch 4. |
| InlineMarkerRuns.* | macos | Same as ClearInlineFormatting. |
| TextEngineMac.* | macos | The Core Text engine behind the seam. |
| SeamConformance.DWriteEngineFollowsTheSeam | windows | The DirectWrite enrollment in the shared conformance grid, the twin of the Core Text row below. |
| SeamConformance.DWriteEngineDrawsALaidOutBlock | windows | The laid out block grid over the DirectWrite engine and the Direct2D target, the twin of the Core Text row below. |
| SeamConformance.CoreTextEngineFollowsTheSeam | macos | The Core Text enrollment in the shared conformance grid. The grid itself runs on both runners through the fake engine; the DirectWrite engine has its own row above. |
| SeamConformance.CoreTextEngineDrawsALaidOutBlock | macos | The laid out block grid over the Core Text engine and the Core Graphics target. The same block assertions run on both runners through the fake engine and the portable path. |
| SvgNativeMac.* | macos | The CoreGraphics SVG probes behind the same seam. |
| SvgInteractionWin.* | windows | The Win32 mouse, key, timer and edit-mode adapter tests exercise the hidden test host and the fake shell route. The shared SVG interaction suite and timer state tests run on both targets. |
| SvgInteractionMac.* | macos | The AppKit mouse, key, timer and edit-mode adapter tests exercise a synthesized NSEvent on the content view and a fake timer. The shared SVG interaction suite and timer state tests run on both targets. |
| DocumentRenderer.* | macos | The shared document renderer's layout arithmetic, compiled into the mac test target only. The Windows exe uses the same class; its shell is covered by the RendererWin suite above, and the portable rules (the source view pitch, the breaks) run on both runners in `tests/source_view_pitch_test.cpp`. |

## Sources built by no target

- `src/textlayout_generic.cpp`: the third, platform-neutral engine
  behind the same `textlayout.h` seam, for builds that have neither
  DirectWrite nor Core Text. No target compiles it: both test suites run
  on Windows or macOS, and 2.2 closed without a portable test target. The
  job it was kept for, a block with no platform engine behind it, now
  belongs to `platform::LineTextLayout` in `src/platform/seams.h`, which
  answers the caret's questions from the line records and is what the fake
  measurer builds. A later step can delete the file once the fake measurer
  covers the engine-level fallback too.
