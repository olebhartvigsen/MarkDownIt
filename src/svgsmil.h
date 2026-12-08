#pragma once

#include <string>
#include <utility>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace svg {

class SvgInteraction;

struct SvgAnimatedColor {
    double r = 0.0;
    double g = 0.0;
    double b = 0.0;
    double a = 1.0;
};

struct SvgSetRule {
    std::string targetId;
    std::string attributeName;
    std::string value;
    double beginSeconds = 0.0;
    double durationSeconds = 0.0;
    double endSeconds = 0.0;
    std::string fill;
    std::vector<std::string> beginButtons;
    std::vector<std::string> endButtons;
};

struct SvgSpline {
    double x1 = 0.0;
    double y1 = 0.0;
    double x2 = 1.0;
    double y2 = 1.0;
};

struct SvgAnimateRule {
    std::string targetId;
    std::string attributeName;
    std::string fromText;
    std::string toText;
    std::vector<std::string> keyValueTexts;
    double from = 0.0;
    double to = 0.0;
    double by = 0.0;
    bool hasFrom = false;
    bool hasTo = false;
    bool hasBy = false;
    double durationSeconds = 1.0;
    double beginSeconds = 0.0;
    std::string eventId;
    std::vector<std::pair<std::string,double>> beginRefs;
    std::vector<double> fixedBegins;
    double minSeconds = 0.0;
    double maxSeconds = 0.0;
    double repeatCount = 1.0;
    double repeatDur = 0.0;
    bool repeatIndefinite = false;
    std::string restart = "always";
    std::string fill;
    std::string calcMode;
    std::vector<double> keyTimes;
    std::vector<double> keyValues;
    std::vector<SvgSpline> keySplines;
    bool additiveSum = false;
    bool accumulateSum = false;
    std::string endText;
};

struct SvgTransform {
    double a = 1.0;
    double b = 0.0;
    double c = 0.0;
    double d = 1.0;
    double e = 0.0;
    double f = 0.0;
    bool additiveSum = false;
};

struct SvgTranslateRule {
    std::string targetId;
    std::string type;
    std::vector<double> fromValues;
    std::vector<double> byValues;
    bool hasBy = false;
    std::vector<double> toValues;
    double durationSeconds = 1.0;
    double beginSeconds = 0.0;
    double endSeconds = 0.0;
    bool repeatIndefinite = false;
    double repeatCount = 1.0;
    double repeatDur = 0.0;
    std::string fill;
    bool additiveSum = false;
    double fromX = 0.0;
    double fromY = 0.0;
    double toX = 0.0;
    double toY = 0.0;
};

struct SvgMotionRule {
    std::string targetId;
    std::string eventId;
    std::string path;
    std::string beginRefId;
    std::vector<double> fixedBegins;
    std::vector<std::pair<std::string,double>> eventBegins;
    std::vector<double> keyTimes;
    std::vector<double> keyPoints;
    std::string rotate;
    std::string origin;
    std::vector<double> fromValues;
    std::vector<double> toValues;
    std::vector<double> byValues;
    bool hasBy = false;
    std::vector<std::vector<double>> valueLists;
    double durationSeconds = 1.0;
    double endSeconds = 0.0;
    bool repeatIndefinite = false;
    double repeatCount = 1.0;
    double repeatDur = 0.0;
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
    bool EvaluateString(const std::string& targetId,
                        const std::string& attributeName,
                        double seconds,
                        const std::string& baseValue,
                        std::string* value) const;
    bool EvaluateColor(const std::string& targetId,
                       const std::string& attributeName,
                       double seconds,
                       const SvgAnimatedColor& baseValue,
                       SvgAnimatedColor* value) const;
    bool EvaluateLength(const std::string& targetId,
                        const std::string& attributeName,
                        double seconds,
                        double* value) const {
        return EvaluateLength(targetId, attributeName, seconds, 0.0, value);
    }
    bool EvaluateLength(const std::string& targetId,
                        const std::string& attributeName,
                        double seconds,
                        double baseValue,
                        double* value) const;
    bool EvaluateTranslate(const std::string& targetId,
                           double seconds,
                           double* x,
                           double* y) const;
    bool EvaluateTransform(const std::string& targetId,
                           double seconds,
                           SvgTransform* transform) const;

    bool EvaluateMotion(const std::string& targetId,
                        double seconds,
                        double* x,
                        double* y) const;
    bool EvaluateMotion(const std::string& targetId,
                        double seconds,
                        double* x,
                        double* y,
                        double* angle) const;
    bool HasMotion(std::size_t targetIndex) const;
    bool EvaluateMotion(std::size_t targetIndex,
                        double seconds,
                        double* x,
                        double* y) const;
    bool EvaluateMotion(std::size_t targetIndex,
                        double seconds,
                        double* x,
                        double* y,
                        double* angle) const;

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
