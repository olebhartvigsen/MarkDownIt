#pragma once

// An SVG document for the macOS renderer.
//
// The Windows build draws an SVG through Direct2D, which reads the
// file as a document of its own. macOS has no such reader, so the
// elements the app handles are parsed here and drawn with the render
// target.
//
// The parser covers the shapes a markdown file holds in practice: the
// rectangles, the ellipses, the lines, the paths, the groups with a
// transform, and the text.

#include <string>
#include <vector>

#include "platform/seams.h"
#include "svgappearance.h"
#include "svgsmil.h"

namespace platform {

class SvgDoc {
public:
    // What a shape is.
    enum class Kind {
        Rect,
        Ellipse,
        Line,
        Polygon,
        Text,
    };

    // The style a shape is drawn with.
    struct Style {
        Color fill;
        bool hasFill = false;
        Color stroke;
        bool hasStroke = false;
        float strokeWidth = 1.0f;
        float fontSize = 12.0f;
        std::string fontFamily;
        bool bold = false;
        // font-style="italic"/"oblique". Diagram annotations and the
        // <<stereotype>> labels are italic, and drawing them upright is a
        // visible difference from a browser.
        bool italic = false;
        // text-anchor="start"/"middle"/"end". Almost every label in a
        // diagram is centred on its box, so ignoring this shifted every
        // label right by half its width.
        std::string anchor;
        // dominant-baseline="central"/"middle" makes y the vertical center;
        // the draw path converts that authored center to a font baseline.
        bool central = false;
        // stroke-dasharray, in user units. A diagram marks a planned or
        // missing link with a dashed line, and drawing it solid loses that
        // meaning.
        std::vector<float> dash;
        // The element's own `color`, which `currentColor` refers to. It is
        // inherited like fill and stroke, so a group that sets it paints
        // every child that says currentColor.
        Color color;
        bool hasColor = false;
        float opacity = 1.0f;
    };

    // An affine transform: x' = a*x + c*y + e, y' = b*x + d*y + f.
    //
    // A transform list can hold translate, scale, rotate, skew and matrix in
    // any order, so a placement is a matrix and not a translate and a scale.
    // The rotation used to be dropped, which pointed every arrowhead in a
    // diagram the same way, because a marker is placed with rotate in the
    // list.
    struct Placement {
        float a = 1.0f;
        float b = 0.0f;
        float c = 0.0f;
        float d = 1.0f;
        float e = 0.0f;
        float f = 0.0f;
    };

    // One shape of the document.
    struct Shape {
        Kind kind = Kind::Rect;
        // The points of the shape, in the coordinates of the document.
        std::vector<Point> points;
        // The radius of an ellipse.
        float radiusX = 0.0f;
        float radiusY = 0.0f;
        // The text of a text shape.
        std::string text;
        // How the shape is drawn.
        Style style;
        // Where the shape sits.
        Placement placement;
        Placement parentPlacement;
        // True when the path ended with Z. An open path must not be stroked
        // closed, or a two-segment arrow grows a diagonal back to its start.
        bool closed = false;
        // The source element id, inherited by descendants for visibility and
        // interaction. A shape with no id can still receive a parent id.
        std::string id;
        std::string elementName;
        // Source-only text metadata used by the Mermaid readability pass.
        // The rendered position may include dy; textBlockY is the authored y.
        std::string elementClass;
        float textBlockX = 0.0f;
        float textBlockY = 0.0f;
        // Authored inner limits for labels. The draw pass converts these into
        // viewport units before shrinking the font to fit the owning box or
        // the message line.
        float maxTextWidth = 0.0f;
        float maxTextHeight = 0.0f;
        bool hasTextBounds = false;
        float textMinX = 0.0f;
        float textMaxX = 0.0f;
        float textMinY = 0.0f;
        float textMaxY = 0.0f;
        std::vector<std::string> animationIds;
    };

    // Parses the document. Returns false when it cannot be read.
    bool Load(const std::string& xml);

    // The page this picture is drawn on. The colours the document wrote
    // stay in the shapes; this only says how they are painted, which is
    // what keeps a dark draw from touching anything stored.
    void SetAppearance(const svg::Appearance& appearance) {
        appearance_ = appearance;
    }
    const svg::Appearance& appearance() const { return appearance_; }

    // The natural size of the document, in points.
    float Width() const { return width_; }
    float Height() const { return height_; }

    // Draws the document into the rectangle, keeping the shape of it. The
    // engine measures a label so text-anchor can place it; without one the
    // text is drawn from its left edge.
    void Draw(RenderTarget* target, TextEngine* engine, float x, float y,
              float w, float h) const;

    // The shapes of the document, which the reader fills.
    std::vector<Shape>& shapes() { return shapes_; }

    // Sets which source element ids are hidden. The draw path skips those
    // shapes and all descendants inherited under an id on the shape.
    void SetHiddenIds(const std::vector<std::string>& ids) {
        hiddenIds_ = ids;
    }

    // Sets the scene's injected animation time for pure SMIL sampling.
    void SetAnimationTime(double seconds) { animationTime_ = seconds; }

private:
    // The size of the document.
    float width_ = 0.0f;
    float height_ = 0.0f;
    // The view box, which says which part of the document is shown.
    float viewBoxX_ = 0.0f;
    float viewBoxY_ = 0.0f;
    float viewBoxWidth_ = 0.0f;
    float viewBoxHeight_ = 0.0f;
    // The shapes of the document.
    std::vector<Shape> shapes_;
    std::vector<std::string> hiddenIds_;
    double animationTime_ = 0.0;
    svg::SvgSmilTimeline smilTimeline_;
    svg::Appearance appearance_;
};

}  // namespace platform
