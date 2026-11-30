# Menu review: the Windows ribbon and the mac menu bar

A review of every item each port shows, grouped by what the item does
rather than by platform, so a gap in one port shows up next to the item
it is missing. The surfaces are `src/ribbon.xml` with `src/ribbon.cpp`
on Windows, and `src/macos/menu_mac.mm` with `src/macos/main_mac.mm` on
macOS. The names, ids and selectors come from `src/commands.h`, the
enabled-state answers from `commands::RequirementsOf` and
`commands::Enabled` in `src/commandstate.cpp`.

The two surfaces are different on purpose. Windows wears a ribbon, its
groups are the platform's own, and a caption may be short because the
group label and the icon carry the rest. macOS wears the menu bar every
mac app wears, including the items AppKit places in the application
menu. Equal function with platform-appropriate presentation is the
goal, not identical pixels.

## How to read the table

The verdict column uses one of these six values:

| Verdict | Meaning |
|---|---|
| identical | The same name, shortcut and enablement on both surfaces. |
| same command, different wording | One command, two labels. The difference is either fixed below or kept on purpose, and the reason is in the findings. |
| Windows-only, justified | Windows shows an item the mac does not, and the difference is the platform's. |
| mac-only, justified | The mac shows an item Windows does not, and the difference is the platform's. |
| inconsistent, to be unified | A difference with no reason behind it. Phase 2 aligns it. |
| dead, to be removed | No handler, an always-false gate, a duplicate, or a document kind the app never opens. |

The enablement shorthand:

- `always`: no gate, the command answers on the welcome screen too.
- `doc`: needs an open document.
- `doc + edit`: needs an open document in edit mode.
- `markdown + edit`: a markdown document in edit mode, and the caret
  not inside a code block or a diagram.
- `in table`: the caret is in a markdown table and the table allows the
  operation.
- `csv grid`: a CSV table document in edit mode with the caret in the
  grid.

## File

| Item as seen | Command id | Windows location | mac location | Enablement | Verdict |
|---|---|---|---|---|---|
| New | New | File menu > File group, and the QAT default is Save only | File > New | always | identical |
| Open… | Open | File menu > File group | File > Open… | always | identical |
| Home / Open Recent | ViewRecent | Home tab > Documents | View > Home, plus File > Open Recent (dynamic items from `openRecentItem:`) | always | inconsistent placement, see L1 |
| Reload | Reload | File menu > File group | File > Reload | doc | identical |
| Close | Close | none; the title bar closes the window | File > Close | doc | mac-only, justified (ledger: closeDocument) |
| Save | Save | File menu > File group, QAT | File > Save | doc + edit, and the file kind must be writable | identical |
| Save As… | SaveAs | File menu > File group | File > Save As… | doc | identical |
| Print… | Print | File menu > File group | File > Print… | doc | identical |
| Share… | Share | none | File > Share… | doc | mac-only, justified (ledger: shareDocument) |
| Office (submenu) | none | File menu > Office group, no submenu label | File > Office (submenu) | n/a | Windows-only, justified: the ribbon menu holds the four items flat |
| Import Word (.docx) / Import from Word… | ImportWord | File menu > Office | File > Office > Import from Word… | always | inconsistent wording, see F8 |
| Import from PDF… | ImportPdf | none | File > Office > Import from PDF… | always | mac-only, justified (ledger: importPdf) |
| Export Word (.docx) / Export as Word… | ExportWord | File menu > Office | File > Office > Export as Word… | doc | inconsistent wording, see F9 |
| Export PDF / Export as PDF… | ExportPdf | File menu > Office | File > Office > Export as PDF… | doc | inconsistent wording, see F10 |
| Open in JSON Editor Online… | OpenInJsonEditor | File menu > Office | File > Open in JSON Editor Online… | doc, and the document is .json | identical |
| Document Width / Reading Width (submenu) | WidthMenu | File menu > Document Width | none | doc (the four entries) | Windows-only, justified (ledger: the width cap row); wording disagrees with the table, see F6 |
| Standard | WidthStandard | File menu > Document Width | none | doc | Windows-only, justified (ledger: cmdWidthStandard) |
| 960 px | Width960 | File menu > Document Width | none | doc | Windows-only, justified (ledger: cmdWidth960) |
| 1600 px | Width1600 | File menu > Document Width | none | doc | Windows-only, justified (ledger: cmdWidth1600) |
| Full width / Full Width | WidthFull | File menu > Document Width | none | doc | Windows-only, justified; the capitalisation disagrees with the table, see F7 |

## Edit and find

| Item as seen | Command id | Windows location | mac location | Enablement | Verdict |
|---|---|---|---|---|---|
| Undo | Undo | Home tab > History, QAT | Edit > Undo | doc + edit, with history | identical |
| Redo | Redo | Home tab > History, QAT | Edit > Redo | doc + edit, with history | identical |
| Cut | Cut | keyboard only (Ctrl+X) | Edit > Cut | doc + edit, with a selection | mac-only, justified (ledger: cut) |
| Copy | Copy | keyboard only (Ctrl+C) | Edit > Copy | doc, with a selection | mac-only, justified (ledger: copy) |
| Paste | Paste | keyboard only (Ctrl+V) | Edit > Paste | doc + edit | mac-only, justified (ledger: paste) |
| Select All | SelectAll | keyboard only (Ctrl+A) | Edit > Select All | doc | mac-only, justified (ledger: selectAll) |
| Find (submenu) | none | Home tab > Find group, no submenu | Edit > Find (submenu) | n/a | different structure, both native |
| Find… | Find | Home tab > Find > Find | Edit > Find > Find… | doc | identical |
| Find Next | FindNext | the find bar's own button | Edit > Find > Find Next | doc, with a query | mac-only, justified (ledger: findNext) |
| Find Previous | FindPrevious | the find bar's own button | Edit > Find > Find Previous | doc, with a query | mac-only, justified (ledger: findPrevious) |
| Replace… | Replace | Edit tab > Editing | Edit > Find > Replace… | doc + edit | identical |
| Highlight | Mark | Home tab > Highlight | Format > Highlight | doc, with a selection | identical (one command, two homes by surface) |

## View

| Item as seen | Command id | Windows location | mac location | Enablement | Verdict |
|---|---|---|---|---|---|
| Zoom In | ZoomIn | Home tab > View | View > Zoom In | doc, inside the zoom range | identical |
| Zoom Out | ZoomOut | Home tab > View | View > Zoom Out | doc, inside the zoom range | identical |
| Actual Size | ZoomReset | Ctrl+0 only, no visible item | View > Actual Size | doc | Windows-only, justified by the ribbon's width; the key exists in `OnKeyDown` and is missing from the command table, see F19 |
| Wrap / Wrap Text | Wrap | Home tab > View (toggle) | View > Wrap Text | doc | inconsistent wording, see F4 |
| Outline | Outline | Home tab > View (toggle) | View > Outline | doc, and the document has headings | identical |
| Edit / Edit Mode | EditToggle | Edit tab > Editing (toggle) | View > Edit Mode | doc, and the file kind has a second mode (not CSV) | inconsistent wording, see F2 |
| View Source / Source View | SourceView | Edit tab > Editing (toggle) | View > Source View | doc | inconsistent wording, see F3 |
| Line numbers / Line Numbers | LineNumbers | Home tab > View (toggle) | View > Line Numbers, plus the settings window checkbox | always | inconsistent capitalisation, see F15 |

The View item for usage statistics is gone from both surfaces since
2026-11-30. The owner kept the setting in the settings surface only: the
mac settings window checkbox. Windows has no settings window, so the REG
value remains but no in-app control changes it there. F14 below records
the wording finding that the removal made moot.
| Theme / Dark Mode | Theme | Home tab > View (toggle) | View > Dark Mode | always | inconsistent wording, see F5 |
| Show Tab Bar | TabBar | none | View > Show Tab Bar | always | mac-only, justified (ledger: toggleTabBar) |
| Enter Full Screen | none (AppKit) | none | View > Enter Full Screen | always | mac-only, justified: AppKit's own item |
| Minimize | none (AppKit) | title bar | Window > Minimize | always | mac-only, justified |
| Zoom (window) | none (AppKit) | title bar | Window > Zoom | always | mac-only, justified; not the document zoom |
| Bring All to Front | none (AppKit) | none | Window > Bring All to Front | always | mac-only, justified |

## Insert and tables

| Item as seen | Command id | Windows location | mac location | Enablement | Verdict |
|---|---|---|---|---|---|
| Table / Insert Table… | InsertTable | Edit tab > Table | Table > Insert Table… | markdown + edit, outside a table | same command, different wording; the ribbon caption is the Word idiom and is kept |
| Table Tools (dropdown) | none | Edit tab > Table, a DropDownButton holding the 24 table items | none; the mac Table menu is flat | n/a | Windows-only, justified: the ribbon needs one button where the mac has a menu |
| Add Row / Add Row Below | AddRow | Edit tab > Table > Table Tools | Table > Add Row Below | in table, below allowed | inconsistent wording, see F12 |
| Add Row Above | AddRowAbove | Edit tab > Table > Table Tools | Table > Add Row Above | in table, above allowed | identical |
| Remove Row | RemoveRow | Edit tab > Table > Table Tools | Table > Remove Row | in table, removal allowed | identical |
| Add Column / Add Column Right | AddColumn | Edit tab > Table > Table Tools | Table > Add Column Right | in table, right allowed | inconsistent wording, see F13 |
| Add Column Left | AddColumnLeft | Edit tab > Table > Table Tools | Table > Add Column Left | in table, left allowed | identical |
| Remove Column | RemoveColumn | Edit tab > Table > Table Tools | Table > Remove Column | in table, removal allowed | identical |
| Split Cell | SplitCell | Edit tab > Table > Table Tools | Table > Split Cell | in table, split allowed | identical |
| Add CSV Row Below | CsvAddRow | Edit tab > Table > Table Tools | Table > Add CSV Row Below | csv grid | identical |
| Add CSV Row Above | CsvAddRowAbove | Edit tab > Table > Table Tools | Table > Add CSV Row Above | csv grid | identical |
| Remove CSV Row | CsvRemoveRow | Edit tab > Table > Table Tools | Table > Remove CSV Row | csv grid | identical |
| Add CSV Column Right | CsvAddColumn | Edit tab > Table > Table Tools | Table > Add CSV Column Right | csv grid | identical |
| Add CSV Column Left | CsvAddColumnLeft | Edit tab > Table > Table Tools | Table > Add CSV Column Left | csv grid | identical |
| Remove CSV Column | CsvRemoveColumn | Edit tab > Table > Table Tools | Table > Remove CSV Column | csv grid | identical |
| Align Left | AlignLeft | Edit tab > Table > Table Tools | Table > Align Left | in table | identical |
| Align Centre / Align Center | AlignCenter | Edit tab > Table > Table Tools | Table > Align Center | in table | inconsistent spelling, see F11 |
| Align Right | AlignRight | Edit tab > Table > Table Tools | Table > Align Right | in table | identical |
| Delete Table | RemoveTable | Edit tab > Table > Table Tools | Table > Delete Table | in table | identical |

The JSON items this table recorded until 2026-11-30 (Add and Remove Member,
Add and Remove Element, Rename Key, and the Fold command) are gone from both
surfaces. The owner made the rendered tree a view and moved JSON editing to
the source view; see L4 and "Owner decisions, 30 November 2026".

## Format

| Item as seen | Command id | Windows location | mac location | Enablement | Verdict |
|---|---|---|---|---|---|
| Bold | Bold | Edit tab > Format (toggle) | Format > Bold | markdown + edit | identical |
| Italic | Italic | Edit tab > Format (toggle) | Format > Italic | markdown + edit | identical |
| Strikethrough | Strike | Edit tab > Format (toggle) | Format > Strikethrough | markdown + edit | identical |
| Code | Code | Edit tab > Format (toggle) | Format > Code | markdown + edit | identical name; the mac has no key, see F18 |
| Link | Link | Edit tab > Format | Format > Link | markdown + edit | identical |
| Clear Format / Clear Formatting | ClearFormat | Edit tab > Format | Format > Clear Formatting | markdown + edit, with a selection | inconsistent wording, see F1 |
| Blocks (submenu) | none | no submenu; the items sit in Headings and Paragraph groups | Format > Blocks (submenu) | n/a | different structure, both native |
| Body Text | BodyText | none | Format > Blocks > Body Text | markdown + edit | mac-only, justified (ledger: setBodyText) |
| H1 / Heading 1 | Heading1 | Edit tab > Headings | Format > Blocks > Heading 1 | markdown + edit | same command, different wording; the short caption is kept, see kept wordings |
| H2 / Heading 2 | Heading2 | Edit tab > Headings | Format > Blocks > Heading 2 | markdown + edit | same command, different wording, kept, see kept wordings |
| H3 / Heading 3 | Heading3 | Edit tab > Headings | Format > Blocks > Heading 3 | markdown + edit | same command, different wording, kept, see kept wordings |
| Heading 4 | Heading4 | Ctrl+4 only, no visible item | Format > Blocks > Heading 4 | markdown + edit | mac-only visible, justified (ledger: setHeading4) |
| Heading 5 | Heading5 | Ctrl+5 only, no visible item | Format > Blocks > Heading 5 | markdown + edit | mac-only visible, justified (ledger: setHeading5) |
| Heading 6 | Heading6 | Ctrl+6 only, no visible item | Format > Blocks > Heading 6 | markdown + edit | mac-only visible, justified (ledger: setHeading6) |
| Bullets / Bulleted List | Bullets | Edit tab > Paragraph (toggle) | Format > Blocks > Bulleted List | markdown + edit | same command, different wording; the ribbon caption is the Word idiom and is kept, see kept wordings |
| Numbering / Numbered List | Numbering | Edit tab > Paragraph (toggle) | Format > Blocks > Numbered List | markdown + edit | same command, different wording, kept, see kept wordings |
| Quote | Quote | Edit tab > Paragraph (toggle) | Format > Blocks > Quote | markdown + edit | identical |
| Indent | Indent | Edit tab > Paragraph | Format > Blocks > Indent | markdown + edit | identical |
| Outdent | Outdent | Edit tab > Paragraph | Format > Blocks > Outdent | markdown + edit | identical |

## Tools and preferences

| Item as seen | Command id | Windows location | mac location | Enablement | Verdict |
|---|---|---|---|---|---|
| About / About MarkDownIt | About | File menu (last group) | MarkDownIt menu > About MarkDownIt | always | same command, platform-standard label; kept |
| Settings… | Settings | none; the ribbon toggles carry the two stored preferences | MarkDownIt menu > Settings… | always | mac-only, justified (ledger: openSettings) |
| Associate .md files / Set as Default Reader… | AssocMd | File menu (last group) | MarkDownIt menu > Set as Default Reader… | always | same command, different wording; kept, see kept wordings |
| Services | none (AppKit) | none | MarkDownIt menu > Services | always | mac-only, justified: AppKit's own |
| Hide MarkDownIt | none (AppKit) | none | MarkDownIt menu > Hide | always | mac-only, justified: AppKit's own |
| Hide Others | none (AppKit) | none | MarkDownIt menu > Hide Others | always | mac-only, justified: AppKit's own |
| Show All | none (AppKit) | none | MarkDownIt menu > Show All | always | mac-only, justified: AppKit's own |
| Quit MarkDownIt | none (AppKit) | title bar, Alt+F4 | MarkDownIt menu > Quit | always | mac-only, justified: AppKit's own |

## Help

| Item as seen | Command id | Windows location | mac location | Enablement | Verdict |
|---|---|---|---|---|---|
| MarkDownIt Help | Help | none | Help > MarkDownIt Help | always | mac-only, justified (ledger: showHelp) |

## Items that are not commands

These carry no `commands.h` row and no command state. They are recorded
so the review covers the whole surface, and none of them is a candidate
for removal.

| Item | Where | Why it stays |
|---|---|---|
| Quick Access Toolbar (Save, Undo, Redo) | Windows, above the tabs | The ribbon guideline pairs the ribbon with a QAT; it repeats three commands on purpose. |
| Tabs Home and Edit, the group labels | Windows | The platform owns its ribbon grouping. The Edit tab is the Edit tab (see L2). |
| Table Tools dropdown | Windows | Its enabled state follows its first item, which is the same answer the items inside it give. |
| Open Recent, Clear Menu | mac, File | Filled by the app delegate when the menu opens, from the same list the home screen shows. |
| Enter Full Screen, Minimize, Zoom, Bring All to Front | mac, View and Window | AppKit's own items. |
| About, Services, Hide, Hide Others, Show All, Quit | mac, application menu | The standard application menu, in its standard place. |

## Findings

Nineteen places where the surfaces disagree in name, shortcut or
documented key, and what happens to each. Seventeen are unified in the
two commits that follow this review. Two are left for the owner, with
the reason written out. The differences that are kept on purpose are
listed after them, so they are not mistaken for leftovers.

### Wording, unified (15)

1. F1 Clear Format (ribbon) against Clear Formatting (mac and the
   command table). Proposal: the ribbon says Clear Formatting.
2. F2 Edit (ribbon toggle) against Edit Mode (mac and the table). The
   toggle also shares its word with the tab it sits in. Proposal: the
   ribbon says Edit Mode.
3. F3 View Source (ribbon) against Source View (mac and the table).
   Proposal: the ribbon says Source View.
4. F4 Wrap (ribbon) against Wrap Text (mac and the table). Proposal:
   the ribbon says Wrap Text.
5. F5 Theme (ribbon) against Dark Mode (mac and the table). The ribbon
   tooltip already says Dark Mode, so the caption disagrees with its
   own tooltip. Proposal: the ribbon says Dark Mode.
6. F6 Document Width (ribbon submenu) against Reading Width (the
   command table). No mac item exists. Proposal: the ribbon says
   Reading Width.
7. F7 Full width (ribbon and the runtime label in `src/ribbon.cpp`)
   against Full Width (the table). Proposal: title case in both.
8. F8 Import Word (.docx) (ribbon) against Import from Word… (mac and
   the table). Proposal: the ribbon says Import from Word.
9. F9 Export Word (.docx) against Export as Word…. Proposal: the
   ribbon says Export as Word.
10. F10 Export PDF against Export as PDF…. Proposal: the ribbon says
    Export as PDF.
11. F11 Align Centre (ribbon) against Align Center (mac and the
    table). British against American spelling for one command.
    Proposal: Align Center.
12. F12 Add Row (ribbon) against Add Row Below (mac and the table).
    The ribbon label hides which side the row lands on while its own
    tooltip says Below. Proposal: Add Row Below.
13. F13 Add Column (ribbon) against Add Column Right (mac and the
    table). The same omission as F12. Proposal: Add Column Right.
14. F14 Usage statistics (ribbon and table) against Usage Statistics
    (mac menu). Proposal: sentence case on both, Usage statistics. The
    item was removed from both surfaces on 2026-11-30, so the wording
    finding is moot; the setting lives in the settings surface only.
15. F15 Line numbers against Line Numbers. Proposal: Line numbers.

### Shortcuts, unified (2)

16. F16 Strikethrough: Ctrl+Shift+X on Windows, no key on the mac,
    though Cmd+Shift+X is free. Proposal: add the mac key.
17. F17 Heading 4, 5 and 6: Ctrl+4, Ctrl+5 and Ctrl+6 on Windows, no
    key on the mac, while levels 1 to 3 have Cmd+1 to Cmd+3. Proposal:
    add Cmd+4 to Cmd+6.

### Left for the owner (2)

18. F18 Code: Ctrl+` on Windows, no key on the mac. Cmd+` is AppKit's
    window cycling, so the mac keeps no key. Proposal: keep, and record
    the difference in the ledger. It is a real gap, not a mistake, and
    closing it would take a different key, which is the owner's call.
19. F19 Zoom In, Zoom Out, Actual Size, New, Find, Replace, Edit Mode
    and Outline: Windows answers all eight from the early branches in
    `AppWindow::OnKeyDown`, but their `commands.h` rows say NoWin. The
    table claims no Windows key for commands that have one. Proposal:
    record the keys in the table in a change that can prove the
    dispatch stays the same. This review does not touch dispatch, so
    the drift is reported here and left.

### Wording differences kept on purpose

These are not counted as inconsistencies. Each is one command with a
caption that follows its own surface, and each is recorded in
`references/platform-parity.md` so a later reader does not "fix" it:

- Associate .md files against Set as Default Reader. The Windows label
  names the registry act and swaps to Unassociate .md files while the
  app owns the extensions (`src/ribbon.cpp`), so the word carries the
  state as well as the action. The mac label names the same act in mac
  words.
- Table (ribbon) against Insert Table… (mac). Word's own ribbon labels
  the table button Table; the mac menu needs the verb.
- H1, H2 and H3 against Heading 1 to 3. The ribbon group is labeled
  Headings, and three large-icon buttons carry the level in two
  characters; the mac menu has no group label above the item.
- Bullets and Numbering against Bulleted List and Numbered List. These
  are the words Word's ribbon uses and the words Pages' menus use.

### Structure, left for the owner

- L1 Home sits in the Windows Home tab's Documents group and in the
  mac View menu. Both are the native place for "back to the recent
  page", so this stays. It needs a ledger row.
- L2 The Windows tab is named Edit and holds formatting, tables and
  the mode switch, because the markup identifier `cmdTabInsert`
  predates the rename (ribbon-menu-guidelines section 12). Renaming the
  tab is a structure change, not a wording fix, and it would collide
  with the Format group inside it.
- L3 Rename JSON Key was enabled only while the caret was already inside
  a key string, because its requirement was `needsJsonKey`. The handler
  `DocumentController::BeginJsonRename` resolved the member from a
  caret anywhere in it (`jsonedit::MemberKey`), so the gate was narrower
  than the command. The gate defect was fixed in 3e20fa7, and the command
  itself was removed on 2026-11-30 with the JSON menu (L4 below): a JSON
  key is now renamed in the source view, as text. The finding is kept as
  the record of a fix whose command no longer exists.
- L4 The JSON commands sat under Table on both ports. A JSON member is
  not a table row, so JSON was given its own ribbon group and its own mac
  menu section. **Reversed by the owner on 2026-11-30:** the JSON rendered
  view stays a view, editing a JSON file takes place in the JSON source
  view, and the JSON menu is removed. The group, the top-level mac menu
  and the six commands behind them are gone; see "Owner decisions,
  30 November 2026".

### Owner decisions, 30 November 2026

The owner answered five of the findings above. Each answer is a
decision, applied in its own commit, and the row it answers is kept as
written so the finding and the fix sit side by side.

- **L3 (applied in 3e20fa7):** the Rename JSON Key gate was a bug, not a
  preference. The command must be enabled whenever a rename resolves at
  the caret, because that is the question `BeginJsonRename` asks. The
  gate now reads `DocumentController::JsonRenameTarget`, which calls the
  same `jsonedit::MemberKey` the handler calls, so an object member
  (key text or value) is live and an array value or a caret outside the
  document is down. It was pinned by
  `CommandState.RenameJsonKeyIsLiveWhereTheRenameResolves`, which was
  removed with the command on 2026-11-30. The command and its gate are
  now history; a key is renamed in the source view, as text.
- **L2 (applied in f6168bd):** rename the Windows tab to Format, and
  move the edit/view mode switch into the View group. The identifier
  `cmdTabInsert` stays; no user-visible text may say Edit for a tab that
  formats.
- **L4 (applied in 6eb3a21, repaired by 4e5ae64, reversed 2026-11-30):**
  JSON got its own ribbon group and its own mac menu section, holding add
  member, add element, remove, rename key and fold. The commands left
  Table on both surfaces. The repair gave the group an unused command id
  after UICC refused a duplicate Id. **Reversed:** the owner made the
  rendered JSON view a view and moved JSON editing to the source view,
  and the JSON group, the JSON menu and the six commands were removed.
- **F19 (applied in 4664263):** the eight shortcuts anchored in
  `AppWindow::OnKeyDown` (zoom in, zoom out, Actual Size, New, Find,
  Replace, Edit Mode, Outline) move into the command table as normal
  shortcuts, with the `NoWin` markers replaced by the real keys and the
  hardcoded branches removed in their own commit.
- **The duplicate `@implementation` hazard (applied in b31420d):**
  clean up the
  remaining duplicate definitions in the mac sources and add a static
  gate that fails when one `@implementation` name appears twice in a
  file, with its own checker test.
- **Usage statistics out of the View surfaces (2026-11-30):** the owner
  removed the item from the Windows View group and the mac View menu and
  kept the choice in the settings surface only. The command id, its
  requirements row and its `Checked` row left with the surfaces, the
  ribbon group went from EightButtons to SevenButtons, and the stored
  field did not change. Windows has no settings window, so the REG value
  is read at launch and no in-app control writes it there; that gap is
  recorded in `references/platform-parity.md` rather than papered over.

What each answer changed on the surfaces:

| Answer | Windows | macOS |
|---|---|---|
| L2 | the second tab reads Format; the mode toggle leaves its Editing group and joins Home > View (SevenButtons to EightButtons) | nothing |
| L4 | a JSON group on the Format tab with the five JSON commands and Fold; the JSON menu group leaves the Table Tools dropdown. Removed again on 2026-11-30 | a JSON menu between Table and Window with the same six items; the JSON submenu leaves Table. Removed again on 2026-11-30 |
| F19 | eight branches in OnKeyDown gone, their keys and aliases in the command table | nothing |
| L3 | Rename JSON Key live at a member, not just in its key | the same, from the shared gate |
| duplicate gate | nothing | a static gate and its test; no duplicate was left to remove |

The two commits that move pixels or menu items name the change in their
own message: L2 moves the ribbon tab caption and two buttons, and L4
adds a ribbon group and a menu section; neither relaxes capture parity.
The mac menu walk counted 81 command items after L4 instead of 80,
because Fold was a new command and the other five moved rather than
multiplied. The L4 commit message said 82 against 81: that number was
written before the walk was run, and the walk is the one to trust. The
2026-11-30 reversal takes the six items away again; by the same count the
walk now holds 75, and the next walk is the one to trust.


## The dead list

Nothing on either surface meets the dead test, and this review removes
nothing. The evidence, surface by surface:

- Every command the ribbon shows has an `Execute` case in
  `src/ribbon.cpp` (`CRibbonCommandHandler::Execute`). The structural
  entries (tabs, groups, the QAT, the Table Tools dropdown, the width
  submenu label) are chrome and carry no command row.
- Every selector the mac menu carries has an implementation on
  `MdAppDelegate`, either directly or as a one-line call into the shared
  controller. `canRunAction` answers YES for a selector with no command
  row, which is exactly the AppKit set.
- No command is permanently disabled. `RequirementsOf` has a row for
  all 79 ids, and every row is satisfied by some state the app reaches:
  the two imports and the app commands on the welcome screen, the edit
  commands in edit mode, the table commands with the caret in a table,
  and the CSV commands in a CSV document.
- No item duplicates another on its own surface. The only repeated
  selector in the mac bar is the hidden `zoomIn:` item that carries
  Cmd+= as an alias, which is deliberate (zoom guide, keyboard safety).
  The QAT repeats Save, Undo and Redo, which the ribbon guideline
  requires.
- Every command applies to a document kind the app opens: markdown,
  Mermaid, SVG, CSV and JSON.

Commands did leave the table on 2026-11-30. JsonAddMember,
JsonRemoveMember, JsonAddElement, JsonRemoveElement, JsonRenameKey and
JsonFold went because the owner made the rendered JSON view a view and
moved JSON editing to the source view, which took away the surfaces that
reached them. UsageStatistics went because the owner moved the setting to
the settings surface and removed its View item from both surfaces. None
was dead before the decision; each lost its surface by decision.

The items a future cleanup might mistake for dead are not dead, and
each has a surface that runs it: Body Text, Heading 4 to 6 and Actual
Size (mac menu, Windows keys), Import from PDF (mac Office menu),
Share, Settings, Show Tab Bar and Help (mac only, ledger rows), and the
width modes (Windows only, ledger rows).

## State marking audit

A second question the owner raised: does every control that stands for a
mode, a panel, an appearance choice or a setting show the state the app
is in? The answer is now yes, but it was not. The mac menu marked ten
items and the Windows ribbon marked six per-command branches, and the
two lists had drifted from each other and from the switches they
represent. The marks now come from `commands::Checked` over the one
`commands::Context` both shells fill, plus the caret's format state for
the document marks.

"Showed" is the state before this commit. "Marked?" asks whether the
control carried a visible state at all.

| Toggle | Where | Showed | Should show | What was wrong |
|---|---|---|---|---|
| Source View | mac View menu | nothing | on while the page is shown as bytes | The item was missing from `validateMenuItem`; the user's report. Fixed, from `ctx.sourceView`. |
| Wrap Text | mac View menu | nothing | on while the text wraps | Missing from `validateMenuItem`. Fixed, from `ctx.wrap`. |
| Edit Mode | mac View menu | checkmark from `app_->Editing()` | on while editing | Right answer, own source. Now `commands::Checked`, one answer with the ribbon. |
| Outline | mac View menu and toolbar | menu checkmark from `outlineVisible_`, toolbar button had none | on while the pane is up | The menu was right but refreshed only when opened; the toolbar item was a plain symbol button. The menu now reads the shared mark, the toolbar item is a toggle whose state `toolbarSync` sets. |
| Dark Mode | mac View menu and Windows ribbon | mac checkmark, Windows never pressed | on while the dark appearance is active | The Windows ribbon had no `UI_PKEY_BooleanValue` branch for `IDC_CMD_THEME` and `SetThemeMode` invalidated nothing, so the button looked off in both appearances. Fixed in both places. |
| Line numbers | mac View menu, mac settings window, Windows ribbon | both marked, from the stored field | on while the column is on | Same as the statistics switch. |
| Bold, Italic, Strikethrough, Code | mac Format menu, Windows ribbon | both marked | on while the caret (or the pending typing state) holds the mark | Right answer, own source on each side. Now one `markForAction` path on the mac, the same `FormatState` the ribbon reads. |
| Highlight | mac Format menu and toolbar, Windows ribbon | both marked | on while the selection touches a marker | Right answer. Unchanged, and the shared `SelectionHasMarker` is the source for all three. |
| Body Text, Heading 1 to 6 | mac Format > Blocks, Windows ribbon (1 to 3) | mac nothing, Windows pressed for the caret's level | the level the caret is in | The mac blocks menu carried no checkmark at all, so the Blocks submenu could not say where the caret was. Added from `GetFormatState().headingLevel`. |
| Bulleted List, Numbered List, Quote | mac Format > Blocks, Windows ribbon | mac nothing, Windows pressed | on while the caret is in that block | Same gap as the headings. Added from `FormatState`. |
| Show Tab Bar | mac View menu | title swaps Show/Hide, no checkmark | the title names the next state | This is the AppKit convention for a window switch, and the item is not a checkmark, so it stays a title. Kept. |
| Enter Full Screen | mac View menu | title swaps Enter/Exit | the title names the next state | AppKit's own convention. Kept. |
| Edit Mode (toolbar) | mac toolbar | title swaps Edit/Done | the title says what the press does | The mac way to show a mode in the toolbar. Kept, and it now syncs through the same path. |
| Set as Default Reader | Windows File menu | label swaps Associate/Unassociate | the label says which way the press goes | The two-state label is the menu idiom in a ribbon menu, which has no checkmark control (`ribbon-menu-guidelines` section 11). Kept. |
| Reading Width | Windows File menu | checkmark prefix on the active entry | the width in force | A label pass in `src/ribbon.cpp`, unchanged. |
| Table column filter | drawn in the CSV header | funnel in the link colour while the column filters | on while the column is filtered | Verified: the shared table layout paints it from the `csvfilter::State` that applies the filter, so the mark cannot disagree. No change. |
| JSON disclosure mark | drawn in the JSON tree gutter | triangle open or folded | the row's fold state | Verified: the shared tree layout paints it from `node.jsonCollapsed`, the same set the click writes. No change. |

Two things the audit turned up beyond the marks:

- The mac window left `Context.sourceView` false even in its source
  view, with a comment saying only Windows had one. The mac has had a
  source view since the shared source editor landed, so the field now
  carries the real flag. That also closes a hit-target gap: the table
  filter buttons and JSON fold marks are gated by
  `DocumentHitTargetsLive`, which is false in source view, and the mac
  click path was not seeing that.
- `src/macos/main_mac.mm` carries two `@implementation MdAppDelegate`
  blocks, one from line 325 and one from line 3337. Both define
  `validateMenuItem` and the command wrappers; the later definition is
  the one the runtime uses. This is why a state fix applied to the
  first block alone would look dead. Both blocks now carry the same
  `validateMenuItem` and `markForAction`, and removing the earlier
  block is a separate cleanup with its own risk.

## What changed

The 15 wording findings and the 2 shortcut findings were fixed in
commits 6ed47ea (names) and e5cb3a9 (keys). The deliberate differences
went into the ledger in f6d05df, and the state marks in c9c9143. The
tables above record the surfaces as the review found them at 74ea1a8,
so a name that no longer exists on one port is the finding itself, not
today's label.

F18 and F19 stay open, as do L1 to L4. The differences this review
confirmed as deliberate now have rows in
`references/platform-parity.md`, section "Deliberate wording and
shortcut differences", so a later reader does not treat them as
inconsistencies.
