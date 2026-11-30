#pragma once

// The one place a colour read out of an SVG becomes a colour that is
// drawn.
//
// The reader keeps the colour the document wrote. This header takes that
// colour and the appearance of the page it lands on and answers the colour
// to paint. Nothing here writes to the document, the XML string or the
// parsed style: the source colour stays where it was, and a second draw
// under the other appearance starts from the same value.
//
// The rule is the one references/night-mode-reference.md states in
// sections 4, 5 and 8: on a dark page a black or near black neutral is
// drawn as the theme's ink, a white or near white neutral as the theme's
// paper (or the theme's surface when the shape is the picture's own
// background), and everything else is left alone. "Everything else" is the
// important half: a saturated colour keeps its hue, because inverting it
// would change what the diagram means, and a grey that is already legible
// on the dark page keeps the value the author chose.

#include <algorithm>
#include <cmath>

#include "platform/seams.h"

namespace svg {

// The appearance of the page an SVG lands on. `paper` is the page behind
// the picture, `surface` the card a picture sits in when the page has a
// different one, and `ink` the text colour of the document.
struct Appearance {
    bool dark = false;
    platform::Color ink{0.0f, 0.0f, 0.0f, 1.0f};
    platform::Color paper{1.0f, 1.0f, 1.0f, 1.0f};
    platform::Color surface{1.0f, 1.0f, 1.0f, 1.0f};
};

// A colour counts as a neutral when its widest and narrowest channel are
// within this distance, 20 of 255. Below it the eye reads a grey; above it
// the colour is a hue and carries meaning (a red error box, a blue node).
constexpr float kNeutralChroma = 0.08f;

// A neutral at or below this relative luminance is drawn as the ink. 0.05
// is about #3f3f3f, the brightest neutral that still has under 2:1
// contrast with the dark page (#1e1e1e at 1.6:1), so it cannot be read at
// all. Darker values, up to pure black, are exactly the ones that vanish.
constexpr float kNearBlackLuminance = 0.05f;

// A neutral at or above this relative luminance is drawn as the paper.
// 0.80 is about #e7e7e7, the point where a neutral stops reading as a
// wash and starts reading as a sheet of paper: 13:1 against the dark page.
constexpr float kNearWhiteLuminance = 0.80f;

namespace detail {

// The sRGB transfer function, the one WCAG relative luminance is defined
// with. A plain average of the channels would call #3f3f3f darker than it
// looks and pull the threshold away from the colours that actually vanish.
inline float LinearChannel(float c) {
    if (c <= 0.0f) return 0.0f;
    if (c >= 1.0f) return 1.0f;
    return c <= 0.04045f ? c / 12.92f
                         : std::pow((c + 0.055f) / 1.055f, 2.4f);
}

inline float RelativeLuminance(const platform::Color& c) {
    return 0.2126f * LinearChannel(c.r) + 0.7152f * LinearChannel(c.g) +
           0.0722f * LinearChannel(c.b);
}

}  // namespace detail

// The colour to paint, given the colour the document wrote and the page it
// lands on. `background` marks a shape that is the picture's own
// full-size background rect: its near white becomes the surface the
// picture sits on, not the page behind it, so a diagram with a baked
// canvas does not glow white in a dark document.
inline platform::Color ForAppearance(const platform::Color& colour,
                                     const Appearance& appearance,
                                     bool background = false) {
    if (!appearance.dark) return colour;

    const float widest = std::max(colour.r, std::max(colour.g, colour.b));
    const float narrowest = std::min(colour.r, std::min(colour.g, colour.b));
    if (widest - narrowest > kNeutralChroma) return colour;

    const float luminance = detail::RelativeLuminance(colour);
    platform::Color mapped = colour;
    if (luminance <= kNearBlackLuminance) {
        mapped = appearance.ink;
    } else if (luminance >= kNearWhiteLuminance) {
        mapped = background ? appearance.surface : appearance.paper;
    } else {
        // A mid neutral, or a dark grey that is already legible: the
        // author's value stands. This is what keeps the rule from
        // becoming the blunt inversion section 4.1 forbids.
        return colour;
    }
    // A faded label stays faded: only the colour moves, not its alpha.
    mapped.a = colour.a;
    return mapped;
}

}  // namespace svg
