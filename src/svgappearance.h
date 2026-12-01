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
// The composition is the owner's choice. It is the one the string pass in
// src/svgtext.cpp used before 31d5cfc, lifted out of the markup and into
// the scene: the colour goes to HSL, the lightness is flipped (l becomes
// 1 - l), a flipped lightness under 0.09 becomes the theme's paper, one
// over 0.93 becomes its ink, and everything between keeps the hue with the
// saturation at 0.85 of what it was. Alpha is carried across. That flips
// hues as well as neutrals, which is deliberate: it is the look the owner
// asked for, and section 43 of references/night-mode-reference.md records
// it, its cost included.
//
// The seam itself is what 31d5cfc added and what stays: the decision is one
// function, made at draw time, reached through the SvgScene seam, so every
// way a colour can arrive in a scene (attribute, inline style, stylesheet
// rule, currentColor, inheritance, the default) passes through it. The
// string pass that this composition came from could only see the markup it
// could parse, which is why the arrival paths were broken.

#include <algorithm>
#include <cmath>

#include "platform/seams.h"

namespace svg {

// The appearance of the page an SVG lands on. `paper` is the page behind
// the picture and `ink` the text colour of the document. A near white
// shape, the picture's own background rect included, becomes the paper:
// the flip sends it to the page, which is what it did before the scene
// took the decision over.
struct Appearance {
    bool dark = false;
    platform::Color ink{0.0f, 0.0f, 0.0f, 1.0f};
    platform::Color paper{1.0f, 1.0f, 1.0f, 1.0f};
};

namespace detail {

struct Hsl {
    double h = 0.0;
    double s = 0.0;
    double l = 0.0;
};

// The HSL conversion the string pass used, on 0..255 channels, so the
// numbers here are the numbers that produced the look the owner wants.
inline Hsl ToHsl(double r255, double g255, double b255) {
    const double r = r255 / 255.0, g = g255 / 255.0, b = b255 / 255.0;
    const double hi = std::max(std::max(r, g), b);
    const double lo = std::min(std::min(r, g), b);
    Hsl out;
    out.l = (hi + lo) * 0.5;
    const double d = hi - lo;
    if (d <= 1e-9) return out;
    out.s = out.l > 0.5 ? d / (2.0 - hi - lo) : d / (hi + lo);
    if (hi == r) {
        out.h = (g - b) / d + (g < b ? 6.0 : 0.0);
    } else if (hi == g) {
        out.h = (b - r) / d + 2.0;
    } else {
        out.h = (r - g) / d + 4.0;
    }
    out.h /= 6.0;
    return out;
}

inline double HueChannel(double p, double q, double t) {
    if (t < 0.0) t += 1.0;
    if (t > 1.0) t -= 1.0;
    if (t < 1.0 / 6.0) return p + (q - p) * 6.0 * t;
    if (t < 0.5) return q;
    if (t < 2.0 / 3.0) return p + (q - p) * (2.0 / 3.0 - t) * 6.0;
    return p;
}

// 0..255 channels from hue, saturation and lightness.
inline void FromHsl(const Hsl& hsl, double* r255, double* g255,
                    double* b255) {
    if (hsl.s <= 1e-9) {
        *r255 = *g255 = *b255 = hsl.l * 255.0;
        return;
    }
    const double q = hsl.l < 0.5 ? hsl.l * (1.0 + hsl.s)
                                 : hsl.l + hsl.s - hsl.l * hsl.s;
    const double p = 2.0 * hsl.l - q;
    *r255 = HueChannel(p, q, hsl.h + 1.0 / 3.0) * 255.0;
    *g255 = HueChannel(p, q, hsl.h) * 255.0;
    *b255 = HueChannel(p, q, hsl.h - 1.0 / 3.0) * 255.0;
}

// The old pass wrote a #rrggbb (or rgba()) string and the reader parsed it
// back, so the colour that reached the target was quantized to eight bits.
// Doing the same here keeps the drawn value identical to the look the owner
// asked for, not merely close to it.
inline float Quantize(double v255) {
    if (v255 < 0.0) v255 = 0.0;
    if (v255 > 255.0) v255 = 255.0;
    const int byte = static_cast<int>(v255 + 0.5);
    return static_cast<float>(byte) / 255.0f;
}

}  // namespace detail

// The colour to paint, given the colour the document wrote and the page it
// lands on.
inline platform::Color ForAppearance(const platform::Color& colour,
                                     const Appearance& appearance) {
    if (!appearance.dark) return colour;

    const detail::Hsl hsl = detail::ToHsl(colour.r * 255.0, colour.g * 255.0,
                                          colour.b * 255.0);
    const double flipped = 1.0 - hsl.l;

    platform::Color mapped;
    if (flipped < 0.09) {
        // A white or near white becomes the page it sits on.
        mapped = appearance.paper;
    } else if (flipped > 0.93) {
        // A black or near black becomes the text of the page.
        mapped = appearance.ink;
    } else {
        // Keep the hue, take a little saturation out so a pastel fill does
        // not turn neon at night.
        detail::Hsl out = hsl;
        out.s *= 0.85;
        out.l = flipped;
        double r = 0.0, g = 0.0, b = 0.0;
        detail::FromHsl(out, &r, &g, &b);
        mapped = platform::Color{detail::Quantize(r), detail::Quantize(g),
                                 detail::Quantize(b), colour.a};
    }
    // A faded label stays faded: only the colour moves, not its alpha.
    mapped.a = colour.a;
    return mapped;
}

}  // namespace svg
