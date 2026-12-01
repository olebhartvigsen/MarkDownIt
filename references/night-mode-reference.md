Below is a reference in the same style as the zoom-behavior guide: implementation-oriented, with **MUST** for required behavior and **SHOULD** for recommended behavior.

# Night Mode behavior guide for word processors

This guide defines expected behavior for **Night Mode / Dark Mode** in a word processor. The purpose is to reduce visual strain in dark environments while preserving the meaning and appearance of the document itself.

**MUST** marks a required behavior. **SHOULD** marks a recommended behavior.

---

## 1. Core principle

Night Mode is a **UI display mode**, not a document formatting operation.

### 1.1 Document content must remain unchanged

**MUST**:

* Not modify the document's underlying text.
* Not modify font sizes.
* Not modify font families.
* Not modify paragraph formatting.
* Not modify document styles.
* Not modify margins or page dimensions.
* Not modify document colors stored as formatting.
* Not create undo/redo entries when Night Mode is toggled.
* Not mark the document as modified merely because Night Mode was changed.

Switching:

> Light Mode → Night Mode → Light Mode

must leave the document exactly as it was.

### 1.2 Night Mode is a presentation layer

Night Mode should be treated as a visual layer between the document model and the display.

Conceptually:

```text
Document
   ↓
Document formatting
   ↓
Night Mode display transformation
   ↓
Screen rendering
```

The Night Mode transformation must not be written back into the document.

---

# 2. Application UI

When Night Mode is enabled, the **application interface** should use a dark color scheme.

This includes, where applicable:

* Application background
* Toolbar
* Ribbon
* Menus
* Context menus
* Sidebars
* Navigation panes
* Dialogs
* Status bar
* Tooltips
* Buttons
* Input fields
* Scrollbars
* Selection controls
* Find/replace interface
* Comments interface
* Track Changes interface

### 2.1 Consistency

**MUST** ensure that UI elements do not remain unintentionally bright.

For example, this is undesirable:

```text
Dark toolbar
Dark sidebar
Dark menus
WHITE document area
```

unless the white document page is intentionally preserved according to the document-page rules below.

---

# 3. Document page / canvas

The document page requires special treatment because it represents the document itself rather than the application UI.

There are two common Night Mode models.

### Model A — Dark application, light document

The page remains white or otherwise retains its document appearance:

```text
┌──────────────────────────────┐
│ Dark application UI          │
│                              │
│       ┌──────────────┐       │
│       │ White page   │       │
│       │              │       │
│       │ Document     │       │
│       │ text         │       │
│       └──────────────┘       │
│                              │
└──────────────────────────────┘
```

### Model B — Fully dark document view

The page itself is rendered using a dark representation:

```text
┌──────────────────────────────┐
│ Dark application UI          │
│                              │
│       ┌──────────────┐       │
│       │ Dark page    │       │
│       │              │       │
│       │ Light text   │       │
│       └──────────────┘       │
│                              │
└──────────────────────────────┘
```

**MUST** define explicitly which model the application uses.

A high-quality word processor **SHOULD support both**, for example:

* **Dark UI**
* **Dark UI + dark page**

This is particularly useful because some users want a dark interface but still want the document to look like a normal printed page.

---

# 4. Dark document rendering

If the application supports a dark document/page view, the document must be **visually transformed without modifying its actual formatting**.

For example:

```text
Normal document:

Page:        #FFFFFF
Text:        #000000

Night Mode:

Displayed page:  dark
Displayed text:  light
```

The actual document values remain:

```text
Page: #FFFFFF
Text: #000000
```

### 4.1 Black and white inversion

The implementation **MUST NOT invert the RGB channels**.

Channel inversion:

```text
black → white
white → black
red   → cyan
blue  → yellow
```

changes the hue of every colour, and a hue is what a diagram means: a red
error box would come out cyan.

For an SVG document this application flips lightness and only lightness.
The colour goes to HSL, `l` becomes `1 - l`, the hue stays, the saturation
becomes 0.85 of what it was, and alpha is carried across. Red stays red and
blue stays blue; what changes is how light the colour is. Section 43
describes the composition, and it is the owner's choice of 2026-12-01.

The earlier reading of this section, that a colour which is neither black
nor white must be drawn at the value the document wrote, is overridden for
SVG documents on that date. The channel-inversion rule above is not
overridden: flipping lightness in HSL is not a channel inversion.

---

# 5. Text colors

### 5.1 Default text

Black or very dark text should be rendered as a light neutral color in dark document mode.

For example:

```text
Document:
#000000

Night Mode display:
#E6E6E6
```

The exact display color may depend on the application's theme.

### 5.2 Colored text

Explicitly colored text keeps its hue, and in an SVG document its lightness
is flipped. Measured on the dark page: a red label written #cc0000 is drawn
as #f04242, a light red; a navy node written #1f3a93 is drawn as #758cd7; a
yellow marker written #ffcc00 is drawn as #ecc113. Each is recognisably the
colour the author meant, and none is the value the author wrote.

The two clamps are the only exception to the flip. A colour whose flipped
lightness lands under 0.09 is drawn as the theme's paper, and one whose
flipped lightness lands over 0.93 as its ink.

This is the owner's decision of 2026-12-01, recorded in section 43. The
earlier preference here, that a coloured value be displayed as the same
value, is overridden for SVG documents. The stored colour is still not
touched (section 5.3).

### 5.3 Document color preservation

**MUST NOT** change the stored text color.

If the user explicitly selected:

> Red text

the stored formatting stays red, and the screen may show it as a light red.
That light red is a display value produced at draw time (section 43); it is
never written back, never offered to undo, and a light-mode draw of the same
document shows the stored red again.

---

# 6. Page background

If dark document mode is enabled, the displayed page background should use a dark neutral color.

It should generally **not be pure black**.

For example:

```text
Preferred:
#181818
#1E1E1E
#202020
```

rather than:

```text
#000000
```

The exact value is theme-dependent.

### 6.1 Contrast

The page background and text must provide sufficient contrast.

**MUST** ensure that:

* Normal text remains clearly readable.
* Headings remain distinguishable.
* Links remain identifiable.
* Disabled text remains distinguishable from the background.
* Comments and annotations remain readable.

---

# 7. Images

Images are document content and should generally **not be inverted**.

For example:

```text
Document image:
[normal photograph]

Night Mode:
[normal photograph]
```

The image should remain visually faithful to the original document.

### 7.1 Image exceptions

The application **MAY** offer an optional setting such as:

> Reduce image brightness in Night Mode

but this must be a display-only operation.

It must never modify the image stored in the document.

### 7.2 Transparent images

Images with transparency must continue to composite correctly against the Night Mode page background.

---

# 8. Shapes, drawings and diagrams

Shapes and drawings are rendered from their document formatting, with the
display-only adjustment section 43 describes: in an SVG scene the fill and
the stroke each go through the lightness flip, a near white becomes the
page's paper and a near black its ink.

For example:

```text
White shape on white page
```

is drawn as paper on paper on the dark page, exactly as it was on the light
one, because the flip sends both to the same clamp.

**MUST NOT** permanently alter the shape's fill or outline color. The
adjustment is made on the way to the render target and never reaches the
document or the parsed scene.

---

# 9. Tables

Tables must remain structurally and visually understandable.

Night Mode must account for:

* Table borders
* Cell backgrounds
* Header rows
* Alternating row colors
* Text
* Selected cells
* Merged cells

A light table border that becomes invisible against a dark page **SHOULD** receive a display-only rendering adjustment.

---

# 10. Links

Hyperlinks must remain recognizable in Night Mode.

For example:

```text
Normal:
blue + underline

Night Mode:
readable blue/light-blue + underline
```

The hyperlink's actual document color must not be changed.

---

# 11. Highlights / markers

Text highlighting requires particular care.

If the word processor has a **marker/highlight layer**, Night Mode must render that layer above the Night Mode document transformation.

Conceptually:

```text
Document
   ↓
Night Mode transformation
   ↓
Text marker / annotation layer
   ↓
Selection / cursor
```

This ensures that highlighted text remains recognizable.

### 11.1 Highlight colors

A yellow marker should remain recognizably yellow rather than becoming an unrelated inverted color.

The marker's stored color must remain unchanged.

---

# 12. Selection

Text selection must remain highly visible in Night Mode.

When the user selects text:

```text
Normal:
blue selection background
```

Night Mode should use a selection color that provides strong contrast against both:

* the document background
* the selected text

**MUST** ensure that selected text remains readable.

---

# 13. Cursor / caret

The text cursor must remain clearly visible.

If the cursor is normally black, it should use a light display color against a dark page.

The cursor's display color should be determined by the current theme.

### 13.1 Cursor blinking

Night Mode must not change cursor blinking behavior.

The caret should continue blinking according to the normal editor timing.

---

# 14. Comments and annotations

Comments, suggestions and annotations are part of the editing UI and must remain readable.

This includes:

* Comment markers
* Comment bubbles
* Comment panels
* Track Changes
* Suggested edits
* Annotation indicators

**MUST** ensure sufficient contrast in Night Mode.

Annotation colors should remain semantically distinguishable.

---

# 15. Track Changes

Track Changes must continue to communicate the same information.

For example:

* Insertions
* Deletions
* Formatting changes
* Reviewer identities

must remain distinguishable.

Night Mode must not cause different change types to become visually indistinguishable.

---

# 16. Find and Replace

Find/Replace must remain fully usable.

This includes:

* Search field
* Search result highlighting
* Current match
* Replace controls
* Match counters

Search highlighting must remain visible against a dark document.

For example:

```text
Document
    ↓
Night Mode
    ↓
Search highlight
```

The search highlight must be rendered on top of the dark-mode document representation.

---

# 17. Spell checking

Spell-check indicators must remain visible.

For example, a red underline must remain identifiable against a dark background.

The underlying spelling state must not change.

---

# 18. Focus and keyboard navigation

Night Mode must not alter keyboard behavior.

All existing shortcuts must continue to work.

Examples:

* `Ctrl+F`
* `Ctrl+H`
* `Ctrl+C`
* `Ctrl+V`
* `Ctrl+Z`
* `Ctrl+Y`
* `Ctrl+A`

The visual focus indicator must remain visible.

---

# 19. Scrolling

Night Mode must apply consistently while scrolling.

The following must remain visually consistent:

* Document background
* Page background
* Text
* Headers
* Footers
* Selection
* Annotations

No flash of the light theme should occur during scrolling.

### 19.1 Scrollbars

Scrollbars should use the Night Mode UI theme.

They should remain visible but visually subordinate to the document.

---

# 20. Zoom

Night Mode must work independently of zoom.

Changing zoom:

```text
80% → 100% → 150% → 200%
```

must not change Night Mode state.

Likewise:

```text
Light Mode → Night Mode
```

must not change the current zoom level.

Night Mode and zoom are independent display transformations.

---

# 21. Full-screen mode

If the application supports full-screen or distraction-free mode, Night Mode must continue to apply.

The transition should not cause a temporary return to Light Mode.

---

# 22. System theme integration

The application **SHOULD** support the operating system's theme.

Possible modes:

```text
Appearance:
    Light
    Dark
    System
```

### 22.1 System mode

When set to **System**, the application follows the operating system's light/dark preference.

Changing the OS theme should update the application without modifying the document.

### 22.2 Explicit user choice

If the user explicitly selects:

> Light

or:

> Dark

the application should not override that choice merely because the OS theme changes.

---

# 23. Automatic switching

If automatic switching is supported, it may follow:

* Operating-system preference
* Sunrise/sunset
* Scheduled time

Automatic switching must only affect presentation.

It must never:

* modify the document
* trigger Save
* create an undo operation
* change document formatting

---

# 24. Printing

Night Mode must **not normally affect printing**.

If the document is printed while Night Mode is active:

```text
Night Mode screen
       ↓
      Print
       ↓
Normal document appearance
```

The printed document should use the document's actual formatting.

For example, black text stored in the document should print as black text—not as the light text used by Night Mode.

### 24.1 Print preview

Print Preview **SHOULD** represent the actual printed output rather than the Night Mode screen representation.

### 24.2 SVG documents

Printing passes the light appearance, and this is the one place where the
composition in section 43 must not apply. `Renderer::PrintLayout`
(src/renderer.cpp) builds the page with `BasePalette()` and `dark = false`
whatever the window is wearing, and the print targets replay the display
list, which carries no SVG scene. An SVG fence is measured for its size so
the page can reserve room for it; its colours are never composed for a dark
page. PDF export writes through the same light layout (section 25).

---

# 25. PDF export

PDF export must similarly use the document's actual formatting.

Night Mode must not cause:

```text
Dark page
Light text
```

to accidentally be exported into the PDF.

Unless the user explicitly requests a **"Export current appearance"** feature, the PDF should represent the document itself.

---

# 26. Copy and paste

Night Mode must not affect copied document content.

Copying text from the editor must copy the underlying content and formatting, not the screen representation.

For example:

```text
Screen:
light text on dark background

Copy
 ↓

Clipboard:
original document text/formatting
```

The dark background must not be copied merely because Night Mode is active.

---

# 27. Saving

Changing Night Mode:

```text
Light → Dark
```

must not make the document appear modified.

**MUST NOT:**

* Enable the Save button solely because Night Mode changed.
* Add an undo entry.
* Change the document's modification timestamp solely because of the theme change.
* Write theme colors into document formatting.

---

# 28. Undo / Redo

Night Mode changes must not participate in the document's undo/redo history.

Example:

```text
Type text
↓
Toggle Night Mode
↓
Ctrl+Z
```

`Ctrl+Z` should undo the text operation—not turn Night Mode off.

---

# 29. Accessibility

Night Mode must meet the same accessibility requirements as Light Mode.

**MUST** ensure adequate contrast for:

* Body text
* Headings
* Links
* Buttons
* Form controls
* Selection
* Focus indicators
* Error indicators
* Spell checking
* Comments
* Annotations

Night Mode should not be treated as inherently more accessible simply because it is darker.

---

# 30. Reduced brightness

The application **SHOULD** avoid extremely bright UI elements.

For example:

```text
Bad:
#000000 background
#FFFFFF everywhere
```

A more comfortable dark theme generally uses:

```text
Dark neutral background
Off-white text
Moderately bright controls
Limited saturated colors
```

This reduces large areas of high luminance.

---

# 31. Color semantics

Colors that carry meaning must retain their semantic relationship.

For example:

| Meaning     | Light Mode      | Night Mode                                     |
| ----------- | --------------- | ---------------------------------------------- |
| Error       | Red             | Red with flipped lightness (#cc0000 → #f04242) |
| Warning     | Orange          | Orange with flipped lightness                  |
| Success     | Green           | Green with flipped lightness                   |
| Information | Blue            | Blue with flipped lightness (#1f3a93 → #758cd7) |
| Selection   | Selection color | High-contrast selection                        |
| Highlight   | Yellow          | Yellow with flipped lightness (#ffcc00 → #ecc113) |

The hue is preserved, so the semantic color stays recognizable. The
lightness is flipped, so the exact RGB value changes by design, not only for
readability. The arrows are the measured SVG values from section 43.
Selection is drawn from the theme and does not go through the SVG
composition.

---

# 32. Theme transition

If the application supports animated theme transitions, the transition should be short and subtle.

**SHOULD** avoid animations that:

* interfere with typing
* cause noticeable flickering
* temporarily reduce text readability
* create flashing regions

A simple immediate transition is acceptable.

---

# 33. Performance

Night Mode must not introduce noticeable editor latency.

It should not cause:

* delayed typing
* delayed cursor rendering
* scrolling stutter
* selection lag
* unnecessary document re-rendering

The implementation **SHOULD** apply theme changes primarily through the rendering/UI layer rather than rewriting document content.

---

# 34. Multi-page documents

Night Mode behavior must remain consistent across all pages.

For example:

```text
Page 1 → dark
Page 2 → dark
Page 3 → dark
```

There must not be accidental white flashes when new pages enter the viewport.

Headers, footers and page separators must also remain consistent.

---

# 35. Page boundaries

If dark document mode is used, page boundaries should remain visible.

For example:

```text
       dark page
┌─────────────────────┐
│                     │
│       content       │
│                     │
└─────────────────────┘
       dark page
```

The boundary may be represented using:

* subtle shadow
* contrast
* thin border
* slightly different background

It should not rely solely on a bright white border.

---

# 36. User preference persistence

The application **SHOULD** remember the user's Night Mode preference.

For example:

```text
User selects:
Dark Mode

Close application
↓
Open application
↓
Dark Mode remains enabled
```

The preference should normally be an **application/user setting**, not a document property.

---

# 37. Document portability

Opening the same document on another computer must not unexpectedly transfer the user's Night Mode preference.

For example:

```text
Computer A
Dark Mode enabled
        ↓
Save document
        ↓
Computer B
Light Mode enabled
```

The document should open according to Computer B's display preference.

---

# 38. Recommended rendering order

For implementation, the visual rendering pipeline should conceptually be:

```text
                 DOCUMENT MODEL
                       │
                       ▼
              Document formatting
                       │
                       ▼
              Night Mode rendering
                       │
          ┌────────────┼────────────┐
          ▼            ▼            ▼
       Selection    Search       Comments
          │            │            │
          └────────────┼────────────┘
                       ▼
                  Cursor/Caret
                       │
                       ▼
                  Final display
```

This is important because Night Mode should be a **display transformation**, while transient UI layers such as selection, search matches and the cursor must remain visible above it.

---

# 39. Mode definitions

A word processor implementing Night Mode should ideally expose three modes:

### Light

```text
UI:       Light
Document: Normal/light
```

### Dark UI

```text
UI:       Dark
Document: Normal/light
```

### Dark

```text
UI:       Dark
Document: Dark display representation
```

Optionally:

### System

```text
OS theme
    ↓
Light or Dark
```

---

# 40. Acceptance criteria

The implementation can be tested against the following requirements.

### MUST

* [ ] Night Mode does not modify document content.
* [ ] Night Mode does not modify document formatting.
* [ ] Night Mode does not create an undo/redo operation.
* [ ] Night Mode does not mark the document as modified.
* [ ] UI changes consistently to the dark theme.
* [ ] Text remains readable.
* [ ] Selection remains readable.
* [ ] Cursor remains visible.
* [ ] Links remain distinguishable.
* [ ] Spell-check indicators remain visible.
* [ ] Comments remain readable.
* [ ] Track Changes remains understandable.
* [ ] Images are not automatically inverted.
* [ ] Find/Replace remains usable.
* [ ] Zoom continues to work independently.
* [ ] Scrolling does not produce light-theme flashes.
* [ ] Printing is unaffected by Night Mode.
* [ ] PDF export is unaffected by Night Mode.
* [ ] Copy/paste is unaffected by Night Mode.
* [ ] Night Mode does not alter the underlying document colors.

### SHOULD

* [ ] Support Light / Dark UI / Dark Document modes.
* [ ] Support following the OS theme.
* [ ] Persist the user's theme preference.
* [ ] Preserve the hue of semantic colors in SVG documents (the lightness is flipped, section 43).
* [ ] Provide sufficient contrast for accessibility.
* [ ] Keep images visually unchanged.
* [ ] Keep page boundaries visible.
* [ ] Avoid pure black/pure white surfaces where unnecessary.
* [ ] Apply Night Mode through the rendering layer.
* [ ] Avoid visible flicker during theme changes.
* [ ] Maintain good performance while switching themes.

---

## 41. Fundamental rule

The most important implementation rule is:

> **Night Mode changes how the document is displayed, not what the document is.**

Therefore:

```text
                SAME DOCUMENT
                     │
          ┌──────────┴──────────┐
          ▼                     ▼
      Light Mode             Night Mode
          │                     │
          ▼                     ▼
    Light rendering       Dark rendering
```

Both modes must ultimately represent **the same underlying document**.

---

# 42. SVG documents: the path a colour takes to the screen

This section is the audit behind the rule in section 4 and section 5. It
names every way a fill or a stroke can arrive in an SVG document, says
where the value is read today, and says why a black value survives the
dark page. It is written before the scene remap so the list is complete
before any code moves.

Scope: an SVG that the reader parses into a scene. That is a fenced
```svg block, an inline SVG block in a markdown file, and a standalone
.svg file opened as a document. An SVG referenced as an image
(``![x](drawing.svg)``) is decoded by the image service and is not part
of this path; section 7 governs it and it stays unmodified.

## 42.1 The path, end to end

1. ``DocumentRenderer::GetSvgDoc`` (src/document_renderer.cpp) takes the
   fence bytes from ``Node::raw``, converts them to UTF-8, and runs
   ``svg::PrepareSvgForAppearance`` on the string. The Windows picture
   path does the same in ``Renderer::GetSvgDoc`` (src/renderer.cpp), and
   the home screen does it in ``WelcomeScreen::SetRecentFiles``
   (src/welcome_screen.cpp).
2. ``PrepareSvgForAppearance`` (src/svgtext.cpp) resolves ``light-dark()``
   to the branch the page shows. That is the only colour work left on the
   markup, and it has to be there: the value is a CSS function, not a
   colour. The colour decision itself is not a string pass any more.
   Before 31d5cfc two more passes rewrote the string, ``AdaptForDark`` and
   ``InkBareText``; both are gone, and section 43.4 says what that costs.
3. ``SvgScene::Load`` hands the rewritten string to the platform's
   reader. Both ports end in the same one: macOS through
   ``src/macos/svg_raster_mac.cpp`` and Windows through
   ``src/windows/svg_raster_win.cpp``, both to ``platform::SvgDoc``
   (src/macos/svg_mac.cpp, despite the directory). ``SvgDoc::Load``
   parses with pugixml and ``ReadShapes`` builds a ``Shape`` per element,
   each with a ``Style`` from ``ReadStyle``.
4. ``SvgDoc::Draw`` (src/macos/svg_mac.cpp) walks the shapes and calls
   ``FillRect``, ``FillRoundedRect``, ``FillEllipse``, ``FillPolygon``,
   ``StrokeRect``, ``StrokeLine``, ``StrokePolygon`` and ``DrawText`` on
   the ``RenderTarget`` seam. Each colour goes through
   ``svg::ForAppearance`` on the way, with the appearance the caller set
   through ``SvgScene::SetAppearance``. ``shape.style.fill`` and
   ``shape.style.stroke`` are not modified.
5. The rasters only forward. ``SvgRenderTarget::Brush`` in
   src/svgdoc.cpp sets the Direct2D brush to the colour it was handed;
   the mac side draws through the same seam. Neither raster reads the
   theme, and neither should.

So the colour decision has to sit at step 3 or 4, in the shared scene.
Nothing below step 4 knows that a dark page exists, and nothing above
step 3 understands an attribute.

## 42.2 Why black survives

The scene has no appearance of its own. ``ReadStyle`` copies what the
markup says and ``Draw`` paints it. Three separate things then go wrong,
and only the first is covered by the textual remap.

- The scene reads only presentation attributes. ``ReadStyle`` reads
  ``fill=`` and ``stroke=`` and nothing else for colour. A fill written
  in a style attribute or in a stylesheet never reaches the ``Style``.
  ``AdaptForDark`` does rewrite ``fill:#000000`` inside a style
  attribute or a ``<style>`` block, but the reader never looks there, so
  the rewritten value is dropped on the floor and the shape falls back
  to the default fill, which is black (``SvgDoc::Load`` seeds the root
  style with ``Color{0, 0, 0, 1}``). A label written
  ``<text style="fill:#000000">`` draws black on a dark page. Measured
  before the change: ``fill='#000000'`` gives #e6e6e6, and
  ``style='fill:#000000'`` gives #000000.
- ``currentColor`` is not resolved anywhere in the scene. ``ReadColor``
  refuses the keyword, ``ReadStyle`` has no ``color`` property, and
  ``AdaptForDark`` leaves the keyword alone on purpose. The element ends
  up with no fill at all and takes the same black default. Measured
  before the change: ``<g color="#000000"><text fill="currentColor">``
  gives #000000.
- The textual remap was a lightness flip. ``AdaptForDark`` mapped
  lightness ``l`` to ``1 - l`` for every colour it could read, so a
  saturated red #cc0000 became #f04242 and a dark grey #333333 became
  #cccccc. It is recorded here because it is the composition the owner
  asked to have back: 31d5cfc replaced it with a neutral-only rule, and
  section 43 describes the flip as it stands now, at draw time.

## 42.3 Every way a colour can arrive

The list is the test list. "Reaches the Style" means the value is
present when ``Draw`` paints, before any remap.

| How the colour is written | Example | Read today | Reaches the Style |
|---|---|---|---|
| Presentation attribute | ``<text fill="#000000">``, ``stroke=`` | ``ReadStyle``, ``ReadColor`` | yes |
| Inline style attribute | ``<text style="fill:#000000">`` | not read for colour; only ``font-style`` is checked | no |
| Stylesheet rule, class selector | ``.label { fill: #000000 }`` with ``class="label"`` | not read; only ``ExtractTextRuns`` parses stylesheets, and that pass does not build the scene | no |
| Stylesheet rule, element selector | ``text { fill: #000000 }`` | not read | no |
| Inherited from an ancestor group | ``<g fill="#000000"><text>`` | ``ReadStyle`` starts from the parent's ``Style`` | yes |
| ``currentColor`` | ``<g color="#000000"><text fill="currentColor">`` | keyword refused, no ``color`` property | no |
| Default when nothing is stated | ``<text>`` with no colour | root style is black, and ``Draw`` falls back to black for text | yes, as black |

Two more forms sit outside colour but change what is painted, and the
remap must not disturb them: ``fill="none"`` as an attribute, which the
reader honours by clearing the fill, and paint servers such as
``url(#grad)``, which the reader treats as no fill at all. The style
form ``style="fill:none"`` is not read, so such a shape keeps the
inherited black fill and paints a black box; that is the same missing
style plumbing as the second row of the table. ``stop-color`` and
``flood-color`` belong to gradients and filters that this reader does
not draw.

## 42.4 What the audit asked for

The scene had to learn the paths it did not read (style attribute,
stylesheet with a class or an element selector, ``currentColor``), and
the decision about a colour had to move out of the string passes and into
one function in the shared scene, so both ports get it from one place and
a test can see the colour that is drawn. 31d5cfc did that. The seven
arrival paths above are the test list, and they pass under the composition
section 43 describes.

---

# 43. The SVG dark composition

## 43.1 The composition

Every colour an SVG scene paints goes through `svg::ForAppearance`
(src/svgappearance.h) on its way to the render target. It takes the colour
the document wrote and the appearance of the page, and answers the colour to
paint. It is the only colour decision on this path, it runs at draw time on
both ports, and it writes nothing back: the source bytes and the parsed
style keep the value the file wrote.

The composition is the one the string pass in src/svgtext.cpp used before
31d5cfc, recovered from `31d5cfc^` and lifted into the scene:

- The colour goes to HSL.
- The lightness flips: `l` becomes `1 - l`.
- A flipped lightness under 0.09 is drawn as the theme's paper.
- A flipped lightness over 0.93 is drawn as the theme's ink.
- Everything between keeps the hue, takes the saturation at 0.85 of what it
  was, and keeps the flipped lightness.
- Alpha is carried across untouched.

The two clamps are what put a white canvas and a black label on the page's
own paper and ink instead of at #fefefe and #010101. Nothing else is a
threshold: a mid grey is flipped like any other colour.

The owner asked for this composition on 2026-12-01, after the neutral-only
rule 31d5cfc introduced changed the look of saturated and mid-dark colours.
It is his choice, recorded here with its cost (43.5) rather than as the
guide's own preference. The seam is kept: one function, draw time, both
ports, reached through `SvgScene::SetAppearance`, so every arrival path in
section 42.3 lands in it.

## 43.2 Why this is not a channel inversion

Section 4.1 forbids inverting the RGB channels, and this composition does
not do that. A channel inversion sends red to cyan because it flips the red
channel while leaving green and blue alone. Flipping lightness in HSL keeps
the hue: #cc0000 stays red, #1f3a93 stays blue, #ffcc00 stays yellow. What
changes is how light the colour is, and the saturation comes down by 15
percent so a pastel fill does not turn neon.

A saturated colour is still visibly different from the value the author
wrote. Sections 4.1, 5.2 and 31 used to read the rule as forbidding that.
The owner overrode that reading on 2026-12-01. What survives is the part
that can still be kept: the hue is preserved, so a reader can tell the error
red from the information blue.

## 43.3 Proof: the old pass and the new function agree

The table sends the same colours through both implementations, with the same
appearance, paper #1e1e1e and ink #e6e6e6. The middle column is
`AdaptForDark` compiled from `31d5cfc^:src/svgtext.cpp`, reading the colour
as CSS text and printing the CSS it wrote. The right column is
`svg::ForAppearance` from src/svgappearance.h, reading the parsed colour and
printing eight-bit hex.

| Written | Old AdaptForDark | Restored ForAppearance |
| --- | --- | --- |
| #000000 | #e6e6e6 | #e6e6e6 |
| #ffffff | #1e1e1e | #1e1e1e |
| #333333 | #cccccc | #cccccc |
| #555555 | #aaaaaa | #aaaaaa |
| #cc0000 | #f04242 | #f04242 |
| #1f3a93 | #758cd7 | #758cd7 |
| #ffcc00 | #ecc113 | #ecc113 |
| #e6e6e6 | #191919 | #191919 |
| #808080 | #7f7f7f | #7f7f7f |
| #0d1117 | #e9ecf1 | #e9ecf1 |
| #000080 | #8989f5 | #8989f5 |
| #cc0000, alpha 0.35 | rgba(240,66,66,0.35) | rgba(240,66,66,0.35) |
| #333333, alpha 0.5 | rgba(204,204,204,0.5) | rgba(204,204,204,0.5) |

The two columns are identical to the byte, not merely to the eye. The old
pass wrote an #rrggbb string and the reader parsed it back, so the colour
that reached the target was already quantized to eight bits per channel. The
new function quantizes the flipped value the same way, and the numbers
therefore agree exactly.

## 43.4 What the draw-time seam cannot reproduce

Three things the old string pass did have no equivalent at draw time. None
of them is a colour the scene used to draw correctly:

- Named CSS colours and other values the old parser could not read. It
  understood hex, `rgb()` and `rgba()`, plus the keywords black and white,
  and copied everything else through unchanged: `fill="red"`,
  `fill="hsl(...)"`, `fill="currentColor"` and `fill="url(#g)"`. The new
  function sees the colour the reader resolved and composes it, so
  `fill="red"` is now drawn as a flipped red instead of as red. That is the
  behaviour the seam exists to give: the value is a colour, so it gets the
  composition.
- `InkBareText` gave every `<text>` without its own fill an explicit ink
  fill, which also overrode a colour inherited from a `<g>`. The seam keeps
  the inherited colour and flips it, so a label under `<g fill="#cc0000">`
  is a flipped red instead of the page ink. The old result was a side
  effect of rewriting markup, not a decision.
- `stop-color` and `flood-color` were rewritten for gradients and filters
  the reader does not draw. The scene never sees them, so nothing is lost
  on screen.

## 43.5 What the composition costs

- A saturated colour changes. Measured: #cc0000 is drawn as #f04242, a
  light red; #1f3a93 as #758cd7; #ffcc00 as #ecc113. The hue survives, the
  value does not.
- A mid grey changes too: #555555 is drawn as #aaaaaa and #333333 as
  #cccccc, so a diagram that used grey for shading has its shading
  inverted.
- A white background and a white stroke behave as they did before the scene
  took the decision: both become the paper. A baked white canvas is drawn as
  the page it sits on, not as a lighter card. White text on that canvas
  disappears with it, on the dark page as on the light one.
- A near black becomes a near white: #3f3f3f is drawn as #c0c0c0. The flip
  applies before any legibility rule would, so only the two clamps are
  thresholds.
- The clamp has an edge. A colour whose flipped lightness lands just above
  0.09 is drawn a hair off the page: #e6e6e6 becomes #191919, which is about
  1.05:1 against a #1e1e1e page. Section 40's "Text remains readable" is not
  true for that value. It is the one measured hole in the composition, and
  it is recorded here rather than papered over.
- Alpha is kept. A faded label keeps its fade; only the colour moves.
- Printing is not affected. It passes the light appearance (section 24.2),
  and the print targets never load a scene.
- Mermaid diagrams are not on this path. src/mermaid/painter.cpp draws them
  from the theme's own tokens (`mermaidNodeFill`, `mermaidText` and the
  rest), and src/layout/svg_mermaid_layout.cpp only measures an SVG fence,
  so neither has a colour from a file to compose.

## 43.6 A file that carries its own dark palette

`light-dark(light, dark)` is how a modern exporter writes both palettes into
one document, and it is the only colour decision that still happens on the
markup: the value is a CSS function, not a colour, so the reader cannot
parse it. The caller resolves it to the branch the page shows before the
document is parsed (src/svgtext.cpp, `ResolveLightDark`), and the scene then
applies the composition from 43.1 to whatever the file chose.

What that means in practice:

- A file with a real dark branch keeps that branch as its input. On a dark
  page the scene receives the dark branch, and a dark branch is usually
  written as a dark neutral against a slightly lighter neutral. The
  composition flips both, so the palette stays coherent instead of becoming
  a light diagram in the middle of a dark page, but the values drawn are the
  flipped ones, not the ones the dark branch wrote.
- A file with only one palette, or with no `light-dark()` at all, has
  nothing to choose, and every colour it draws is flipped.
- `color-scheme: light dark` on the root declares that the file is safe to
  show either way. It is not a colour and the reader ignores it.
- A file that pre-renders a dark page inside itself (a dark rect plus light
  text) comes out as the same pairing with its two values exchanged, on a
  dark page as on a light one. #111111 becomes the ink and #eeeeee becomes
  the paper, so the text is still drawn against its box; what reverses is
  which of the two is light.

## 43.7 What is not evaluated

- Media queries. The stylesheet reader skips an `@media` block whole, so a
  rule inside `@media (prefers-color-scheme: dark)` applies on neither page.
  A file that keeps its dark rules there is shown with its light rules and
  then composed, which reads the same as any single-palette file. Ignoring
  the query is the safe direction: applying a dark block to a light page
  would hide the diagram on the page most readers use.
- Custom properties. `fill: var(--node, #ffffff)` is not a colour the reader
  can parse, so the element keeps the inherited colour, and an inherited
  default of black is composed to the ink on a dark page. The shape is still
  visible; it just does not get the colour the variable held.
- `currentColor` is resolved, against the element's own `color` or the one
  it inherits from its group, and the resolved colour is composed like any
  other.

## 43.8 What the gates see

- The SVG drawing parity job records the scene's drawing commands for the
  seven fixtures in tests/fixtures and tests/markdown-mermaid, and compares
  Windows with macOS. `tests/svg_parity_dump.cpp` sets no appearance, so the
  scene draws every colour at the value the file wrote, and the dump is
  byte-identical before and after this composition: 42 cases, 3096 drawing
  commands, the same bytes. The job neither moves nor protects the
  composition. The table in 43.3 and the tests in tests/svgtext_test.cpp do.
- The capture states do not move. `dark` shows
  tests/fixtures/layout-showcase.md, whose one diagram is a Mermaid fence
  drawn from the theme's tokens, not through this function. `welcome-dark`
  shows the home screen, and a recent-file card previews an SVG only when the
  recent list holds an .svg file, which the QA walk does not seed. No capture
  is a golden: the job compares Windows with macOS, and both run the same
  shared function, so there is no number to regenerate.
- The Mermaid goldens in tests/mermaid/golden carry the engine's own output.
  The pie goldens hold the pie palette (#ECECFF, #ffffde) from the Mermaid
  source and the rest hold geometry. None of them passes through the SVG
  scene, and the suite is unchanged under the composition.
- The layout dump and the transcript digests do not see it either: the
  composition runs at draw time and changes no geometry and no text.
- If the dark composition is to be gated, it needs a dark dump of its own.
  The existing parity job runs light and cannot see it.

---

# 44. The ribbon in dark mode on Windows

This section answers the one question the rest of the guide could not:
what paints the ribbon's tab captions in dark mode, and what this app may
and may not do about them. It is the record behind `SetRibbonDarkMode`
(src/ribbon.cpp) and behind the guard in `tools/check_ribbon_caption.py`.

## 44.1 Who paints the caption

The Windows Ribbon framework (uiribbon.dll) does. The app hands it the
markup (`src/ribbon.xml`, `cmdTabHome` Id 10001 at line 991, the second
tab at line 1015) and one boolean: the reverse-engineered property 2004
on the framework's property store, set in `SetRibbonDarkMode`
(src/ribbon.cpp) and called from `ApplyNativeTheme` (src/app.cpp). The
app draws no part of the tab strip. `src/ribbon.cpp` holds no paint code
for it, and the `WM_PAINT` handlers in `src/app.cpp` belong to the
document window and the table picker.

The framework does not ask the app about a tab either. The trace of the
QA walk (run 46601131443) carries no `UpdateProperty` for 10001 or
10002, and no property of any kind is queried for them. A tab caption is
therefore not a command state, not a `theme.h` token and not an answer of
ours. A tab that reads disabled is not a disabled command.

## 44.2 What it paints

Measured on the `dark` and `doc` captures of run 46601131443
(windows-2022, 1024x768, the QA walk, Home selected):

| Element | Light | Dark |
| --- | --- | --- |
| Strip behind the tabs | #ffffff | #000000 |
| Selected tab's card (Home) | #ffffff | #202020 |
| Ribbon body | #f5f6f7 | #202020 |
| Selected tab's caption | #3c3c3c | #ffffff |
| Other tab's caption (Format) | #3c3c3c | #efefef |

Two things follow from the table. The selected tab has a caption entry of
its own only in dark mode, because in light mode both captions come out
at the same value. And the strip behind the tabs is the window's own
background brush in dark mode (`BLACK_BRUSH`, `ApplyNativeTheme` in
src/app.cpp), not a surface the framework painted: the framework leaves
the strip transparent there.

The framework's inks on that dark ribbon are not all one value. Its
normal caption and label ink is #efefef or #ffffff, and a label it draws
dimmer comes out at #b8b8b8, about 55 levels below the normal ink. That
gap is what a caption drawn in the dimmer entry looks like.

## 44.3 Why the Home tab can read grey

Because the selected tab's caption is drawn from the framework's
selected-tab entry, and on some Windows builds that entry resolves to the
dimmer ink instead of the tab ink. The result is a Home caption at about
the dim tone on a #202020 card, while Format keeps the normal tab ink:
exactly the reading "grey, as if it were disabled". The same artefact
appears in BowPad's own dark-theme screenshot, and BowPad ships the same
property 2004 call, so it is the framework's rendering and not this app's
state, and not a Windows version this project can pin.

## 44.4 What a native ribbon can and cannot be told

- Can: dark or light, through property 2004. Undocumented, in no SDK
  header, reverse engineered by BowPad and TortoiseGit, and dependent on
  the Windows build. The call fails soft and leaves a light ribbon.
- Can: three global HSB colours, `UI_PKEY_GlobalBackgroundColor`,
  `UI_PKEY_GlobalHighlightColor` and `UI_PKEY_GlobalTextColor`, from the
  Ribbon "Customizing Ribbon Colors" guide. They apply to every ribbon
  element, cannot be aimed at one control, and the guide's own rule is
  that the text is darker than the lightest shade of the ribbon, which is
  the light scheme's contract.
- Cannot: a colour for one tab, one caption, or one state. The framework
  queries no colour property for a tab at all.

So the caption cannot be repaired from this side of the API, and a global
text colour is not a repair: it repaints every caption and every label on
the ribbon for the sake of one tab, and on the builds where the framework's
dark table is correct it replaces a right entry with ours.

## 44.5 The decision, and the fallback

The limit is recorded rather than hidden.

The app does not draw a tab strip of its own. The ribbon is native chrome
(AGENTS.md, the layers section), and a hand-painted strip would be a
second chrome implementation that drifts from the framework's layout, its
DPI handling, its KeyTips and its accessibility tree.

It also does not drop property 2004. A light ribbon inside a dark window
is the failure section 2.1 of this guide names, and it is worse than one
dim caption on a tab the reader can still read.

The fallback, if a future Windows build makes that caption unreadable
rather than merely dim, is to stop claiming the dark ribbon: remove the
property 2004 call and let the ribbon be light in a dark window, which is
legible and honest. That is a one-line change in `SetRibbonDarkMode`,
plus this section updated with the reason.

## 44.6 The guard

`tools/check_ribbon_caption.py` measures the two captions in the Windows
captures of every build. It finds the tab row by the File tab's blue
block, reads the first two captions after it, and asserts that the
selected one is at least as bright as the other in dark mode and at least
as dark in light mode, within 8 levels of luminance. Its first run,
on 61c0cc2 in run 46608909035, measured the dark captions at #ffffff
and #efefef (delta +16) and both light captions at #3c3c3c (delta 0),
and passed. The ribbon guidelines carry the same table in section 13.

The check is Windows only on purpose. The mac window wears a native
toolbar and has no ribbon, so there is no counterpart capture to compare
against, and the capture parity job keeps comparing the two platforms for
every other state.
