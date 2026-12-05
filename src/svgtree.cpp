#include "svginteraction.h"
#include "svgtree.h"

#include "pugixml.hpp"

#include <cctype>
#include <cstddef>
#include <cstdlib>
#include <functional>
#include <string>

namespace svg {
namespace {

const std::string& EmptyAttribute() {
    static const std::string empty;
    return empty;
}

std::string Lower(std::string text) {
    for (char& c : text) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return text;
}

std::string Trim(std::string text) {
    while (!text.empty() &&
           std::isspace(static_cast<unsigned char>(text.front()))) {
        text.erase(text.begin());
    }
    while (!text.empty() &&
           std::isspace(static_cast<unsigned char>(text.back()))) {
        text.pop_back();
    }
    return text;
}

}  // namespace

const std::string& SvgElement::Attribute(const std::string& name) const {
    const auto found = attributes.find(name);
    return found == attributes.end() ? EmptyAttribute() : found->second;
}

std::string SvgElement::Href() const {
    const std::string& href = Attribute("href");
    if (!href.empty()) return href;
    return Attribute("xlink:href");
}

bool SvgTree::Parse(const std::string& xml) {
    elements_.clear();
    ids_.clear();

    if (xml.size() > 8u * 1024u * 1024u) return false;

    std::string lower = Lower(xml);
    if (lower.find("<!doctype") != std::string::npos) return false;

    pugi::xml_document document;
    const pugi::xml_parse_result result = document.load_buffer(
        xml.data(), xml.size(), pugi::parse_default, pugi::encoding_utf8);
    if (!result) return false;

    const pugi::xml_node root = document.document_element();
    if (!root) return false;

    bool complete = true;
    std::function<bool(pugi::xml_node, std::size_t, std::size_t)> walk;
    walk = [this, &walk, &complete](pugi::xml_node node,
                                     std::size_t parent,
                                     std::size_t depth) {
        if (!complete) return false;
        if (depth > 256u) {
            complete = false;
            return false;
        }
        if (elements_.size() >= 200000u) {
            complete = false;
            return false;
        }

        const std::size_t index = elements_.size();
        elements_.push_back(SvgElement{});
        SvgElement& element = elements_[index];
        element.tag = node.name();
        element.parent = parent;

        if (parent < elements_.size()) {
            elements_[parent].children.push_back(index);
        }

        for (pugi::xml_attribute attribute = node.first_attribute(); attribute;
             attribute = attribute.next_attribute()) {
            element.attributes[attribute.name()] = attribute.value();
        }
        element.text = node.text().get();

        element.id = element.Attribute("id");
        if (!element.id.empty()) ids_[element.id] = index;

        for (pugi::xml_node child = node.first_child(); child;
             child = child.next_sibling()) {
            if (child.type() == pugi::node_element) {
                if (!walk(child, index, depth + 1u)) return false;
            }
        }
        return true;
    };

    if (!walk(root, 0u, 1u)) {
        elements_.clear();
        ids_.clear();
        return false;
    }

    if (!elements_.empty()) elements_[0].parent = 0u;
    return true;
}

const SvgElement* SvgTree::FindId(const std::string& id) const {
    const auto found = ids_.find(id);
    if (found == ids_.end()) return nullptr;
    return &elements_[found->second];
}

const SvgElement* SvgTree::FindTag(const std::string& tag,
                                   std::size_t occurrence) const {
    std::size_t seen = 0;
    for (const SvgElement& element : elements_) {
        if (element.tag != tag) continue;
        if (seen++ == occurrence) return &element;
    }
    return nullptr;
}

bool SvgTree::IsEmbeddedResource(const std::string& reference) const {
    const std::string text = Trim(reference);
    if (text.empty()) return false;
    if (text.front() == '#') return true;

    const std::string lower = Lower(text);
    return lower.rfind("data:", 0) == 0;
}

std::vector<std::string> SvgTree::ExternalResources() const {
    std::vector<std::string> result;
    std::unordered_map<std::string, bool> seen;

    const auto add = [&result, &seen](const std::string& reference) {
        const std::string text = Trim(reference);
        if (text.empty()) return;
        if (text.front() == '#' ||
            Lower(text).rfind("data:", 0) == 0) return;
        if (seen.find(text) == seen.end()) {
            seen[text] = true;
            result.push_back(text);
        }
    };

    for (const SvgElement& element : elements_) {
        const std::string& href = element.Attribute("href");
        if (!href.empty() && element.tag != "a") add(href);
        const std::string& xlink = element.Attribute("xlink:href");
        if (!xlink.empty()) add(xlink);

        for (const auto& attribute : element.attributes) {
            std::string css = attribute.second;
            std::size_t at = 0;
            while ((at = css.find("url(", at)) != std::string::npos) {
                const std::size_t start = at + 4;
                const std::size_t end = css.find(')', start);
                if (end == std::string::npos) break;
                std::string reference = Trim(css.substr(start, end - start));
                if (!reference.empty() &&
                    ((reference.front() == '\'' && reference.back() == '\'') ||
                     (reference.front() == '"' && reference.back() == '"'))) {
                    reference = reference.substr(1, reference.size() - 2);
                }
                add(reference);
                at = end + 1;
            }
        }

        std::size_t at = 0;
        while ((at = element.text.find("url(", at)) != std::string::npos) {
            const std::size_t start = at + 4;
            const std::size_t end = element.text.find(')', start);
            if (end == std::string::npos) break;
            std::string reference = Trim(element.text.substr(start, end - start));
            if (!reference.empty() &&
                ((reference.front() == '\'' && reference.back() == '\'') ||
                 (reference.front() == '"' && reference.back() == '"'))) {
                reference = reference.substr(1, reference.size() - 2);
            }
            add(reference);
            at = end + 1;
        }
    }

    return result;
}

void SvgTree::RegisterHitShapes(SvgInteraction& interaction) const {
    interaction.ClearHitRects();

    const auto number = [](const std::string& text, float fallback) {
        if (text.empty()) return fallback;
        char* end = nullptr;
        const float value = std::strtof(text.c_str(), &end);
        return end != text.c_str() ? value : fallback;
    };
    const auto pointerEvents = [](const std::string& value) {
        std::string lower = Lower(value);
        if (lower == "none") return SvgPointerEvents::None;
        if (lower == "bounding-box") return SvgPointerEvents::BoundingBox;
        if (lower == "fill") return SvgPointerEvents::Fill;
        if (lower == "visiblefill") return SvgPointerEvents::VisibleFill;
        if (lower == "stroke") return SvgPointerEvents::Stroke;
        if (lower == "visiblestroke") return SvgPointerEvents::VisibleStroke;
        if (lower == "painted") return SvgPointerEvents::Painted;
        if (lower == "visiblepainted") return SvgPointerEvents::VisiblePainted;
        if (lower == "visible") return SvgPointerEvents::Visible;
        if (lower == "all") return SvgPointerEvents::All;
        return SvgPointerEvents::VisiblePainted;
    };

    for (const SvgElement& element : elements_) {
        std::string id = element.id;
        if (id.empty()) {
            std::size_t parent = element.parent;
            for (std::size_t guards = 0; guards < elements_.size() && parent < elements_.size(); ++guards) {
                if (!elements_[parent].id.empty()) {
                    id = elements_[parent].id;
                    break;
                }
                if (elements_[parent].parent == parent) break;
                parent = elements_[parent].parent;
            }
        }
        if (id.empty()) continue;

        const SvgPointerEvents events = pointerEvents(element.Attribute("pointer-events"));
        const std::string fill = element.Attribute("fill");
        const std::string stroke = element.Attribute("stroke");
        const bool hasFill = fill.empty() || (fill != "none" && fill != "transparent");
        const bool hasStroke = !stroke.empty() && stroke != "none" && stroke != "transparent";

        if (element.tag == "rect") {
            const float x = number(element.Attribute("x"), 0.0f);
            const float y = number(element.Attribute("y"), 0.0f);
            const float width = number(element.Attribute("width"), 0.0f);
            const float height = number(element.Attribute("height"), 0.0f);
            interaction.AddHitRect(id, x, y, width, height,
                                   hasFill, hasStroke, events);
        } else if (element.tag == "circle" || element.tag == "ellipse") {
            const float cx = number(element.Attribute("cx"), 0.0f);
            const float cy = number(element.Attribute("cy"), 0.0f);
            float rx = number(element.Attribute("r"), 0.0f);
            float ry = rx;
            if (element.tag == "ellipse") {
                rx = number(element.Attribute("rx"), 0.0f);
                ry = number(element.Attribute("ry"), 0.0f);
            }
            interaction.AddHitEllipse(id, cx, cy, rx, ry,
                                      hasFill, hasStroke, events);
        } else if (element.tag == "line") {
            const float strokeWidth = number(element.Attribute("stroke-width"), 1.0f);
            interaction.AddHitLine(id,
                                   number(element.Attribute("x1"), 0.0f),
                                   number(element.Attribute("y1"), 0.0f),
                                   number(element.Attribute("x2"), 0.0f),
                                   number(element.Attribute("y2"), 0.0f),
                                   false, hasStroke, strokeWidth);
        } else if (element.tag == "polygon" || element.tag == "polyline") {
            std::vector<float> points;
            const std::string text = element.Attribute("points");
            char* cursor = const_cast<char*>(text.c_str());
            while (*cursor) {
                while (*cursor && (*cursor == ' ' || *cursor == ',' ||
                                   *cursor == '\t' || *cursor == '\n' ||
                                   *cursor == '\r')) ++cursor;
                if (!*cursor) break;
                char* end = nullptr;
                const float value = std::strtof(cursor, &end);
                if (end == cursor) break;
                points.push_back(value);
                cursor = end;
            }
            if (!points.empty()) {
                interaction.AddHitPolygon(id, points, hasFill, hasStroke,
                                          element.tag == "polygon");
            }
        }
    }
}

}  // namespace svg
