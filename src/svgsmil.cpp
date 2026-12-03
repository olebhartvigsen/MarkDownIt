#include "svgsmil.h"

#include "svginteraction.h"
#include "pugixml.hpp"

#include <cctype>
#include <cstdlib>
#include <functional>
#include <vector>

namespace svg {
namespace {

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
        if (rule.durationSeconds <= 0.0) return false;
        double t = seconds / rule.durationSeconds;
        if (t < 0.0) t = 0.0;
        if (t > 1.0) t = 1.0;
        *value = rule.from + (rule.to - rule.from) * t;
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
