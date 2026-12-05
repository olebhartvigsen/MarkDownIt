#pragma once

#include <cstddef>
#include <string>
#include <unordered_map>
#include <vector>

namespace svg {

class SvgInteraction;

struct SvgElement {
    std::string tag;
    std::string id;
    std::unordered_map<std::string, std::string> attributes;
    std::string text;
    std::size_t parent = 0;
    std::vector<std::size_t> children;

    const std::string& Attribute(const std::string& name) const;
    std::string Href() const;
};

class SvgTree {
public:
    bool Parse(const std::string& xml);

    const std::vector<SvgElement>& Elements() const { return elements_; }
    const SvgElement* FindId(const std::string& id) const;
    const SvgElement* FindTag(const std::string& tag,
                              std::size_t occurrence) const;

    bool IsEmbeddedResource(const std::string& reference) const;
    std::vector<std::string> ExternalResources() const;
    void RegisterHitShapes(SvgInteraction& interaction) const;

private:
    std::vector<SvgElement> elements_;
    std::unordered_map<std::string, std::size_t> ids_;
};

}  // namespace svg
