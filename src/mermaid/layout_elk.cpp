// ELK's layered ordering and node placement, for the ELK profile.
//
// The engine's dagre port keeps its own phases in layout_order.cpp and
// layout_position.cpp, because the dagre goldens are that port's reference.
// This file is the ELK path: ELK's crossing minimisation (barycenter sweeps
// over port ranks, best sweep kept, then the greedy switch) and ELK's
// Brandes-Koepf placement (four alignments, port aware inside-block shift,
// block compaction, and the smallest of the four chosen).
//
// Coordinates: the engine normalises every rank gap to two ranks, so real
// nodes sit on even ranks and the dummy of each edge segment on odd ones.
// That mid-rank row is where ELK's orthogonal router bends a long edge, so
// the placement below can align ports across it exactly as ELK does.
//
// Port model: ELK distributes the ports of one side evenly, with the side
// length divided by (count + 1). A node with two bottom ports therefore has
// them at -width/6 and +width/6 from its centre, and a node with three at
// -width/4, 0 and +width/4. The aligner shifts a block until the two ports
// of an edge share one coordinate, which is what makes ELK's drawing
// straight where a centre-to-centre alignment would not be.

#include "layout_internal.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <unordered_set>
#include <utility>
#include <vector>

namespace mermaid {

namespace {

using Layers = std::vector<std::vector<int>>;

int MaxRankOf(const LayoutGraph& g) {
    int r = -1;
    for (const auto& n : g.nodes) if (n.rank > r) r = n.rank;
    return r;
}

// One row per rank, each row in model order (node id order) or in the
// current `order` when asked for it.
Layers BuildLayers(const LayoutGraph& g, bool by_order) {
    const int rmax = MaxRankOf(g);
    Layers L(rmax < 0 ? 0 : static_cast<size_t>(rmax) + 1);
    for (const auto& n : g.nodes) {
        if (n.rank >= 0) L[static_cast<size_t>(n.rank)].push_back(n.id);
    }
    if (by_order) {
        for (auto& row : L) {
            std::stable_sort(row.begin(), row.end(), [&](int a, int b) {
                return g.nodes[static_cast<size_t>(a)].order <
                       g.nodes[static_cast<size_t>(b)].order;
            });
        }
    }
    return L;
}

void WriteOrders(LayoutGraph& g, const Layers& L) {
    for (const auto& row : L) {
        for (size_t i = 0; i < row.size(); ++i) {
            g.nodes[static_cast<size_t>(row[i])].order = static_cast<int>(i);
        }
    }
}


int CountCrossings(const LayoutGraph& g, const Layers& L) {
    std::vector<int> pos(g.nodes.size(), -1);
    for (size_t r = 0; r < L.size(); ++r) {
        for (size_t i = 0; i < L[r].size(); ++i) pos[static_cast<size_t>(L[r][i])] = static_cast<int>(i);
    }
    int total = 0;
    for (size_t r = 0; r + 1 < L.size(); ++r) {
        std::vector<std::pair<int,int>> pairs;
        for (const auto& e : g.edges) {
            if (e.from < 0 || e.to < 0) continue;
            const int ru = g.nodes[static_cast<size_t>(e.from)].rank;
            const int rv = g.nodes[static_cast<size_t>(e.to)].rank;
            if (ru == static_cast<int>(r) && rv == static_cast<int>(r) + 1) {
                pairs.emplace_back(pos[static_cast<size_t>(e.from)],
                                   pos[static_cast<size_t>(e.to)]);
            }
        }
        for (size_t i = 0; i < pairs.size(); ++i) {
            for (size_t j = i + 1; j < pairs.size(); ++j) {
                if ((pairs[i].first < pairs[j].first && pairs[i].second > pairs[j].second) ||
                    (pairs[i].first > pairs[j].first && pairs[i].second < pairs[j].second)) {
                    ++total;
                }
            }
        }
    }
    return total;
}

// ---------------------------------------------------------------------------
// Ports.

struct Ports {
    // Outgoing and incoming edge indices per node, in edge order.
    std::vector<std::vector<int>> out;
    std::vector<std::vector<int>> in;
    // Offset of each edge endpoint from its node's centre, along the
    // within-layer axis (x in this engine).
    std::vector<double> src_offset;
    std::vector<double> dst_offset;
};

// The port's anchor from the node's left edge. ELK places one port per side
// at the side's centre and spreads several evenly, so the anchor carries the
// node's width and a block of differently sized nodes aligns on the ports,
// not on the boxes.
double PortOffset(int index, int count, double side) {
    if (count <= 0) return side * 0.5;
    return side * (index + 1) / (count + 1);
}

Ports BuildPorts(const LayoutGraph& g) {
    Ports p;
    p.out.assign(g.nodes.size(), {});
    p.in.assign(g.nodes.size(), {});
    for (size_t i = 0; i < g.edges.size(); ++i) {
        const auto& e = g.edges[i];
        if (e.from < 0 || e.to < 0) continue;
        p.out[static_cast<size_t>(e.from)].push_back(static_cast<int>(i));
        p.in[static_cast<size_t>(e.to)].push_back(static_cast<int>(i));
    }
    p.src_offset.assign(g.edges.size(), 0.0);
    p.dst_offset.assign(g.edges.size(), 0.0);
    for (size_t v = 0; v < g.nodes.size(); ++v) {
        const double w = g.nodes[v].width;
        const int n_out = static_cast<int>(p.out[v].size());
        for (int i = 0; i < n_out; ++i) {
            p.src_offset[static_cast<size_t>(p.out[v][static_cast<size_t>(i)])] =
                PortOffset(i, n_out, w);
        }
        const int n_in = static_cast<int>(p.in[v].size());
        for (int i = 0; i < n_in; ++i) {
            p.dst_offset[static_cast<size_t>(p.in[v][static_cast<size_t>(i)])] =
                PortOffset(i, n_in, w);
        }
    }
    return p;
}

// ---------------------------------------------------------------------------
// Ordering: ELK's layer sweep over port ranks.

// Rank of a port in the fixed layer: the node's position plus the port's
// share of the node's side.
double PortRank(int position, int port_index, int port_count) {
    return static_cast<double>(position) +
           static_cast<double>(port_index + 1) /
               static_cast<double>(port_count + 1);
}

void SweepLayer(const LayoutGraph& g, const Ports& ports, Layers& L, int r,
                bool use_preds) {
    if (r < 0 || r >= static_cast<int>(L.size())) return;
    const int adj = use_preds ? r - 1 : r + 1;
    if (adj < 0 || adj >= static_cast<int>(L.size())) return;

    std::vector<int> pos(g.nodes.size(), -1);
    for (size_t i = 0; i < L[static_cast<size_t>(adj)].size(); ++i) {
        pos[static_cast<size_t>(L[static_cast<size_t>(adj)][i])] = static_cast<int>(i);
    }

    std::vector<int> row = L[static_cast<size_t>(r)];
    std::vector<double> bary(row.size(), 0.0);
    std::vector<char> known(row.size(), 0);
    for (size_t k = 0; k < row.size(); ++k) {
        const int v = row[k];
        const std::vector<int>& edges =
            use_preds ? ports.in[static_cast<size_t>(v)] : ports.out[static_cast<size_t>(v)];
        double sum = 0.0;
        int count = 0;
        for (int ei : edges) {
            const auto& e = g.edges[static_cast<size_t>(ei)];
            const int fixed = use_preds ? e.from : e.to;
            const int p = pos[static_cast<size_t>(fixed)];
            if (p < 0) continue;
            const std::vector<int>& fixed_side =
                use_preds ? ports.out[static_cast<size_t>(fixed)]
                          : ports.in[static_cast<size_t>(fixed)];
            int port_index = 0;
            for (size_t t = 0; t < fixed_side.size(); ++t) {
                if (fixed_side[t] == ei) { port_index = static_cast<int>(t); break; }
            }
            sum += PortRank(p, port_index, static_cast<int>(fixed_side.size()));
            ++count;
        }
        if (count > 0) {
            bary[k] = sum / static_cast<double>(count);
            known[k] = 1;
        } else {
            // ELK interpolates a node without neighbours between its
            // neighbours in the current order. Keeping its own slot does
            // the same for a node that has no neighbour at all.
            bary[k] = static_cast<double>(k);
            known[k] = 0;
        }
    }

    std::vector<size_t> idx(row.size());
    for (size_t i = 0; i < idx.size(); ++i) idx[i] = i;
    std::stable_sort(idx.begin(), idx.end(), [&](size_t a, size_t b) {
        if (known[a] != known[b]) return known[a] != 0;  // placed nodes first
        return bary[a] < bary[b];
    });
    std::vector<int> sorted;
    sorted.reserve(row.size());
    for (size_t i : idx) sorted.push_back(row[i]);
    L[static_cast<size_t>(r)] = std::move(sorted);
}

// ELK's greedy switch: swap two adjacent nodes when the swap removes
// crossings. It never swaps on a tie.
void GreedySwitch(const LayoutGraph& g, Layers& L) {
    int current = CountCrossings(g, L);
    bool improved = true;
    int guard = 0;
    while (improved && guard++ < 16) {
        improved = false;
        for (auto& row : L) {
            for (size_t i = 0; i + 1 < row.size(); ++i) {
                std::swap(row[i], row[i + 1]);
                const int next = CountCrossings(g, L);
                if (next < current) {
                    current = next;
                    improved = true;
                } else {
                    std::swap(row[i], row[i + 1]);
                }
            }
        }
    }
}

// ---------------------------------------------------------------------------
// Placement: ELK's Brandes-Koepf.

struct ConflictSet {
    std::unordered_set<long long> pairs;
    static long long Key(int a, int b) {
        if (a > b) std::swap(a, b);
        return (static_cast<long long>(a) << 32) ^ static_cast<unsigned int>(b);
    }
    void Add(int a, int b) { pairs.insert(Key(a, b)); }
    bool Has(int a, int b) const { return pairs.count(Key(a, b)) > 0; }
};

// Type 1 conflicts, the dagre rule: a dummy's inner segment may not be
// crossed by another segment. ELK marks the same pairs before aligning.
ConflictSet FindConflicts(const LayoutGraph& g, const Ports& ports,
                          const Layers& L) {
    ConflictSet conflicts;
    std::vector<int> pos(g.nodes.size(), -1);
    for (size_t r = 0; r < L.size(); ++r) {
        for (size_t i = 0; i < L[r].size(); ++i) pos[static_cast<size_t>(L[r][i])] = static_cast<int>(i);
    }
    for (size_t li = 1; li < L.size(); ++li) {
        const auto& prev = L[li - 1];
        const auto& layer = L[li];
        int k0 = 0;
        size_t scan = 0;
        for (size_t i = 0; i < layer.size(); ++i) {
            const int v = layer[i];
            int inner = -1;
            if (g.nodes[static_cast<size_t>(v)].is_dummy) {
                for (int ei : ports.in[static_cast<size_t>(v)]) {
                    const int u = g.edges[static_cast<size_t>(ei)].from;
                    if (g.nodes[static_cast<size_t>(u)].is_dummy) { inner = u; break; }
                }
            }
            const int k1 = inner >= 0 ? pos[static_cast<size_t>(inner)]
                                      : static_cast<int>(prev.size());
            if (inner >= 0 || i + 1 == layer.size()) {
                for (size_t j = scan; j <= i; ++j) {
                    const int scan_node = layer[j];
                    for (int ei : ports.in[static_cast<size_t>(scan_node)]) {
                        const int u = g.edges[static_cast<size_t>(ei)].from;
                        const int u_pos = pos[static_cast<size_t>(u)];
                        const bool both_dummy =
                            g.nodes[static_cast<size_t>(u)].is_dummy &&
                            g.nodes[static_cast<size_t>(scan_node)].is_dummy;
                        if ((u_pos < k0 || u_pos > k1) && !both_dummy) {
                            conflicts.Add(u, scan_node);
                        }
                    }
                }
                scan = i + 1;
                k0 = k1;
            }
        }
    }
    return conflicts;
}

struct Alignment {
    std::vector<int> root;
    std::vector<int> align;
    std::vector<double> inner_shift;
};

// hdir_right: layers top to bottom, aligning with predecessors.
// hdir_right false: layers bottom to top, aligning with successors.
// vdir_up: nodes right to left, median neighbours high to low.
Alignment AlignBlocks(const LayoutGraph& g, const Ports& ports,
                      const Layers& L, const ConflictSet& conflicts,
                      bool hdir_right, bool vdir_up) {
    Alignment a;
    const size_t n = g.nodes.size();
    a.root.resize(n);
    a.align.resize(n);
    a.inner_shift.assign(n, 0.0);
    for (size_t v = 0; v < n; ++v) { a.root[v] = static_cast<int>(v); a.align[v] = static_cast<int>(v); }

    std::vector<int> pos(n, -1);
    for (size_t r = 0; r < L.size(); ++r) {
        for (size_t i = 0; i < L[r].size(); ++i) pos[static_cast<size_t>(L[r][i])] = static_cast<int>(i);
    }

    const int layer_count = static_cast<int>(L.size());
    for (int step = 0; step < layer_count; ++step) {
        const int r = hdir_right ? step : layer_count - 1 - step;
        std::vector<int> row = L[static_cast<size_t>(r)];
        if (!hdir_right) std::reverse(row.begin(), row.end());
        if (vdir_up) std::reverse(row.begin(), row.end());

        int last = vdir_up ? std::numeric_limits<int>::max() : -1;
        for (int v : row) {
            std::vector<std::pair<int,int>> neighbours;  // (node, edge)
            const std::vector<int>& edges =
                hdir_right ? ports.in[static_cast<size_t>(v)]
                           : ports.out[static_cast<size_t>(v)];
            for (int ei : edges) {
                const auto& e = g.edges[static_cast<size_t>(ei)];
                const int u = hdir_right ? e.from : e.to;
                neighbours.emplace_back(u, ei);
            }
            if (neighbours.empty()) continue;
            std::stable_sort(neighbours.begin(), neighbours.end(),
                             [&](const std::pair<int,int>& x,
                                 const std::pair<int,int>& y) {
                                 return pos[static_cast<size_t>(x.first)] <
                                        pos[static_cast<size_t>(y.first)];
                             });
            const int d = static_cast<int>(neighbours.size());
            const int low = static_cast<int>(std::floor((d + 1.0) / 2.0)) - 1;
            const int high = static_cast<int>(std::ceil((d + 1.0) / 2.0)) - 1;
            if (vdir_up) {
                for (int m = high; m >= low; --m) {
                    if (a.align[static_cast<size_t>(v)] != v) break;
                    const int u = neighbours[static_cast<size_t>(m)].first;
                    const int ei = neighbours[static_cast<size_t>(m)].second;
                    if (conflicts.Has(u, v)) continue;
                    if (last > pos[static_cast<size_t>(u)]) {
                        a.align[static_cast<size_t>(u)] = v;
                        a.root[static_cast<size_t>(v)] = a.root[static_cast<size_t>(u)];
                        a.align[static_cast<size_t>(v)] = a.root[static_cast<size_t>(v)];
                        last = pos[static_cast<size_t>(u)];
                    }
                    (void)ei;
                }
            } else {
                for (int m = low; m <= high; ++m) {
                    if (a.align[static_cast<size_t>(v)] != v) break;
                    const int u = neighbours[static_cast<size_t>(m)].first;
                    const int ei = neighbours[static_cast<size_t>(m)].second;
                    if (conflicts.Has(u, v)) continue;
                    if (last < pos[static_cast<size_t>(u)]) {
                        a.align[static_cast<size_t>(u)] = v;
                        a.root[static_cast<size_t>(v)] = a.root[static_cast<size_t>(u)];
                        a.align[static_cast<size_t>(v)] = a.root[static_cast<size_t>(v)];
                        last = pos[static_cast<size_t>(u)];
                    }
                    (void)ei;
                }
            }
        }
    }

    // Inside-block shift: move each node until the ports of the edge to the
    // next node in its block share one coordinate.
    std::vector<char> seen(n, 0);
    for (size_t v = 0; v < n; ++v) {
        if (seen[v] || a.root[v] != static_cast<int>(v)) continue;
        double above = 0.0, below = g.nodes[v].width;
        int current = static_cast<int>(v);
        seen[v] = 1;
        while (a.align[static_cast<size_t>(current)] != static_cast<int>(v)) {
            const int next = a.align[static_cast<size_t>(current)];
            if (next < 0 || seen[static_cast<size_t>(next)]) break;
            double diff = 0.0;
            bool found = false;
            for (size_t ei = 0; ei < g.edges.size(); ++ei) {
                const auto& e = g.edges[ei];
                if (e.from == current && e.to == next) {
                    diff = ports.src_offset[ei] - ports.dst_offset[ei];
                    found = true;
                    break;
                }
                if (e.from == next && e.to == current) {
                    diff = ports.src_offset[ei] - ports.dst_offset[ei];
                    found = true;
                    break;
                }
            }
            if (!found) break;
            a.inner_shift[static_cast<size_t>(next)] =
                a.inner_shift[static_cast<size_t>(current)] + diff;
            seen[static_cast<size_t>(next)] = 1;
            above = std::max(above, -a.inner_shift[static_cast<size_t>(next)]);
            below = std::max(below, a.inner_shift[static_cast<size_t>(next)] +
                                        g.nodes[static_cast<size_t>(next)].width);
            current = next;
        }
        current = static_cast<int>(v);
        do {
            a.inner_shift[static_cast<size_t>(current)] += above;
            current = a.align[static_cast<size_t>(current)];
        } while (current != static_cast<int>(v) && current >= 0);
    }
    return a;
}

double Separation(const LayoutGraph& g, int u, int v, const LayoutParams& p) {
    const bool du = g.nodes[static_cast<size_t>(u)].is_dummy;
    const bool dv = g.nodes[static_cast<size_t>(v)].is_dummy;
    if (du && dv) return p.edge_sep;          // elk.spacing.edgeEdge
    if (du || dv) return p.edge_node_sep;     // elk.spacing.edgeNode
    return p.node_sep;                        // elk.spacing.nodeNode
}

struct Placed {
    std::vector<double> left;   // left edge per node
    double width = 0.0;
};

// Longest-path compaction over the block graph. Blocks are the alignment
// roots; every adjacent pair in a layer constrains the right block.
Placed Compact(const LayoutGraph& g, const Layers& L, const Alignment& a,
               const LayoutParams& p) {
    const size_t n = g.nodes.size();
    Placed out;
    out.left.assign(n, 0.0);

    std::vector<int> block_of(n, -1);
    std::vector<int> blocks;
    for (size_t v = 0; v < n; ++v) {
        const int root = a.root[v];
        if (block_of[static_cast<size_t>(root)] < 0) {
            block_of[static_cast<size_t>(root)] = static_cast<int>(blocks.size());
            blocks.push_back(root);
        }
        block_of[v] = block_of[static_cast<size_t>(root)];
    }

    struct Constraint { int from, to; double weight; };
    std::vector<Constraint> constraints;
    for (const auto& row : L) {
        for (size_t i = 0; i + 1 < row.size(); ++i) {
            const int u = row[i], v = row[i + 1];
            const int bu = block_of[static_cast<size_t>(u)];
            const int bv = block_of[static_cast<size_t>(v)];
            if (bu == bv) continue;
            const double weight = a.inner_shift[static_cast<size_t>(u)] +
                                  g.nodes[static_cast<size_t>(u)].width +
                                  Separation(g, u, v, p) -
                                  a.inner_shift[static_cast<size_t>(v)];
            constraints.push_back({bu, bv, weight});
        }
    }

    std::vector<double> y(blocks.size(), 0.0);
    // Relax until stable; the block graph is acyclic by construction, and a
    // small graph settles in a few passes.
    for (int pass = 0; pass < static_cast<int>(blocks.size()) + 1; ++pass) {
        bool changed = false;
        for (const auto& c : constraints) {
            const double want = y[static_cast<size_t>(c.from)] + c.weight;
            if (want > y[static_cast<size_t>(c.to)] + 1e-9) {
                y[static_cast<size_t>(c.to)] = want;
                changed = true;
            }
        }
        if (!changed) break;
    }

    double min_left = std::numeric_limits<double>::infinity();
    double max_right = -std::numeric_limits<double>::infinity();
    for (size_t v = 0; v < n; ++v) {
        const int b = block_of[v];
        const double left = y[static_cast<size_t>(b)] + a.inner_shift[v];
        out.left[v] = left;
        min_left = std::min(min_left, left);
        max_right = std::max(max_right, left + g.nodes[v].width);
    }
    if (min_left != std::numeric_limits<double>::infinity()) {
        for (size_t v = 0; v < n; ++v) out.left[v] -= min_left;
        out.width = max_right - min_left;
    }
    return out;
}

}  // namespace

void OrderElk(LayoutGraph& g) {
    Layers L = BuildLayers(g, false);
    if (L.empty()) return;
    const Ports ports = BuildPorts(g);
    WriteOrders(g, L);

    int best_crossings = CountCrossings(g, L);
    Layers best = L;
    // ELK's default thoroughness is 7 sweeps, alternating direction.
    for (int iter = 0; iter < 7; ++iter) {
        const bool forward = (iter % 2 == 0);
        if (forward) {
            for (int r = 1; r < static_cast<int>(L.size()); ++r) {
                SweepLayer(g, ports, L, r, true);
                WriteOrders(g, L);
            }
        } else {
            for (int r = static_cast<int>(L.size()) - 2; r >= 0; --r) {
                SweepLayer(g, ports, L, r, false);
                WriteOrders(g, L);
            }
        }
        GreedySwitch(g, L);
        WriteOrders(g, L);
        const int crossings = CountCrossings(g, L);
        if (crossings < best_crossings) {
            best_crossings = crossings;
            best = L;
        }
    }
    WriteOrders(g, best);
}

// The row gap ELK opens between two real layers. Every edge that bends in
// the gap needs a routing slot, the slots are edgeEdge apart, and the gap
// keeps edgeNode from each side; a crossing between two bending edges makes
// the router split one of them, which costs another slot. A gap that carries
// an edge label also has to fit the label.
double GapBetweenLayers(const LayoutGraph& g, const Ports& ports,
                        const LayoutParams& p, int upper_row) {
    struct Bend { int edge_index; double from_x, to_x; };
    std::vector<Bend> bends;
    std::vector<char> seen(g.original_edges.size(), 0);
    for (size_t i = 0; i < g.edges.size(); ++i) {
        const auto& e = g.edges[i];
        if (e.from < 0 || e.to < 0 || e.original_edge_index < 0) continue;
        const int ru = g.nodes[static_cast<size_t>(e.from)].rank;
        const int rv = g.nodes[static_cast<size_t>(e.to)].rank;
        if (ru < upper_row || rv > upper_row + 2) continue;
        const double from_x = static_cast<double>(g.nodes[static_cast<size_t>(e.from)].x) -
                              g.nodes[static_cast<size_t>(e.from)].width * 0.5 +
                              ports.src_offset[i];
        const double to_x = static_cast<double>(g.nodes[static_cast<size_t>(e.to)].x) -
                            g.nodes[static_cast<size_t>(e.to)].width * 0.5 +
                            ports.dst_offset[i];
        if (std::fabs(from_x - to_x) < 1e-3) continue;  // float node coordinates
        const size_t oi = static_cast<size_t>(e.original_edge_index);
        if (seen[oi]) continue;
        seen[oi] = 1;
        bends.push_back({e.original_edge_index, from_x, to_x});
    }
    int slots = static_cast<int>(bends.size());
    for (size_t i = 0; i < bends.size(); ++i) {
        for (size_t j = i + 1; j < bends.size(); ++j) {
            if ((bends[i].from_x < bends[j].from_x && bends[i].to_x > bends[j].to_x) ||
                (bends[i].from_x > bends[j].from_x && bends[i].to_x < bends[j].to_x)) {
                ++slots;
                break;
            }
        }
    }
    double gap = p.rank_sep;
    if (slots > 0) {
        gap = std::max(gap, (slots - 1) * p.edge_sep + 2.0 * p.edge_node_sep);
    }
    for (const auto& e : g.original_edges) {
        if (e.label.empty()) continue;
        const int ru = g.nodes[static_cast<size_t>(e.from)].rank;
        const int rv = g.nodes[static_cast<size_t>(e.to)].rank;
        const int lo = std::min(ru, rv);
        const int hi = std::max(ru, rv);
        if (lo <= upper_row + 1 && hi >= upper_row + 1) {
            gap += 10.0 + 2.0 * p.edge_node_sep;
            break;
        }
    }
    return gap;
}

// Rows after the x placement: a real layer sits on an even row, the dummy of
// each edge segment on the odd row between, at the middle of the gap.
void AssignRowsElk(LayoutGraph& g, const Ports& ports, const LayoutParams& p) {
    const int rmax = MaxRankOf(g);
    if (rmax < 0) return;
    std::vector<double> row_h(static_cast<size_t>(rmax) + 1, 0.0);
    for (const auto& n : g.nodes) {
        if (n.rank >= 0) {
            row_h[static_cast<size_t>(n.rank)] =
                std::max(row_h[static_cast<size_t>(n.rank)], static_cast<double>(n.height));
        }
    }
    std::vector<double> center(static_cast<size_t>(rmax) + 1, 0.0);
    center[0] = row_h[0] * 0.5;
    for (int r = 1; r <= rmax; ++r) {
        // The gap of the real layer boundary that this step is part of.
        const int upper_real = (r - 1) / 2 * 2;
        const double gap = GapBetweenLayers(g, ports, p, upper_real);
        const double half = gap * 0.5;
        center[static_cast<size_t>(r)] = center[static_cast<size_t>(r - 1)] +
                                         row_h[static_cast<size_t>(r - 1)] * 0.5 + half +
                                         row_h[static_cast<size_t>(r)] * 0.5;
    }
    for (const auto& n : g.nodes) {
        if (n.rank >= 0) {
            g.nodes[static_cast<size_t>(n.id)].y =
                static_cast<float>(center[static_cast<size_t>(n.rank)]);
        }
    }
}


void AssignCoordinatesElk(LayoutGraph& g, const LayoutParams& p) {
    if (g.nodes.empty()) return;
    Layers L = BuildLayers(g, true);
    if (L.empty()) return;

    const Ports ports = BuildPorts(g);
    const ConflictSet conflicts = FindConflicts(g, ports, L);

    // ELK tries rightdown, rightup, leftdown and leftup in that order and
    // keeps the smallest drawing, the first one on a tie.
    const bool dirs[4][2] = {{true, false}, {true, true}, {false, false}, {false, true}};
    Placed chosen;
    bool have_chosen = false;
    for (const auto& d : dirs) {
        const Alignment a = AlignBlocks(g, ports, L, conflicts, d[0], d[1]);
        Placed placed = Compact(g, L, a, p);
        if (!have_chosen || placed.width < chosen.width) {
            chosen = std::move(placed);
            have_chosen = true;
        }
    }
    for (size_t v = 0; v < g.nodes.size(); ++v) {
        g.nodes[v].x = static_cast<float>(chosen.left[v] +
                                          g.nodes[v].width * 0.5);
    }

    AssignRowsElk(g, ports, p);
}

namespace {

void AppendPoint(std::vector<Point>& route, double x, double y) {
    if (!route.empty()) {
        const Point& last = route.back();
        if (std::fabs(last.x - x) < 1e-3 && std::fabs(last.y - y) < 1e-3) return;
    }
    route.push_back(Point{x, y});
}

// Drop a point that sits on the straight line between its neighbours.
void Simplify(std::vector<Point>& route) {
    if (route.size() < 3) return;
    std::vector<Point> out;
    out.push_back(route.front());
    for (size_t i = 1; i + 1 < route.size(); ++i) {
        const Point& a = out.back();
        const Point& b = route[i];
        const Point& c = route[i + 1];
        const bool vertical = std::fabs(a.x - b.x) < 1e-3 && std::fabs(b.x - c.x) < 1e-3;
        const bool horizontal = std::fabs(a.y - b.y) < 1e-3 && std::fabs(b.y - c.y) < 1e-3;
        if (!vertical && !horizontal) out.push_back(b);
    }
    out.push_back(route.back());
    route.swap(out);
}

}  // namespace

// The y of the horizontal run of each bending edge in each gap. ELK keeps
// edgeNode between the upper layer and the first run and edgeEdge between
// two runs, so the runs sit near the source layer rather than mid-gap.
struct SlotTable {
    std::vector<std::vector<double>> by_gap;  // [gap][original edge] or -1
};

SlotTable BuildSlots(const LayoutGraph& g, const Ports& ports,
                     const LayoutParams& p) {
    SlotTable table;
    const int rmax = MaxRankOf(g);
    if (rmax < 0) return table;
    const int gaps = (rmax + 1) / 2;
    table.by_gap.assign(static_cast<size_t>(gaps),
                        std::vector<double>(g.original_edges.size(), -1.0));
    for (int k = 0; k < gaps; ++k) {
        const int upper = 2 * k;
        double bottom = -std::numeric_limits<double>::infinity();
        for (const auto& n : g.nodes) {
            if (n.rank == upper) bottom = std::max(bottom, static_cast<double>(n.y) + n.height * 0.5);
        }
        struct Span { int edge; double span; };
        std::vector<Span> spans;
        std::vector<char> seen(g.original_edges.size(), 0);
        for (size_t i = 0; i < g.edges.size(); ++i) {
            const auto& e = g.edges[i];
            if (e.from < 0 || e.to < 0 || e.original_edge_index < 0) continue;
            const int ru = g.nodes[static_cast<size_t>(e.from)].rank;
            const int rv = g.nodes[static_cast<size_t>(e.to)].rank;
            if (ru < upper || rv > upper + 2) continue;
            const double from_x = static_cast<double>(g.nodes[static_cast<size_t>(e.from)].x) -
                                  g.nodes[static_cast<size_t>(e.from)].width * 0.5 +
                                  ports.src_offset[i];
            const double to_x = static_cast<double>(g.nodes[static_cast<size_t>(e.to)].x) -
                                g.nodes[static_cast<size_t>(e.to)].width * 0.5 +
                                ports.dst_offset[i];
            const double span = std::fabs(from_x - to_x);
            if (span < 1e-3) continue;
            const size_t oi = static_cast<size_t>(e.original_edge_index);
            if (seen[oi]) continue;
            seen[oi] = 1;
            spans.push_back({e.original_edge_index, span});
        }
        std::stable_sort(spans.begin(), spans.end(),
                         [](const Span& a, const Span& b) { return a.span > b.span; });
        for (size_t s = 0; s < spans.size(); ++s) {
            table.by_gap[static_cast<size_t>(k)][static_cast<size_t>(spans[s].edge)] =
                bottom + p.edge_node_sep + static_cast<double>(s) * p.edge_sep;
        }
    }
    return table;
}

// ELK's orthogonal route: leave the source port downwards, bend on the dummy
// row of each gap, and arrive on the target port from above.
void RouteEdgesElk(LayoutGraph& g, const LayoutParams& p) {
    if (g.original_edges.empty()) return;
    const Ports ports = BuildPorts(g);
    const SlotTable slots = BuildSlots(g, ports, p);

    std::vector<const DummyChain*> chain_by_edge(g.original_edges.size(), nullptr);
    for (const auto& c : g.dummy_chains) {
        if (c.original_edge_index >= 0 &&
            static_cast<size_t>(c.original_edge_index) < chain_by_edge.size()) {
            chain_by_edge[static_cast<size_t>(c.original_edge_index)] = &c;
        }
    }

    for (size_t i = 0; i < g.original_edges.size(); ++i) {
        LayoutEdge& oe = g.original_edges[i];
        const LayoutNode& u = g.nodes[static_cast<size_t>(oe.from)];
        const LayoutNode& v = g.nodes[static_cast<size_t>(oe.to)];
        oe.route.clear();
        // The port of the original edge at each end is the port of its first
        // and last segment; the offsets are indexed by segment, not by edge.
        int first_seg = -1, last_seg = -1;
        for (size_t k = 0; k < g.edges.size(); ++k) {
            if (g.edges[k].original_edge_index != static_cast<int>(i)) continue;
            if (g.edges[k].from == oe.from && first_seg < 0) first_seg = static_cast<int>(k);
            if (g.edges[k].to == oe.to) last_seg = static_cast<int>(k);
        }
        const double src_off = first_seg >= 0 ? ports.src_offset[static_cast<size_t>(first_seg)] : 0.0;
        const double dst_off = last_seg >= 0 ? ports.dst_offset[static_cast<size_t>(last_seg)] : 0.0;
        const double sx = static_cast<double>(u.x) - u.width * 0.5 + src_off;
        const double tx = static_cast<double>(v.x) - v.width * 0.5 + dst_off;
        const double sy = static_cast<double>(u.y) + u.height * 0.5;
        const double ty = static_cast<double>(v.y) - v.height * 0.5;

        AppendPoint(oe.route, sx, sy);
        const DummyChain* chain = chain_by_edge[i];
        double current_x = sx;
        double last_row = sy;
        if (chain != nullptr) {
            for (int did : chain->dummy_nodes) {
                const LayoutNode& d = g.nodes[static_cast<size_t>(did)];
                const int gap = (d.rank - 1) / 2;
                double row = d.y;
                if (gap >= 0 && static_cast<size_t>(gap) < slots.by_gap.size()) {
                    const double slot = slots.by_gap[static_cast<size_t>(gap)][i];
                    if (slot >= 0.0) row = slot;
                }
                AppendPoint(oe.route, current_x, row);
                AppendPoint(oe.route, d.x, row);
                current_x = d.x;
                last_row = row;
            }
        }
        if (std::fabs(current_x - tx) > 1e-9) {
            AppendPoint(oe.route, current_x, last_row);
            AppendPoint(oe.route, tx, last_row);
        }
        AppendPoint(oe.route, tx, ty);
        Simplify(oe.route);
    }
}

}  // namespace mermaid
