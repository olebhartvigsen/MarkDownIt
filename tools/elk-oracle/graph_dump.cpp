// Dump a Mermaid fixture as the graph JSON tools/elk-oracle/elk_oracle.mjs
// takes: the nodes with the app's own measured size and the edges in order.
//
// This is the bridge the golden gate needs. The oracle must see the graph the
// app builds, or a difference in the goldens could be a difference in the
// measurement rather than in the layout. It is a CI tool and is compiled with
// the host compiler by tools/elk-oracle/check_goldens.sh; nothing in the app
// links it.

#include "mermaid/layout.h"
#include "mermaid/layout_internal.h"
#include "mermaid/parse.h"

#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>

namespace {

std::string Escape(const std::string& text) {
    std::string out;
    out.reserve(text.size() + 8);
    for (char c : text) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default: out.push_back(c);
        }
    }
    return out;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: graph_dump <fixture.mmd>\n");
        return 2;
    }
    std::ifstream f(argv[1]);
    if (!f) {
        std::fprintf(stderr, "graph_dump: cannot open %s\n", argv[1]);
        return 1;
    }
    std::stringstream ss;
    ss << f.rdbuf();
    const std::string source = ss.str();

    const mermaid::Flowchart flow = mermaid::ParseFlowchart(source);
    const mermaid::LayoutGraph g = mermaid::FlowchartToLayoutGraph(flow);

    std::printf("{\n  \"source\": \"%s\",\n  \"nodes\": [", Escape(source).c_str());
    for (size_t i = 0; i < g.nodes.size(); ++i) {
        std::printf("%s\n    {\"id\": \"%d\", \"width\": %g, \"height\": %g}",
                    i ? "," : "", g.nodes[i].id,
                    static_cast<double>(g.nodes[i].width),
                    static_cast<double>(g.nodes[i].height));
    }
    std::printf("\n  ],\n  \"edges\": [");
    for (size_t i = 0; i < g.edges.size(); ++i) {
        std::printf("%s\n    {\"from\": \"%d\", \"to\": \"%d\", \"label\": \"%s\"}",
                    i ? "," : "", g.edges[i].from, g.edges[i].to,
                    Escape(g.edges[i].label).c_str());
    }
    std::printf("\n  ]\n}\n");
    return 0;
}
