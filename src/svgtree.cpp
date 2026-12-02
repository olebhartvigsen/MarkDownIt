#include "svgtree.h"

#include "pugixml.hpp"

#include <cctype>
#include <cstddef>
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

}  // namespace svg
