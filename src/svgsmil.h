#pragma once

#include <string>
#include <vector>

namespace svg {

class SvgInteraction;

struct SvgSetRule {
    std::string targetId;
    std::string attributeName;
    std::string value;
    std::vector<std::string> beginButtons;
    std::vector<std::string> endButtons;
};

class SvgSmilTimeline {
public:
    bool Parse(const std::string& xml);
    void OnClick(const std::string& buttonId, SvgInteraction& interaction) const;

private:
    std::vector<SvgSetRule> rules_;
};

}  // namespace svg
