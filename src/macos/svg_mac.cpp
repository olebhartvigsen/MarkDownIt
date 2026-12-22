// An SVG document for the macOS renderer.
//
// The elements are read with the XML parser the office bridge already
// uses, and the shapes are drawn with the render target, so the SVG
// goes through the same narrow interface as the rest of the document.

#include "svg_mac.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <string>
#include <unordered_map>
#include <vector>

#include "pugixml.hpp"
#include "svgtext.h"

namespace platform {
namespace {

// The first family of a CSS font-family list, trimmed. Core Text takes one
// family name, and an SVG root usually carries a list ("Arial, Helvetica,
// sans-serif"). Passing the list through finds no such family and silently
// falls back, which is how every label ended up in the wrong face.
std::string FirstFamily(const std::string& list) {
    std::string out;
    for (char c : list) {
        if (c == ',') break;
        if (c != '\'' && c != '"') out.push_back(c);
    }
    while (!out.empty() && (out.back() == ' ' || out.back() == '\t')) {
        out.pop_back();
    }
    size_t b = 0;
    while (b < out.size() && (out[b] == ' ' || out[b] == '\t')) ++b;
    out = out.substr(b);
    // The generic CSS families have no Core Text family of their own.
    if (out == "sans-serif") return "Helvetica";
    if (out == "serif") return "Times New Roman";
    if (out == "monospace") return "Menlo";
    return out;
}
// Reads a number out of an attribute, and says whether it was there.
bool ReadNumber(const pugi::xml_attribute& attribute, float* out) {
    if (!attribute) return false;
    const char* text = attribute.value();
    if (!text || !*text) return false;
    char* end = nullptr;
    const double value = std::strtod(text, &end);
    if (end == text) return false;
    *out = static_cast<float>(value);
    return true;
}

bool ReadNumber(const std::string& text, float* out) {
    if (text.empty()) return false;
    char* end = nullptr;
    const double value = std::strtod(text.c_str(), &end);
    if (end == text.c_str()) return false;
    *out = static_cast<float>(value);
    return true;
}

// Reads a length, which may carry a unit such as "12px" or "50%".
//
// The unit is dropped and the number is used, which is right for the
// absolute units and close enough for the others.
float ReadLength(const pugi::xml_attribute& attribute, float fallback) {
    float value = fallback;
    if (!ReadNumber(attribute, &value)) return fallback;
    return value;
}

float ReadRootLength(const pugi::xml_attribute& attribute,
                    float viewBoxLength, float fallback) {
    if (!attribute) return fallback;
    const std::string text = attribute.value();
    if (!text.empty() && text.back() == '%') {
        char* end = nullptr;
        const double percent = std::strtod(text.c_str(), &end);
        if (end != text.c_str() && viewBoxLength > 0.0f) {
            return static_cast<float>(viewBoxLength * percent / 100.0);
        }
    }
    return ReadLength(attribute, fallback);
}

// Reads a colour out of an attribute.
//
// The colours the documents use are the named ones and the ones with
// a number in them, so both are read here.
bool ReadColor(const std::string& text, Color* out) {
    if (text.empty()) return false;
    if (text == "none" || text == "transparent") return false;

    if (text[0] == '#') {
        const std::string hex = text.substr(1);
        if (hex.size() == 3 || hex.size() == 4) {
            auto digit = [](char c) -> int {
                if (c >= '0' && c <= '9') return c - '0';
                if (c >= 'a' && c <= 'f') return c - 'a' + 10;
                if (c >= 'A' && c <= 'F') return c - 'A' + 10;
                return 0;
            };
            out->r = digit(hex[0]) * 17 / 255.0f;
            out->g = digit(hex[1]) * 17 / 255.0f;
            out->b = digit(hex[2]) * 17 / 255.0f;
            out->a = hex.size() == 4 ? digit(hex[3]) * 17 / 255.0f : 1.0f;
            return true;
        }
        if (hex.size() == 6 || hex.size() == 8) {
            auto digit = [](char c) -> int {
                if (c >= '0' && c <= '9') return c - '0';
                if (c >= 'a' && c <= 'f') return c - 'a' + 10;
                if (c >= 'A' && c <= 'F') return c - 'A' + 10;
                return 0;
            };
            out->r = (digit(hex[0]) * 16 + digit(hex[1])) / 255.0f;
            out->g = (digit(hex[2]) * 16 + digit(hex[3])) / 255.0f;
            out->b = (digit(hex[4]) * 16 + digit(hex[5])) / 255.0f;
            out->a = hex.size() == 8
                          ? (digit(hex[6]) * 16 + digit(hex[7])) / 255.0f
                          : 1.0f;
            return true;
        }
        return false;
    }

    if (text.compare(0, 4, "rgb(") == 0) {
        const size_t open = text.find('(');
        const size_t close = text.find(')');
        if (open == std::string::npos || close == std::string::npos) return false;
        const std::string inner = text.substr(open + 1, close - open - 1);
        float parts[3] = {0.0f, 0.0f, 0.0f};
        size_t start = 0;
        for (int i = 0; i < 3; ++i) {
            const size_t comma = inner.find(',', start);
            const std::string piece = inner.substr(
                start, comma == std::string::npos ? std::string::npos
                                                 : comma - start);
            parts[i] = static_cast<float>(std::atof(piece.c_str()));
            if (comma == std::string::npos) break;
            start = comma + 1;
        }
        out->r = parts[0] / 255.0f;
        out->g = parts[1] / 255.0f;
        out->b = parts[2] / 255.0f;
        out->a = 1.0f;
        return true;
    }

    // The named colours the documents use most.
    struct Named {
        const char* name;
        float r;
        float g;
        float b;
    };
    static const Named kNamed[] = {
        {"black", 0.0f, 0.0f, 0.0f},
        {"white", 1.0f, 1.0f, 1.0f},
        {"red", 1.0f, 0.0f, 0.0f},
        {"green", 0.0f, 0.5f, 0.0f},
        {"blue", 0.0f, 0.0f, 1.0f},
        {"yellow", 1.0f, 1.0f, 0.0f},
        {"gray", 0.5f, 0.5f, 0.5f},
        {"grey", 0.5f, 0.5f, 0.5f},
        {"orange", 1.0f, 0.65f, 0.0f},
        {"purple", 0.5f, 0.0f, 0.5f},
        {"silver", 0.75f, 0.75f, 0.75f},
        {"navy", 0.0f, 0.0f, 0.5f},
        {"teal", 0.0f, 0.5f, 0.5f},
        {"olive", 0.5f, 0.5f, 0.0f},
        {"maroon", 0.5f, 0.0f, 0.0f},
        {"lime", 0.0f, 1.0f, 0.0f},
        {"aqua", 0.0f, 1.0f, 1.0f},
        {"cyan", 0.0f, 1.0f, 1.0f},
        {"magenta", 1.0f, 0.0f, 1.0f},
        {"fuchsia", 1.0f, 0.0f, 1.0f},
    };
    for (const Named& named : kNamed) {
        if (text == named.name) {
            out->r = named.r;
            out->g = named.g;
            out->b = named.b;
            out->a = 1.0f;
            return true;
        }
    }
    return false;
}

// Multiplies two transforms. The left one is applied after the right one,
// which is how a transform list reads: "translate(a) rotate(b)" rotates
// first and then translates.
SvgDoc::Placement Multiply(const SvgDoc::Placement& left,
                           const SvgDoc::Placement& right) {
    SvgDoc::Placement out;
    out.a = left.a * right.a + left.c * right.b;
    out.b = left.b * right.a + left.d * right.b;
    out.c = left.a * right.c + left.c * right.d;
    out.d = left.b * right.c + left.d * right.d;
    out.e = left.a * right.e + left.c * right.f + left.e;
    out.f = left.b * right.e + left.d * right.f + left.f;
    return out;
}

// The factor a transform applies to a stroke width. A marker carries a
// rotation and a uniform scale, where the two column lengths agree; the
// average keeps a width sane when a caller scales unevenly.
float MatrixScale(const SvgDoc::Placement& placement) {
    const float x = std::sqrt(placement.a * placement.a +
                              placement.b * placement.b);
    const float y = std::sqrt(placement.c * placement.c +
                              placement.d * placement.d);
    const float scale = (x + y) * 0.5f;
    return scale > 0.0f ? scale : 1.0f;
}

// Reads the placement of a group or a shape.
//
// Every function in the list becomes a matrix, and the list is composed in
// order. Markers are the reason this has to be complete: a marker is placed
// with translate, rotate, scale, translate, and leaving the rotation out made
// every arrowhead in a diagram point the same way.
SvgDoc::Placement ReadPlacement(const pugi::xml_node& node,
                                const SvgDoc::Placement& base) {
    SvgDoc::Placement placement = base;
    const char* transform = node.attribute("transform").value();
    if (!transform) return placement;

    const float kDegreesToRadians = 3.14159265358979f / 180.0f;
    const std::string text(transform);
    size_t at = 0;
    while (at < text.size()) {
        const size_t open = text.find('(', at);
        if (open == std::string::npos) break;
        const size_t close = text.find(')', open);
        if (close == std::string::npos) break;

        // The functions are separated by spaces or commas, so the name is
        // trimmed before it is compared.
        std::string name = text.substr(at, open - at);
        const char* kPad = " \t\r\n,";
        const size_t first = name.find_first_not_of(kPad);
        const size_t last = name.find_last_not_of(kPad);
        name = (first == std::string::npos) ? std::string()
                                            : name.substr(first, last - first + 1);

        const std::string inner = text.substr(open + 1, close - open - 1);
        std::vector<float> numbers;
        const char* p = inner.c_str();
        while (*p) {
            char* end = nullptr;
            const double value = std::strtod(p, &end);
            if (end == p) {
                ++p;
                continue;
            }
            numbers.push_back(static_cast<float>(value));
            p = end;
        }

        SvgDoc::Placement step;
        if (name == "translate" && !numbers.empty()) {
            step.e = numbers[0];
            step.f = numbers.size() > 1 ? numbers[1] : 0.0f;
        } else if (name == "scale" && !numbers.empty()) {
            step.a = numbers[0];
            step.d = numbers.size() > 1 ? numbers[1] : numbers[0];
        } else if (name == "rotate" && !numbers.empty()) {
            const float radians = numbers[0] * kDegreesToRadians;
            const float cs = std::cos(radians);
            const float sn = std::sin(radians);
            step.a = cs;
            step.b = sn;
            step.c = -sn;
            step.d = cs;
            if (numbers.size() >= 3) {
                // rotate(angle, cx, cy) turns around a point, which is a
                // translate before and after the turn.
                step.e = numbers[1] * (1.0f - cs) + sn * numbers[2];
                step.f = numbers[2] * (1.0f - cs) - sn * numbers[1];
            }
        } else if (name == "matrix" && numbers.size() >= 6) {
            step.a = numbers[0];
            step.b = numbers[1];
            step.c = numbers[2];
            step.d = numbers[3];
            step.e = numbers[4];
            step.f = numbers[5];
        } else if (name == "skewX" && !numbers.empty()) {
            step.c = std::tan(numbers[0] * kDegreesToRadians);
        } else if (name == "skewY" && !numbers.empty()) {
            step.b = std::tan(numbers[0] * kDegreesToRadians);
        }
        placement = Multiply(placement, step);
        at = close + 1;
    }
    return placement;
}

// A length written as text: "12px", "1.2em" and "12" all name a number,
// and the unit is dropped, which is what this parser works in.
float ReadLengthText(const std::string& text) {
    const char* p = text.c_str();
    while (*p && !std::isdigit(static_cast<unsigned char>(*p)) && *p != '-' &&
           *p != '.' && *p != '+') {
        ++p;
    }
    char* end = nullptr;
    const double value = std::strtod(p, &end);
    if (end == p) return 0.0f;
    return static_cast<float>(value);
}

// One declaration out of an inline style, trimmed; empty when absent.
std::string CssValue(const std::string& style, const std::string& property) {
    const std::string key = property + ":";
    size_t at = style.find(key);
    while (at != std::string::npos) {
        // A whole property name, not the tail of another one.
        if (at == 0 || style[at - 1] == ';' || style[at - 1] == ' ') {
            const size_t end = style.find(';', at);
            std::string value = style.substr(
                at + key.size(),
                (end == std::string::npos ? style.size() : end) - at - key.size());
            const size_t first = value.find_first_not_of(" \t\r\n");
            const size_t last = value.find_last_not_of(" \t\r\n");
            if (first == std::string::npos) return std::string();
            std::string result = value.substr(first, last - first + 1);
            const size_t important = result.find("!important");
            if (important != std::string::npos) {
                result.resize(important);
                while (!result.empty() &&
                       std::isspace(static_cast<unsigned char>(result.back()))) {
                    result.pop_back();
                }
            }
            return result;
        }
        at = style.find(key, at + 1);
    }
    return std::string();
}

// A CSS colour. light-dark() names the light value first, which is the one
// a light page shows; the first argument may itself hold commas inside
// rgb().
bool ReadCssColor(const std::string& value, Color* out) {
    const size_t at = value.find("light-dark");
    if (at != std::string::npos) {
        const size_t open = value.find('(', at);
        if (open == std::string::npos) return false;
        size_t depth = 0;
        size_t end = open + 1;
        for (; end < value.size(); ++end) {
            if (value[end] == '(') {
                ++depth;
            } else if (value[end] == ')') {
                if (depth == 0) break;
                --depth;
            } else if (value[end] == ',' && depth == 0) {
                break;
            }
        }
        return ReadColor(value.substr(open + 1, end - open - 1), out);
    }
    return ReadColor(value, out);
}

// One CSS rule out of a <style> block: a simple selector and its body.
struct CssRule {
    std::string selector;
    std::string body;
};

// Every rule the document's <style> blocks hold, in document order.
struct CssSheet {
    std::vector<CssRule> rules;
};

std::string TrimAscii(const std::string& text) {
    const size_t first = text.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) return std::string();
    const size_t last = text.find_last_not_of(" \t\r\n");
    return text.substr(first, last - first + 1);
}

// Reads one stylesheet body. Only the selectors this reader can match are
// kept: a tag, a class, a tag with a class, and the universal selector.
// A rule with a descendant, child, attribute or state selector is dropped
// rather than applied to an element it was not written for, which is the
// same choice the text extractor makes for the class form.
void AddCssRules(const std::string& css, CssSheet* sheet) {
    if (!sheet) return;
    size_t at = 0;
    while (at < css.size()) {
        const size_t open = css.find('{', at);
        if (open == std::string::npos) break;
        const size_t close = css.find('}', open);
        if (close == std::string::npos) break;
        const std::string selectors = TrimAscii(css.substr(at, open - at));
        const std::string body = css.substr(open + 1, close - open - 1);
        at = close + 1;
        // @media and the rest of the at-rules have no element to match.
        if (selectors.empty() || selectors[0] == '@') continue;
        size_t start = 0;
        while (start <= selectors.size()) {
            const size_t comma = selectors.find(',', start);
            const std::string one = TrimAscii(selectors.substr(
                start, comma == std::string::npos ? std::string::npos
                                                  : comma - start));
            if (!one.empty() &&
                one.find_first_of("+~[]:") == std::string::npos) {
                sheet->rules.push_back(CssRule{one, body});
            }
            if (comma == std::string::npos) break;
            start = comma + 1;
        }
    }
}

// Walks the document for <style> blocks. A stylesheet may sit anywhere,
// including inside <defs>, and a browser applies it wherever it is.
void CollectCss(const pugi::xml_node& node, CssSheet* sheet) {
    for (pugi::xml_node child = node.first_child(); child;
         child = child.next_sibling()) {
        if (std::string(child.name()) == "style") {
            std::string css;
            for (pugi::xml_node part = child.first_child(); part;
                 part = part.next_sibling()) {
                css += part.value();
            }
            AddCssRules(css, sheet);
            continue;
        }
        CollectCss(child, sheet);
    }
}

bool ClassListHas(const std::string& classes, const std::string& wanted) {
    if (wanted.empty()) return false;
    size_t at = 0;
    while (at < classes.size()) {
        while (at < classes.size() && std::isspace(
                   static_cast<unsigned char>(classes[at]))) {
            ++at;
        }
        const size_t start = at;
        while (at < classes.size() && !std::isspace(
                   static_cast<unsigned char>(classes[at]))) {
            ++at;
        }
        if (at > start && classes.compare(start, at - start, wanted) == 0) {
            return true;
        }
    }
    return false;
}

// Whether one compound selector names this element. Mermaid scopes almost
// every rule under the root id, so #root .class is part of the useful subset.
bool SimpleSelectorMatches(const std::string& selector,
                          const pugi::xml_node& node) {
    if (selector == "*") return true;
    if (selector.empty()) return false;

    const std::string tag = node.name();
    const std::string classes = node.attribute("class").value();
    size_t at = 0;
    bool matched = false;
    while (at < selector.size()) {
        const char prefix = selector[at];
        if (prefix == '.' || prefix == '#') {
            ++at;
            const size_t begin = at;
            while (at < selector.size() && selector[at] != '.' &&
                   selector[at] != '#') {
                ++at;
            }
            const std::string wanted = selector.substr(begin, at - begin);
            if (wanted.empty()) return false;
            if (prefix == '.' && !ClassListHas(classes, wanted)) return false;
            if (prefix == '#' &&
                std::string(node.attribute("id").value()) != wanted) {
                return false;
            }
            matched = true;
            continue;
        }

        const size_t begin = at;
        while (at < selector.size() && selector[at] != '.' &&
               selector[at] != '#') {
            ++at;
        }
        const std::string wanted = selector.substr(begin, at - begin);
        if (!wanted.empty() && wanted != "*" && wanted != tag) return false;
        matched = matched || !wanted.empty();
    }
    return matched;
}

bool SelectorMatches(const std::string& selector,
                     const pugi::xml_node& node) {
    std::vector<std::string> compounds;
    std::vector<bool> child;
    size_t at = 0;
    bool nextIsChild = false;
    while (at < selector.size()) {
        while (at < selector.size() &&
               std::isspace(static_cast<unsigned char>(selector[at]))) {
            ++at;
            if (!compounds.empty()) nextIsChild = false;
        }
        if (at < selector.size() && selector[at] == '>') {
            nextIsChild = true;
            ++at;
            continue;
        }
        const size_t begin = at;
        while (at < selector.size() && selector[at] != '>' &&
               !std::isspace(static_cast<unsigned char>(selector[at]))) {
            ++at;
        }
        if (begin == at) break;
        compounds.push_back(selector.substr(begin, at - begin));
        child.push_back(nextIsChild);
        nextIsChild = false;
    }
    if (compounds.empty() ||
        !SimpleSelectorMatches(compounds.back(), node)) {
        return false;
    }

    pugi::xml_node ancestor = node.parent();
    for (size_t i = compounds.size() - 1; i > 0; --i) {
        const size_t wanted = i - 1;
        if (child[i]) {
            if (!ancestor || !SimpleSelectorMatches(compounds[wanted], ancestor)) {
                return false;
            }
            ancestor = ancestor.parent();
            continue;
        }
        while (ancestor && !SimpleSelectorMatches(compounds[wanted], ancestor)) {
            ancestor = ancestor.parent();
        }
        if (!ancestor) return false;
        ancestor = ancestor.parent();
    }
    return true;
}

// Id rules outweigh class rules, which outweigh element rules.
int SelectorWeight(const std::string& selector) {
    int weight = 0;
    for (char c : selector) {
        if (c == '#') weight += 100;
        else if (c == '.') weight += 10;
    }
    size_t at = 0;
    while (at < selector.size()) {
        while (at < selector.size() &&
               (std::isspace(static_cast<unsigned char>(selector[at])) ||
                selector[at] == '>' || selector[at] == '.' || selector[at] == '#')) {
            ++at;
        }
        if (at >= selector.size()) break;
        ++weight;
        while (at < selector.size() &&
               !std::isspace(static_cast<unsigned char>(selector[at])) &&
               selector[at] != '>' && selector[at] != '.' && selector[at] != '#') {
            ++at;
        }
    }
    return weight;
}

// The value of one property for one element, in the order CSS applies
// them: the presentation attribute (an author rule of the lowest weight),
// then a matching stylesheet rule, the strongest winning and a later rule
// of the same weight beating an earlier one, then the inline style, which
// sits above both.
// The value of one property for one element, in the order CSS applies
// them: presentation attribute, matching stylesheet, then inline style.
std::string PropertyValue(const pugi::xml_node& node, const CssSheet* sheet,
                          const char* name) {
    std::string value;
    const char* attribute = node.attribute(name).value();
    if (attribute && *attribute) value = attribute;
    if (sheet && !sheet->rules.empty()) {
        int best = -1;
        for (const CssRule& rule : sheet->rules) {
            if (!SelectorMatches(rule.selector, node)) {
                continue;
            }
            const std::string candidate = CssValue(rule.body, name);
            if (candidate.empty()) continue;
            const int weight = SelectorWeight(rule.selector);
            if (weight >= best) {
                value = candidate;
                best = weight;
            }
        }
    }
    const std::string inline_value =
        CssValue(node.attribute("style").value(), name);
    if (!inline_value.empty()) value = inline_value;
    return value;
}

float ReadTextOffset(const pugi::xml_node& node, const SvgDoc::Style& style,
                     const CssSheet* sheet, const char* name) {
    const std::string value = PropertyValue(node, sheet, name);
    if (value.empty()) return 0.0f;
    const float amount = ReadLengthText(value);
    return value.find("em") != std::string::npos ? amount * style.fontSize : amount;
}

std::string PropertyValue(const pugi::xml_node& node, const CssSheet* sheet,
                          const char* name);
std::vector<float> ReadNumbers(const std::string& text);

// The value of an SVG geometry property. Presentation attributes, a
// stylesheet and an inline style reach this helper through PropertyValue.
// Percentages are resolved against the root viewBox (or root dimensions).
float GeometryLength(const pugi::xml_node& node, const CssSheet* sheet,
                     const char* name, bool horizontal) {
    const std::string text = PropertyValue(node, sheet, name);
    if (text.empty()) return 0.0f;
    const char* p = text.c_str();
    while (*p && std::isspace(static_cast<unsigned char>(*p))) ++p;
    char* end = nullptr;
    const double value = std::strtod(p, &end);
    if (end == p) return 0.0f;
    while (*end && std::isspace(static_cast<unsigned char>(*end))) ++end;
    if (*end != '%') return static_cast<float>(value);

    pugi::xml_node root = node;
    while (root.parent()) root = root.parent();
    pugi::xml_node svg = root;
    if (std::string(svg.name()) != "svg") {
        svg = root.first_child();
    }
    while (svg && std::string(svg.name()) != "svg") svg = svg.next_sibling();

    float viewport = 0.0f;
    if (svg) {
        const std::vector<float> box = ReadNumbers(svg.attribute("viewBox").value());
        if (box.size() >= 4) viewport = horizontal ? box[2] : box[3];
        if (!(viewport > 0.0f)) {
            const pugi::xml_attribute axis = svg.attribute(horizontal ? "width" : "height");
            if (axis) viewport = ReadLength(axis, 0.0f);
        }
    }
    return viewport > 0.0f
               ? static_cast<float>(viewport * value / 100.0)
               : 0.0f;
}
// The typography a browser draws for a diagram label.
//
// draw.io and its kin put every label inside a <switch> as HTML in a
// <foreignObject>, with the same words repeated as a <text> fallback for
// viewers without HTML. This renderer draws the fallback, because it has
// no HTML layout, but the typography of the HTML is what the browser
// shows: the exporter writes 'Architects Daughter' on the <text> while
// the label's own span says the family that actually renders.
struct HtmlLabel {
    bool valid = false;
    std::string fontFamily;
    float fontSize = 0.0f;
    bool hasColor = false;
    Color color;
    bool bold = false;
    bool italic = false;
    // The lines the browser lays the label out on, and the leading it uses
    // between them. A label is written as HTML in one place and as tspan
    // lines in the other, and the two disagree: a short label is often one
    // HTML line but two tspans, which drew an extra line.
    std::vector<std::string> lines;
    float lineHeight = 0.0f;   // in points, or a multiplier below 4
    bool centred = false;      // the HTML block is centred vertically
};

// The lines a browser lays the label's HTML out on: a block element and a
// <br> both start a new line, inline text joins the line it is on.
void ReadHtmlLines(const pugi::xml_node& node, std::vector<std::string>* lines,
                   bool fresh) {
    for (pugi::xml_node child = node.first_child(); child;
         child = child.next_sibling()) {
        const std::string name = child.name();
        if (name.empty()) {  // a text node
            std::string text = child.value();
            const size_t first = text.find_first_not_of(" \t\r\n");
            const size_t last = text.find_last_not_of(" \t\r\n");
            if (first == std::string::npos) continue;
            text = text.substr(first, last - first + 1);
            if (fresh || lines->empty()) {
                lines->push_back(text);
                fresh = false;
            } else {
                lines->back() += text;
            }
            continue;
        }
        if (name == "br") {
            fresh = true;
            continue;
        }
        const bool block = name == "div" || name == "p";
        if (block && !lines->empty()) fresh = true;
        ReadHtmlLines(child, lines, fresh);
        if (block) fresh = true;
    }
}

// Reads the typography out of a <foreignObject>, deepest element last,
// which is the cascade order the browser applies.
void ReadHtmlLabel(const pugi::xml_node& node, HtmlLabel* label) {
    for (pugi::xml_node child = node.first_child(); child;
         child = child.next_sibling()) {
        const std::string style = child.attribute("style").value();
        if (!style.empty()) {
            const std::string family = CssValue(style, "font-family");
            if (!family.empty()) {
                label->fontFamily = family;
                label->valid = true;
            }
            const std::string size = CssValue(style, "font-size");
            if (!size.empty()) {
                // "12px" and "12" both name a size; the unit is dropped by
                // the number reader.
                const float value = ReadLengthText(size);
                if (value > 0.0f) {
                    label->fontSize = value;
                    label->valid = true;
                }
            }
            const std::string color = CssValue(style, "color");
            if (!color.empty() && color != "transparent") {
                Color parsed;
                if (ReadCssColor(color, &parsed)) {
                    label->color = parsed;
                    label->hasColor = true;
                    label->valid = true;
                }
            }
            const std::string weight = CssValue(style, "font-weight");
            if (!weight.empty()) {
                label->bold = weight == "bold" || weight == "600" ||
                              weight == "700" || weight == "800" ||
                              weight == "900";
            }
            const std::string slant = CssValue(style, "font-style");
            if (!slant.empty()) {
                label->italic = slant == "italic" || slant == "oblique";
            }
            const std::string align = CssValue(style, "align-items");
            if (!align.empty()) label->centred = align.find("center") != std::string::npos;
            const std::string leading = CssValue(style, "line-height");
            if (!leading.empty()) {
                const float value = ReadLengthText(leading);
                if (value > 0.0f) label->lineHeight = value;
            }
        }
        ReadHtmlLabel(child, label);
    }
    if (!label->valid) return;
    std::vector<std::string> lines;
    ReadHtmlLines(node, &lines, false);
    if (!lines.empty()) label->lines = lines;
}

// Mermaid's sequence export assigns 700 to every text class as part of its
// theme. Treat that generated label weight as regular so the source's own bold
// spans can remain the exception. Keep sequenceNumber bold: it is the badge's
// deliberate emphasis rather than ordinary diagram copy.
bool IsMermaidSequenceLabel(const pugi::xml_node& node) {
    pugi::xml_node root = node;
    for (pugi::xml_node parent = root.parent();
         parent && std::string(parent.name()) != "";
         parent = root.parent()) {
        root = parent;
    }
    if (std::string(root.attribute("aria-roledescription").value()) !=
        "sequence") {
        return false;
    }

    const std::string name = node.name();
    pugi::xml_node label = node;
    if (name == "tspan") {
        if (!node.attribute("font-weight").empty() ||
            !CssValue(node.attribute("style").value(), "font-weight").empty()) {
            return false;
        }
        label = node.parent();
    }
    if (std::string(label.name()) != "text") return false;
    const std::string classes = " " +
        std::string(label.attribute("class").value()) + " ";
    const char* regular[] = {"actor", "actor-box", "messageText", "noteText",
                             "labelText", "loopText", "sectionTitle"};
    for (const char* className : regular) {
        if (classes.find(std::string(" ") + className + " ") !=
            std::string::npos) {
            return true;
        }
    }
    return false;
}

// Reads the style of a shape, which the group may have set.
//
// The colours come through PropertyValue, so a fill written as an
// attribute, in a style attribute or in a stylesheet rule all arrive here,
// and `currentColor` resolves against the element's own or inherited
// `color`. The parsed value is the colour the document wrote; the page's
// appearance is applied when the shape is drawn, never here.
SvgDoc::Style ReadStyle(const pugi::xml_node& node,
                          const SvgDoc::Style& base,
                          const CssSheet* sheet = nullptr) {
    SvgDoc::Style style = base;

    // `color` first: currentColor in fill or stroke refers to it, and a
    // group that sets it colours every child that asks for it.
    const std::string colour = PropertyValue(node, sheet, "color");
    if (!colour.empty() && colour != "currentColor") {
        Color parsed;
        if (ReadCssColor(colour, &parsed)) {
            style.color = parsed;
            style.hasColor = true;
        }
    }

    const std::string fill = PropertyValue(node, sheet, "fill");
    if (!fill.empty()) {
        if (fill == "none" || fill == "transparent") {
            style.hasFill = false;
        } else if (fill == "currentColor") {
            // No colour of its own: the inherited colour is the paint, and
            // with none at all the draw falls back to the document default.
            if (style.hasColor) {
                style.fill = style.color;
                style.hasFill = true;
            }
        } else {
            Color color;
            if (ReadCssColor(fill, &color)) {
                style.fill = color;
                style.hasFill = true;
            }
        }
    }

    const std::string stroke = PropertyValue(node, sheet, "stroke");
    if (!stroke.empty()) {
        if (stroke == "none" || stroke == "transparent") {
            style.hasStroke = false;
        } else if (stroke == "currentColor") {
            if (style.hasColor) {
                style.stroke = style.color;
                style.hasStroke = true;
            }
        } else {
            Color color;
            if (ReadCssColor(stroke, &color)) {
                style.stroke = color;
                style.hasStroke = true;
            }
        }
    }

    float width = 0.0f;
    const std::string strokeWidth = PropertyValue(node, sheet, "stroke-width");
    if (ReadNumber(strokeWidth, &width) && width > 0.0f) {
        style.strokeWidth = width;
    }

    float size = 0.0f;
    const std::string fontSize = PropertyValue(node, sheet, "font-size");
    if (ReadNumber(fontSize, &size) && size > 0.0f) {
        style.fontSize = size;
    }

    const std::string family = PropertyValue(node, sheet, "font-family");
    if (!family.empty()) style.fontFamily = family;

    const std::string weight = PropertyValue(node, sheet, "font-weight");
    if (!weight.empty()) {
        const bool bold = weight == "bold" || weight == "600" ||
                          weight == "700" || weight == "800" ||
                          weight == "900";
        style.bold = bold && !(weight == "700" &&
                               IsMermaidSequenceLabel(node));
    }

    const std::string anchor = PropertyValue(node, sheet, "text-anchor");
    if (!anchor.empty()) style.anchor = anchor;

    std::string baseline = PropertyValue(node, sheet, "dominant-baseline");
    if (baseline.empty()) {
        baseline = PropertyValue(node, sheet, "alignment-baseline");
    }
    if (!baseline.empty()) {
        style.central = baseline == "central" || baseline == "middle";
    }

    const std::string dash = PropertyValue(node, sheet, "stroke-dasharray");
    if (!dash.empty() && dash != "none") {
        style.dash.clear();
        const char* p = dash.c_str();
        while (*p) {
            char* end = nullptr;
            const double value = std::strtod(p, &end);
            if (end == p) {
                ++p;
                continue;
            }
            if (value > 0.0) style.dash.push_back(static_cast<float>(value));
            p = end;
        }
        // An odd list repeats, the way the SVG spec says.
        if (style.dash.size() % 2 == 1) {
            const std::vector<float> once = style.dash;
            style.dash.insert(style.dash.end(), once.begin(), once.end());
        }
    }

    const std::string fontStyle = PropertyValue(node, sheet, "font-style");
    if (!fontStyle.empty()) {
        style.italic = fontStyle == "italic" || fontStyle == "oblique";
    }

    float opacity = 0.0f;
    if (ReadNumber(PropertyValue(node, sheet, "opacity"), &opacity)) {
        style.opacity = opacity;
    }
    return style;
}

// Reads the numbers out of a list, the way the points of a polygon are
// written.
std::vector<float> ReadNumbers(const std::string& text) {
    std::vector<float> numbers;
    const char* p = text.c_str();
    while (*p) {
        char* end = nullptr;
        const double value = std::strtod(p, &end);
        if (end == p) {
            ++p;
            continue;
        }
        numbers.push_back(static_cast<float>(value));
        p = end;
    }
    return numbers;
}

// Turns the path of a shape into points.
//
// The commands are read one by one. The curves are cut into short
// lines, which is close enough at the size the documents are shown.
// Reads one number, skipping the separators SVG allows between numbers
// (whitespace and commas). Returns false at the end of the data or at a
// command letter.
bool ReadPathNumber(const std::string& text, size_t* at, float* out) {
    size_t p = *at;
    while (p < text.size() &&
           (text[p] == ',' ||
            std::isspace(static_cast<unsigned char>(text[p])))) {
        ++p;
    }
    if (p >= text.size()) return false;
    char* end = nullptr;
    const double value = std::strtod(text.c_str() + p, &end);
    if (end == text.c_str() + p) return false;
    *out = static_cast<float>(value);
    *at = static_cast<size_t>(end - text.c_str());
    return true;
}

// Appends the ellipse arc of a path, cut into short lines.
//
// The centre, the radii and the sweep come from the SVG implementation notes
// (F.6.5), so a rounded elbow lands where a browser puts it. Without this the
// arc was dropped and the elbow came out sharp.
void AppendArc(std::vector<Point>* points, float x1, float y1, float rx,
               float ry, float rotationDegrees, bool largeArc, bool sweep,
               float x2, float y2) {
    if (!points) return;
    if (rx == 0.0f || ry == 0.0f || (x1 == x2 && y1 == y2)) {
        points->push_back(Point{x2, y2});
        return;
    }
    const float kPi = 3.14159265358979f;
    rx = std::fabs(rx);
    ry = std::fabs(ry);
    const float phi = rotationDegrees * kPi / 180.0f;
    const float cs = std::cos(phi);
    const float sn = std::sin(phi);

    const float dx = (x1 - x2) * 0.5f;
    const float dy = (y1 - y2) * 0.5f;
    const float x1p = cs * dx + sn * dy;
    const float y1p = -sn * dx + cs * dy;

    // The radii are enlarged when they are too small to span the endpoints.
    const float lambda = (x1p * x1p) / (rx * rx) + (y1p * y1p) / (ry * ry);
    if (lambda > 1.0f) {
        const float factor = std::sqrt(lambda);
        rx *= factor;
        ry *= factor;
    }

    const float rx2 = rx * rx;
    const float ry2 = ry * ry;
    const float den = rx2 * y1p * y1p + ry2 * x1p * x1p;
    float coefficient = 0.0f;
    if (den > 0.0f) {
        const float numerator = rx2 * ry2 - rx2 * y1p * y1p - ry2 * x1p * x1p;
        const float ratio = numerator / den;
        coefficient = std::sqrt(ratio > 0.0f ? ratio : 0.0f);
        if (largeArc == sweep) coefficient = -coefficient;
    }
    const float cxp = coefficient * (rx * y1p / ry);
    const float cyp = coefficient * (-ry * x1p / rx);
    const float cx = cs * cxp - sn * cyp + (x1 + x2) * 0.5f;
    const float cy = sn * cxp + cs * cyp + (y1 + y2) * 0.5f;

    auto angleBetween = [](float ux, float uy, float vx, float vy) {
        return std::atan2(ux * vy - uy * vx, ux * vx + uy * vy);
    };
    const float ux = (x1p - cxp) / rx;
    const float uy = (y1p - cyp) / ry;
    const float vx = (-x1p - cxp) / rx;
    const float vy = (-y1p - cyp) / ry;
    const float startAngle = angleBetween(1.0f, 0.0f, ux, uy);
    float sweepAngle = angleBetween(ux, uy, vx, vy);
    if (!sweep && sweepAngle > 0.0f) sweepAngle -= 2.0f * kPi;
    else if (sweep && sweepAngle < 0.0f) sweepAngle += 2.0f * kPi;

    const int steps = std::max(
        4, static_cast<int>(std::ceil(std::fabs(sweepAngle) / (kPi / 16.0f))));
    for (int i = 1; i <= steps; ++i) {
        const float angle =
            startAngle + sweepAngle * (static_cast<float>(i) / steps);
        const float px = cx + rx * std::cos(angle) * cs - ry * std::sin(angle) * sn;
        const float py = cy + rx * std::cos(angle) * sn + ry * std::sin(angle) * cs;
        points->push_back(Point{px, py});
    }
    // Land exactly on the endpoint, so a cut arc does not drift.
    points->back() = Point{x2, y2};
}

std::vector<Point> ReadPath(const std::string& text, bool* closed) {
    if (closed) *closed = false;
    std::vector<Point> points;
    float currentX = 0.0f;
    float currentY = 0.0f;
    float startX = 0.0f;
    float startY = 0.0f;

    size_t at = 0;
    char command = 0;
    while (at < text.size()) {
        const char c = text[at];
        if (std::isspace(static_cast<unsigned char>(c)) || c == ',') {
            ++at;
            continue;
        }
        if (std::isalpha(static_cast<unsigned char>(c))) {
            command = c;
            ++at;
            // A close command carries no numbers, so it has to be handled
            // here: the switch below only runs when a number was read, and a
            // trailing "z" would otherwise never close the path.
            if (c == 'Z' || c == 'z') {
                if (closed) *closed = true;
                points.push_back(Point{startX, startY});
                currentX = startX;
                currentY = startY;
            }
            continue;
        }

        float value = 0.0f;
        if (!ReadPathNumber(text, &at, &value)) {
            ++at;
            continue;
        }

        switch (command) {
            case 'M':
            case 'm': {
                float y = 0.0f;
                if (!ReadPathNumber(text, &at, &y)) y = 0.0f;
                if (command == 'm') {
                    currentX += value;
                    currentY += y;
                } else {
                    currentX = value;
                    currentY = y;
                }
                startX = currentX;
                startY = currentY;
                points.push_back(Point{currentX, currentY});
                // The pairs that follow a move are lines.
                command = command == 'M' ? 'L' : 'l';
                break;
            }
            case 'L':
            case 'l': {
                float y = 0.0f;
                if (!ReadPathNumber(text, &at, &y)) y = 0.0f;
                if (command == 'l') {
                    currentX += value;
                    currentY += y;
                } else {
                    currentX = value;
                    currentY = y;
                }
                points.push_back(Point{currentX, currentY});
                break;
            }
            case 'H':
            case 'h': {
                if (command == 'h') {
                    currentX += value;
                } else {
                    currentX = value;
                }
                points.push_back(Point{currentX, currentY});
                break;
            }
            case 'V':
            case 'v': {
                if (command == 'v') {
                    currentY += value;
                } else {
                    currentY = value;
                }
                points.push_back(Point{currentX, currentY});
                break;
            }
            case 'C':
            case 'c': {
                // The control points and the end point.
                float values[6] = {value, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
                for (int i = 1; i < 6; ++i) {
                    if (!ReadPathNumber(text, &at, &values[i])) break;
                }
                float x1 = currentX;
                float y1 = currentY;
                if (command == 'c') {
                    x1 += values[0];
                    y1 += values[1];
                } else {
                    x1 = values[0];
                    y1 = values[1];
                }
                float x2 = x1;
                float y2 = y1;
                if (command == 'c') {
                    x2 += values[2];
                    y2 += values[3];
                } else {
                    x2 = values[2];
                    y2 = values[3];
                }
                float x3 = x2;
                float y3 = y2;
                if (command == 'c') {
                    x3 += values[4];
                    y3 += values[5];
                } else {
                    x3 = values[4];
                    y3 = values[5];
                }
                // The curve is cut into eight lines.
                const int kSteps = 8;
                for (int i = 1; i <= kSteps; ++i) {
                    const float t = static_cast<float>(i) / kSteps;
                    const float u = 1.0f - t;
                    const float px = u * u * u * currentX +
                                     3.0f * u * u * t * x1 +
                                     3.0f * u * t * t * x2 + t * t * t * x3;
                    const float py = u * u * u * currentY +
                                     3.0f * u * u * t * y1 +
                                     3.0f * u * t * t * y2 + t * t * t * y3;
                    points.push_back(Point{px, py});
                }
                currentX = x3;
                currentY = y3;
                break;
            }
            case 'Q':
            case 'q': {
                float values[4] = {value, 0.0f, 0.0f, 0.0f};
                for (int i = 1; i < 4; ++i) {
                    if (!ReadPathNumber(text, &at, &values[i])) break;
                }
                float x1 = values[0];
                float y1 = values[1];
                float x2 = values[2];
                float y2 = values[3];
                if (command == 'q') {
                    x2 += currentX;
                    y2 += currentY;
                }
                const int kSteps = 8;
                for (int i = 1; i <= kSteps; ++i) {
                    const float t = static_cast<float>(i) / kSteps;
                    const float u = 1.0f - t;
                    const float px = u * u * currentX + 2.0f * u * t * x1 +
                                     t * t * x2;
                    const float py = u * u * currentY + 2.0f * u * t * y1 +
                                     t * t * y2;
                    points.push_back(Point{px, py});
                }
                currentX = x2;
                currentY = y2;
                break;
            }
            case 'A':
            case 'a': {
                // rx ry rotation large-arc sweep x y
                float values[7] = {value, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
                bool complete = true;
                for (int i = 1; i < 7; ++i) {
                    if (!ReadPathNumber(text, &at, &values[i])) {
                        complete = false;
                        break;
                    }
                }
                if (!complete) break;
                float x = values[5];
                float y = values[6];
                if (command == 'a') {
                    x += currentX;
                    y += currentY;
                }
                AppendArc(&points, currentX, currentY, values[0], values[1],
                          values[2], values[3] != 0.0f, values[4] != 0.0f, x, y);
                currentX = x;
                currentY = y;
                break;
            }
            case 'Z':
            case 'z':
                break;
            default:
                break;
        }
    }
    return points;
}

struct TextLimits {
    float width = 0.0f;
    float height = 0.0f;
    float minX = 0.0f;
    float maxX = 0.0f;
    float minY = 0.0f;
    float maxY = 0.0f;
};

TextLimits ReadTextLimits(const pugi::xml_node& node) {
    const std::string classes = node.attribute("class").value();
    std::string boxClass;
    std::string textClass;
    if (ClassListHas(classes, "actor-box")) {
        boxClass = "actor";
        textClass = "actor-box";
    } else if (ClassListHas(classes, "noteText")) {
        boxClass = "note";
        textClass = "noteText";
    } else if (ClassListHas(classes, "labelText")) {
        boxClass = "labelBox";
        textClass = "labelText";
    } else if (ClassListHas(classes, "loopText")) {
        boxClass = "loopLine";
        textClass = "loopText";
    } else {
        return {};
    }

    const pugi::xml_node parent = node.parent();
    for (pugi::xml_node child = parent.first_child(); child;
         child = child.next_sibling()) {
        if (std::string(child.name()) != "rect" ||
            !ClassListHas(child.attribute("class").value(), boxClass)) {
            continue;
        }
        size_t lineCount = 0;
        for (pugi::xml_node sibling = parent.first_child(); sibling;
             sibling = sibling.next_sibling()) {
            if (std::string(sibling.name()) == "text" &&
                ClassListHas(sibling.attribute("class").value(), textClass)) {
                ++lineCount;
            }
        }
        const float width = ReadLength(child.attribute("width"), 0.0f);
        const float height = ReadLength(child.attribute("height"), 0.0f);
        constexpr float kInnerPadding = 4.0f;
        TextLimits limits;
        limits.minX = ReadLength(child.attribute("x"), 0.0f) + kInnerPadding;
        limits.maxX = limits.minX + std::max(
            0.0f, width - kInnerPadding * 2.0f);
        limits.minY = ReadLength(child.attribute("y"), 0.0f) + kInnerPadding;
        limits.maxY = limits.minY + std::max(
            0.0f, height - kInnerPadding * 2.0f);
        limits.width = limits.maxX - limits.minX;
        if (lineCount > 0) {
            limits.height = std::max(
                0.0f, (height - kInnerPadding * 2.0f) /
                          static_cast<float>(lineCount));
        }
        return limits;
    }
    return {};
}

// Reads the shapes out of a node and its children. `sheet` holds the
// document's stylesheet rules, which give an element a colour it does not
// carry itself.
void ReadShapes(const pugi::xml_node& node, const SvgDoc::Style& style,
                const SvgDoc::Placement& placement, const HtmlLabel* html,
                const CssSheet* sheet, const std::vector<std::string>& ancestorIds,
                std::vector<SvgDoc::Shape>* out);

void ReadShapes(const pugi::xml_node& node, const SvgDoc::Style& style,
                const SvgDoc::Placement& placement, const HtmlLabel* html,
                const CssSheet* sheet, const std::vector<std::string>& ancestorIds,
                std::vector<SvgDoc::Shape>* out) {
    SvgDoc::Style childStyle = ReadStyle(node, style, sheet);
    const SvgDoc::Placement childPlacement = ReadPlacement(node, placement);

    const std::string name = node.name();
    std::vector<std::string> childAnimationIds = ancestorIds;
    const std::string sourceId = node.attribute("id").value();
    if (!sourceId.empty()) childAnimationIds.push_back(sourceId);

    // Containers that define things rather than draw them. Their content is
    // reached through a reference, so walking into them would draw a copy of
    // every marker at the origin.
    if (name == "defs" || name == "marker" || name == "symbol" ||
        name == "clipPath" || name == "mask" || name == "pattern" ||
        name == "linearGradient" || name == "radialGradient" ||
        name == "filter" || name == "style" || name == "title" ||
        name == "desc" || name == "metadata") {
        return;
    }

    // A switch draws its first branch whose feature tests pass. This
    // renderer cannot lay out HTML, so a <foreignObject> branch is passed
    // over and the next branch, in a diagram export always the <text>
    // fallback, is drawn with the HTML's own typography. When the first
    // branch is something that can be drawn, even an empty
    // <g requiredFeatures=".."/>, the switch ends there: everything after
    // it is a fallback, and a browser draws none of it. The draw.io
    // "Text is not SVG - cannot display" notice lives in exactly such a
    // tail switch.
    if (name == "switch") {
        HtmlLabel label;
        for (pugi::xml_node child = node.first_child(); child;
             child = child.next_sibling()) {
            const std::string branch = child.name();
            if (branch.empty()) continue;  // a text node between branches
            if (branch == "foreignObject") {
                ReadHtmlLabel(child, &label);
                continue;
            }
            // An empty group with no feature test is "no content yet" in the
            // older exports, which put one before the real branch: taking it
            // would drop the label. With a test it is a branch a browser
            // takes, and the rest of the switch is never reached.
            if (branch == "g" && child.first_child().empty() &&
                child.attribute("requiredFeatures").empty() &&
                child.attribute("requiredExtensions").empty() &&
                child.attribute("systemLanguage").empty()) {
                continue;
            }
            ReadShapes(child, childStyle, childPlacement,
                       label.valid ? &label : nullptr, sheet, childAnimationIds, out);
            break;
        }
        return;
    }

    SvgDoc::Shape shape;
    // A label the exporter wrapped line by line: every <tspan> carries its
    // own x and y. Joining them into one string ran the wrap together and
    // let a long label spill out of its box.
    std::vector<SvgDoc::Shape> tspanLines;

    if (name == "rect") {
        const float x = GeometryLength(node, sheet, "x", true);
        const float y = GeometryLength(node, sheet, "y", false);
        const float w = GeometryLength(node, sheet, "width", true);
        const float h = GeometryLength(node, sheet, "height", false);
        if (w >= 0.0f && h >= 0.0f &&
            node.attribute("width") && node.attribute("height")) {
            shape.kind = SvgDoc::Kind::Rect;
            shape.points.push_back(Point{x, y});
            shape.points.push_back(Point{x + w, y + h});
            const float rx = GeometryLength(node, sheet, "rx", true);
            const float ry = GeometryLength(node, sheet, "ry", false);
            shape.radiusX = rx > 0.0f ? rx : ry;
            shape.radiusY = ry > 0.0f ? ry : rx;
        }
    } else if (name == "circle") {
        const float cx = GeometryLength(node, sheet, "cx", true);
        const float cy = GeometryLength(node, sheet, "cy", false);
        const float r = GeometryLength(node, sheet, "r", true);
        if (r >= 0.0f && node.attribute("r")) {
            shape.kind = SvgDoc::Kind::Ellipse;
            shape.points.push_back(Point{cx, cy});
            shape.radiusX = r;
            shape.radiusY = r;
        }
    } else if (name == "ellipse") {
        const float cx = GeometryLength(node, sheet, "cx", true);
        const float cy = GeometryLength(node, sheet, "cy", false);
        float rx = GeometryLength(node, sheet, "rx", true);
        float ry = GeometryLength(node, sheet, "ry", false);
        if ((ry <= 0.0f) && rx > 0.0f) {
            ry = rx;
        }
        if (rx >= 0.0f && ry >= 0.0f &&
            (rx > 0.0f || ry > 0.0f || node.attribute("rx") || node.attribute("ry"))) {
            shape.kind = SvgDoc::Kind::Ellipse;
            shape.points.push_back(Point{cx, cy});
            shape.radiusX = rx;
            shape.radiusY = ry;
        }
    } else if (name == "line") {
        const float x1 = ReadLength(node.attribute("x1"), 0.0f);
        const float y1 = ReadLength(node.attribute("y1"), 0.0f);
        const float x2 = ReadLength(node.attribute("x2"), 0.0f);
        const float y2 = ReadLength(node.attribute("y2"), 0.0f);
        shape.kind = SvgDoc::Kind::Line;
        shape.points.push_back(Point{x1, y1});
        shape.points.push_back(Point{x2, y2});
    } else if (name == "polyline" || name == "polygon") {
        const std::vector<float> numbers =
            ReadNumbers(node.attribute("points").value());
        shape.kind = SvgDoc::Kind::Polygon;
        for (size_t i = 0; i + 1 < numbers.size(); i += 2) {
            shape.points.push_back(Point{numbers[i], numbers[i + 1]});
        }
        if (name == "polyline") shape.kind = SvgDoc::Kind::Line;
    } else if (name == "path") {
        shape.kind = SvgDoc::Kind::Polygon;
        shape.points = ReadPath(node.attribute("d").value(), &shape.closed);
    } else if (name == "text") {
        const TextLimits textLimits = ReadTextLimits(node);
        const float x = ReadLength(node.attribute("x"), 0.0f);
        float y = ReadLength(node.attribute("y"), 0.0f);
        y += ReadTextOffset(node, childStyle, sheet, "dy");
        shape.kind = SvgDoc::Kind::Text;
        shape.points.push_back(Point{x, y});
        std::string content = node.child_value();
        // The text of an element can be spread over several nodes.
        for (pugi::xml_node child = node.first_child(); child;
             child = child.next_sibling()) {
            content += child.child_value();
        }
        shape.text = content;

        // One line per positioned <tspan>: that is how a wrapped label is
        // written, and the browser draws each one where its x, y and dy say.
        float currentX = x;
        float currentY = y;
        for (pugi::xml_node child = node.first_child(); child;
             child = child.next_sibling()) {
            if (std::string(child.name()) != "tspan") continue;
            SvgDoc::Style tspanStyle = ReadStyle(child, childStyle, sheet);
            const bool hasX = !child.attribute("x").empty();
            const bool hasY = !child.attribute("y").empty();
            const bool hasDy = !PropertyValue(child, sheet, "dy").empty();
            if (hasX) currentX = ReadLength(child.attribute("x"), x);
            if (hasY) currentY = ReadLength(child.attribute("y"), y);
            if (hasDy) currentY += ReadTextOffset(child, tspanStyle, sheet, "dy");
            if (!hasX && !hasY && !hasDy) continue;
            SvgDoc::Shape line;
            line.kind = SvgDoc::Kind::Text;
            line.points.push_back(Point{currentX, currentY});
            line.text = child.child_value();
            line.style = tspanStyle;
            line.elementName = "tspan";
            line.elementClass = node.attribute("class").value();
            line.textBlockX = x;
            line.textBlockY = y;
            line.maxTextWidth = textLimits.width;
            line.maxTextHeight = textLimits.height;
            line.hasTextBounds = textLimits.maxX > textLimits.minX;
            line.textMinX = textLimits.minX;
            line.textMaxX = textLimits.maxX;
            line.textMinY = textLimits.minY;
            line.textMaxY = textLimits.maxY;
            if (line.text.empty()) continue;
            tspanLines.push_back(line);
        }
        if (!tspanLines.empty()) shape.text.clear();

        // The HTML label the switch passed over is what a browser draws.
        if (html && html->valid) {
            if (!html->fontFamily.empty()) {
                childStyle.fontFamily = html->fontFamily;
            }
            if (html->fontSize > 0.0f) childStyle.fontSize = html->fontSize;
            if (html->hasColor) {
                childStyle.fill = html->color;
                childStyle.hasFill = true;
            }
            childStyle.bold = html->bold;
            childStyle.italic = html->italic;

            // The browser breaks the HTML's lines, not the exporter's
            // tspans: a short label is one HTML line though it is written
            // as two tspans, and drawing both added a line.
            if (!html->lines.empty()) {
                const float size =
                    childStyle.fontSize > 0.0f ? childStyle.fontSize : 12.0f;
                float leading = html->lineHeight;
                if (leading > 0.0f && leading < 4.0f) leading *= size;
                if (leading <= 0.0f) leading = size * 1.2f;
                float first = y;
                if (!tspanLines.empty()) first = tspanLines.front().points[0].y;
                if (html->centred && !tspanLines.empty()) {
                    // The block is centred on the box, so a line count
                    // other than the tspans' one moves the whole block.
                    const float last = tspanLines.back().points[0].y;
                    first = (first + last) * 0.5f -
                            (static_cast<float>(html->lines.size()) - 1.0f) *
                                leading * 0.5f;
                }
                tspanLines.clear();
                for (size_t i = 0; i < html->lines.size(); ++i) {
                    SvgDoc::Shape line;
                    line.kind = SvgDoc::Kind::Text;
                    line.points.push_back(
                        Point{x, first + static_cast<float>(i) * leading});
                    line.text = html->lines[i];
                    line.id = node.attribute("id").value();
                    line.elementClass = node.attribute("class").value();
                    line.textBlockX = x;
                    line.textBlockY = first;
                    line.maxTextWidth = textLimits.width;
                    line.maxTextHeight = textLimits.height;
                    line.hasTextBounds = textLimits.maxX > textLimits.minX;
                    line.textMinX = textLimits.minX;
                    line.textMaxX = textLimits.maxX;
                    line.textMinY = textLimits.minY;
                    line.textMaxY = textLimits.maxY;
                    tspanLines.push_back(line);
                }
                shape.text.clear();
            }
        }
    } else {
        shape.kind = SvgDoc::Kind::Polygon;
        shape.points.clear();
    }

    if (!tspanLines.empty()) {
        for (SvgDoc::Shape& line : tspanLines) {
            if (line.elementName != "tspan") line.style = childStyle;
            line.placement = childPlacement;
            line.parentPlacement = placement;
            line.elementName = name;
            line.animationIds = childAnimationIds;
            out->push_back(line);
        }
    } else if (!shape.points.empty() || name == "text") {
        shape.style = childStyle;
        shape.placement = childPlacement;
        shape.parentPlacement = placement;
        shape.id = node.attribute("id").value();
        shape.elementName = name;
        shape.elementClass = node.attribute("class").value();
        if (name == "text") {
            shape.textBlockX = ReadLength(node.attribute("x"), 0.0f);
            shape.textBlockY = ReadLength(node.attribute("y"), 0.0f);
            const TextLimits limits = ReadTextLimits(node);
            shape.maxTextWidth = limits.width;
            shape.maxTextHeight = limits.height;
            shape.hasTextBounds = limits.maxX > limits.minX;
            shape.textMinX = limits.minX;
            shape.textMaxX = limits.maxX;
            shape.textMinY = limits.minY;
            shape.textMaxY = limits.maxY;
        }
        shape.animationIds = childAnimationIds;
        out->push_back(shape);
    }

    for (pugi::xml_node child = node.first_child(); child;
         child = child.next_sibling()) {
        ReadShapes(child, childStyle, childPlacement, nullptr, sheet, childAnimationIds, out);
    }
}

bool HasClass(const std::string& classes, const std::string& wanted) {
    return (" " + classes + " ").find(" " + wanted + " ") != std::string::npos;
}

// Mermaid actor labels are often emitted as separate <text> siblings with
// fixed dy values from its 16px base export. A later stylesheet can enlarge
// the face to 20px while those offsets stay 8px apart, making the lines share
// ink. Re-space lines of one actor block by its measured font size. This is a
// layout correction for the shared actor block, not a font glyph tweak.
void KeepActorLinesReadable(std::vector<SvgDoc::Shape>* shapes) {
    std::unordered_map<std::string, std::vector<size_t>> groups;
    for (size_t i = 0; i < shapes->size(); ++i) {
        const SvgDoc::Shape& shape = (*shapes)[i];
        if (shape.kind != SvgDoc::Kind::Text ||
            !HasClass(shape.elementClass, "actor-box") ||
            shape.points.empty()) {
            continue;
        }
        const long long x = std::llround(shape.textBlockX * 1000.0f);
        const long long y = std::llround(shape.textBlockY * 1000.0f);
        const long long e = std::llround(shape.placement.e * 1000.0f);
        const long long f = std::llround(shape.placement.f * 1000.0f);
        const std::string key = std::to_string(x) + ":" + std::to_string(y) +
                                ":" + std::to_string(e) + ":" + std::to_string(f);
        groups[key].push_back(i);
    }

    for (auto& entry : groups) {
        std::vector<size_t>& lines = entry.second;
        if (lines.size() < 2) continue;
        std::sort(lines.begin(), lines.end(), [&](size_t a, size_t b) {
            return (*shapes)[a].points[0].y < (*shapes)[b].points[0].y;
        });
        float leading = 0.0f;
        float centre = 0.0f;
        for (size_t index : lines) {
            leading = std::max(leading, (*shapes)[index].style.fontSize);
            centre = (*shapes)[index].textBlockY;
        }
        if (!(leading > 0.0f)) continue;
        if ((*shapes)[lines[1]].points[0].y -
                (*shapes)[lines[0]].points[0].y >= leading) {
            continue;
        }
        const float first = centre -
            leading * static_cast<float>(lines.size() - 1) * 0.5f;
        for (size_t line = 0; line < lines.size(); ++line) {
            (*shapes)[lines[line]].points[0].y =
                first + leading * static_cast<float>(line);
        }
    }
}

void KeepMessageLabelsWithinLines(std::vector<SvgDoc::Shape>* shapes) {
    constexpr float kInnerPadding = 4.0f;
    for (size_t i = 0; i < shapes->size(); ++i) {
        SvgDoc::Shape& text = (*shapes)[i];
        if (text.kind != SvgDoc::Kind::Text ||
            !HasClass(text.elementClass, "messageText")) {
            continue;
        }
        const size_t limit = std::min(shapes->size(), i + 9u);
        for (size_t j = i + 1; j < limit; ++j) {
            const SvgDoc::Shape& line = (*shapes)[j];
            if (line.kind != SvgDoc::Kind::Line ||
                (!HasClass(line.elementClass, "messageLine0") &&
                 !HasClass(line.elementClass, "messageLine1"))) {
                continue;
            }
            if (line.points.size() < 2) break;
            float length = 0.0f;
            for (size_t p = 1; p < line.points.size(); ++p) {
                const float dx = line.points[p].x - line.points[p - 1].x;
                const float dy = line.points[p].y - line.points[p - 1].y;
                length += std::sqrt(dx * dx + dy * dy);
            }
            text.maxTextWidth = std::max(0.0f, length - kInnerPadding * 2.0f);
            text.hasTextBounds = true;
            float minX = line.points[0].x;
            float maxX = line.points[0].x;
            for (const Point& point : line.points) {
                minX = std::min(minX, point.x);
                maxX = std::max(maxX, point.x);
            }
            text.textMinX = minX + kInnerPadding;
            text.textMaxX = maxX - kInnerPadding;
            text.textMinY = -1.0e9f;
            text.textMaxY = 1.0e9f;
            break;
        }
    }
}

void CentreSequenceNumbers(std::vector<SvgDoc::Shape>* shapes) {
    for (size_t i = 0; i < shapes->size(); ++i) {
        SvgDoc::Shape& text = (*shapes)[i];
        if (text.kind != SvgDoc::Kind::Text ||
            !HasClass(text.elementClass, "sequenceNumber")) {
            continue;
        }
        const size_t begin = i > 16u ? i - 16u : 0u;
        for (size_t j = i; j > begin; --j) {
            const SvgDoc::Shape& line = (*shapes)[j - 1];
            if (line.kind != SvgDoc::Kind::Line || line.points.size() != 2u) {
                continue;
            }
            const float dx = line.points[1].x - line.points[0].x;
            const float dy = line.points[1].y - line.points[0].y;
            if (dx * dx + dy * dy > 0.001f ||
                std::abs(line.points[0].x - text.textBlockX) > 0.1f) {
                continue;
            }
            if (std::abs(line.points[0].y - text.textBlockY) >
                text.style.fontSize) {
                continue;
            }
            text.points[0].y = line.points[0].y;
            text.style.central = true;
            text.maxTextWidth = 20.0f;
            text.maxTextHeight = 20.0f;
            break;
        }
    }
}

}  // namespace

bool SvgDoc::Load(const std::string& xml) {
    shapes_.clear();
    width_ = 0.0f;
    height_ = 0.0f;

    // This renderer has no <marker> support either, so every arrowhead is
    // rewritten into an explicit group before the XML is parsed. The rewrite
    // is geometric only and leaves a document without markers untouched.
    const std::string expanded = svg::ExpandMarkers(xml);
    smilTimeline_.Parse(expanded);

    pugi::xml_document document;
    const pugi::xml_parse_result result = document.load_buffer(
        expanded.data(), expanded.size(),
        pugi::parse_default | pugi::parse_escapes);
    if (!result) return false;

    // The root of the document is the element named svg.
    pugi::xml_node root;
    for (pugi::xml_node child = document.first_child(); child;
         child = child.next_sibling()) {
        if (std::string(child.name()) == "svg") {
            root = child;
            break;
        }
    }
    if (!root) return false;

    // The view box says which part of the document is shown and resolves
    // percentage root dimensions against the same viewport.
    float viewBoxX = 0.0f;
    float viewBoxY = 0.0f;
    float viewBoxWidth = 0.0f;
    float viewBoxHeight = 0.0f;
    const std::vector<float> box =
        ReadNumbers(root.attribute("viewBox").value());
    if (box.size() >= 4) {
        viewBoxX = box[0];
        viewBoxY = box[1];
        viewBoxWidth = box[2];
        viewBoxHeight = box[3];
    }

    const float width = ReadRootLength(root.attribute("width"), viewBoxWidth, 0.0f);
    const float height = ReadRootLength(root.attribute("height"), viewBoxHeight, 0.0f);

    if (viewBoxWidth > 0.0f && viewBoxHeight > 0.0f) {
        viewBoxX_ = viewBoxX;
        viewBoxY_ = viewBoxY;
        viewBoxWidth_ = viewBoxWidth;
        viewBoxHeight_ = viewBoxHeight;
        width_ = width > 0.0f ? width : viewBoxWidth;
        height_ = height > 0.0f ? height : viewBoxHeight;
    } else {
        width_ = width;
        height_ = height;
    }

    if (width_ <= 0.0f || height_ <= 0.0f) return false;

    SvgDoc::Style style;
    style.fill = Color{0.0f, 0.0f, 0.0f, 1.0f};
    style.hasFill = true;
    SvgDoc::Placement placement;
    CssSheet sheet;
    CollectCss(document, &sheet);
    ReadShapes(root, style, placement, nullptr, &sheet, {}, &shapes_);
    KeepActorLinesReadable(&shapes_);
    KeepMessageLabelsWithinLines(&shapes_);
    CentreSequenceNumbers(&shapes_);
    return true;
}

namespace {

// Strokes a polyline with a dash pattern. The pattern is in user units and
// scales with the shape, the way a browser scales it. Each dash is its own
// line, which is what the render target can draw.
void StrokeDashed(RenderTarget* target, const std::vector<Point>& points,
                  bool closed, const std::vector<float>& dash, float scale,
                  const Color& color, float lineWidth) {
    if (!target || dash.empty() || points.size() < 2) return;
    std::vector<float> pattern;
    pattern.reserve(dash.size());
    for (float d : dash) pattern.push_back(d * scale);
    float total = 0.0f;
    for (float d : pattern) total += d;
    if (!(total > 0.0f)) return;

    size_t index = 0;
    float remaining = pattern[0];
    bool on = true;
    const size_t segments = closed ? points.size() : points.size() - 1;
    for (size_t i = 0; i < segments; ++i) {
        const Point& a = points[i];
        const Point& b = points[(i + 1) % points.size()];
        float dx = b.x - a.x;
        float dy = b.y - a.y;
        const float length = std::sqrt(dx * dx + dy * dy);
        if (!(length > 0.0f)) continue;
        dx /= length;
        dy /= length;
        float pos = 0.0f;
        while (pos < length) {
            const float step = std::min(remaining, length - pos);
            if (on) {
                target->StrokeLine(a.x + dx * pos, a.y + dy * pos,
                                   a.x + dx * (pos + step),
                                   a.y + dy * (pos + step), color, lineWidth);
            }
            pos += step;
            remaining -= step;
            if (remaining <= 1e-4f) {
                index = (index + 1) % pattern.size();
                remaining = pattern[index];
                on = !on;
            }
        }
    }
}

struct SvgTextPlan {
    float fontSize = 0.0f;
    std::vector<TextLine> lines;
    float firstLineTop = 0.0f;
};

std::vector<TextLine> MeasureSvgLines(TextEngine* engine,
                                      const std::string& text,
                                      const FontSpec& font,
                                      float maxWidth) {
    if (!engine || text.empty()) return {};
    GlyphRun base;
    base.text = text;
    base.font = font;
    std::vector<TextLine> lines = engine->MeasureWrapped({base}, maxWidth, 0.0f);
    bool fits = !lines.empty();
    for (const TextLine& line : lines) {
        if (line.width > maxWidth + 0.01f) fits = false;
    }
    if (fits) return lines;

    std::vector<TextLine> wrapped;
    std::string current;
    size_t start = 0;
    for (;;) {
        const size_t space = text.find(' ', start);
        const std::string word = text.substr(start, space - start);
        const std::string next = current.empty() ? word : current + " " + word;
        GlyphRun nextRun = base;
        nextRun.text = next;
        const std::vector<TextLine> nextLines =
            engine->MeasureWrapped({nextRun}, 1.0e9f, 0.0f);
        const bool mustBreak = !current.empty() && !nextLines.empty() &&
                               nextLines.front().width > maxWidth;
        if (mustBreak) {
            GlyphRun lineRun = base;
            lineRun.text = current;
            const std::vector<TextLine> measured =
                engine->MeasureWrapped({lineRun}, 1.0e9f, 0.0f);
            if (!measured.empty()) wrapped.push_back(measured.front());
            current = word;
        } else {
            current = next;
        }
        if (space == std::string::npos) break;
        start = space + 1;
    }
    if (!current.empty()) {
        GlyphRun lineRun = base;
        lineRun.text = current;
        const std::vector<TextLine> measured =
            engine->MeasureWrapped({lineRun}, 1.0e9f, 0.0f);
        if (!measured.empty()) wrapped.push_back(measured.front());
    }
    fits = !wrapped.empty();
    for (const TextLine& line : wrapped) {
        if (line.width > maxWidth + 0.01f) fits = false;
    }
    return fits ? wrapped : std::vector<TextLine>{};
}

float SvgLinesHeight(const std::vector<TextLine>& lines) {
    float height = 0.0f;
    for (const TextLine& line : lines) height += line.height;
    return height;
}

}  // namespace

void SvgDoc::Draw(RenderTarget* target, TextEngine* engine, float x, float y,
                   float w, float h) const {
    if (!target || width_ <= 0.0f || height_ <= 0.0f) return;

    // The document is scaled into the rectangle, and the shape of it is
    // kept.
    const float scale = std::min(w / width_, h / height_);
    const float offsetX = x + (w - width_ * scale) * 0.5f;
    const float offsetY = y + (h - height_ * scale) * 0.5f;

    // The view box says which part of the document is shown.
    const float sourceX = viewBoxWidth_ > 0.0f ? viewBoxX_ : 0.0f;
    const float sourceY = viewBoxHeight_ > 0.0f ? viewBoxY_ : 0.0f;
    const float sourceWidth = viewBoxWidth_ > 0.0f ? viewBoxWidth_ : width_;
    const float sourceHeight = viewBoxHeight_ > 0.0f ? viewBoxHeight_ : height_;
    const float viewScale = std::min(width_ / sourceWidth, height_ / sourceHeight);

    // A rect that covers the whole view box is the picture's own canvas.
    // The flip sends its near white to the paper like any other white
    // shape, so a baked white card becomes the page it sits on, which is
    // what it did before the scene took the colour decision over.
    std::unordered_map<std::string, float> reflowOffsetY;
    std::unordered_map<std::string, float> reflowHeight;
    {
        struct Card {
            std::string id;
            float x;
            float y;
            float height;
        };
        struct Background {
            std::string id;
            float x;
            float y;
            float width;
        };
        std::vector<Card> cards;
        std::vector<Background> backgrounds;
        for (const Shape& shape : shapes_) {
            if (shape.kind != Kind::Rect || shape.points.size() < 2) continue;
            const float width = shape.points[1].x - shape.points[0].x;
            const float height = shape.points[1].y - shape.points[0].y;
            if (shape.id.rfind("feature-background-", 0) == 0 &&
                width > 0.0f && height > 0.0f) {
                backgrounds.push_back({shape.id, shape.points[0].x,
                                       shape.points[0].y, width});
                continue;
            }
            if (shape.id.rfind("story-", 0) != 0) continue;
            if (width < 100.0f || height <= 0.0f) continue;
            cards.push_back({shape.id, shape.points[0].x,
                             shape.points[0].y, height});
        }
        std::unordered_map<float, std::vector<Card>> columns;
        for (const Card& card : cards) columns[std::round(card.x)].push_back(card);
        for (const Background& background : backgrounds) {
            float headerFloor = 0.0f;
            bool hasColumn = false;
            float yTarget = 0.0f;
            bool hasVisible = false;
            for (const auto& entry : columns) {
                if (entry.second.empty()) continue;
                const float cardX = entry.second.front().x;
                if (cardX < background.x || cardX > background.x + background.width) continue;
                std::vector<Card> column = entry.second;
                std::sort(column.begin(), column.end(),
                          [](const Card& a, const Card& b){ return a.y < b.y; });
                yTarget = column.front().y;
                headerFloor = yTarget + 4.0f;
                hasColumn = true;
                for (const Card& card : column) {
                    const bool hidden = std::find(hiddenIds_.begin(), hiddenIds_.end(), card.id) != hiddenIds_.end();
                    if (!hidden) {
                        reflowOffsetY[card.id] = yTarget - card.y;
                        yTarget += card.height + 8.0f;
                        hasVisible = true;
                    }
                }
                break;
            }
            if (!hasColumn) continue;
            const float bottom = hasVisible ? yTarget - 8.0f + 18.0f : headerFloor;
            reflowHeight[background.id] = std::max(1.0f, bottom - background.y);
        }
    }
    std::vector<SvgTextPlan> textPlans(shapes_.size());
    if (engine) {
        std::unordered_map<std::string, std::vector<size_t>> boxedTextGroups;
        for (size_t i = 0; i < shapes_.size(); ++i) {
            const Shape& shape = shapes_[i];
            if (shape.kind != Kind::Text || !shape.hasTextBounds ||
                shape.maxTextWidth <= 0.0f || shape.text.empty() ||
                shape.textMaxY - shape.textMinY >= 1.0e8f) {
                continue;
            }
            const std::string key =
                std::to_string(std::llround(shape.textMinX * 1000.0f)) + ":" +
                std::to_string(std::llround(shape.textMinY * 1000.0f)) + ":" +
                std::to_string(std::llround(shape.textMaxX * 1000.0f)) + ":" +
                std::to_string(std::llround(shape.textMaxY * 1000.0f)) + ":" +
                std::to_string(std::llround(shape.placement.a * 1000.0f)) + ":" +
                std::to_string(std::llround(shape.placement.b * 1000.0f)) + ":" +
                std::to_string(std::llround(shape.placement.c * 1000.0f)) + ":" +
                std::to_string(std::llround(shape.placement.d * 1000.0f)) + ":" +
                std::to_string(std::llround(shape.placement.e * 1000.0f)) + ":" +
                std::to_string(std::llround(shape.placement.f * 1000.0f));
            boxedTextGroups[key].push_back(i);
        }

        for (const auto& group : boxedTextGroups) {
            const std::vector<size_t>& indices = group.second;
            if (indices.empty()) continue;
            const float shapeScale = scale * viewScale;
            float high = 0.0f;
            float availableHeight = 0.0f;
            float boxTop = 0.0f;
            float boxBottom = 0.0f;
            for (size_t index : indices) {
                const Shape& shape = shapes_[index];
                high = std::max(high, shape.style.fontSize * shapeScale *
                                           MatrixScale(shape.placement));
                const auto place = [&](const Point& point) {
                    const float px = shape.placement.a * point.x +
                                     shape.placement.c * point.y + shape.placement.e;
                    const float py = shape.placement.b * point.x +
                                     shape.placement.d * point.y + shape.placement.f;
                    return Point{offsetX + (px - sourceX) * shapeScale,
                                 offsetY + (py - sourceY) * shapeScale};
                };
                const Point top = place({shape.points[0].x, shape.textMinY});
                const Point bottom = place({shape.points[0].x, shape.textMaxY});
                boxTop = std::min(top.y, bottom.y);
                boxBottom = std::max(top.y, bottom.y);
                availableHeight = boxBottom - boxTop;
            }

            auto build = [&](float candidate,
                             std::vector<std::vector<TextLine>>* outLines) {
                float totalHeight = 0.0f;
                outLines->assign(indices.size(), {});
                for (size_t n = 0; n < indices.size(); ++n) {
                    const Shape& shape = shapes_[indices[n]];
                    const float factor = shapeScale * MatrixScale(shape.placement);
                    const float availableWidth = shape.maxTextWidth * factor;
                    FontSpec font;
                    font.family = shape.style.fontFamily.empty()
                                      ? std::string("Segoe UI")
                                      : FirstFamily(shape.style.fontFamily);
                    font.size = candidate;
                    font.bold = shape.style.bold;
                    font.italic = shape.style.italic;
                    (*outLines)[n] = MeasureSvgLines(
                        engine, shape.text, font, availableWidth);
                    if ((*outLines)[n].empty()) return false;
                    totalHeight += SvgLinesHeight((*outLines)[n]);
                }
                return totalHeight <= availableHeight + 0.01f;
            };

            float low = std::max(1.0f, high / 100.0f);
            std::vector<std::vector<TextLine>> bestLines;
            float chosen = high;
            if (!build(high, &bestLines)) {
                chosen = low;
                for (int iteration = 0; iteration < 14; ++iteration) {
                    const float middle = (low + high) * 0.5f;
                    std::vector<std::vector<TextLine>> candidateLines;
                    if (build(middle, &candidateLines)) {
                        low = middle;
                        chosen = middle;
                        bestLines = std::move(candidateLines);
                    } else {
                        high = middle;
                    }
                }
            }
            if (bestLines.empty() && !build(chosen, &bestLines)) continue;

            float totalHeight = 0.0f;
            for (const auto& lines : bestLines) totalHeight += SvgLinesHeight(lines);
            float lineTop = boxTop + (availableHeight - totalHeight) * 0.5f;
            for (size_t n = 0; n < indices.size(); ++n) {
                const size_t index = indices[n];
                textPlans[index].fontSize = chosen;
                textPlans[index].lines = std::move(bestLines[n]);
                textPlans[index].firstLineTop = lineTop;
                lineTop += SvgLinesHeight(textPlans[index].lines);
            }
        }
    }

    std::size_t motionEllipseIndex = 0;
    for (size_t shapeIndex = 0; shapeIndex < shapes_.size(); ++shapeIndex) {
        const Shape& baseShape = shapes_[shapeIndex];
        if (baseShape.points.empty()) continue;
        Shape shape = baseShape;
        if (!shape.id.empty()) {
            const auto reflow = reflowOffsetY.find(shape.id);
            if (reflow != reflowOffsetY.end()) shape.placement.f += reflow->second;
            const auto resized = reflowHeight.find(shape.id);
            if (resized != reflowHeight.end() && shape.kind == Kind::Rect &&
                shape.points.size() >= 2) {
                shape.points[1].y = shape.points[0].y + resized->second;
            }
        }
        const std::vector<std::string> animationIds = shape.animationIds.empty()
            ? std::vector<std::string>{shape.id}
            : shape.animationIds;
        bool smilHidden = false;
        for (const std::string& animationId : animationIds) {
            if (animationId.empty()) continue;
            svg::SvgTransform animatedTransform;
            if (smilTimeline_.EvaluateTransform(animationId, animationTime_, &animatedTransform)) {
                const Placement addition{
                    static_cast<float>(animatedTransform.a),
                    static_cast<float>(animatedTransform.b),
                    static_cast<float>(animatedTransform.c),
                    static_cast<float>(animatedTransform.d),
                    static_cast<float>(animatedTransform.e),
                    static_cast<float>(animatedTransform.f),
                };
                if (animatedTransform.additiveSum) {
                    shape.placement = Multiply(shape.placement, addition);
                } else if (animationId == shape.id) {
                    shape.placement = Multiply(shape.parentPlacement, addition);
                } else {
                    shape.placement = Multiply(shape.placement, addition);
                }
            }

            double number = 0.0;
            if (shape.kind == Kind::Rect && shape.points.size() >= 2) {
                const double baseX = shape.points[0].x;
                const double baseY = shape.points[0].y;
                const double baseWidth = shape.points[1].x - shape.points[0].x;
                const double baseHeight = shape.points[1].y - shape.points[0].y;
                if (smilTimeline_.EvaluateLength(animationId, "x", animationTime_, baseX, &number)) {
                    const float dx = static_cast<float>(number-baseX);
                    shape.points[0].x += dx;
                    shape.points[1].x += dx;
                }
                if (smilTimeline_.EvaluateLength(animationId, "y", animationTime_, baseY, &number)) {
                    const float dy = static_cast<float>(number-baseY);
                    shape.points[0].y += dy;
                    shape.points[1].y += dy;
                }
                if (smilTimeline_.EvaluateLength(animationId, "width", animationTime_, baseWidth, &number))
                    shape.points[1].x = shape.points[0].x + static_cast<float>(number);
                if (smilTimeline_.EvaluateLength(animationId, "height", animationTime_, baseHeight, &number))
                    shape.points[1].y = shape.points[0].y + static_cast<float>(number);
                if (smilTimeline_.EvaluateLength(animationId, "rx", animationTime_, shape.radiusX, &number))
                    shape.radiusX = static_cast<float>(number);
                if (smilTimeline_.EvaluateLength(animationId, "ry", animationTime_, shape.radiusY, &number))
                    shape.radiusY = static_cast<float>(number);
            } else if (shape.kind == Kind::Ellipse && !shape.points.empty()) {
                if (smilTimeline_.EvaluateLength(animationId, "cx", animationTime_, shape.points[0].x, &number))
                    shape.points[0].x = static_cast<float>(number);
                if (smilTimeline_.EvaluateLength(animationId, "cy", animationTime_, shape.points[0].y, &number))
                    shape.points[0].y = static_cast<float>(number);
                if (shape.elementName == "circle" &&
                    smilTimeline_.EvaluateLength(animationId, "r", animationTime_, shape.radiusX, &number)) {
                    shape.radiusX = shape.radiusY = static_cast<float>(number);
                }
                if (smilTimeline_.EvaluateLength(animationId, "rx", animationTime_, shape.radiusX, &number))
                    shape.radiusX = static_cast<float>(number);
                if (smilTimeline_.EvaluateLength(animationId, "ry", animationTime_, shape.radiusY, &number))
                    shape.radiusY = static_cast<float>(number);
            } else if (shape.kind == Kind::Line && shape.points.size() >= 2) {
                const char* attrs[] = {"x1", "y1", "x2", "y2"};
                for (std::size_t i = 0; i < 4; ++i) {
                    const std::size_t point = i / 2;
                    const bool isY = i % 2 == 1;
                    const double base = isY ? shape.points[point].y : shape.points[point].x;
                    if (smilTimeline_.EvaluateLength(animationId, attrs[i], animationTime_, base, &number)) {
                        if (isY) shape.points[point].y = static_cast<float>(number);
                        else shape.points[point].x = static_cast<float>(number);
                    }
                }
            } else if (shape.kind == Kind::Text && !shape.points.empty()) {
                if (smilTimeline_.EvaluateLength(animationId, "x", animationTime_, shape.points[0].x, &number))
                    shape.points[0].x = static_cast<float>(number);
                if (smilTimeline_.EvaluateLength(animationId, "y", animationTime_, shape.points[0].y, &number))
                    shape.points[0].y = static_cast<float>(number);
            }

            if (smilTimeline_.EvaluateLength(animationId, "stroke-width", animationTime_, shape.style.strokeWidth, &number))
                shape.style.strokeWidth = static_cast<float>(number);
            if (smilTimeline_.EvaluateLength(animationId, "font-size", animationTime_, shape.style.fontSize, &number))
                shape.style.fontSize = static_cast<float>(number);
            if (smilTimeline_.EvaluateLength(animationId, "opacity", animationTime_, shape.style.opacity, &number)) {
                shape.style.opacity = static_cast<float>(std::clamp(number, 0.0, 1.0));
            }

            svg::SvgAnimatedColor color;
            if (smilTimeline_.EvaluateColor(animationId, "fill", animationTime_,
                    {shape.style.fill.r, shape.style.fill.g, shape.style.fill.b, shape.style.fill.a}, &color)) {
                shape.style.hasFill = true;
                shape.style.fill = {static_cast<float>(color.r), static_cast<float>(color.g),
                                    static_cast<float>(color.b), static_cast<float>(color.a)};
            }
            if (smilTimeline_.EvaluateColor(animationId, "stroke", animationTime_,
                    {shape.style.stroke.r, shape.style.stroke.g, shape.style.stroke.b, shape.style.stroke.a}, &color)) {
                shape.style.hasStroke = true;
                shape.style.stroke = {static_cast<float>(color.r), static_cast<float>(color.g),
                                      static_cast<float>(color.b), static_cast<float>(color.a)};
            }
            std::string presentationValue;
            if (smilTimeline_.EvaluateString(animationId, "visibility", animationTime_,
                                             "visible", &presentationValue)) {
                smilHidden = smilHidden || presentationValue == "hidden" || presentationValue == "collapse";
            }
            if (smilTimeline_.EvaluateString(animationId, "display", animationTime_,
                                             "inline", &presentationValue)) {
                smilHidden = smilHidden || presentationValue == "none";
            }
            if (smilTimeline_.EvaluateString(animationId, "fill", animationTime_,
                                             shape.style.hasFill ? "paint" : "none", &presentationValue)) {
                shape.style.hasFill = presentationValue != "none";
            }
            if (smilTimeline_.EvaluateString(animationId, "stroke", animationTime_,
                                             shape.style.hasStroke ? "paint" : "none", &presentationValue)) {
                shape.style.hasStroke = presentationValue != "none";
            }
        }

        if (smilHidden) continue;
        double mx = 0.0;
        double my = 0.0;
        double motionAngle = 0.0;
        bool motionFound = false;
        for (const std::string& animationId : animationIds) {
            if (!animationId.empty() &&
                smilTimeline_.EvaluateMotion(animationId, animationTime_, &mx, &my, &motionAngle)) {
                motionFound = true;
                break;
            }
        }
        if (shape.kind == Kind::Ellipse && shape.id.empty()) {
            const std::size_t motionIndex = motionEllipseIndex++;
            if (!motionFound) {
                motionFound = smilTimeline_.EvaluateMotion(motionIndex, animationTime_, &mx, &my, &motionAngle);
            }
        }
        if (motionFound) {
            const Placement translate{1.0f, 0.0f, 0.0f, 1.0f,
                                      static_cast<float>(mx), static_cast<float>(my)};
            if (std::abs(motionAngle) > 0.0001) {
                const double radians = motionAngle * 3.14159265358979323846 / 180.0;
                const float cosine = static_cast<float>(std::cos(radians));
                const float sine = static_cast<float>(std::sin(radians));
                const Placement rotate{cosine, sine, -sine, cosine, 0.0f, 0.0f};
                shape.placement = Multiply(translate,
                                          Multiply(rotate, shape.placement));
            } else {
                shape.placement = Multiply(translate, shape.placement);
            }
        }
        if (std::find(hiddenIds_.begin(), hiddenIds_.end(), shape.id) !=
            hiddenIds_.end()) {
            continue;
        }

        // The colours the document wrote, as the page this picture lands
        // on shows them. This is the only place the appearance is applied,
        // and it is applied on the way to the target, so nothing stored
        // and nothing parsed is touched.
        Color fill = svg::ForAppearance(shape.style.fill, appearance_);
        Color stroke = svg::ForAppearance(shape.style.stroke, appearance_);
        fill.a *= shape.style.opacity;
        stroke.a *= shape.style.opacity;

        const float shapeScale = scale * viewScale;
        // The shape's own transform multiplies its stroke widths and its
        // corner radii as well as its geometry.
        const float strokeFactor = shapeScale * MatrixScale(shape.placement);

        auto placeShape = [&](const Point& point) {
            const float x = shape.placement.a * point.x +
                            shape.placement.c * point.y + shape.placement.e;
            const float y = shape.placement.b * point.x +
                            shape.placement.d * point.y + shape.placement.f;
            return Point{offsetX + (x - sourceX) * shapeScale,
                         offsetY + (y - sourceY) * shapeScale};
        };

        switch (shape.kind) {
            case Kind::Rect: {
                if (std::abs(shape.placement.b) > 0.0001f ||
                    std::abs(shape.placement.c) > 0.0001f) {
                    const Point tl = placeShape(shape.points[0]);
                    const Point br = placeShape(shape.points[1]);
                    const Point tr = placeShape({shape.points[1].x, shape.points[0].y});
                    const Point bl = placeShape({shape.points[0].x, shape.points[1].y});
                    const std::vector<Point> polygon{tl, tr, br, bl};
                    if (shape.style.hasFill) target->FillPolygon(polygon, fill);
                    if (shape.style.hasStroke) {
                        const float width = shape.style.strokeWidth * strokeFactor;
                        if (!shape.style.dash.empty()) {
                            StrokeDashed(target, polygon, true, shape.style.dash,
                                         strokeFactor, stroke, width);
                        } else {
                            target->StrokePolygon(polygon, stroke, width, true);
                        }
                    }
                    break;
                }
                const Point topLeft = placeShape(shape.points[0]);
                const Point bottomRight = placeShape(shape.points[1]);
                Rect rect{topLeft.x, topLeft.y, bottomRight.x - topLeft.x,
                          bottomRight.y - topLeft.y};
                const float radius = shape.radiusX * strokeFactor;
                if (radius > 0.0f) {
                    if (shape.style.hasFill) {
                        target->FillRoundedRect(rect, radius, fill);
                    }
                    if (shape.style.hasStroke) {
                        if (!shape.style.dash.empty()) {
                            const Point topRight{bottomRight.x, topLeft.y};
                            const Point bottomLeft{topLeft.x, bottomRight.y};
                            StrokeDashed(target,
                                         {topLeft, topRight, bottomRight, bottomLeft},
                                         true, shape.style.dash, strokeFactor,
                                         stroke, shape.style.strokeWidth * strokeFactor);
                        } else {
                            target->StrokeRoundedRect(
                                rect, radius, stroke,
                                shape.style.strokeWidth * strokeFactor);
                        }
                    }
                } else {
                    if (shape.style.hasFill) {
                        target->FillRect(rect, fill);
                    }
                    if (shape.style.hasStroke) {
                        if (!shape.style.dash.empty()) {
                            const Point topRight{bottomRight.x, topLeft.y};
                            const Point bottomLeft{topLeft.x, bottomRight.y};
                            StrokeDashed(target,
                                         {topLeft, topRight, bottomRight, bottomLeft},
                                         true, shape.style.dash, strokeFactor,
                                         stroke, shape.style.strokeWidth * strokeFactor);
                        } else {
                            target->StrokeRect(rect, stroke,
                                               shape.style.strokeWidth * strokeFactor);
                        }
                    }
                }
                break;
            }
            case Kind::Ellipse: {
                if (std::abs(shape.placement.b) > 0.0001f ||
                    std::abs(shape.placement.c) > 0.0001f) {
                    const double pi = 3.14159265358979323846;
                    std::vector<Point> polygon;
                    polygon.reserve(48);
                    for (int i = 0; i < 48; ++i) {
                        const double angle = pi*2.0*static_cast<double>(i)/48.0;
                        polygon.push_back(placeShape({
                            shape.points[0].x + shape.radiusX*static_cast<float>(std::cos(angle)),
                            shape.points[0].y + shape.radiusY*static_cast<float>(std::sin(angle)),
                        }));
                    }
                    if (shape.style.hasFill) target->FillPolygon(polygon, fill);
                    if (shape.style.hasStroke) {
                        target->StrokePolygon(polygon, stroke,
                                              shape.style.strokeWidth * strokeFactor, true);
                    }
                    break;
                }
                const Point centre = placeShape(shape.points[0]);
                Rect rect{centre.x - shape.radiusX * strokeFactor,
                          centre.y - shape.radiusY * strokeFactor,
                          shape.radiusX * 2.0f * strokeFactor,
                          shape.radiusY * 2.0f * strokeFactor};
                if (shape.style.hasFill) {
                    target->FillEllipse(rect, fill);
                }
                if (shape.style.hasStroke) {
                    target->StrokeEllipse(rect, stroke,
                                          shape.style.strokeWidth * strokeFactor);
                }
                break;
            }
            case Kind::Line: {
                if (shape.points.size() < 2) break;
                if (shape.points.size() > 2) {
                    // A polyline with bends: the routed relations of a
                    // diagram. Every segment is drawn, not just the first.
                    std::vector<Point> bent;
                    bent.reserve(shape.points.size());
                    for (const Point& point : shape.points) {
                        bent.push_back(placeShape(point));
                    }
                    const float width = shape.style.strokeWidth * strokeFactor;
                    if (!shape.style.dash.empty()) {
                        StrokeDashed(target, bent, false, shape.style.dash,
                                     strokeFactor, stroke, width);
                    } else {
                        target->StrokePolygon(bent, stroke, width, false);
                    }
                    break;
                }
                const Point from = placeShape(shape.points[0]);
                const Point to = placeShape(shape.points[1]);
                if (!shape.style.dash.empty()) {
                    StrokeDashed(target, {from, to}, false, shape.style.dash,
                                 strokeFactor, stroke,
                                 shape.style.strokeWidth * strokeFactor);
                } else {
                    target->StrokeLine(from.x, from.y, to.x, to.y, stroke,
                                       shape.style.strokeWidth * strokeFactor);
                }
                break;
            }
            case Kind::Polygon: {
                std::vector<Point> points;
                points.reserve(shape.points.size());
                for (const Point& point : shape.points) {
                    points.push_back(placeShape(point));
                }
                if (points.size() < 2) break;
                if (shape.style.hasFill) {
                    target->FillPolygon(points, fill);
                }
                if (shape.style.hasStroke) {
                    if (!shape.style.dash.empty()) {
                        StrokeDashed(target, points, shape.closed,
                                     shape.style.dash, strokeFactor, stroke,
                                     shape.style.strokeWidth * strokeFactor);
                    } else {
                        target->StrokePolygon(
                            points, stroke,
                            shape.style.strokeWidth * strokeFactor,
                            shape.closed);
                    }
                }
                break;
            }
            case Kind::Text: {
                const Point anchor = placeShape(shape.points[0]);
                FontSpec font;
                font.family = shape.style.fontFamily.empty()
                                  ? std::string("Segoe UI")
                                  : FirstFamily(shape.style.fontFamily);
                font.size = shape.style.fontSize * strokeFactor;
                font.bold = shape.style.bold;
                font.italic = shape.style.italic;
                // A label with no colour of its own is the document's
                // default ink, which is black, and the page maps it.
                Color color = svg::ForAppearance(
                    shape.style.hasFill ? shape.style.fill
                                        : Color{0.0f, 0.0f, 0.0f, 1.0f},
                    appearance_);
                color.a *= shape.style.opacity;
                const SvgTextPlan& plan = textPlans[shapeIndex];
                if (plan.fontSize > 0.0f && !plan.lines.empty()) {
                    font.size = plan.fontSize;
                    float lineTop = plan.firstLineTop;
                    for (const TextLine& line : plan.lines) {
                        float lineX = anchor.x;
                        if (shape.style.anchor == "middle") {
                            lineX -= line.width * 0.5f;
                        } else if (shape.style.anchor == "end") {
                            lineX -= line.width;
                        }
                        const Point boundsLeft = placeShape(
                            {shape.textMinX, shape.points[0].y});
                        const Point boundsRight = placeShape(
                            {shape.textMaxX, shape.points[0].y});
                        const float left = std::min(boundsLeft.x, boundsRight.x);
                        const float right = std::max(boundsLeft.x, boundsRight.x);
                        if (right >= left) {
                            lineX = std::max(left,
                                             std::min(lineX, right - line.width));
                        }
                        const float baseline = lineTop + line.ascent;
                        for (const GlyphRun& run : line.runs) {
                            FontSpec runFont = run.font;
                            runFont.size = plan.fontSize;
                            target->DrawText(run.text, runFont, lineX + run.x,
                                             baseline, color);
                        }
                        lineTop += line.height;
                    }
                    break;
                }
                // text-anchor places the label relative to its own width, so
                // the width has to be measured with the same engine that
                // draws it. A browser centres almost every diagram label.
                float tx = anchor.x;
                float baseline = anchor.y;
                TextLine metrics;
                bool measured = false;
                if (engine && !shape.text.empty()) {
                    GlyphRun run;
                    run.text = shape.text;
                    run.font = font;
                    std::vector<TextLine> lines =
                        engine->MeasureWrapped({run}, 1.0e9f, 0.0f);
                    if (!lines.empty()) {
                        metrics = lines.front();
                        measured = true;
                        const float availableWidth =
                            shape.maxTextWidth > 0.0f
                                ? shape.maxTextWidth * strokeFactor
                                : 0.0f;
                        const float availableHeight =
                            shape.maxTextHeight > 0.0f
                                ? shape.maxTextHeight * strokeFactor
                                : 0.0f;
                        float fit = 1.0f;
                        if (availableWidth > 0.0f && metrics.width > availableWidth) {
                            fit = std::min(fit, availableWidth / metrics.width);
                        }
                        if (availableHeight > 0.0f && metrics.height > availableHeight) {
                            fit = std::min(fit, availableHeight / metrics.height);
                        }
                        if (fit < 1.0f) {
                            font.size = std::max(1.0f, font.size * fit);
                            run.font = font;
                            lines = engine->MeasureWrapped({run}, 1.0e9f, 0.0f);
                            if (!lines.empty()) metrics = lines.front();
                        }
                    }
                }
                if (measured) {
                    if (shape.style.anchor == "middle") {
                        tx -= metrics.width * 0.5f;
                    } else if (shape.style.anchor == "end") {
                        tx -= metrics.width;
                    }
                    if (shape.style.central) {
                        baseline += metrics.ascent - metrics.height * 0.5f;
                    }
                    if (shape.hasTextBounds) {
                        const Point boundsLeft = placeShape(
                            {shape.textMinX, shape.points[0].y});
                        const Point boundsRight = placeShape(
                            {shape.textMaxX, shape.points[0].y});
                        const float left = std::min(boundsLeft.x, boundsRight.x);
                        const float right = std::max(boundsLeft.x, boundsRight.x);
                        if (right >= left) {
                            tx = std::max(left,
                                          std::min(tx, right - metrics.width));
                        }
                        if (shape.textMaxY - shape.textMinY < 1.0e8f) {
                            const Point boundsTop = placeShape(
                                {shape.points[0].x, shape.textMinY});
                            const Point boundsBottom = placeShape(
                                {shape.points[0].x, shape.textMaxY});
                            const float top = std::min(boundsTop.y, boundsBottom.y);
                            const float bottom = std::max(boundsTop.y, boundsBottom.y);
                            baseline = std::max(
                                top + metrics.ascent,
                                std::min(baseline,
                                         bottom - metrics.height + metrics.ascent));
                        }
                    }
                }
                target->DrawText(shape.text, font, tx, baseline, color);
                break;
            }
        }
    }
}

}  // namespace platform
