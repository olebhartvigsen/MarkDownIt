#include "svgsmil.h"

#include "svginteraction.h"
#include "pugixml.hpp"

#include <cctype>
#include <cstring>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <functional>
#include <vector>

namespace svg {
namespace {

double ParseClockSeconds(std::string text) {
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.back()))) text.pop_back();
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.front()))) text.erase(text.begin());
    if (text.empty()) return 0.0;

    double sign = 1.0;
    if (text.front() == '+') text.erase(text.begin());
    if (!text.empty() && text.front() == '-') {
        sign = -1.0;
        text.erase(text.begin());
    }
    if (text.empty()) return 0.0;

    const std::size_t firstColon = text.find(':');
    if (firstColon != std::string::npos) {
        const std::size_t secondColon = text.find(':', firstColon + 1);
        char* end = nullptr;
        double first = std::strtod(text.c_str(), &end);
        if (end != text.c_str() + firstColon) return 0.0;
        if (secondColon == std::string::npos) {
            double seconds = std::strtod(text.c_str() + firstColon + 1, &end);
            if (end != text.c_str() + text.size()) return 0.0;
            return sign * (first * 60.0 + seconds);
        }
        const char* minuteStart = text.c_str() + firstColon + 1;
        double minutes = std::strtod(minuteStart, &end);
        if (end != text.c_str() + secondColon) return 0.0;
        double seconds = std::strtod(text.c_str() + secondColon + 1, &end);
        if (end != text.c_str() + text.size()) return 0.0;
        return sign * (first * 3600.0 + minutes * 60.0 + seconds);
    }

    char* end = nullptr;
    const double count = std::strtod(text.c_str(), &end);
    if (end == text.c_str()) return 0.0;
    const std::string unit = text.substr(static_cast<std::size_t>(end - text.c_str()));
    double factor = 1.0;
    if (unit == "h") factor = 3600.0;
    else if (unit == "min") factor = 60.0;
    else if (unit == "ms") factor = 0.001;
    else if (!unit.empty() && unit != "s") return 0.0;
    return sign * count * factor;
}

std::vector<double> ParseFixedBegins(const char* text) {
    std::vector<double> begins;
    if (!text) return begins;
    std::string value(text);
    std::size_t start = 0;
    while (start <= value.size()) {
        std::size_t end = value.find(';', start);
        if (end == std::string::npos) end = value.size();
        begins.push_back(ParseClockSeconds(value.substr(start, end-start)));
        if (end == value.size()) break;
        start = end+1;
    }
    return begins;
}

std::vector<std::pair<std::string,double>> ParseSyncbaseRefs(const char* text) {
    std::vector<std::pair<std::string,double>> refs;
    if (!text) return refs;
    std::string value(text);
    std::size_t start = 0;
    while (start <= value.size()) {
        std::size_t end = value.find(';', start);
        if (end == std::string::npos) end = value.size();
        std::string item = value.substr(start, end-start);
        while (!item.empty() && std::isspace(static_cast<unsigned char>(item.front()))) item.erase(item.begin());
        while (!item.empty() && std::isspace(static_cast<unsigned char>(item.back()))) item.pop_back();
        const std::size_t dot = item.rfind('.');
        if (dot != std::string::npos) {
            std::string id = item.substr(0,dot);
            std::string type = item.substr(dot+1);
            if (type == "begin" || type == "end") {
                refs.push_back({id, type == "end" ? 1.0 : 0.0});
            }
        }
        if (end == value.size()) break;
        start = end+1;
    }
    return refs;
}

std::vector<double> ParseNumberTokens(const char* text) {
    std::vector<double> values;
    if (!text) return values;
    const char* p = text;
    while (*p) {
        if (*p == ',' || std::isspace(static_cast<unsigned char>(*p)) || *p == ';') {
            ++p;
            continue;
        }
        char* end = nullptr;
        const double value = std::strtod(p, &end);
        if (end == p) { ++p; continue; }
        values.push_back(value);
        p = end;
    }
    return values;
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

std::string AnimationTargetId(pugi::xml_node node) {
    pugi::xml_attribute href = node.attribute("href");
    if (!href) href = node.attribute("xlink:href");
    if (href) {
        std::string target = href.value();
        if (!target.empty() && target.front() == '#') target.erase(target.begin());
        return target;
    }
    return node.parent().attribute("id").value();
}

bool FindPathData(pugi::xml_node node, const std::string& id,
                  std::string* path) {
    if (node.type() == pugi::node_element && node.attribute("id") &&
        id == node.attribute("id").value()) {
        const pugi::xml_attribute data = node.attribute("d");
        if (data) {
            *path = data.value();
            return true;
        }
    }
    for (pugi::xml_node child = node.first_child(); child; child = child.next_sibling()) {
        if (FindPathData(child, id, path)) return true;
    }
    return false;
}

std::vector<std::string> ParseStringList(const char* text) {
    std::vector<std::string> values;
    if (!text) return values;
    std::string source(text);
    if (source.empty()) return values;
    std::size_t start = 0;
    while (start <= source.size()) {
        std::size_t end = source.find(';', start);
        if (end == std::string::npos) end = source.size();
        std::string value = source.substr(start, end-start);
        while (!value.empty() && std::isspace(static_cast<unsigned char>(value.front()))) value.erase(value.begin());
        while (!value.empty() && std::isspace(static_cast<unsigned char>(value.back()))) value.pop_back();
        values.push_back(value);
        if (end == source.size()) break;
        start = end+1;
    }
    return values;
}

std::vector<std::vector<double>> ParseMotionValues(const char* text) {
    std::vector<std::vector<double>> values;
    if (!text) return values;
    std::string source(text);
    if (source.empty()) return values;
    std::size_t start = 0;
    while (start <= source.size()) {
        std::size_t end = source.find(';', start);
        if (end == std::string::npos) end = source.size();
        std::string item = source.substr(start, end-start);
        values.push_back(ParseNumberTokens(item.c_str()));
        if (end == source.size()) break;
        start = end+1;
    }
    return values;
}

SvgAnimatedColor ParseColorValue(const char* text) {
    SvgAnimatedColor result;
    if (!text) return result;
    std::string value = text;
    for (char& c : value) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (value == "red") return {1.0, 0.0, 0.0, 1.0};
    if (value == "blue") return {0.0, 0.0, 1.0, 1.0};
    if (value == "green") return {0.0, 0.5, 0.0, 1.0};
    if (value == "black") return {0.0, 0.0, 0.0, 1.0};
    if (value == "white") return {1.0, 1.0, 1.0, 1.0};
    if (!value.empty() && value.front() == '#') {
        if (value.size() == 4) {
            std::string expanded = "#";
            expanded.push_back(value[1]); expanded.push_back(value[1]);
            expanded.push_back(value[2]); expanded.push_back(value[2]);
            expanded.push_back(value[3]); expanded.push_back(value[3]);
            value = expanded;
        }
        if (value.size() == 7 || value.size() == 9) {
            const auto component = [&value](std::size_t offset) {
                const std::string pair = value.substr(offset, 2);
                return static_cast<double>(std::strtoul(pair.c_str(), nullptr, 16))/255.0;
            };
            result.r = component(1);
            result.g = component(3);
            result.b = component(5);
            if (value.size() == 9) result.a = component(7);
            return result;
        }
    }
    return result;
}

double AnimationProgress(const SvgAnimateRule& rule, double seconds,
                         double* iteration) {
    const double elapsed = seconds - rule.beginSeconds;
    if (rule.durationSeconds <= 0.0) return 1.0;
    if (iteration) *iteration = std::floor(std::max(0.0, elapsed)/rule.durationSeconds);
    if (rule.repeatCount > 0.0 || rule.repeatDur > 0.0 || rule.repeatIndefinite) {
        const double cycle = std::fmod(std::max(0.0, elapsed), rule.durationSeconds);
        return std::clamp(cycle/rule.durationSeconds, 0.0, 1.0);
    }
    return std::clamp(elapsed/rule.durationSeconds, 0.0, 1.0);
}

double AnimationEnd(const SvgAnimateRule& rule) {
    double end = rule.durationSeconds;
    if (rule.repeatCount > 0.0) end = rule.durationSeconds*rule.repeatCount;
    if (rule.repeatIndefinite) end = std::numeric_limits<double>::infinity();
    if (rule.repeatDur > 0.0) end = std::min(end, rule.repeatDur);
    if (!rule.endText.empty()) end = std::min(end, ParseClockSeconds(rule.endText)-rule.beginSeconds);
    if (rule.minSeconds > 0.0) end = std::max(end, rule.minSeconds);
    if (rule.maxSeconds > 0.0) end = std::min(end, rule.maxSeconds);
    return end;
}

std::vector<SvgSpline> ParseSplineList(const char* text) {
    std::vector<SvgSpline> splines;
    if (!text) return splines;
    std::string value = text;
    std::size_t start = 0;
    while (start <= value.size()) {
        std::size_t end = value.find(';', start);
        if (end == std::string::npos) end = value.size();
        std::string item = value.substr(start, end-start);
        for (char& c : item) if (c == ',') c = ' ';
        double points[4] = {0.0, 0.0, 1.0, 1.0};
        std::size_t at = 0;
        bool valid = true;
        for (double& point : points) {
            char* parsedEnd = nullptr;
            point = std::strtod(item.c_str()+at, &parsedEnd);
            if (parsedEnd == item.c_str()+at) { valid = false; break; }
            at = static_cast<std::size_t>(parsedEnd-item.c_str());
            while (at < item.size() && std::isspace(static_cast<unsigned char>(item[at]))) ++at;
        }
        if (valid && at == item.size() &&
            points[0] >= 0.0 && points[0] <= 1.0 && points[2] >= 0.0 && points[2] <= 1.0) {
            splines.push_back({points[0], points[1], points[2], points[3]});
        }
        if (end == value.size()) break;
        start = end+1;
    }
    return splines;
}

double CubicBezier(double t, double a, double b) {
    const double u = 1.0-t;
    return 3.0*u*u*t*a + 3.0*u*t*t*b + t*t*t;
}

double SplineProgress(double progress, const SvgSpline& spline) {
    double low = 0.0;
    double high = 1.0;
    for (int i = 0; i < 24; ++i) {
        const double mid = (low+high)*0.5;
        if (CubicBezier(mid, spline.x1, spline.x2) < progress) low = mid;
        else high = mid;
    }
    return CubicBezier((low+high)*0.5, spline.y1, spline.y2);
}

std::vector<double> DefaultTransformValues(const std::string& type) {
    if (type == "scale") return {1.0};
    if (type == "matrix") return {1.0, 0.0, 0.0, 1.0, 0.0, 0.0};
    return {0.0};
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
            if (!item.empty()) result.push_back(item);
        }
        if (end == std::string::npos) break;
        start = end + 1;
    }
    return result;
}

struct MotionPoint {
    double x = 0.0;
    double y = 0.0;
};

struct MotionSegment {
    MotionPoint a;
    MotionPoint b;
};

bool ReadMotionNumber(const std::string& text, size_t* at, double* value) {
    size_t p = *at;
    while (p < text.size() && (text[p] == ',' || text[p] == ' ' ||
                               text[p] == '\t' || text[p] == '\n' || text[p] == '\r')) ++p;
    if (p >= text.size()) return false;
    char* end = nullptr;
    const double parsed = std::strtod(text.c_str()+p, &end);
    if (end == text.c_str()+p) return false;
    *value = parsed;
    *at = static_cast<size_t>(end-text.c_str());
    return true;
}

void AddMotionLine(std::vector<MotionSegment>* segments,
                   const MotionPoint& a, const MotionPoint& b) {
    double dx = b.x-a.x;
    double dy = b.y-a.y;
    if (std::sqrt(dx*dx+dy*dy) > 1e-6) segments->push_back({a,b});
}

void AddMotionCurve(std::vector<MotionSegment>* segments,
                    const MotionPoint& a, const MotionPoint& c1,
                    const MotionPoint& c2, const MotionPoint& b) {
    MotionPoint previous = a;
    for (int i = 1; i <= 24; ++i) {
        const double t = static_cast<double>(i)/24.0;
        const double u = 1.0-t;
        MotionPoint point{
            u*u*u*a.x + 3.0*u*u*t*c1.x + 3.0*u*t*t*c2.x + t*t*t*b.x,
            u*u*u*a.y + 3.0*u*u*t*c1.y + 3.0*u*t*t*c2.y + t*t*t*b.y,
        };
        AddMotionLine(segments, previous, point);
        previous = point;
    }
}

std::vector<MotionSegment> MotionSegments(const std::string& path) {
    std::vector<MotionSegment> segments;
    size_t at = 0;
    char cmd = 0;
    MotionPoint current{0.0,0.0};
    MotionPoint substart{0.0,0.0};
    while (at < path.size()) {
        while (at < path.size() && (path[at] == ',' || path[at] == ' ' ||
                                    path[at] == '\t' || path[at] == '\n' || path[at] == '\r')) ++at;
        if (at >= path.size()) break;
        if (std::isalpha(static_cast<unsigned char>(path[at]))) {
            cmd = path[at++];
        }
        double a = 0.0, b = 0.0;
        if (cmd == 'M' || cmd == 'm' || cmd == 'L' || cmd == 'l') {
            if (!ReadMotionNumber(path,&at,&a) || !ReadMotionNumber(path,&at,&b)) break;
            MotionPoint next{a,b};
            if (cmd == 'm' || cmd == 'l') {
                next.x += current.x;
                next.y += current.y;
            }
            if (cmd == 'M' || cmd == 'm') {
                substart = next;
                current = next;
                cmd = (cmd == 'M') ? 'L' : 'l';
            } else {
                AddMotionLine(&segments,current,next);
                current = next;
            }
        } else if (cmd == 'C' || cmd == 'c') {
            double x1 = 0.0, y1 = 0.0, x2 = 0.0, y2 = 0.0, x3 = 0.0, y3 = 0.0;
            if (!ReadMotionNumber(path,&at,&x1) || !ReadMotionNumber(path,&at,&y1) ||
                !ReadMotionNumber(path,&at,&x2) || !ReadMotionNumber(path,&at,&y2) ||
                !ReadMotionNumber(path,&at,&x3) || !ReadMotionNumber(path,&at,&y3)) break;
            MotionPoint c1{x1,y1};
            MotionPoint c2{x2,y2};
            MotionPoint next{x3,y3};
            if (cmd == 'c') {
                c1.x += current.x; c1.y += current.y;
                c2.x += current.x; c2.y += current.y;
                next.x += current.x; next.y += current.y;
            }
            AddMotionCurve(&segments, current, c1, c2, next);
            current = next;
        } else if (cmd == 'H' || cmd == 'h') {
            if (!ReadMotionNumber(path,&at,&a)) break;
            MotionPoint next{cmd == 'h' ? current.x+a : a,current.y};
            AddMotionLine(&segments,current,next);
            current = next;
        } else if (cmd == 'V' || cmd == 'v') {
            if (!ReadMotionNumber(path,&at,&a)) break;
            MotionPoint next{current.x,cmd == 'v' ? current.y+a : a};
            AddMotionLine(&segments,current,next);
            current = next;
        } else if (cmd == 'Z' || cmd == 'z') {
            AddMotionLine(&segments,current,substart);
            current = substart;
        } else {
            ++at;
        }
    }
    return segments;
}

bool PointOnMotionPath(const std::string& path, double t,
                       double* x, double* y) {
    if (x == nullptr || y == nullptr) return false;
    std::vector<MotionSegment> segments = MotionSegments(path);
    if (segments.empty()) return false;
    if (t < 0.0) t = 0.0;
    if (t > 1.0) t = 1.0;
    std::vector<double> lengths;
    double total = 0.0;
    for (const MotionSegment& segment : segments) {
        double dx=segment.b.x-segment.a.x;
        double dy=segment.b.y-segment.a.y;
        double length=std::sqrt(dx*dx+dy*dy);
        lengths.push_back(length);
        total += length;
    }
    if (!(total > 0.0)) return false;
    double distance = t*total;
    for (size_t i=0;i<segments.size();++i) {
        if (distance > lengths[i] && i+1<segments.size()) {
            distance -= lengths[i];
            continue;
        }
        const MotionSegment& segment=segments[i];
        double length=lengths[i];
        double local=length>0.0 ? distance/length : 0.0;
        if (local<0.0) local=0.0;
        if (local>1.0) local=1.0;
        *x=segment.a.x+(segment.b.x-segment.a.x)*local;
        *y=segment.a.y+(segment.b.y-segment.a.y)*local;
        return true;
    }
    return false;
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
    motionRules_.clear();
    storyFilters_.clear();
    activeFilterIds_.clear();
    filterControlIds_.clear();
    if (xml.size() > 8u * 1024u * 1024u) return false;

    pugi::xml_document document;
    const pugi::xml_parse_result result = document.load_buffer(
        xml.data(), xml.size(), pugi::parse_default, pugi::encoding_utf8);
    if (!result) return false;

    std::size_t motionIndex = 0;
    std::function<void(pugi::xml_node)> walk;
    walk = [this, &walk, &motionIndex, &document](pugi::xml_node node) {
        if (node.type() == pugi::node_element) {
            const std::string name = node.name();
            if (name == "rect") {
                const pugi::xml_attribute idAttr = node.attribute("id");
                if (idAttr) {
                    const std::string id = idAttr.value();
                    if (id.rfind("filter-", 0) == 0) {
                        filterControlIds_.insert(id);
                    }
                    if (id.rfind("story-", 0) == 0 && node.attribute("data-state")) {
                        StoryFilter sf;
                        sf.state = node.attribute("data-state").value();
                        sf.pilot = std::string(node.attribute("data-pilot").value()) == "1";
                        std::string tags = node.attribute("data-tags").value();
                        std::string::size_type at = 0;
                        while (at < tags.size()) {
                            auto pos = tags.find(';', at);
                            std::string tag = tags.substr(at, pos == std::string::npos ? tags.size()-at : pos-at);
                            if (!tag.empty()) sf.tags.insert(tag);
                            if (pos == std::string::npos) break;
                            at = pos+1;
                        }
                        storyFilters_[id] = sf;
                    }
                }
            }
        }
        if (node.type() == pugi::node_element &&
            std::string(node.name()) == "set") {
            SvgSetRule rule;
            const std::string target = AnimationTargetId(node);
            if (!target.empty()) {
                rule.targetId = target;
                rule.attributeName = node.attribute("attributeName").value();
                rule.value = node.attribute("to").value();
                rule.beginSeconds = ParseClockSeconds(node.attribute("begin").value());
                rule.durationSeconds = ParseClockSeconds(node.attribute("dur").value());
                rule.endSeconds = ParseClockSeconds(node.attribute("end").value());
                rule.fill = node.attribute("fill").value();
                rule.beginButtons = ClickEvents(node.attribute("begin").value());
                rule.endButtons = ClickEvents(node.attribute("end").value());
                if (!rule.targetId.empty() && !rule.attributeName.empty()) {
                    rules_.push_back(rule);
                }
            }
        }
        if (node.type() == pugi::node_element &&
            (std::string(node.name()) == "animate" ||
             std::string(node.name()) == "animateColor")) {
            const std::string target = AnimationTargetId(node);
            if (!target.empty()) {
                SvgAnimateRule rule;
                rule.targetId = target;
                rule.attributeName = node.attribute("attributeName").value();
                pugi::xml_attribute from = node.attribute("from");
                pugi::xml_attribute to = node.attribute("to");
                pugi::xml_attribute by = node.attribute("by");
                rule.hasFrom = from != pugi::xml_attribute();
                rule.hasTo = to != pugi::xml_attribute();
                rule.hasBy = by != pugi::xml_attribute();
                rule.fromText = from.value();
                rule.toText = to.value();
                rule.keyValueTexts = ParseStringList(node.attribute("values").value());
                rule.from = std::strtod(from.value(), nullptr);
                rule.to = std::strtod(to.value(), nullptr);
                rule.by = std::strtod(by.value(), nullptr);
                rule.eventId = node.attribute("id").value();
                rule.beginSeconds = ParseClockSeconds(node.attribute("begin").value());
                rule.beginRefs = ParseSyncbaseRefs(node.attribute("begin").value());
                rule.fixedBegins = ParseFixedBegins(node.attribute("begin").value());
                rule.minSeconds = ParseClockSeconds(node.attribute("min").value());
                rule.maxSeconds = ParseClockSeconds(node.attribute("max").value());
                rule.restart = node.attribute("restart").value();
                rule.repeatCount = std::strtod(node.attribute("repeatCount").value(), nullptr);
                rule.repeatIndefinite = std::string(node.attribute("repeatCount").value()) == "indefinite";
                rule.repeatDur = ParseClockSeconds(node.attribute("repeatDur").value());
                rule.fill = node.attribute("fill").value();
                rule.calcMode = node.attribute("calcMode").value();
                rule.keyTimes = ParseDoubleList(node.attribute("keyTimes").value());
                rule.keyValues = ParseDoubleList(node.attribute("values").value());
                rule.keySplines = ParseSplineList(node.attribute("keySplines").value());
                rule.additiveSum = std::string(node.attribute("additive").value()) == "sum";
                rule.accumulateSum = std::string(node.attribute("accumulate").value()) == "sum";
                std::string dur = node.attribute("dur").value();
                rule.durationSeconds = ParseClockSeconds(dur);
                rule.endText = node.attribute("end").value();
                if (rule.durationSeconds < 0.0) rule.durationSeconds = 0.0;
                if (rule.durationSeconds == 0.0) rule.durationSeconds = 1.0;
                if (!rule.targetId.empty() && !rule.attributeName.empty()) {
                    animateRules_.push_back(rule);
                }
            }
        }
        if (node.type() == pugi::node_element &&
            std::string(node.name()) == "animateTransform") {
            const std::string target = AnimationTargetId(node);
            const std::string type = node.attribute("type").value();
            if (!target.empty() && !type.empty()) {
                SvgTranslateRule rule;
                rule.targetId = target;
                rule.type = type;
                rule.fromValues = ParseNumberTokens(node.attribute("from").value());
                rule.toValues = ParseNumberTokens(node.attribute("to").value());
                rule.byValues = ParseNumberTokens(node.attribute("by").value());
                rule.hasBy = node.attribute("by") != pugi::xml_attribute();
                if (rule.fromValues.empty()) rule.fromValues = DefaultTransformValues(type);
                if (rule.hasBy && rule.toValues.empty()) {
                    rule.toValues = rule.fromValues;
                    const std::size_t count = std::max(rule.toValues.size(), rule.byValues.size());
                    rule.toValues.resize(count, type == "scale" ? 1.0 : 0.0);
                    for (std::size_t i = 0; i < rule.byValues.size(); ++i) {
                        rule.toValues[i] += rule.byValues[i];
                    }
                }
                if (rule.toValues.empty()) rule.toValues = rule.fromValues;
                if (!rule.fromValues.empty()) {
                    rule.fromX = rule.fromValues[0];
                    if (rule.fromValues.size() > 1) rule.fromY = rule.fromValues[1];
                }
                if (!rule.toValues.empty()) {
                    rule.toX = rule.toValues[0];
                    if (rule.toValues.size() > 1) rule.toY = rule.toValues[1];
                }
                rule.beginSeconds = ParseClockSeconds(node.attribute("begin").value());
                rule.endSeconds = ParseClockSeconds(node.attribute("end").value());
                rule.durationSeconds = ParseClockSeconds(node.attribute("dur").value());
                if (rule.durationSeconds <= 0.0) rule.durationSeconds = 1.0;
                rule.repeatIndefinite = std::string(node.attribute("repeatCount").value()) == "indefinite";
                rule.repeatCount = std::strtod(node.attribute("repeatCount").value(), nullptr);
                rule.repeatDur = ParseClockSeconds(node.attribute("repeatDur").value());
                rule.fill = node.attribute("fill").value();
                rule.additiveSum = std::string(node.attribute("additive").value()) == "sum";
                translateRules_.push_back(rule);
            }
        }
        if (node.type() == pugi::node_element &&
            std::string(node.name()) == "animateMotion") {
            std::string targetId = AnimationTargetId(node);
            SvgMotionRule rule;
            rule.targetId = targetId;
            rule.eventId = node.attribute("id").value();
            rule.path = node.attribute("path").value();
            rule.keyTimes = ParseDoubleList(node.attribute("keyTimes").value());
            rule.keyPoints = ParseDoubleList(node.attribute("keyPoints").value());
            rule.rotate = node.attribute("rotate").value();
            rule.origin = node.attribute("origin").value();
            rule.fromValues = ParseNumberTokens(node.attribute("from").value());
            rule.toValues = ParseNumberTokens(node.attribute("to").value());
            rule.byValues = ParseNumberTokens(node.attribute("by").value());
            rule.hasBy = node.attribute("by") != pugi::xml_attribute();
            rule.valueLists = ParseMotionValues(node.attribute("values").value());
            if (rule.path.empty()) {
                const pugi::xml_node mpath = node.child("mpath");
                pugi::xml_attribute href = mpath.attribute("href");
                if (!href) href = mpath.attribute("xlink:href");
                if (href) {
                    std::string id = href.value();
                    if (!id.empty() && id.front() == '#') id.erase(id.begin());
                    FindPathData(document, id, &rule.path);
                }
            }
            rule.fill = node.attribute("fill").value();
            rule.endSeconds = ParseClockSeconds(node.attribute("end").value());
            rule.durationSeconds = ParseClockSeconds(node.attribute("dur").value());
            if (rule.durationSeconds <= 0.0) rule.durationSeconds = 1.0;
            rule.repeatIndefinite = std::string(node.attribute("repeatCount").value()) == "indefinite";
            rule.repeatCount = std::strtod(node.attribute("repeatCount").value(), nullptr);
            rule.repeatDur = ParseClockSeconds(node.attribute("repeatDur").value());

            const std::string begin = node.attribute("begin").value();
            size_t start = 0;
            while (start <= begin.size()) {
                size_t end = begin.find(';', start);
                if (end == std::string::npos) end = begin.size();
                std::string item = begin.substr(start, end-start);
                while (!item.empty() && std::isspace(static_cast<unsigned char>(item.front()))) item.erase(item.begin());
                while (!item.empty() && std::isspace(static_cast<unsigned char>(item.back()))) item.pop_back();
                if (!item.empty()) {
                    char* scan = nullptr;
                    double fixed = std::strtod(item.c_str(), &scan);
                    (void)fixed;
                    if (scan != item.c_str() &&
                        (*scan == '\0' || strcmp(scan,"s")==0 || strcmp(scan,"ms")==0 ||
                         strcmp(scan,"min")==0 || strcmp(scan,"h")==0 || strchr(item.c_str(), ':'))) {
                        rule.fixedBegins.push_back(ParseClockSeconds(item));
                    } else {
                        size_t dot = item.find(".end");
                        if (dot != std::string::npos) {
                            std::string ref = item.substr(0, dot);
                            std::string rest = item.substr(dot+4);
                            double offset = 0.0;
                            if (!rest.empty()) {
                                if (rest.front() == '+') rest.erase(rest.begin());
                                offset = ParseClockSeconds(rest);
                            }
                            rule.eventBegins.emplace_back(ref, offset);
                        }
                    }
                }
                if (end == begin.size()) break;
                start = end+1;
            }
            if (!rule.path.empty() || !rule.fromValues.empty() || !rule.toValues.empty() ||
                !rule.byValues.empty() || !rule.valueLists.empty()) {
                if (rule.targetId.empty()) {
                    rule.targetIndex = motionIndex;
                    ++motionIndex;
                } else {
                    rule.targetIndex = std::numeric_limits<std::size_t>::max();
                }
                motionRules_.push_back(rule);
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
                             SvgInteraction& interaction) {
    if (interaction.Mode() == SvgMode::Edit) return;
    if (buttonId.rfind("filter-", 0) != 0) {
        for (const SvgSetRule& rule : rules_) {
            if (ContainsClick(rule.beginButtons, buttonId)) {
                std::string lower = rule.value;
                for (char& c : lower) c = (char)std::tolower((unsigned char)c);
                if (lower == "none" || lower == "hidden") interaction.SetHidden(rule.targetId);
                else interaction.SetVisible(rule.targetId);
            }
            if (ContainsClick(rule.endButtons, buttonId)) {
                interaction.SetVisible(rule.targetId);
            }
        }
        return;
    }

    std::string controlId = buttonId;
    const std::string activeSuffix = "-active";
    if (controlId.size() >= activeSuffix.size() &&
        controlId.compare(controlId.size()-activeSuffix.size(), activeSuffix.size(), activeSuffix)==0) {
        controlId.erase(controlId.size()-activeSuffix.size());
    }

    if (controlId == "filter-all") {
        activeFilterIds_.erase("filter-pilot");
        activeFilterIds_.erase("filter-nonpilot");
        for (auto it=activeFilterIds_.begin(); it!=activeFilterIds_.end();) {
            if (it->rfind("filter-status-",0)==0 || it->rfind("filter-tag-",0)==0) it=activeFilterIds_.erase(it);
            else ++it;
        }
    } else if (activeFilterIds_.find(controlId)==activeFilterIds_.end()) {
        activeFilterIds_.insert(controlId);
    } else {
        activeFilterIds_.erase(controlId);
    }

    bool anyScope = false, anyStatus = false, anyTag = false;
    for (const std::string& id : activeFilterIds_) {
        if (id=="filter-pilot" || id=="filter-nonpilot") anyScope=true;
        if (id.rfind("filter-status-",0)==0) anyStatus=true;
        if (id.rfind("filter-tag-",0)==0) anyTag=true;
    }

    interaction.ResetVisibility();

    for (const std::string& control : filterControlIds_) {
        if (control.find("-active")!=std::string::npos || control.find("-text")!=std::string::npos) continue;
        const bool active = control=="filter-all"
            ? (!anyScope && !anyStatus && !anyTag)
            : activeFilterIds_.find(control)!=activeFilterIds_.end();
        if (active) {
            interaction.SetVisible(control+"-active");
            interaction.SetVisible(control+"-active-text");
            interaction.SetHidden(control+"-base-text");
        } else {
            interaction.SetHidden(control+"-active");
            interaction.SetHidden(control+"-active-text");
            interaction.SetVisible(control+"-base-text");
        }
    }

    for (const auto& entry : storyFilters_) {
        const std::string& storyId = entry.first;
        const StoryFilter& sf = entry.second;
        bool ok=true;
        if (anyScope) {
            ok=(activeFilterIds_.find("filter-pilot")!=activeFilterIds_.end() && sf.pilot) ||
               (activeFilterIds_.find("filter-nonpilot")!=activeFilterIds_.end() && !sf.pilot);
        }
        if (ok && anyStatus) {
            bool stateMatch=false;
            for (const std::string& id : activeFilterIds_) {
                if (id.rfind("filter-status-",0)==0) {
                    std::string state=id.substr(strlen("filter-status-"));
                    for (char& c:state) c=(char)std::tolower((unsigned char)c);
                    std::string storyState=sf.state;
                    for (char& c:storyState) c=(char)std::tolower((unsigned char)c);
                    if (state==storyState) stateMatch=true;
                }
            }
            ok=stateMatch;
        }
        if (ok && anyTag) {
            bool tagMatch=false;
            for (const std::string& id : activeFilterIds_) {
                if (id.rfind("filter-tag-",0)==0) {
                    std::string suffix=id.substr(strlen("filter-tag-"));
                    for (const std::string& tag:sf.tags) {
                        std::string normTag, normSuffix;
                        for (char c:tag) if (std::isalnum((unsigned char)c)) normTag+=(char)std::tolower((unsigned char)c);
                        for (char c:suffix) if (std::isalnum((unsigned char)c)) normSuffix+=(char)std::tolower((unsigned char)c);
                        if (normTag==normSuffix) tagMatch=true;
                    }
                }
            }
            ok=tagMatch;
        }
        if (ok) interaction.SetVisible(storyId);
        else interaction.SetHidden(storyId);
        if (ok) interaction.SetVisible(storyId+"-group");
        else interaction.SetHidden(storyId+"-group");
    }

    interaction.RecompactStoryCards(8.0f);
}

bool SvgSmilTimeline::EvaluateString(const std::string& targetId,
                                     const std::string& attributeName,
                                     double seconds,
                                     const std::string& baseValue,
                                     std::string* value) const {
    if (!value) return false;
    for (const SvgSetRule& rule : rules_) {
        if (rule.targetId != targetId || rule.attributeName != attributeName ||
            !rule.beginButtons.empty()) continue;
        if (seconds + 0.000001 < rule.beginSeconds) continue;
        const bool endedByDuration = rule.durationSeconds > 0.0 &&
            seconds >= rule.beginSeconds+rule.durationSeconds;
        const bool endedByEnd = rule.endSeconds > rule.beginSeconds &&
            seconds >= rule.endSeconds;
        if ((endedByDuration || endedByEnd) && rule.fill != "freeze") continue;
        *value = rule.value;
        return true;
    }
    for (const SvgAnimateRule& rule : animateRules_) {
        if (rule.targetId != targetId || rule.attributeName != attributeName ||
            (rule.keyValueTexts.empty() && !rule.hasFrom && !rule.hasTo)) continue;
        if (seconds + 0.000001 < rule.beginSeconds) continue;
        const double elapsed = seconds-rule.beginSeconds;
        const double end = AnimationEnd(rule);
        if (elapsed >= end && rule.fill != "freeze") continue;
        if (rule.keyValueTexts.empty()) {
            const double progress = AnimationProgress(rule, seconds, nullptr);
            if (rule.calcMode == "discrete") {
                *value = progress < 0.5 && rule.hasFrom ? rule.fromText :
                         (rule.hasTo ? rule.toText : baseValue);
                return true;
            }
            *value = rule.hasTo ? rule.toText : baseValue;
            return true;
        }
        if (rule.keyValueTexts.size() == 1 || rule.calcMode == "discrete") {
            const double progress = AnimationProgress(rule, seconds, nullptr);
            std::size_t index = rule.keyValueTexts.size()-1;
            if (rule.keyTimes.size() == rule.keyValueTexts.size() && rule.keyTimes.size() > 1) {
                index = 0;
                for (std::size_t i = 1; i < rule.keyTimes.size(); ++i) {
                    if (progress < rule.keyTimes[i]) break;
                    index = i;
                }
            } else if (rule.keyValueTexts.size() > 1) {
                index = static_cast<std::size_t>(progress*static_cast<double>(rule.keyValueTexts.size()));
                if (index >= rule.keyValueTexts.size()) index = rule.keyValueTexts.size()-1;
            }
            *value = rule.keyValueTexts[index];
            return true;
        }
        *value = rule.keyValueTexts.front();
        return true;
    }
    return false;
}

bool SvgSmilTimeline::EvaluateColor(const std::string& targetId,
                                    const std::string& attributeName,
                                    double seconds,
                                    const SvgAnimatedColor& baseValue,
                                    SvgAnimatedColor* value) const {
    if (!value) return false;
    for (const SvgSetRule& rule : rules_) {
        if (rule.targetId != targetId || rule.attributeName != attributeName ||
            !rule.beginButtons.empty()) continue;
        if (seconds + 0.000001 < rule.beginSeconds) continue;
        const bool endedByDuration = rule.durationSeconds > 0.0 &&
            seconds >= rule.beginSeconds+rule.durationSeconds;
        const bool endedByEnd = rule.endSeconds > rule.beginSeconds &&
            seconds >= rule.endSeconds;
        if ((endedByDuration || endedByEnd) && rule.fill != "freeze") continue;
        if (rule.value == "none") return false;
        *value = ParseColorValue(rule.value.c_str());
        return true;
    }
    for (const SvgAnimateRule& rule : animateRules_) {
        if (rule.targetId != targetId || rule.attributeName != attributeName) continue;
        if (seconds + 0.000001 < rule.beginSeconds) continue;
        const double elapsed = seconds-rule.beginSeconds;
        if (elapsed >= AnimationEnd(rule) && rule.fill != "freeze") continue;
        SvgAnimatedColor from = rule.hasFrom ? ParseColorValue(rule.fromText.c_str()) : baseValue;
        SvgAnimatedColor to = rule.hasTo ? ParseColorValue(rule.toText.c_str()) : from;
        const double animationEnd = AnimationEnd(rule);
        double progress = AnimationProgress(rule,
            elapsed >= animationEnd ? rule.beginSeconds+animationEnd : seconds,
            nullptr);
        if (rule.keyValueTexts.size() == 1) {
            from = to = ParseColorValue(rule.keyValueTexts.front().c_str());
            progress = 0.0;
        } else if (!rule.keyValueTexts.empty() && rule.keyValueTexts.size() >= 2) {
            std::vector<double> keyTimes = rule.keyTimes;
            if (keyTimes.empty()) {
                keyTimes.resize(rule.keyValueTexts.size());
                for (std::size_t i = 0; i < keyTimes.size(); ++i)
                    keyTimes[i] = static_cast<double>(i)/static_cast<double>(keyTimes.size()-1);
            }
            if (keyTimes.size() == rule.keyValueTexts.size()) {
                std::size_t segment = 0;
                while (segment+1 < keyTimes.size()-1 && progress >= keyTimes[segment+1]) ++segment;
                from = ParseColorValue(rule.keyValueTexts[segment].c_str());
                to = ParseColorValue(rule.keyValueTexts[std::min(segment+1, keyTimes.size()-1)].c_str());
                if (rule.calcMode == "discrete") {
                    to = from;
                } else {
                    const double span = keyTimes[segment+1]-keyTimes[segment];
                    progress = span > 0.0 ? (progress-keyTimes[segment])/span : 0.0;
                }
            }
        }
        value->r = from.r + (to.r-from.r)*progress;
        value->g = from.g + (to.g-from.g)*progress;
        value->b = from.b + (to.b-from.b)*progress;
        value->a = from.a + (to.a-from.a)*progress;
        return true;
    }
    return false;
}

bool SvgSmilTimeline::EvaluateLength(const std::string& targetId,
                                     const std::string& attributeName,
                                     double seconds,
                                     double baseValue,
                                     double* value) const {
    if (value == nullptr) return false;
    for (const SvgAnimateRule& rule : animateRules_) {
        if (rule.targetId != targetId || rule.attributeName != attributeName) continue;
        double startValue = rule.from;
        double endValue = rule.to;
        if (!rule.hasFrom) startValue = baseValue;
        if (rule.hasBy && !rule.hasTo) endValue = startValue + rule.by;
        if (!rule.hasTo && !rule.hasBy && !rule.keyValues.empty()) {
            startValue = rule.keyValues.front();
            endValue = rule.keyValues.back();
        }
        double beginSeconds = rule.beginSeconds;
        if (!rule.beginRefs.empty()) {
            beginSeconds = rule.beginSeconds;
            for (const auto& ref : rule.beginRefs) {
                for (const SvgAnimateRule& source : animateRules_) {
                    if (source.eventId == ref.first) {
                        const double sourceEnd = source.beginSeconds+AnimationEnd(source);
                        beginSeconds = ref.second > 0.5 ? sourceEnd : source.beginSeconds;
                    }
                }
            }
        }
        if (rule.restart == "never" && !rule.fixedBegins.empty()) {
            beginSeconds = rule.fixedBegins.front();
        }
        if (seconds + 0.000001 < beginSeconds) continue;
        double elapsed = seconds - beginSeconds;
        double activeEnd = rule.durationSeconds;
        if (rule.repeatIndefinite) activeEnd = std::numeric_limits<double>::infinity();
        else if (rule.repeatCount > 0.0) activeEnd = rule.durationSeconds * rule.repeatCount;
        if (rule.repeatDur > 0.0) {
            activeEnd = rule.repeatCount > 0.0
                ? std::min(activeEnd, rule.repeatDur)
                : rule.repeatDur;
        }
        if (rule.minSeconds > 0.0) activeEnd = std::max(activeEnd, rule.minSeconds);
        if (rule.maxSeconds > 0.0) activeEnd = std::min(activeEnd, rule.maxSeconds);
        if (elapsed >= activeEnd) {
            if (rule.fill != "freeze") return false;
            elapsed = activeEnd;
        }

        double iteration = std::floor(std::max(0.0, elapsed) / rule.durationSeconds);
        double cycle = elapsed;
        if ((rule.repeatCount > 0.0 || rule.repeatDur > 0.0 || rule.repeatIndefinite) && elapsed >= rule.durationSeconds) {
            cycle = elapsed - rule.durationSeconds * iteration;
            if (cycle <= 0.0000001 && !std::isinf(activeEnd) && elapsed >= activeEnd) {
                cycle = rule.durationSeconds;
                iteration = std::max(0.0, iteration-1.0);
            }
        }
        auto compose = [&](double rawValue) {
            if (rule.accumulateSum) rawValue += iteration * (endValue - startValue);
            return rule.additiveSum ? baseValue + rawValue : rawValue;
        };
        double t = cycle / rule.durationSeconds;
        if (t < 0.0) t = 0.0;
        if (t > 1.0) t = 1.0;

    std::vector<double> keyedValues = rule.keyValues.empty()
        ? std::vector<double>{startValue, endValue}
        : rule.keyValues;
    std::vector<double> keyedTimes = rule.keyTimes;
    if (keyedTimes.empty() && keyedValues.size() >= 2) {
        keyedTimes.resize(keyedValues.size());
        for (std::size_t i = 0; i < keyedTimes.size(); ++i) {
            keyedTimes[i] = static_cast<double>(i) /
                static_cast<double>(keyedTimes.size()-1);
        }
    }
        if (!keyedTimes.empty() && keyedTimes.size() >= 2) {
            if (keyedValues.size() == keyedTimes.size()) {
                for (std::size_t i = 0; i+1 < keyedTimes.size(); ++i) {
                    if (t < keyedTimes[i] ||
                        (i + 2 < keyedTimes.size() && t >= keyedTimes[i+1])) continue;
                    if (rule.calcMode == "discrete") {
                        *value = compose(keyedValues[i]);
                        return true;
                    }
                    double span = keyedTimes[i+1]-keyedTimes[i];
                    double local = span > 0.0 ? (t-keyedTimes[i])/span : 0.0;
                    if (rule.calcMode == "spline" && i < rule.keySplines.size()) {
                        local = SplineProgress(local, rule.keySplines[i]);
                    }
                    *value = compose(keyedValues[i]+(keyedValues[i+1]-keyedValues[i])*local);
                    return true;
                }
            }
        }
        *value = compose(startValue+(endValue-startValue)*t);
        return true;
    }
    return false;
}

double MotionKeyPointProgress(const SvgMotionRule& rule, double progress) {
    if (rule.keyPoints.empty()) return progress;
    std::vector<double> keyTimes = rule.keyTimes;
    if (keyTimes.empty() || keyTimes.size() != rule.keyPoints.size()) {
        keyTimes.resize(rule.keyPoints.size());
        for (std::size_t i = 0; i < keyTimes.size(); ++i) {
            keyTimes[i] = keyTimes.size() > 1
                ? static_cast<double>(i)/static_cast<double>(keyTimes.size()-1)
                : 0.0;
        }
    }
    if (keyTimes.size() != rule.keyPoints.size() || keyTimes.size() < 2) {
        return progress;
    }
    for (std::size_t i = 0; i+1 < keyTimes.size(); ++i) {
        if (progress <= keyTimes[i+1] || i+2 == keyTimes.size()) {
            const double span = keyTimes[i+1]-keyTimes[i];
            const double local = span > 0.0
                ? std::clamp((progress-keyTimes[i])/span, 0.0, 1.0)
                : 0.0;
            return rule.keyPoints[i] +
                (rule.keyPoints[i+1]-rule.keyPoints[i])*local;
        }
    }
    return rule.keyPoints.back();
}

bool EvaluateMotionRulePoint(const SvgMotionRule& rule, double begin,
                             double seconds, double* x, double* y) {
    const double elapsed = seconds-begin;
    double activeEnd = rule.durationSeconds;
    if (rule.repeatIndefinite) activeEnd = std::numeric_limits<double>::infinity();
    else if (rule.repeatCount > 0.0) activeEnd = rule.durationSeconds*rule.repeatCount;
    if (rule.repeatDur > 0.0) activeEnd = rule.repeatCount > 0.0
        ? std::min(activeEnd, rule.repeatDur) : rule.repeatDur;
    if (rule.endSeconds > begin) activeEnd = std::min(activeEnd, rule.endSeconds-begin);

    double progress = elapsed/rule.durationSeconds;
    if (elapsed >= activeEnd) {
        if (rule.fill != "freeze") return false;
        progress = std::fmod(activeEnd, rule.durationSeconds);
        progress = progress <= 0.0 ? 1.0 : progress/rule.durationSeconds;
    } else {
        const bool repeats = rule.repeatIndefinite || rule.repeatCount > 0.0 || rule.repeatDur > 0.0;
        progress = repeats && elapsed >= rule.durationSeconds
            ? std::fmod(elapsed, rule.durationSeconds)/rule.durationSeconds
            : std::clamp(progress, 0.0, 1.0);
    }

    progress = MotionKeyPointProgress(rule, progress);
    if (!rule.path.empty()) return PointOnMotionPath(rule.path, progress, x, y);

    if (!rule.valueLists.empty()) {
        if (rule.valueLists.size() == 1) {
            *x = rule.valueLists[0].empty() ? 0.0 : rule.valueLists[0][0];
            *y = rule.valueLists[0].size() < 2 ? 0.0 : rule.valueLists[0][1];
            return true;
        }
        std::vector<double> times = rule.keyTimes;
        if (times.empty()) {
            times.resize(rule.valueLists.size());
            for (std::size_t i = 0; i < times.size(); ++i)
                times[i] = static_cast<double>(i)/static_cast<double>(times.size()-1);
        }
        for (std::size_t i = 0; i+1 < times.size(); ++i) {
            if (progress <= times[i+1] || i+2 == times.size()) {
                const double span = times[i+1]-times[i];
                const double local = span > 0.0
                    ? std::clamp((progress-times[i])/span, 0.0, 1.0) : 0.0;
                const auto& a = rule.valueLists[i];
                const auto& b = rule.valueLists[i+1];
                const double ax = a.empty() ? 0.0 : a[0];
                const double bx = b.empty() ? 0.0 : b[0];
                const double ay = a.size() < 2 ? 0.0 : a[1];
                const double by = b.size() < 2 ? 0.0 : b[1];
                *x = ax+(bx-ax)*local;
                *y = ay+(by-ay)*local;
                return true;
            }
        }
        const auto& last = rule.valueLists.back();
        *x = last.empty() ? 0.0 : last[0];
        *y = last.size() < 2 ? 0.0 : last[1];
        return true;
    }

    std::vector<double> from = rule.fromValues;
    std::vector<double> to = rule.toValues;
    if (rule.hasBy && to.empty()) {
        to = from;
        to.resize(std::max(to.size(), rule.byValues.size()), 0.0);
        for (std::size_t i = 0; i < rule.byValues.size(); ++i)
            to[i] = (i < from.size() ? from[i] : 0.0)+rule.byValues[i];
    }
    if (from.empty()) from = {0.0, 0.0};
    if (to.empty()) to = from;
    *x = from[0]+(to[0]-from[0])*progress;
    *y = (from.size() > 1 ? from[1] : 0.0)+
         ((to.size() > 1 ? to[1] : 0.0)-(from.size() > 1 ? from[1] : 0.0))*progress;
    return true;
}

bool SvgSmilTimeline::EvaluateMotion(const std::string& targetId,
                                     double seconds,
                                     double* x,
                                     double* y) const {
    if (x == nullptr || y == nullptr) return false;
    for (const SvgMotionRule& rule : motionRules_) {
        if (!rule.targetId.empty() && rule.targetId == targetId) {
        std::vector<double> candidates;
        candidates.insert(candidates.end(), rule.fixedBegins.begin(), rule.fixedBegins.end());
        for (const auto& event : rule.eventBegins) {
            for (const SvgMotionRule& ref : motionRules_) {
                if (ref.eventId != event.first && ref.targetId != event.first) continue;
                std::vector<double> refCandidates;
                refCandidates.insert(refCandidates.end(), ref.fixedBegins.begin(), ref.fixedBegins.end());
                for (const auto& refEvent : ref.eventBegins) {
                    for (const SvgMotionRule& ref2 : motionRules_) {
                        if (ref2.eventId == refEvent.first || ref2.targetId == refEvent.first) {
                            refCandidates.insert(refCandidates.end(), ref2.fixedBegins.begin(), ref2.fixedBegins.end());
                        }
                    }
                }
                if (refCandidates.empty()) refCandidates.push_back(0.0);
                for (double refBegin : refCandidates) {
                    candidates.push_back(refBegin + ref.durationSeconds + event.second);
                }
            }
        }
        if (candidates.empty()) candidates.push_back(0.0);
        double begin = candidates[0];
        for (double candidate : candidates) {
            if (candidate <= seconds && candidate > begin) begin = candidate;
        }
        if (begin > seconds + 0.000001) return false;
            if (seconds + 0.000001 < begin) return false;
            return EvaluateMotionRulePoint(rule, begin, seconds, x, y);
        }
    }
    return false;
}

bool SvgSmilTimeline::EvaluateMotion(const std::string& targetId,
                                     double seconds,
                                     double* x,
                                     double* y,
                                     double* angle) const {
    if (!angle || !EvaluateMotion(targetId, seconds, x, y)) return false;
    for (const SvgMotionRule& rule : motionRules_) {
        if (!rule.targetId.empty() && rule.targetId == targetId) {
            if (rule.rotate.empty()) {
                *angle = 0.0;
                return true;
            }
            if (rule.rotate == "auto-reverse") {
                double beforeX = 0.0;
                double beforeY = 0.0;
                double afterX = 0.0;
                double afterY = 0.0;
                if (EvaluateMotion(targetId, std::max(0.0, seconds-0.001), &beforeX, &beforeY) &&
                    EvaluateMotion(targetId, seconds+0.001, &afterX, &afterY)) {
                    *angle = std::atan2(afterY-beforeY, afterX-beforeX)*180.0/3.14159265358979323846+180.0;
                } else {
                    *angle = 180.0;
                }
                return true;
            }
            if (rule.rotate == "auto") {
                double beforeX = 0.0;
                double beforeY = 0.0;
                double afterX = 0.0;
                double afterY = 0.0;
                if (EvaluateMotion(targetId, std::max(0.0, seconds-0.001), &beforeX, &beforeY) &&
                    EvaluateMotion(targetId, seconds+0.001, &afterX, &afterY)) {
                    *angle = std::atan2(afterY-beforeY, afterX-beforeX)*180.0/3.14159265358979323846;
                } else {
                    *angle = 0.0;
                }
                return true;
            }
            char* end = nullptr;
            const double fixed = std::strtod(rule.rotate.c_str(), &end);
            *angle = end == rule.rotate.c_str() ? 0.0 : fixed;
            return true;
        }
    }
    return false;
}

bool SvgSmilTimeline::EvaluateMotion(std::size_t targetIndex,
                                     double seconds,
                                     double* x,
                                     double* y) const {
    if (x == nullptr || y == nullptr) return false;
    for (const SvgMotionRule& rule : motionRules_) {
        if (rule.targetIndex != targetIndex) continue;

        std::vector<double> candidates;
        candidates.insert(candidates.end(), rule.fixedBegins.begin(), rule.fixedBegins.end());
        for (const auto& event : rule.eventBegins) {
            for (const SvgMotionRule& ref : motionRules_) {
                if (ref.eventId != event.first && ref.targetId != event.first) continue;
                std::vector<double> refCandidates;
                refCandidates.insert(refCandidates.end(), ref.fixedBegins.begin(), ref.fixedBegins.end());
                for (const auto& refEvent : ref.eventBegins) {
                    for (const SvgMotionRule& ref2 : motionRules_) {
                        if (ref2.eventId == refEvent.first || ref2.targetId == refEvent.first) {
                            refCandidates.insert(refCandidates.end(), ref2.fixedBegins.begin(), ref2.fixedBegins.end());
                        }
                    }
                }
                if (refCandidates.empty()) refCandidates.push_back(0.0);
                for (double refBegin : refCandidates) {
                    candidates.push_back(refBegin + ref.durationSeconds + event.second);
                }
            }
        }
        if (candidates.empty()) candidates.push_back(0.0);
        double begin = candidates[0];
        for (double candidate : candidates) {
            if (candidate <= seconds && candidate > begin) begin = candidate;
        }

        if (seconds + 0.000001 < begin) return false;
        return EvaluateMotionRulePoint(rule, begin, seconds, x, y);
    }
    return false;
}
bool SvgSmilTimeline::EvaluateMotion(std::size_t targetIndex,
                                     double seconds,
                                     double* x,
                                     double* y,
                                     double* angle) const {
    if (!angle || !EvaluateMotion(targetIndex, seconds, x, y)) return false;
    for (const SvgMotionRule& rule : motionRules_) {
        if (rule.targetIndex == targetIndex) {
            if (rule.rotate.empty()) *angle = 0.0;
            else {
                char* end = nullptr;
                const double fixed = std::strtod(rule.rotate.c_str(), &end);
                *angle = end == rule.rotate.c_str() ? 0.0 : fixed;
            }
            return true;
        }
    }
    return false;
}

bool SvgSmilTimeline::HasMotion(std::size_t targetIndex) const {
    for (const SvgMotionRule& rule : motionRules_) {
        if (rule.targetIndex == targetIndex) return true;
    }
    return false;
}

SvgTransform TransformFromValues(const std::string& type,
                                 const std::vector<double>& from,
                                 const std::vector<double>& to,
                                 double progress) {
    const double kPi = 3.14159265358979323846;
    std::vector<double> values;
    const std::size_t count = std::max(from.size(), to.size());
    values.resize(count, 0.0);
    for (std::size_t i = 0; i < count; ++i) {
        const double a = i < from.size() ? from[i] : 0.0;
        const double b = i < to.size() ? to[i] : a;
        values[i] = a + (b-a)*progress;
    }
    SvgTransform result;
    if (type == "translate") {
        result.e = values.empty() ? 0.0 : values[0];
        result.f = values.size() > 1 ? values[1] : 0.0;
    } else if (type == "scale") {
        result.a = values.empty() ? 1.0 : values[0];
        result.d = values.size() > 1 ? values[1] : result.a;
    } else if (type == "rotate") {
        const double angle = (values.empty() ? 0.0 : values[0]) * kPi / 180.0;
        const double cx = values.size() > 1 ? values[1] : 0.0;
        const double cy = values.size() > 2 ? values[2] : 0.0;
        const double cs = std::cos(angle);
        const double sn = std::sin(angle);
        result.a = result.d = cs;
        result.b = sn;
        result.c = -sn;
        result.e = cx - cs*cx + sn*cy;
        result.f = cy - sn*cx - cs*cy;
    } else if (type == "skewX") {
        result.c = std::tan((values.empty() ? 0.0 : values[0]) * kPi / 180.0);
    } else if (type == "skewY") {
        result.b = std::tan((values.empty() ? 0.0 : values[0]) * kPi / 180.0);
    } else if (type == "matrix" && values.size() >= 6) {
        result.a = values[0]; result.b = values[1]; result.c = values[2];
        result.d = values[3]; result.e = values[4]; result.f = values[5];
    }
    return result;
}

SvgTransform MultiplyTransform(const SvgTransform& left,
                               const SvgTransform& right) {
    return {
        left.a*right.a + left.c*right.b,
        left.b*right.a + left.d*right.b,
        left.a*right.c + left.c*right.d,
        left.b*right.c + left.d*right.d,
        left.a*right.e + left.c*right.f + left.e,
        left.b*right.e + left.d*right.f + left.f,
    };
}

bool SvgSmilTimeline::EvaluateTransform(const std::string& targetId,
                                        double seconds,
                                        SvgTransform* transform) const {
    if (!transform) return false;
    SvgTransform output;
    bool found = false;
    for (const SvgTranslateRule& rule : translateRules_) {
        if (rule.targetId != targetId || seconds < rule.beginSeconds) continue;
        const double elapsed = seconds - rule.beginSeconds;
        double activeEnd = rule.durationSeconds;
        if (rule.repeatIndefinite) activeEnd = std::numeric_limits<double>::infinity();
        else if (rule.repeatCount > 0.0) activeEnd = rule.durationSeconds*rule.repeatCount;
        if (rule.repeatDur > 0.0) activeEnd = rule.repeatCount > 0.0
            ? std::min(activeEnd, rule.repeatDur)
            : rule.repeatDur;
        if (rule.endSeconds > rule.beginSeconds)
            activeEnd = std::min(activeEnd, rule.endSeconds-rule.beginSeconds);
        if (elapsed >= activeEnd && rule.fill != "freeze") continue;
        const double boundedElapsed = std::min(elapsed, activeEnd);
        const double cycle = rule.repeatIndefinite || rule.repeatCount > 0.0 || rule.repeatDur > 0.0
            ? std::fmod(boundedElapsed, rule.durationSeconds)
            : boundedElapsed;
        const bool partialEnd = std::isfinite(activeEnd) && elapsed >= activeEnd && cycle <= 0.0;
        const double t = partialEnd ? 1.0
            : std::clamp(cycle/rule.durationSeconds, 0.0, 1.0);
        const SvgTransform current = TransformFromValues(
            rule.type, rule.fromValues, rule.toValues, t);
        output = rule.additiveSum ? MultiplyTransform(output, current) : current;
        output.additiveSum = rule.additiveSum;
        found = true;
    }
    if (found) *transform = output;
    return found;
}

bool SvgSmilTimeline::EvaluateTranslate(const std::string& targetId,
                                        double seconds,
                                        double* x,
                                        double* y) const {
    if (x == nullptr || y == nullptr) return false;
    SvgTransform transform;
    if (!EvaluateTransform(targetId, seconds, &transform)) return false;
    *x = transform.e;
    *y = transform.f;
    return true;
}

}  // namespace svg
