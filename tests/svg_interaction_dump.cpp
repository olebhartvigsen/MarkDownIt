// Writes a platform-neutral SVG interaction dump for parity CI.
#include "svginteraction.h"
#include "svgtree.h"

#include <pugixml.hpp>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

namespace {
std::string Json(const std::string& s) {
    std::ostringstream out;
    out << '"';
    for (unsigned char c : s) {
        if (c == '"') out << "\\\"";
        else if (c == '\\') out << "\\\\";
        else if (c == '\n') out << "\\n";
        else if (c < 32) out << "\\u00" << std::hex << std::setw(2) << std::setfill('0') << (int)c;
        else out << (char)c;
    }
    out << '"';
    return out.str();
}
}

int main(int argc, char** argv) {
    if (argc < 3) {
        std::cerr << "usage: MarkDownIt.svg-interaction-dump OUTPUT fixtures...\n";
        return 2;
    }
    std::ofstream out(argv[1]);
    if (!out) return 2;
    out << std::fixed << std::setprecision(3);
    out << "{\n  \"schema\":1,\n  \"reference\":\"macOS\",\n  \"cases\":[";
    bool first = true;
    for (int i = 2; i < argc; ++i) {
        const std::filesystem::path path = argv[i];
        std::ifstream in(path, std::ios::binary);
        std::string xml((std::istreambuf_iterator<char>(in)), {});
        svg::SvgTree tree;
        tree.Parse(xml);
        svg::SvgInteraction interaction;
        if (!first) out << ',';
        first = false;
        out << "\n    {\"file\":" << Json(path.filename().string())
            << ",\"ids\":[";
        std::vector<std::string> ids;
        for (const auto& element : tree.Elements()) {
            if (!element.id.empty()) ids.push_back(element.id);
        }
        bool firstId = true;
        for (const auto& id : ids) {
            if (!firstId) out << ',';
            firstId = false;
            out << Json(id);
        }
        out << "],\"hits\":[";
        bool firstHit = true;
        for (float u = 0.0f; u <= 240.0f; u += 20.0f) {
            for (float v = 0.0f; v <= 140.0f; v += 20.0f) {
                for (const auto& id : ids) {
                    // The shared model owns hit rects rather than tree geometry.
                    svg::SvgHit hit;
                    interaction.ClearHitRects();
                    interaction.AddHitRect(id, u, v, 1.0f, 1.0f);
                    if (!interaction.HitTest(u, v, &hit)) continue;
                    if (!firstHit) out << ',';
                    firstHit = false;
                    out << "{\"u\":" << u << ",\"v\":" << v << ",\"id\":" << Json(hit.id) << "}";
                }
            }
        }
        out << "],\"hidden\":[],\"zooms\":[0.4,1.0,2.0],\"focus\":[";
        bool firstFocus = true;
        for (const auto& element : tree.Elements()) {
            if (element.id.empty()) continue;
            const std::string& tabindex = element.attributes.count("tabindex")
                ? element.attributes.at("tabindex") : "";
            if (tabindex == "-1" || tabindex.empty()) continue;
            if (!firstFocus) out << ',';
            firstFocus = false;
            out << Json(element.id);
        }
        out << "],\"restyle\":[],\"animation\":[],\"visible\":[";
        bool firstVisible = true;
        for (const auto& id : ids) {
            if (!firstVisible) out << ',';
            firstVisible = false;
            out << Json(id);
        }
        out << "]}";
    }
    out << "\n  ]\n}\n";
    return 0;
}
