# Settings

## Shape

Both ports use one two-pane Settings window. A fixed-width sidebar selects
General, Appearance, Documents, Privacy or About. The content pane builds one
rounded card for the selected category.

Changes apply and save immediately. There is no OK, Cancel or Apply button.
The user closes the window with the platform close control or Esc.

Windows uses a modal Win32 dialog and macOS uses a modeless AppKit window. The
controls are native because focus order, keyboard use, VoiceOver and UI
Automation belong to the platform.

## Shared model

`src/settingsmodel.{h,cpp}` owns the category order, row list, labels, help,
choices, links, stored values and effects. A view may choose native controls,
but it may not keep a second list of settings.

`settingsui::Port` is a function argument, not a compile-time platform branch.
The portable model test therefore checks both port inventories on Linux.

`AppSettings` is persisted by the existing native stores. Both stores call
`NormalizeSettings` after loading, so corrupt values receive one shared range
check.

## Effects

1. A control changes a value through `settingsui::Apply`.
2. `Apply` returns effect bits.
3. The native `SettingsHost` writes the store and performs live effects.

Menu and ribbon commands that still overlap a setting use the same path. For
example, Dark Mode and Outline remain quick controls, but both call into the
shared model rather than writing the stored field themselves.

## Rows

| Category | Row | Platforms |
|---|---|---|
| General | Open .md files with MarkDownIt | Windows |
| General | Default Markdown reader | macOS |
| General | Clear recent files | both |
| Appearance | Theme | both |
| Appearance | Content width | Windows |
| Documents | Outline pane | both |
| Documents | Document line numbers | both |
| Documents | Reset zoom to 100% | both |
| Privacy | Anonymous usage statistics | both |
| Privacy | Privacy policy | both |
| About | Version | both |
| About | Copyright | both |
| About | Source code | both |
| About | License | both |
| About | Report an issue | both |
| About | Third-party components | both |

Print scale, Markdown style and word wrap stay out for now. Print scale is
stored but unread by the print path, Markdown style is read once from the
environment, and word wrap is not persisted.

## Add a row

1. Add a `SettingId` and one `Row` in the shared model.
2. Add the value and apply behavior.
3. Add a row-list or behavior assertion in `settings_model_test.cpp`.
4. Let both native views create the control from the shared row.
5. Implement any live effect in both `SettingsHost` implementations when the
   platform behavior differs.
6. Update this file, the parity ledger and the capture states when the row has
   a platform-specific shape.

## Tests

- `SettingsModel.*` runs on both targets and covers the row inventory, values,
  choices, links, effects and normalization.
- `SettingsMac.*` covers the macOS recent-file store.
- `SettingsWindowMac.*` verifies every model row has an AppKit control and a
  switch changes the shared setting.
- `SettingsWindowWin.*` verifies every model row has a Win32 control and a
  checkbox changes the shared setting.
