# SVG animation support

MarkDownIt supports the SVG animation elements that fit its script-free, local document model. The implementation follows the timing and value rules in [SMIL Animation](https://www.w3.org/TR/2001/REC-smil-animation-20010904/) and the [SVG Animations](https://svgwg.org/specs/animations/) integration points.

The macOS and Windows renderers both use the shared `platform::SvgDoc` scene. The sampled animation state in `SvgSmilTimeline` therefore has one implementation on both ports.

## Supported elements

| Element | Supported behavior |
|---|---|
| `animate` | Numeric attributes, `from`, `to`, `by`, `values`, `keyTimes`, linear and discrete interpolation, spline easing, repetition, additive animation, accumulation, and freeze/remove filling |
| `animateColor` | Hex colors and basic named colors for fill and stroke interpolation |
| `set` | Timed and click-triggered changes to string or discrete presentation values, including `visibility` and `display` |
| `animateTransform` | `translate`, `scale`, `rotate`, `skewX`, `skewY`, matrix interpolation, `by`, repetition, additive composition, and freeze filling |
| `animateMotion` | Absolute paths, cubic paths, relative line commands, repeated motion, event-linked end offsets, explicit targets, implicit parent targets, and `mpath` references |

The scene samples animated geometry for rectangles, circles, ellipses, lines, and text. It also samples stroke width, font size, opacity, fill, stroke, visibility, display, and inherited group transforms.

## Timing support

The clock parser accepts seconds, milliseconds, minutes, hours, `mm:ss`, and `hh:mm:ss`. Numeric begin offsets, `repeatCount`, indefinite repetition, `repeatDur`, `fill`, and partial-repeat freeze positions are sampled deterministically.

Motion animations additionally accept begin lists and a syncbase form such as `a2.end+0.9s`. Click-triggered `set` effects use the same interaction state as SVG links and controls.

## Intentional scope

MarkDownIt does not execute SVG scripts. The following SMIL features are outside the local, script-free viewer model:

- DOM animation methods and animation events that invoke JavaScript
- wall-clock timing and access-key timing
- external media timing and SMIL media containers
- SMIL `par` and `seq` time containers
- SVG links that resolve to network or local resources outside the existing SVG security policy

CSS animations and transitions are separate from SMIL and are not covered by this implementation.

## Current limitations

The remaining work is in the interval and motion model, not in platform drawing:

- Generic `begin` and `end` syncbase graphs outside motion
- `min`, `max`, and `restart` timing controls
- `keyPoints`, fixed or path-following `rotate`, and `origin` for motion
- SVG path commands other than line, horizontal, vertical, cubic, close, and move
- `from`, `to`, `by`, and `values` motion syntax without a path
- Color interpolation for the complete CSS paint grammar
- Validation and diagnostics for malformed key-time and spline lists
- Rotated or skewed text requires a text-transform seam that the current renderer does not expose
- Implicit-target motion on anonymous shapes is limited to ellipses and circles; explicit IDs work for all sampled shape kinds
- A full animation sandwich for overlapping rules with mixed replacement and additive composition

Until those items are implemented, MarkDownIt should not be described as a complete SMIL engine.
