#pragma once

#include <string>
#include <utility>
#include <unordered_map>
#include <unordered_set>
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
    double beginSeconds = 0.0;
    double repeatCount = 1.0;
    double repeatDur = 0.0;
    std::string fill;
    std::vector<double> keyTimes;
    std::vector<double> keyValues;
};

struct SvgTranslateRule {
    std::string targetId;
    double fromX = 0.0;
    double fromY = 0.0;
    double toX = 0.0;
    double toY = 0.0;
    double durationSeconds = 1.0;
};

struct SvgMotionRule {
    std::string targetId;
    std::string eventId;
    std::string path;
    std::string beginRefId;
    std::vector<double> fixedBegins;
    std::vector<std::pair<std::string,double>> eventBegins;
    double durationSeconds = 1.0;
    std::string fill;
    std::size_t targetIndex = 0;
};

class SvgAnimationDriver {
public:
    bool Active() const { return active_; }
    void SetActive(bool active) { active_ = active; }
    bool Tick(double seconds, double* time) {
        if (!active_) return false;
        timeSeconds_ = seconds;
        if (time) *time = timeSeconds_;
        return true;
    }

private:
    bool active_ = false;
    double timeSeconds_ = 0.0;
};

// Decides whether the draw pass has to parse a picture's source again.
// The draw pass hands over the same source every frame. Parsing it again
// clears the active filter buttons, the hit rects and the repacked card
// positions, so a click would be forgotten at the next paint. Only a
// changed source, or an explicit Invalidate(), needs a new parse.
class SvgSourceGate {
public:
    bool NeedsParse(const std::string& xml) {
        if (parsed_ && xml == source_) return false;
        source_ = xml;
        parsed_ = true;
        return true;
    }
    void Invalidate() { parsed_ = false; }

private:
    std::string source_;
    bool parsed_ = false;
};

class SvgSmilTimeline {
public:
    bool Parse(const std::string& xml);
    void OnClick(const std::string& buttonId, SvgInteraction& interaction);
    bool EvaluateLength(const std::string& targetId,
                        const std::string& attributeName,
                        double seconds,
                        double* value) const;
    bool EvaluateTranslate(const std::string& targetId,
                           double seconds,
                           double* x,
                           double* y) const;

    bool EvaluateMotion(const std::string& targetId,
                        double seconds,
                        double* x,
                        double* y) const;
    bool HasMotion(std::size_t targetIndex) const;
    bool EvaluateMotion(std::size_t targetIndex,
                        double seconds,
                        double* x,
                        double* y) const;

private:
    std::vector<SvgSetRule> rules_;
    std::vector<SvgAnimateRule> animateRules_;
    std::vector<SvgTranslateRule> translateRules_;
    std::vector<SvgMotionRule> motionRules_;
    struct StoryFilter {
        std::string state;
        bool pilot = false;
        std::unordered_set<std::string> tags;
    };
    std::unordered_map<std::string, StoryFilter> storyFilters_;
    mutable std::unordered_set<std::string> activeFilterIds_;
    std::unordered_set<std::string> filterControlIds_;
};

}  // namespace svg
