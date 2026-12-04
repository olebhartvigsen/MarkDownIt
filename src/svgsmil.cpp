#include "svgsmil.h"

#include "svginteraction.h"
#include "pugixml.hpp"

#include <cctype>
#include <cmath>
#include <cstdlib>
#include <functional>
#include <vector>

namespace svg {
namespace {

std::string ParseSecondsText(std::string text) {
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.back()))) text.pop_back();
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.front()))) text.erase(text.begin());
    if (text.size() >= 2 && text.substr(text.size()-2) == "ms") {
        text.erase(text.size()-2);
        return std::to_string(std::strtod(text.c_str(), nullptr)/1000.0);
    }
    if (!text.empty() && text.back() == 's') text.pop_back();
    return text;
}

std::vector<double> ParseDoubleList(const char* text) {
    std::vector<double> values;
    if (!text || text[0] == '\0') return values;
    std::string s(text);
    std::size_t begin = 0;
    while (begin <= s.size()) {
        std::size_t end = s.find(';', begin);
        if (end == std::string::npos) end = s.size();
        values.push_back(std::strtod(s.substr(begin, end-begin).c_str(), nullptr));
        if (end == s.size()) break;
        begin = end+1;
    }
    return values;
}

std::vector<std::string> ClickEvents(const char* text) {
    std::vector<std::string> result;
    if (!text) return result;

    std::string value(text);
    std::size_t start = 0;
    while (start <= value.size()) {
        const std::size_t end = value.find(';', start);
        std::string item = value.substr(start, end - start);
        while (!item.empty() && std::isspace(static_cast<unsigned char>(item.front()))) {
            item.erase(item.begin());
        }
        while (!item.empty() && std::isspace(static_cast<unsigned char>(item.back()))) {
            item.pop_back();
        }
        const std::string suffix = ".click";
        if (item.size() >= suffix.size() &&
            item.compare(item.size() - suffix.size(), suffix.size(), suffix) == 0) {
            item.resize(item.size() - suffix.size());
        }
        if (!item.empty()) result.push_back(item);
        if (end == std::string::npos) break;
        start = end + 1;
    }
    return result;
}

bool ContainsClick(const std::vector<std::string>& events,
                   const std::string& buttonId) {
    for (const std::string& event : events) {
        if (event == buttonId) return true;
    }
    return false;
}

}  // namespace

bool SvgSmilTimeline::Parse(const std::string& xml) {
    rules_.clear();
    animateRules_.clear();
    translateRules_.clear();
    if (xml.size() > 8u * 1024u * 1024u) return false;

    pugi::xml_document document;
    const pugi::xml_parse_result result = document.load_buffer(
        xml.data(), xml.size(), pugi::parse_default, pugi::encoding_utf8);
    if (!result) return false;

    std::function<void(pugi::xml_node)> walk;
    walk = [this, &walk](pugi::xml_node node) {
        if (node.type() == pugi::node_element &&
            std::string(node.name()) == "set") {
            SvgSetRule rule;
            const pugi::xml_attribute href = node.attribute("href");
            if (href) {
                std::string target = href.value();
                if (!target.empty() && target.front() == '#') target.erase(target.begin());
                rule.targetId = target;
                rule.attributeName = node.attribute("attributeName").value();
                rule.value = node.attribute("to").value();
                rule.beginButtons = ClickEvents(node.attribute("begin").value());
                rule.endButtons = ClickEvents(node.attribute("end").value());
                if (!rule.targetId.empty() &&
                    (rule.attributeName == "visibility" ||
                     rule.attributeName == "display")) {
                    rules_.push_back(rule);
                }
            }
        }
        if (node.type() == pugi::node_element &&
            std::string(node.name()) == "animate") {
            const pugi::xml_attribute href = node.attribute("href");
            if (href) {
                std::string target = href.value();
                if (!target.empty() && target.front() == '#') target.erase(target.begin());
                SvgAnimateRule rule;
                rule.targetId = target;
                rule.attributeName = node.attribute("attributeName").value();
                rule.from = std::strtod(node.attribute("from").value(), nullptr);
                rule.to = std::strtod(node.attribute("to").value(), nullptr);
                rule.beginSeconds = std::strtod(ParseSecondsText(node.attribute("begin").value()).c_str(), nullptr);
                rule.repeatCount = std::strtod(node.attribute("repeatCount").value(), nullptr);
                rule.repeatDur = std::strtod(ParseSecondsText(node.attribute("repeatDur").value()).c_str(), nullptr);
                rule.fill = node.attribute("fill").value();
                rule.keyTimes = ParseDoubleList(node.attribute("keyTimes").value());
                rule.keyValues = ParseDoubleList(node.attribute("values").value());
                if (!rule.keyValues.empty()) rule.to = rule.keyValues.back();
                std::string dur = node.attribute("dur").value();
                if (!dur.empty() && dur.back() == 's') dur.pop_back();
                rule.durationSeconds = std::strtod(dur.c_str(), nullptr);
                if (rule.durationSeconds < 0.0) rule.durationSeconds = 0.0;
                if (rule.durationSeconds == 0.0) rule.durationSeconds = 1.0;
                if (!rule.targetId.empty() && !rule.attributeName.empty()) {
                    animateRules_.push_back(rule);
                }
            }
        }
        if (node.type() == pugi::node_element &&
            std::string(node.name()) == "animateTransform") {
            const pugi::xml_attribute href = node.attribute("href");
            if (href && std::string(node.attribute("type").value()) == "translate") {
                std::string target = href.value();
                if (!target.empty() && target.front() == '#') target.erase(target.begin());

                SvgTranslateRule rule;
                rule.targetId = target;
                const char* from = node.attribute("from").value();
                const char* to = node.attribute("to").value();
                std::sscanf(from, "%lf %lf", &rule.fromX, &rule.fromY);
                std::sscanf(to, "%lf %lf", &rule.toX, &rule.toY);
                std::string dur = node.attribute("dur").value();
                if (!dur.empty() && dur.back() == 's') dur.pop_back();
                rule.durationSeconds = std::strtod(dur.c_str(), nullptr);
                if (rule.durationSeconds <= 0.0) rule.durationSeconds = 1.0;
                if (!rule.targetId.empty()) translateRules_.push_back(rule);
            }
        }
        for (pugi::xml_node child = node.first_child(); child;
             child = child.next_sibling()) {
            if (child.type() == pugi::node_element) walk(child);
        }
    };

    for (pugi::xml_node node = document.first_child(); node;
         node = node.next_sibling()) {
        if (node.type() == pugi::node_element) walk(node);
    }
    return true;
}

void SvgSmilTimeline::OnClick(const std::string& buttonId,
                             SvgInteraction& interaction) const {
    if (interaction.Mode() == SvgMode::Edit) return;

    for (const SvgSetRule& rule : rules_) {
        if (ContainsClick(rule.beginButtons, buttonId)) {
            const std::string lower = [&]() {
                std::string result = rule.value;
                for (char& c : result) {
                    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                }
                return result;
            }();
            const bool hidden = lower == "none" || lower == "hidden";
            if (hidden) interaction.SetHidden(rule.targetId);
            else interaction.SetVisible(rule.targetId);
        }
        if (ContainsClick(rule.endButtons, buttonId)) {
            interaction.SetVisible(rule.targetId);
        }
    }
}

bool SvgSmilTimeline::EvaluateLength(const std::string& targetId,
                                     const std::string& attributeName,
                                     double seconds,
                                     double* value) const {
    if (value == nullptr) return false;
    for (const SvgAnimateRule& rule : animateRules_) {
        if (rule.targetId != targetId || rule.attributeName != attributeName) continue;
        if (seconds + 0.000001 < rule.beginSeconds) {
            *value = rule.from;
            return true;
        }
        double elapsed = seconds - rule.beginSeconds;
        double activeEnd = rule.durationSeconds;
        if (rule.repeatCount > 0.0) activeEnd = rule.durationSeconds * rule.repeatCount;
        if (rule.repeatDur > 0.0) activeEnd = rule.repeatDur;
        if (elapsed >= activeEnd) {
            if (rule.fill != "remove") {
                *value = rule.to;
                return true;
            }
            return false;
        }

        double cycle = elapsed;
        if (rule.repeatCount > 0.0 && elapsed >= rule.durationSeconds) {
            cycle = elapsed - rule.durationSeconds * std::floor(elapsed / rule.durationSeconds);
        } else if (rule.repeatDur > 0.0 && elapsed >= rule.durationSeconds) {
            cycle = elapsed - rule.durationSeconds * std::floor(elapsed / rule.durationSeconds);
        }
        double t = cycle / rule.durationSeconds;
        if (t < 0.0) t = 0.0;
        if (t > 1.0) t = 1.0;

        if (!rule.keyTimes.empty() && rule.keyTimes.size() >= 2 &&
            rule.keyValues.size() == rule.keyTimes.size()) {
            for (std::size_t i = 0; i+1 < rule.keyTimes.size(); ++i) {
                if (t < rule.keyTimes[i] || t > rule.keyTimes[i+1]) continue;
                double span = rule.keyTimes[i+1]-rule.keyTimes[i];
                double local = span > 0.0 ? (t-rule.keyTimes[i])/span : 0.0;
                *value = rule.keyValues[i]+(rule.keyValues[i+1]-rule.keyValues[i])*local;
                return true;
            }
        }
        *value = rule.from+(rule.to-rule.from)*t;
        return true;
    }
    return false;
}

bool SvgSmilTimeline::EvaluateTranslate(const std::string& targetId,
                                        double seconds,
                                        double* x,
                                        double* y) const {
    if (x == nullptr || y == nullptr) return false;
    for (const SvgTranslateRule& rule : translateRules_) {
        if (rule.targetId != targetId) continue;
        double t = seconds / rule.durationSeconds;
        if (t < 0.0) t = 0.0;
        if (t > 1.0) t = 1.0;
        *x = rule.fromX + (rule.toX - rule.fromX) * t;
        *y = rule.fromY + (rule.toY - rule.fromY) * t;
        return true;
    }
    return false;
}

}  // namespace svg
