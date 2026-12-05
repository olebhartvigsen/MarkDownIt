# Plan: Interactive SVG files

Date: 2026-12-01 (revised after a code and spec review)

Status: implementation complete for the first supported SVG interaction subset.
A dated implementation checkpoint is below.

**Implementation checkpoint (2026-12-05):** shared shape hit registration now covers
rect, ellipse, circle, line, polygon and polyline elements. The frame registers
those shapes from the existing SVG tree and routes pointer hover and press
activation through the same interaction model on Windows and macOS. Reset visibility
clears pointer, active, focus and fragment state. Returning from edit mode restores
source animation activity from the base markup rather than stale interaction state.
Verified by 249 shared SVG checks and `tools/check_alignment.sh`. Native Windows,
macOS and CI capture gates remain unverified until their platform runs execute.

Scope: add real interaction to standalone `.svg` documents on Windows and
macOS, while keeping the existing static SVG renderer, image dark mode,
document selection, zoom and print behavior unchanged.

## Goal

An SVG opened in MarkDownIt may contain hyperlinks, pointer feedback,
keyboard focus and declarative animation. Script execution is not supported.
The viewer must never run arbitrary code from a file.

The processing mode this plan targets is not one of the five modes in the
W3C SVG Integration draft.[5] It is "secure animated" (animation on, scripts
off, external references off) plus interaction (hover, focus, links). The
draft defines interaction as "the delivery of DOM Events or the invocation of
any user agent specific UI behaviors such as text selection, focus changing,
link traversal". We use the user agent behaviors and skip DOM event delivery,
because DOM events only matter once scripts exist. This is written down
because the draft's secure modes switch interaction off completely, and a
reader should not assume the opposite.

## Findings from the review that shaped this revision

Each item is a defect in the first version of this plan.

1. `src/svgscene.h` has no interaction, hit-test or animation-time method
   today (`Load`, `SetAppearance`, `Width`, `Height`, `Draw` only). They are
   new work, not reuse.
2. Three places read SVG markup independently: `src/svglink.cpp` (a text scan
   of the XML), `src/svgtext.cpp` (class rules only) and the shared reader
   `platform::SvgDoc` in `src/macos/svg_mac.cpp`. The Windows painter
   (`src/svgdoc.cpp`) wraps that same shared reader, so Windows and macOS
   already paint from one scene. A fourth parser must not be added. One
   element tree must feed the paint path, links, hit-testing, focus and
   animation.
3. Dynamic CSS (`:hover`, `:active`, `:focus`) needs a selector engine with
   specificity and restyle invalidation. `svgtext.cpp` today matches class
   names only. It is its own slice.
4. The reader cuts curves into eight lines and reduces shapes to rect,
   ellipse, line, polygon and text. Hit-testing therefore works on the
   painted polygons, which is also what the user sees. The plan states that
   rule instead of promising "exact path geometry".
5. DirectWrite and Core Text measure text differently, so a 0.01 DIP
   Windows-versus-macOS agreement cannot hold for text. It holds for shapes,
   and for text only under the fake text engine.
6. A standalone `.svg` is wrapped in a `svg` fence by `documentfile.cpp` and
   painted by `DocumentRenderer::PaintOverlays` outside the display list.
   Animation needs a frame clock and a picture-only repaint that do not exist
   yet. Slice 0 designs both.
7. The SVG 2 linking chapter says `href` wins over `xlink:href` when both are
   present.[2] The old test name `XlinkHrefAndHrefAgree` encoded the wrong
   rule.
8. `_self` replaces the current document, which an https URL cannot do inside
   this viewer. The plan now defines the behavior (slice 4).
9. `:visited` is dropped. MDN lists it among the features browsers disable in
   restricted contexts,[11] and the plan had no history store to back it.
10. SMIL is a separate specification from the interaction chapter.[6][7]
    Slice 6 now names an explicit subset and cites the sources.
11. `pointer-events: auto` was missing from the value list. SVG 2 lists
    `auto | bounding-box | visiblePainted | visibleFill | visibleStroke |
    visible | painted | fill | stroke | all | none`.[1]
12. Accessibility was a one-line task and is a large piece of native work. It
    is now out of scope for this plan (see "Decisions").

## Product contract

Native interactive mode (slices 1 to 6):

- Links and same-document `#id` and `svgView(...)` navigation.
- Hover, active and focus states through CSS pseudo-classes.
- `pointer-events` hit-testing on the painted shapes.
- Tab order from `tabindex` and document order, Enter and Space activation.
- `title` and `desc` as pointer text.
- SMIL `animate`, `animateTransform` and `set` for a fixed subset.
- Show, hide and filter: a click on one element changes which other elements
  are visible, with no script (see "Show, hide and filter").
- Text selection stays the existing document behavior, not an SVG editor.

Script execution is never supported. `<script>` and event attributes are inert.

Where interaction applies in the first release:

- A standalone `.svg` document: everything above.
- An `svg` fence inside a `.md` file: links only, as today. No hover, focus,
  animation, show, hide or filter. This keeps the markdown editing surface
  untouched. The design stays open for a later release (slice 0, question 4).

### View mode and edit mode

Interaction exists in view mode only.

- Entering edit mode clears all interaction state (hover, active, focus,
  `:target`, the visibility state, the animation timeline) and stops the
  animation timer. The picture then shows the base state of the markup, with no
  hover, focus, filter or animation.
- In edit mode clicks and Tab go to the editor and never to the SVG. A link does
  not open on a plain click. Slice 0 confirms what the current edit mode does
  with link clicks, and any existing modifier-click behavior is kept.
- Returning to view mode resumes interaction. It starts from the base state of
  the current markup, because the edit may have renamed or removed the elements
  that the old state referred to. The earlier state is not restored.
- Nothing is parsed against a running timeline while the user types, because the
  timeline is stopped in edit mode.
- This is one shared rule, in the interaction model's mode input. The shells
  only report the mode.


## Show, hide and filter

Goal: a click (or Enter on a focused element) on one element, for example a
button drawn in the SVG or a legend entry, changes which other elements are
visible. A filter is the same thing applied to a set: clicking "Category A"
hides everything that is not category A, and "All" brings everything back.
No script runs. The file declares the behavior with standard SVG features, and
the viewer implements those features.

### Mechanisms

Two standard mechanisms ship in the first release.

1. SMIL `set` on `display` or `visibility`, started and ended by click events
   on other elements (`begin="btnA.click"`, `end="btnB.click; btnAll.click"`).
   This is the general mechanism and covers show, hide and exclusive filters.
2. CSS `:target`, driven by links to a fragment (`<a href="#catA">`). A
   fragment link marks one element as the target, and rules such as
   `#catA:target ~ .item-b { display: none }` filter the siblings that follow
   the marker. This covers filters that need no animation timeline and
   survive a pause. The selector subset gains the sibling combinators `~` and
   `+` for it.

### Patterns that must work

Each pattern is a fixture and a named test (Layer 1 `SvgVisibility`):

1. Show: a group is hidden at load (`display="none"`), and a click on a button
   starts a `set` that shows it.
2. Hide: a click on an element hides another element.
3. Exclusive filter: buttons A, B and All, with groups A, B and C. For each
   button X and each group G that is not X, one `set` hides G with
   `begin="X.click"` and `end` listing every other button. Clicking A hides B
   and C, clicking B then ends A's sets and starts B's, clicking All ends
   everything.
4. Toggle: the same button shows and then hides. SMIL has no direct toggle, so
   authors chain `set` elements with syncbase values. The toggle is required.
   Slice 0 uses the browser oracle to find which chained patterns actually
   toggle in a browser, and the supported patterns are exactly those. The model
   is fixed until it matches the oracle on every one of them. If no pure SMIL
   pattern toggles in the browser, work stops and the question comes back to
   the product owner. The viewer does not invent toggle behavior that browsers
   lack.
5. `:target` filter: marker elements with ids, links to them, sibling
   selectors that hide the other items. An empty fragment (`href="#"`) clears
   the target, and so does a fragment that names no element.
6. Keyboard: a focusable button (`tabindex="0"`) fires its click begin on Enter,
   so every filter above works without a pointer.

### Rules

- `display: none` removes an element, and its descendants, from painting,
  hit-testing and the focus order. `visibility: hidden` stops painting and
  hit-testing for `visiblePainted` style values, but a descendant that sets
  `visibility: visible` still shows, as in SVG 2.
- SVG has no layout flow. Hiding an item does not move the others, so a hidden
  item leaves a gap. Authors place items for that. The plan does not add
  reflow, and a test pins that sibling geometry is unchanged.
- After any visibility change the pointer position is hit-tested again with no
  mouse move, so hover and cursor follow what is now under the pointer.
- If the focused element becomes hidden, focus moves to its nearest focusable
  ancestor, or clears if there is none. The control that was clicked stays
  focused unless the click hid it.
- A control that is hidden by its own filter cannot be clicked until its hiding
  interval ends. The fixture and a test cover a filter that hides its own
  buttons, which is an author bug the viewer must survive, not repair.
- The dirty rectangle is the union of the old and new bounding boxes of every
  element whose state changed. The picture rectangle is repainted, and nothing
  else.
- All of this state lives in the viewer. It is reset on reload, on a file
  change on disk, and on a document swap. It is not written to the file, to
  settings or to the undo stack, and it never sets the dirty flag.
- Print, PDF export and Save use the base state of the document: the markup as
  loaded, with no click applied. This is decided: print never follows the
  filtered view in the first release.
- Dark mode and this state are independent.
- Cycles are survivable: a `set` chain whose syncbase values depend on each
  other terminates within the per-tick evaluation cap and a trace line is
  written.

## Existing code to reuse

- `src/svglink.*`: the URL policy (`IsOpenableUrl`, https and mailto only) and
  the `LinkBox` consumers in `document_renderer.cpp`, `renderer.cpp`,
  `app.cpp` and `content_view_mac.mm`. It becomes a thin wrapper over the new
  model, so the call sites do not change in slice 1.
- `platform::SvgDoc` in `src/macos/svg_mac.*` (shared despite its path): the
  one scene both ports paint.
- `src/svgscene.h`: the seam the document renderer calls.
- `svg::Appearance`: the dark-mode remap, applied before interaction state.
- Test infrastructure: `tests/gtest_lite.h`, `tests/fake_text_engine.h`,
  `tests/svg_parity_dump.cpp`, `tests/svg_native_fixture.h`,
  `tools/check_svg_parity.py`, `tools/check_svg_native_parity.py`, the QA state
  walk, `tools/check_test_inventory.py` and the transcript runner.

The ledger row for the SVG fence rasterizer in `references/platform-parity.md`
still says the Windows scene is "over the Direct2D scene", while `svgdoc.h`
says it wraps the shared reader. Slice 0 confirms which is true and the row is
corrected.

## Architecture

### One element tree

New shared files `src/svgtree.h` and `src/svgtree.cpp` (no platform headers)
parse the markup once into an element tree: tag, id, attributes, inline style,
parent, children, source offsets and document order. It enforces the limits in
"Parser limits".

Migration happens in two steps so the static output cannot move by accident:

1. The tree is added and used for the new queries only. `SvgDoc` keeps its
   own paint path. The `svg-parity` dumps must stay byte-identical.
2. In a later commit the paint path reads the tree. The same dumps must stay
   identical, which is the proof that nothing moved.

The text scan in `svglink.cpp` is replaced by tree queries in step 1.

### Shared interaction model

New shared files `src/svginteraction.h` and `src/svginteraction.cpp`. They sit
on top of the tree and the painted shapes and own:

- hit-testing over the painted polygons and text boxes, with computed
  `pointer-events`, `display`, `visibility`, clip and transform;
- a selector engine for the supported CSS subset and a restyle function that
  returns the changed paint properties and the dirty rectangle;
- the interaction state: hovered, active and focused element, pending
  fragment view, tooltip text and cursor kind;
- the focus list and its order;
- the link action, a closed result type (slice 4);
- the animation timeline (slice 6), driven by an injected clock.

It never touches the source text, the undo stack or the dirty flag. Its state
type is small and copyable, so tests can snapshot and compare it.

### The seam

`src/svgscene.h` grows one small interface, kept separate from drawing:

- `SetInteractionState(const SvgInteractionState&)` before `Draw`;
- `HitTest(float u, float v, SvgHit* out)` in user units;
- `FocusableElements()` returns ids in tab order;
- `SetAnimationTime(double seconds)` and `DirtyRect()` after a change.

The scene still draws. The model decides what is hovered, focused or animated
and hands the scene a state to paint. No platform file compares a raw
`pointer-events` string or parses a pseudo-class.

### Frame clock

A shared `SvgAnimationDriver` takes `Tick(double nowSeconds)` and returns
whether anything changed and the dirty rectangle in user units. The shell owns
only the timer that calls it:

- Windows: a `SetTimer` on the content window, started when an animation is
  active and stopped when none is;
- macOS: a timer or display link on the content view, with the same rule.

The clock source is injectable, so tests and QA states never read wall time.
The driver pauses on a hidden, minimized or unfocused window and when printing
or exporting. It repaints only the picture rectangle.

### Platform work

Native shells forward events and own system services:

- Windows: mouse and key messages into the model, redraw scheduling,
  `ShellExecuteW` after the policy returns an open action, tooltip and cursor;
- macOS: `mouseMoved:`, `mouseDown:`, `keyDown:` into the model, redraw
  scheduling, `NSWorkspace` after policy, tooltip and cursor.

## Parser limits

Applied by the tree and enforced by tests:

- Maximum input 8 MiB for an interactive document. Larger files stay static.
- Maximum element depth 256 and maximum element count 200,000.
- No DTD processing and no entity expansion beyond the five predefined
  entities and numeric character references. A document that declares entities
  loads as static, with the entities left unexpanded.
- Maximum 2,000 selectors, each at most 512 bytes.
- Maximum 2,000 animation elements, and at most 500 active animations
  evaluated per tick.
- Anything over a limit degrades to static rendering with a QA trace line. It
  never fails the open.

## Slice plan

### Slice 0: Spike and design review

No product code is committed. The output is a short design note next to this
plan, plus throwaway probes kept out of the repository (capture policy).

Questions to answer:

1. Does `platform::SvgDoc` keep enough per-element data (id, ancestor chain,
   transform, painted polygons) to hit-test without a second pass? If not,
   list the fields to add.
2. Which of the two ledger statements about the Windows scene is correct, and
   does Direct2D paint anything the shared reader does not?
3. What is the dirty-rectangle story for the picture on each shell, and what
   is the cheapest repaint that stays correct with the pinned header band?
4. Can the frame clock run for the fenced picture too, so the fence decision
   can be reversed later without redesign?
5. What do the current edit modes do for a standalone `.svg` and for a fenced
   SVG (what is drawn, and what a click on a link does)? The view and edit
   rule needs this.
6. Read the SMIL timing model (interval list, restart rules) in the SMIL
   Animation Recommendation[6] and SVG Animations[7] end to end, and confirm
   the slice 6 subset against it.
7. Which chained `set` patterns toggle in a browser? Use the oracle on candidate
   patterns, record the supported ones, and write each as a fixture.
8. Is `display` animatable by `set` in the browser, and does `:target` apply in
   a standalone SVG? The oracle answers both.

Exit criteria: each question has a written answer, the slice list is adjusted
if an answer breaks an assumption, and the local Linux loop works (see "Local
loop").

### Slice 1: Element tree and interaction inventory

Tasks:

- Add `svgtree` and the limits above.
- Index ids, tags, attributes, presentation attributes, `<style>` text, links
  and animation elements once.
- Parse `href` and `xlink:href`. When both exist, `href` wins.
- Parse `pointer-events`, `display`, `visibility`, `fill`, `stroke`,
  `tabindex`, `title` and `desc` as defined attributes.
- Keep unsupported features in a QA trace, not silently dropped.
- Rebuild `CollectLinks` on top of the tree. The existing `SvgLinks` tests
  stay green and unchanged.

Acceptance:

- Reading state creates no dirty file and no undo entry.
- The `svg-parity` dumps are byte-identical to the previous commit.

### Slice 2: Pointer hit-testing

Tasks:

- Hit-test the painted polygons (rect, ellipse, line, polygon, flattened
  path) and text boxes, in reverse paint order.
- Implement every `pointer-events` value for the shapes the reader supports,
  following the SVG 2 definitions of fill, stroke and painted regions.[1]
  `bounding-box` uses the object bounding box. `auto` behaves as
  `visiblePainted`.
- Respect `display:none` (also on ancestors), `visibility`, the `clip-path`
  forms the reader supports, and nested transforms.
- Text hit-testing uses the character cell box, which is what SVG 2 specifies.
  Raster images use the whole image box.
- Return the topmost target and, for debugging, the stack of hit elements.
- A cursor kind: default, pointer (link) or text.

Known deviation, recorded in the ledger: hit regions follow the painted
polygons, so a curve cut into eight lines differs from the mathematical curve
by the cut's sagitta. A test pins the bound.

Acceptance:

- The same shared code answers on both ports, so shape hit results are exactly
  equal on Windows and macOS for the same fixture, zoom and point.
- The oracle comparison (Layer 4) agrees outside a 0.5 user unit band around
  every boundary.

### Slice 3: Selector engine and dynamic CSS

Tasks:

- Selector subset: type, class, id, universal, descendant and child
  combinators, attribute presence and equality, `:hover`, `:active`, `:focus`,
  `:focus-visible`, `:target`, `:not()` over simple selectors, the sibling
  combinators `~` and `+`, and a conservative `@media` (`prefers-color-scheme`
  only).
- Specificity and cascade order: presentation attributes, then author rules,
  then inline style.
- Restyle on state change, returning the changed properties and the dirty
  rectangle. Properties that change layout (font size, geometry) are ignored
  in the first pass and traced. `display` and `visibility` are not layout in
  SVG and are restyled.
- `:target` follows the fragment state held by the model (slice 4).
- `:visited` is not supported.
- `light-dark()` stays resolved by the caller before this runs.

Acceptance:

- A state change repaints only the affected elements' rectangle.
- With no dynamic rules in the file, nothing is restyled and the output is
  unchanged.

### Slice 4: Links and fragments

The link action is a closed type:

- `None`
- `OpenExternal(url)` for https and mailto only
- `ShowFragment(viewSpec)` for `#id`, `#viewId` and `#svgView(...)`
- `Denied(reason)` for everything else

Tasks:

- External: https and mailto open in the system browser. `http` is refused, as
  today, with a reason. `javascript:`, `data:`, `file:`, `vbscript:`, custom
  schemes and relative URLs are refused.
- `target`: `_blank` opens the browser, and so does `_self` for an https or
  mailto URL, because the viewer has no other browsing context to navigate.
  `_parent`, `_top` and named targets are refused. Same-document fragments
  ignore `target`.
- Internal: `#id` makes that element the `:target`, brings it into view and
  focuses it when it is focusable. `#` alone, or a fragment that names no
  element, clears the target. A bare view name selects a `<view>` element. `svgView(viewBox(...))`
  and `preserveAspectRatio` set the visible region. Media fragments (`xywh`,
  time) are refused.
- Nested `<a>` is invalid. The inner anchor is ignored.
- Animation `href` values are same-document only, per the linking chapter.[2]
- Keyboard: Enter activates a focused link. Space activates a focused
  non-link element only where SVG 2 says it fires click.[1]

Acceptance:

- A link never reaches the shell as a raw string. The shell receives an
  action and opens only `OpenExternal`.
- Link hit areas use the shared hit-test, not the old union box.

### Slice 5: Focus and tooltips

Tasks:

- Focusable set per SVG 2: valid `<a>` links, and rendered elements with a
  valid integer `tabindex`.[1] Elements with `display:none`, or inside
  `<defs>`, never take focus.
- Order follows the HTML `tabindex` rules: positive values first in ascending
  order, then zero and links in document order. Negative values are skipped by
  Tab but focusable by pointer.
- The shell draws a focus ring in both color schemes. A document rule
  `outline: none` does not remove it.
- The pointer tooltip comes from `title`, then `desc`.
- Focus never moves the document caret or selection.
- When the focused element is hidden, focus moves to the nearest focusable
  ancestor or clears (see "Show, hide and filter").
- Accessibility is out of scope: no accessible names, no UIA or NSAccessibility
  tree, no screen reader support work. The ledger records this as a standing
  gap.
- SVG text selection ships only if a native engine returns exact glyph
  ranges. Otherwise it is documented as unsupported.

Acceptance:

- Tab order is identical on both ports for every fixture.

### Slice 6: Declarative animation

Subset, stated up front:

- Click and Enter on a focusable element both fire `click` for event begin
  values, per SVG 2.
- Elements: `animate`, `animateTransform` (translate, scale, rotate, skewX,
  skewY) and `set`. `animateMotion`, `mpath` and `animateColor` are out of the
  first pass and are traced.
- `attributeName` is limited to paint and geometry properties the reader
  already paints: `fill`, `stroke`, `opacity`, `fill-opacity`,
  `stroke-opacity`, `stroke-width`, `x`, `y`, `width`, `height`, `cx`, `cy`,
  `r`, `rx`, `ry`, `transform`, `visibility` and `display`. Slice 0 checks
  `display` against the browser oracle. If it is not animatable there, only
  `visibility` ships and the filter fixtures use it.
- Values: `values`, `from`, `to`, `by`, `keyTimes`, `keySplines`, `calcMode`
  (`linear`, `discrete`, `paced`, `spline`), `additive` and `accumulate`.
- Timing: `begin` and `end` with offsets, `indefinite`, event values (`click`,
  `mouseover`, `mouseout`, `focusin`, `focusout` and their element-id forms)
  and syncbase values (`id.begin`, `id.end` with an offset). Also `dur`,
  `repeatCount`, `repeatDur`, `min`, `max`, `fill` (`freeze`, `remove`) and
  `restart`.
- `beginEvent`, `endEvent` and `repeatEvent` are not supported, because there
  is no script to listen for them.

Behavior:

- The timeline is a pure function of document time and the recorded event
  times, so any time can be evaluated without stepping.
- Static files with no animation elements are byte-identical in output and
  never start a timer.
- Print, PDF export and Save use the static state and never the clock.
- Animation pauses when the window is hidden or unfocused and resumes in
  place.

Acceptance:

- At fixed times 0, 500, 1000 and 1500 ms the evaluated attribute values are
  exactly equal on both ports.

### Slice 6b: Show, hide and filter

Slice 6 delivers the timeline, and slice 3 delivers `:target`. This slice
proves they work together as the patterns in "Show, hide and filter".

Tasks:

- A shared visibility state: the set of elements currently hidden by the
  timeline and by `:target` rules, with one query, `IsVisible(id)`, used by
  painting, hit-testing and focus.
- Re-hit-test after every visibility change, focus repair, and the dirty
  rectangle rule.
- Reset on reload, file change, document swap and entering edit mode.
- The toggle patterns that slice 0 found.

Acceptance:

- All six patterns pass on both ports with identical visible sets.
- Every supported toggle pattern matches the browser oracle.
- A filter click on a 1,000 item fixture touches only the affected elements
  (work-count budget, Layer 9).

### Slice 7: Documentation, QA states and CI gates

- `references/svg-interaction.md`: the contract, the subset lists and the
  limits.
- Ledger rows for every standing difference (accessibility not supported, timer
  owner, hit region deviation).
- The QA states and gates in "Test plan" and "CI gates".

## Native shell and command changes

The feature is shared except for the timer, input forwarding and system
services. Commands are optional.

If controls are added (Play and Pause animation, Restart animation, Focus first
interactive element), each needs a row in `src/commands.h`, a row in
`commands::RequirementsOf` (`src/commandstate.cpp`), ribbon XML and a mac
selector, and a ledger row, following `references/ribbon-menu-guidelines.md`
and `references/macos-native-chrome.md`. `commandstate_test` covers the
requirements row. Pointer and keyboard work without any menu item, so the first
release ships without one.

## Security rules

Each rule has a named test in Layer 8.

- No `javascript:`, `data:`, `file:`, `vbscript:` or custom-scheme action.
- No relative resource URL is resolved from the file system.
- All resources must be part of the document itself. No external script,
  stylesheet, font, image, `use`, `feImage` or CSS `url()` load, whatever the
  scheme and whether the URL is absolute or relative. Same-document references
  (`#id`) and `data:` URIs inside the file are the only allowed references.
  An external reference is dropped and traced, and the rest of the picture still
  draws.
- No network call from native mode.
- The shell receives an action value and never a raw URL string from the
  document.
- XML entity expansion and unbounded input are limited by the parser limits.
- Hover, click and animation never write to the source, the dirty flag or the
  undo stack.
- Print and Save use the static document.
- Draw-time code never gives a platform handle to anything document-controlled.

## Test plan

The suites are written with the slice they test. Each test is committed failing
first against a stub, then the code makes it pass. Both the Windows and the
Apple test targets get every shared suite.

### Principles

1. Shared logic is tested once, in both runners, with the fake text engine.
   Same inputs, same bytes out. This is the gate for parity.
2. Nothing in a test reads wall time, the network, fonts or the display. The
   clock, the engine and the input are injected.
3. Expected values come from a source other than the code under test: the spec
   text, a hand derivation written in the test, or the browser oracle. A golden
   is never edited to match new output. If a golden is wrong, the fix goes in
   the same commit with the reason in the commit message.
4. Platform tests cover only what the platform owns: input routing, timers,
   cursor, tooltip, pixel paint and the system open call. They do not re-test
   shared logic.
5. Each security rule has a test that fails when its guard is removed.
6. A suite that only one platform can run needs a row in the test table of
   `references/platform-parity.md`.

### Fixtures

All under `tests/fixtures/svg-interaction/`. Shape-only fixtures have no text,
so pixel probes never depend on a font.

| File | Content |
|------|---------|
| `shapes.svg` | rect, circle, ellipse, line, polygon, curved path, nested groups with transforms |
| `pointer-events.svg` | one shape per `pointer-events` value, plus stacked pairs |
| `hidden.svg` | `display:none`, `visibility:hidden`, hidden ancestor, `defs` content |
| `clip.svg` | `clip-path` and a transformed clip |
| `links.svg` | https, mailto, http, `javascript:`, data, file, relative, nested anchor, `xlink:href` plus `href`, `target` variants |
| `fragments.svg` | `#id`, `<view>`, `svgView(...)`, a missing id |
| `focus.svg` | links and `tabindex` of 0, 1, 2 and -1, a hidden focusable |
| `states.svg` | `:hover`, `:active`, `:focus`, specificity ties, an `outline: none` rule |
| `anim-basic.svg` | `animate` (linear, discrete, paced, spline), `set`, `animateTransform` |
| `anim-timing.svg` | offsets, `indefinite`, event begin, syncbase, `repeatCount`, `repeatDur`, `fill` |
| `text.svg` | text, `title`, `desc` |
| `show-hide.svg` | one button that shows a group, one that hides another, nested hidden parent with a visible child |
| `filter.svg` | buttons A, B, C and All, nine items in three groups, a keyboard-reachable variant with `tabindex` |
| `filter-self-hide.svg` | a filter that hides its own buttons, and a `set` syncbase cycle |
| `toggle.svg` | every chained `set` toggle pattern that slice 0 found, one per group |
| `target-filter.svg` | marker elements, `<a href="#...">` links, sibling-selector filters, a clear link |
| `filter-large.svg` | 1,000 items in ten groups with ten buttons, generated in the test and also committed for the oracle |
| `external-resources.svg` | image `href` with https, http, file and relative URLs, `@import`, `@font-face` `url()`, external `use` and `feImage`, CSS `url()`, plus a `data:` image and a `#id` `use` that must still work |
| `script-inert.svg` | `<script>`, event attributes, an external script `href` |

The limit fixtures (deep nesting, element flood, entity bomb, long selector)
are generated inside the tests, not committed.

### Layer 1: shared unit suites (both runners)

Registered in both CMake test targets. The names are the `suite.case` strings
that `--list` prints and `check_test_inventory.py` compares.

| Suite | Cases |
|-------|-------|
| `SvgTree` | `IndexesEveryIdAndLink`, `HrefWinsOverXlinkHref`, `PreservesSourceBytes`, `LimitsDegradeToStatic`, `EntityBombLoadsStatic`, `DepthLimit`, `ElementCountLimit`, `MalformedXmlIsRejectedCleanly`, `ForeignObjectHasNoEventDom`, `UnsupportedFeaturesAreTraced` |
| `SvgHit` | `FilledShape`, `StrokedShape`, `FillOnlyAndStrokeOnly`, `PointerEventsEachValue`, `PointerEventsNonePassesThrough`, `AutoIsVisiblePainted`, `BoundingBoxMode`, `DisplayNoneAndAncestor`, `VisibilityHidden`, `NestedTransforms`, `ClipBoundary`, `TopmostWins`, `TextCharacterCell`, `ImageWholeBox`, `CurveDeviationBound`, `ZoomIndependent` |
| `SvgSelector` | `TypeClassId`, `Combinators`, `AttributeSelectors`, `HoverActiveFocus`, `FocusVisible`, `NotSimple`, `SpecificityOrder`, `PresentationAttributeLosesToRule`, `InlineStyleWins`, `MediaColorScheme`, `UnsupportedSelectorIsDropped`, `VisitedIsIgnored`, `RestyleReturnsDirtyRect`, `NoDynamicRulesNoRestyle` |
| `SvgLinkPolicy` | `UrlCorpus` (table driven, Layer 8), `TargetMatrix`, `FragmentIdResolves`, `ViewElementResolves`, `SvgViewParsesViewBox`, `MediaFragmentRefused`, `NestedAnchorIgnored`, `DeniedActionCarriesNoUrl`, `AnimationHrefSameDocumentOnly` |
| `SvgFocus` | `OrderPositiveThenDocument`, `NegativeSkippedByTab`, `HiddenNeverFocusable`, `DefsNeverFocusable`, `LinkFocusableWithoutTabindex`, `EnterActivatesLink`, `SpaceOnNonLink`, `TooltipFromTitleThenDesc`, `FocusLeavesCaretAlone`, `OutlineNoneKeepsRing` |
| `SvgSmilTiming` | `SyncbaseCycleTerminates`, `OffsetBegin`, `Indefinite`, `EventBegin`, `SyncbaseBegin`, `SyncbaseEnd`, `RepeatCount`, `RepeatDur`, `MinMax`, `RestartAlways`, `RestartWhenNotActive`, `RestartNever`, `EndBeforeBegin`, `IntervalList` |
| `SvgSmilValues` | `LinearFromTo`, `By`, `Values`, `KeyTimes`, `KeySplines`, `Discrete`, `Paced`, `AdditiveSum`, `AccumulateSum`, `FillFreeze`, `FillRemove`, `TransformKinds`, `ColorInterpolation`, `LengthInterpolation`, `UnknownAttributeTraced` |
| `SvgVisibility` | `ClickShowsHiddenGroup`, `ClickHidesGroup`, `ExclusiveFilterHidesOthers`, `FilterSwitchAToB`, `FilterAllRestores`, `ToggleTwoSetPattern`, `TargetShowsGroup`, `TargetSiblingFilter`, `EmptyFragmentClearsTarget`, `UnknownFragmentClearsTarget`, `SiblingCombinators`, `HiddenElementNotHit`, `HiddenElementNotFocusable`, `FocusedElementHiddenMovesFocus`, `HoverReevaluatedWithoutMove`, `VisibleChildOfHiddenVisibilityShows`, `DisplayNoneAncestorWins`, `NoReflowOfSiblings`, `DirtyRectCoversOldAndNew`, `EnterOnFocusedButtonFires`, `SelfHidingFilterSurvives`, `StateResetOnReload`, `StateResetOnDocumentSwap`, `StateResetOnFileChange`, `PrintUsesBaseState`, `SourceDirtyUndoUnchanged`, `DarkModeIndependent`, `ToggleEachOraclePattern`, `ToggleSurvivesRapidClicks`, `ToggleStateClearedInEditMode` |
| `SvgInteractionSession` | `SourceBytesUnchanged`, `DirtyFlagUnchanged`, `UndoDepthUnchanged`, `StateSnapshotRoundTrip`, `HoverMoveSequence`, `PressReleaseClick`, `DragOffTargetCancelsClick`, `FocusAndPointerCoexist`, `DocumentSwapResetsState`, `ReloadResetsState`, `AppearanceChangeKeepsState`, `EditModeClearsAllState`, `EditModeStopsTimer`, `EditModeClickGoesToEditor`, `ViewModeResumesFromBase`, `EditRenamedIdThenViewIsClean`, `FencedSvgLinksOnlyInViewMode`, `FencedSvgNoInteractionInEditMode` |
| `SvgInteractionTranscript` | replays `tests/transcripts/svg_interaction/*.json` (Layer 2) |
| `SvgInteractionPolicy` | the security tests (Layer 8), including `ExternalResourcesAreDropped`, `DataUriAndSameDocumentStillDraw`, `ExternalResourceNeverFetched` |
| `SvgInteractionFuzz` | the bounded seeded fuzz (Layer 9) |
| `SvgInteractionPerf` | the work-count budgets (Layer 9) |

The existing `SvgLinks`, `SvgText` and `SvgDocTransform` suites stay unchanged
and green. If an existing assertion must change, the commit message says why.

### Layer 2: interaction transcripts (digest parity)

The editing transcripts already prove that both runners give one digest for the
same command list (`tests/transcripts/`, `tools/check_transcript_parity.py`).
Interaction uses the same mechanism, in `tests/transcripts/svg_interaction/`:

```json
{
  "name": "hover-then-click-link",
  "fixture": "svg-interaction/links.svg",
  "zoom": 1.0,
  "commands": [
    { "cmd": "move", "u": 40, "v": 30 },
    { "cmd": "press", "u": 40, "v": 30 },
    { "cmd": "release", "u": 40, "v": 30 },
    { "cmd": "key", "key": "Tab" },
    { "cmd": "advance", "ms": 500 }
  ],
  "expected": {
    "hovered": "a1",
    "focused": "a1",
    "action": { "kind": "OpenExternal", "url": "https://example.com/docs" },
    "dirty": false,
    "undo_depth": 0
  }
}
```

Each run also emits a digest of the full state sequence, and the
`transcript-parity` job compares the two digests. The minimum set:
hover-in-out, press-drag-off-cancels, one link click per action kind, tab cycle
with `tabindex`, shift-tab wrap, fragment jump, animation begin on click,
animation restart, focus then hover, and a dark-mode toggle in mid-hover.
For show, hide and filter: filter A, filter A then B, filter All resets,
keyboard Tab then Enter on a filter button, `:target` link then clear link,
hide the focused element, hide the element under the pointer, and filter then
reload. For modes: filter, enter edit mode, rename an id, return to view mode
(must be the clean base state); a click in edit mode; a toggle clicked ten times.

### Layer 3: dump parity (both runners, compared on Linux)

A new target `MarkDownIt.svg-interaction-dump` (a twin of
`svg_parity_dump.cpp`) runs on both platforms with the fake engine and writes
JSON:

- hit results for a point grid over each fixture at zooms 0.4, 1 and 2,
  including the stack of hit elements;
- the focus order and names for each fixture;
- restyle results (changed properties, dirty rectangle) for a scripted state
  sequence;
- animation values for a list of elements at 0, 250, 500, 1000, 1500 and 3000
  ms;
- the visible element ids after each step of the filter and `:target`
  sequences, and the hit results with a filter active.

`tools/check_svg_interaction_parity.py` compares the macOS and Windows files.
The code is shared, so the tolerance is zero for everything, text included,
because the fake engine fixes the text metrics. The checker has its own tests
(`tools/test_check_svg_interaction_parity.py`), including a case that must fail
when one value is moved. It runs in the existing `svg-parity` job.

### Layer 4: oracle (browser reference, run in CI)

Expected hit and animation values need a source other than this code. A small
oracle in `tools/svg-interaction-oracle/` follows the pattern of
`tools/mermaid-oracle`:

- It loads each fixture in headless Chromium and records
  `document.elementsFromPoint` for the same grid, and the computed attribute
  values of animated elements at the same fixed times (through
  `SVGSVGElement.setCurrentTime`).
- For the filter fixtures it clicks each button with a real pointer click and
  records the computed `display` and `visibility` of every item, and
  `elementsFromPoint` with the filter active. For `:target` fixtures it
  navigates to each fragment and records the same values. This is also how
  slice 0 settles whether `display` is animatable by `set`, whether `:target`
  applies in a standalone SVG, and which chained `set` patterns toggle. The oracle clicks each toggle fixture
  repeatedly, including rapid double clicks, and the model must match every
  step.
- Output goes to `tests/golden/svg-interaction-oracle.json`, committed.
- A shared test compares the model against that golden. Points within 0.5 user
  units of a boundary are skipped (polygon cut deviation). Text points are
  skipped, because glyph cells differ between engines.
- The `oracle` job regenerates the file in CI and fails if it differs from the
  committed copy, so the golden cannot drift from the browser.
- Where Chromium and the spec disagree, the spec wins and the fixture point is
  removed with a comment. That is the only reason a point may be dropped.

### Layer 5: native adapter tests (one per platform)

These test only what the platform owns.

Windows (`SvgInteractionWin`, in the Windows branch of the test target):

- `WM_MOUSEMOVE`, `WM_LBUTTONDOWN`, `WM_LBUTTONUP` and `WM_KEYDOWN` posted to
  the content window of a hidden test host reach the model and produce the same
  state as the shared API call. This tests the `WndProc` route, which shared
  tests cannot see.
- The animation timer starts only while an animation is active, stops after
  `fill=freeze` ends, and stops when the window is minimized. A fake timer
  factory is injected, so no real time passes.
- The cursor kind and tooltip text requested by the shell match the model.
- The open-URL call receives a value only for `OpenExternal`. A fake shell
  records the calls.

macOS (`SvgInteractionMac`, an `.mm` file in the Apple test target beside
`svg_native_mac_test.mm`):

- A synthesized `NSEvent` passed to `mouseMoved:`, `mouseDown:`, `mouseUp:` and
  `keyDown:` on the content view produces the same state as the shared API
  call. No accessibility permission is needed, because nothing posts a system
  event.
- The timer starts and stops under the same rules, with a fake timer.
- Cursor, tooltip, and a fake open-URL seam in place of `NSWorkspace`.

Both platforms also test the mode switch: a fake mode change from view to edit
clears the state and stops the fake timer, and a click in edit mode reaches the
editor.

Both rows go into the test table of `references/platform-parity.md`.

### Layer 6: native pixel probes (both runners, compared on Linux)

The existing native probes (`tests/svg_native_fixture.h`, `svg-native.json`,
`tools/check_svg_native_parity.py`) sample pixels at points that avoid
antialiased edges. The same approach covers interaction states:

- `svg_interaction_fixture.h` renders `states.svg` (shape-only) in base, hover,
  active and focus states and, for animation, at fixed times 0, 500 and
  1000 ms, into an offscreen target on each platform.
- `filter.svg` is rendered after each filter step. Probe points inside a hidden
  item read the background color, and points inside a visible item read its
  fill, so a wrong hide shows up as a color, not a layout guess.
- The probe list gives a point, an expected color and a name, away from edges,
  so fonts and antialiasing cannot move the result.
- Each runner writes `svg-interaction-native.json`. The comparison tool is
  extended with the new probe names, and its test file gets a case that must
  fail on a changed color.
- Windows paints through Direct2D and macOS through Core Graphics, so this is
  a real cross-engine check.

### Layer 7: QA state captures (CI only)

Screenshots are taken only in CI (`tools/check_capture_policy.py`). The QA walk
already announces named states. New states go into `MARKDOWNIT_QA_STATES` on
both platforms:

- `svg-base`, `svg-hover`, `svg-active`, `svg-focus`, `svg-link-fragment`
- `svg-anim-0`, `svg-anim-mid`, `svg-anim-end`
- `svg-filter-a`, `svg-filter-all`, `svg-target-b`
- `svg-toggle-on`, `svg-toggle-off`, `svg-edit-mode-base`
- `svg-hover-routed`, `svg-focus-routed`, `svg-filter-a-routed`

The first group drives the model through the shared API with an injected clock,
so the screen shows an exact state. The `-routed` states drive the same
interaction through the real shell route: a posted `WM_MOUSEMOVE` on Windows
and a synthesized `NSEvent` on macOS, delivered inside the app. On each
platform the routed capture must match the injected one in the picture
rectangle. That is a same-platform comparison and is expected to be exact. It
proves the shell route and the shared API agree.

Cross-platform comparison of these states uses probe points on text-free
fixtures (`tools/check_svg_capture_probes.py`, tolerance 8 per channel at probe
centers). `compare_platform_captures.py` is not used for them, because it
compares document row structure and these pictures are not rows of text. The
probe checker has its own tests.

Print: a `svg-print` state prints the document while hovered and with an
animation mid-flight. The output of `MARKDOWNIT_QA_PRINT_PDF` is compared with
the same print made in the base state. The page count and the extracted draw
commands must be identical.

### Layer 8: security tests (`SvgInteractionPolicy`)

Table driven, so that removing a guard turns a row red.

URL corpus (`SvgLinkPolicy.UrlCorpus`), each row `input -> expected`:

- Allowed: `https://example.com/a`, `HTTPS://EXAMPLE.com`, `mailto:a@b.dk`.
- Refused: `http://example.com`, `javascript:alert(1)`, `JaVaScRiPt:x`,
  `java\tscript:x`, `java\nscript:x`, `&#x6A;avascript:x`, leading and trailing
  spaces and control characters, `data:text/html,x`, `file:///etc/x`,
  `vbscript:x`, `ms-settings:`, `ftp://x`, `//example.com`, `/abs/path`,
  `rel/path`, `..\x`, `\\server\share`, `https://user@host` (userinfo),
  `https://` with no host, a 4,097 byte URL, an embedded NUL and `https:\\x`.
- Each refused row returns a `Denied` action with a reason string and no URL.

Inert script pins (`script-inert.svg`):

- Loading the file starts no network request (a fake fetch seam counts zero
  calls).
- `<script>`, `onclick` and the other event attributes produce a QA trace line
  and no state change.
- An external script `href` is never opened, resolved or fetched.

Resource limits:

- Each parser limit has a test that exceeds it and asserts static rendering, a
  trace line and no crash.

Immutability:

- After a long mixed sequence of moves, presses, keys and clock ticks, the
  source buffer hash, the dirty flag, the undo depth and the caret position
  equal their values before.

Filter state:

- Visibility state is never written to the source, to settings or to any
  file, and a test reads the settings store and the buffer after a long filter
  sequence.
- A hostile file that hides every element, or chains `set` elements in a cycle,
  renders blank or settles, never hangs, and writes a trace line.

Shell boundary:

- A static check, `tools/check_svg_interaction_policy.py`, runs in
  `alignment-static`. It fails if a shell file passes a document string to
  `ShellExecute` or `openURL` outside the action path, or if the literal
  `pointer-events` appears outside the shared SVG files. It has its own tests.

### Layer 9: robustness and performance

Fuzz (`SvgInteractionFuzz`): a seeded mutator (fixed seed list, 2,000 cases per
fixture, bounded runtime) flips, drops and duplicates bytes in each fixture and
runs load, hit-test, restyle and 3 seconds of animation time. The assertion is
no crash, no hang, no sanitizer report and no state outside the limits.

Sanitizers: a new `svg-shared-sanitize` job on `ubuntu-latest` builds the
shared SVG suites, the fuzz suite and the dump tool with
`-fsanitize=address,undefined` and runs them. This works today: the existing
`svglink_test` compiles and passes with those flags under the local Linux g++
(39 checks, 0 failures), and the `svg-parity` and `layout-parity` jobs already
run on Linux.

Performance budgets are counts, not milliseconds, so they do not flake:

- Hit-test examines at most a fixed ceiling of candidates on the 200,000
  element fixture, measured by a counter in the model.
- One restyle touches only the elements whose selectors mention the changed
  state, asserted by a counter.
- One animation tick evaluates only active animations, asserted by a counter.
- A frame with no active animation does no work and requests no timer.
- One filter click on the 1,000 item fixture re-evaluates only the `set`
  elements whose begin or end names the clicked button, and dirty-rects only
  the changed items.

### Layer 10: manual and exploratory (not a gate)

A short checklist run once per release candidate on real hardware, because CI
cannot cover it: real mouse and trackpad hover feel, high DPI and mixed DPI
monitors on Windows, Retina on macOS, focus ring visibility in light and dark, and an animation left
running for ten minutes (CPU use, and the timer stopping on minimize). Results
go in `references/macos-qa.md` for macOS and in the Windows QA notes. This layer
never replaces an automated test.

### Traceability

| Requirement | Layers |
|-------------|--------|
| Hit-testing follows `pointer-events` | 1 `SvgHit`, 3, 4 |
| Hover, active and focus styling | 1 `SvgSelector`, 3, 5, 6, 7 |
| Links open only safe URLs | 1 `SvgLinkPolicy`, 5, 8 |
| Fragments and views | 1 `SvgLinkPolicy`, 2, 7 |
| Tab order and names | 1 `SvgFocus`, 3, 5 |
| Animation values and timing | 1 `SvgSmil*`, 3, 4, 6, 7 |
| Show, hide and filter by click, key or fragment | 1 `SvgVisibility`, 2, 3, 4, 6, 7 |
| Visibility state stays in the viewer | 1 `SvgVisibility`, 8 |
| Clock, timers, pause | 1, 5, 9 |
| Interaction off in edit mode, resumes from base | 1 `SvgInteractionSession`, 2, 5, 7 |
| No external resources | 1 `SvgTree`, 8 |
| Toggle matches the browser | 1 `SvgVisibility`, 3, 4, 7 |
| Source, dirty and undo untouched | 1 `SvgInteractionSession`, 2, 8 |
| Print and export stay static | 1 `SvgInteractionSession`, 7 |
| Scripts inert | 8 |
| Parser limits | 1 `SvgTree`, 8, 9 |
| Windows and macOS agree | 2, 3, 6, 7 |
| Shell route equals shared API | 5, 7 |
| No parser drift | 1, `svg-parity` dumps byte-identical |

### Local loop

The shared SVG suites compile and run on this Linux machine with plain `g++`
(`gtest_lite`, the shared sources and `tests/test_main.cpp`), under AddressSanitizer
and UBSan. Every shared slice is developed against that loop. Native tests and
captures run only in CI. `tools/check_alignment.sh` runs before every push.

## CI gates

Added to the existing workflow. Only the sanitizer job is new infrastructure.

| Gate | Where |
|------|-------|
| Shared suites in both test targets | `build` (Windows) and `macos` jobs |
| `svg-interaction-dump` JSON from both | `build` and `macos`, compared in `svg-parity` |
| `svg-interaction-native` probes from both | same jobs |
| Interaction transcripts and digest compare | `transcript-parity` |
| Oracle regeneration equals golden | `oracle` job |
| Policy static check and its tests | `alignment-static` |
| Sanitizer and fuzz run (new job) | `svg-shared-sanitize`, `ubuntu-latest` |
| Test inventory parity | `test-inventory-parity` |
| QA states and probe compare | `build`, `macos`, `capture-parity` |
| `svg-parity` and `layout-parity` dumps unchanged | existing jobs |
| Ledger rows for each standing difference | `check_parity_ledger.py` |

## Commits and merge order

One commit per independently green slice. Each is built on both platforms, its
CI run is read on its own head SHA, and only then is the next slice built on
it. Each commit carries its tests.

1. Slice 0 design note (documentation only), with the oracle probes for the
   toggle patterns, `display` and `:target`.
2. Element tree, inventory and links rebuilt on the tree (slice 1), with the
   `svg-parity` dumps unchanged.
3. Pointer hit-testing, the dump tool and the oracle (slice 2).
4. Selector engine and dynamic CSS (slice 3).
5. Links and fragments (slice 4).
6. Focus and tooltips (slice 5).
7. Animation and the frame clock (slice 6).
   7b. Show, hide and filter, and the toggle (slice 6b).
8. Documentation, QA states and the remaining gates (slice 7).

A real platform difference gets a named ledger row. It is never hidden behind a
looser tolerance.

## Decisions

All answered by the product owner.

- Script execution: not supported. Scripts are inert and nothing from the file
  runs.
- Resources: everything must be part of the document itself. No external
  resources of any kind. `data:` URIs and `#id` references inside the file are
  allowed.
- SMIL: the subset in slice 6.
- SVG text selection: only if a native engine proves exact glyph ranges.
  Otherwise it is documented as unsupported.
- Fenced SVG in `.md`: links only. Interaction exists in view mode only. In
  edit mode the state is cleared and interaction is off, and it resumes from the
  base state when the user returns to view mode ("View mode and edit mode").
- Accessibility: out of scope for now. No names, no UIA or NSAccessibility tree.
- `target`: as defined in slice 4.
- Print and PDF: always the base state in the first release. Printing the
  filtered view is not planned.
- Layer panel: out of scope.
- Toggle pattern: required. It must match the browser oracle (slice 6b).
- "Reset view" command: out of scope for the first release, since reload does
  the same. A later release.

## Out of scope for the first implementation

- ECMAScript execution and DOM mutation by script;
- external scripts and network fetches from SVG;
- a native process, file or clipboard bridge;
- `<foreignObject>` HTML interaction;
- `<iframe>`, `<object>` and nested documents;
- drag and drop and text editing inside SVG;
- `animateMotion`, `mpath`, `animateColor`, CSS animations and transitions;
- accessibility support (names, UIA, NSAccessibility, screen reader testing);
- the layer panel and its commands;
- a "Reset view" command, and printing a filtered view;
- interaction in fenced SVG, and interaction in edit mode;
- reflow of remaining items after a hide, filtering by script, `:has()`,
  form controls and `:checked` tricks, `<switch>` and `systemLanguage`;
- `:visited`, media fragments, and the `beginEvent`, `endEvent` and
  `repeatEvent` DOM events.

## Definition of done

- Links, hover, focus, `pointer-events` and the SMIL subset behave identically
  on Windows and macOS, proven by Layers 2, 3 and 6.
- The shell route equals the shared API on both ports, proven by Layers 5 and 7.
- Scripts are inert and nothing external is loaded, with the Layer 8 tests
  passing.
- Interaction is off in edit mode and resumes from the base state in view mode.
- Every toggle pattern matches the browser oracle.
- Show, hide and filter work by click, by keyboard and by fragment link, with
  identical visible sets on both ports.
- Source bytes, dirty state, undo and caret never change from interaction.
- Print and PDF stay static, proven by Layer 7.
- Dark mode remaps SVG appearance and interaction state independently.
- Every committed slice has a green Windows and macOS run read on the same head
  SHA, and `check_alignment.sh` is green before the push.

## Sources

1. https://www.w3.org/TR/SVG2/interact.html, SVG 2, Scripting and Interactivity (hit-testing, `pointer-events`, focus)
2. https://www.w3.org/TR/SVG2/linking.html, SVG 2, Linking (`href` precedence, `target`, fragment identifiers, animation `href`)
3. https://www.w3.org/TR/uievents, UI Events
4. https://developer.mozilla.org/en-US/docs/Web/SVG/Guides/Scripting, MDN, Scripting SVG with JavaScript
5. https://svgwg.org/specs/integration/, SVG Integration (processing modes, secure animated mode)
6. https://www.w3.org/TR/2001/REC-smil-animation-20010904/, SMIL Animation
7. https://svgwg.org/specs/animations/, SVG Animations
11. https://developer.mozilla.org/en-US/docs/Web/SVG/Guides/SVG_as_an_image, MDN, SVG as an image
12. https://learn.microsoft.com/en-us/windows/win32/direct2d/svg-support, Direct2D SVG support
