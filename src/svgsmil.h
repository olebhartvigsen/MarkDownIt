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

struct SvgAnimateRule {
    std::string targetId;
    std::string attributeName;
    double from = 0.0;
    double to = 0.0;
    double durationSeconds = 1.0;
};

class SvgSmilTimeline {
public:
    bool Parse(const std::string& xml);
    void OnClick(const std::string& buttonId, SvgInteraction& interaction) const;
    bool EvaluateLength(const std::string& targetId,
                        const std::string& attributeName,
                        double seconds,
                        double* value) const;

private:
    std::vector<SvgSetRule> rules_;
    std::vector<SvgAnimateRule> animateRules_;
};

}  // namespace svg
