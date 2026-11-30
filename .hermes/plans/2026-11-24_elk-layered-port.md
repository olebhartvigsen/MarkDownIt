# ELK layered port: an oracle first

**Status (2026-11-30): landed, with two recorded gaps.**
All six phases are in. The ELK profile matches ELK's own goldens exactly on
seven of the nine fixtures; 02-shapes-edges and 04-crossing carry a recorded
allowance and its reason in the suite.

- Landed, phase 1: `tools/elk-oracle/elk_oracle.mjs` with its pinned settings
  and the nine generated goldens in `tests/mermaid/golden-elk/` (`1fc3425`).
- Landed, phase 2: the 267 point difference is explained below as the cycle
  break, and recorded in `1fc3425`. No code change was made from it.
- Landed, phase 3: `src/mermaid/layout_elk.cpp` carries ELK's crossing
  minimisation (barycenter sweeps over port ranks, best sweep kept, greedy
  switch) and ELK's Brandes-Koepf placement (four alignments, port aware
  inside-block shift, block compaction, smallest of the four). The ELK profile
  runs it; the dagre port is untouched and its goldens still pass. Node centres
  now match the ELK goldens exactly on 01, 03, 05, 07, 08 and 09, and on 06 in
  x. See "Phase 3 result" below for the remaining three fixtures.
- Landed, phase 4: `RouteEdgesElk` in `src/mermaid/layout_elk.cpp` routes
  from port to port orthogonally, bends on the routing slot of each gap
  (edgeNode from the source layer, edgeEdge between slots), and the layer gap
  itself follows ELK's slot count, with label space added where an edge label
  crosses. Seven of the nine fixtures now match the goldens exactly in node
  centres and edge routes. See "Phase 4 result" below.
- Landed, phase 5: `tests/mermaid_elk_golden_test.cpp` holds the ELK profile
  to `tests/mermaid/golden-elk/` node by node and point by point, and runs in
  the existing test jobs on both platforms. The `elk-goldens` job reruns
  elkjs with the pinned lock file and diffs the regenerated goldens byte for
  byte, so the reference is still ELK's output and not a frozen copy of it.
  The two fixtures that do not match carry their allowance and its reason in
  the suite, tied to the findings above.
- Landed, phase 6: the nine dagre flowchart goldens (01 to 09) are retired.
  Their ground is the ELK goldens now. The dagre gate keeps 12-flowchart, the
  two swimlane fixtures and the class, state, sequence and pie references,
  which have no ELK golden and are still the fallback profile's reference.
  `MermaidGolden.RanksMatchDagre_01Linear` became a rank property and
  `MermaidPosition.GoldenAgreesWith_01Linear` went away, its ground taken by
  `tests/mermaid_elk_golden_test.cpp`.
- Nothing was dropped. The two gaps are findings, not skipped phases.

## Why

The app lays Mermaid flowcharts out with an ELK-shaped profile over the
engine in `src/mermaid/`. That engine is a dagre port whose golden gate
holds it to dagre-d3-es geometry, and since the default moved to ELK the
goldens no longer describe what ships. A property suite
(`tests/mermaid_elk_fixtures_test.cpp`) covers the shipped profile, but a
property is not a reference: it cannot tell a slightly wrong placement
from a right one.

The only honest reference for an ELK layout is ELK. That means porting
ELK's layered algorithm well enough that its own numbers can be recorded
once and compared for years.

## Hard constraint

ELK is Java (elkjs is JavaScript). The app ships neither runtime, and it
never will: the Mermaid renderer is native and offline by design. elkjs
is therefore a **development and CI tool only**, living in
`tools/elk-oracle/`, exactly like `tools/mermaid-oracle/` is today.

## Method

1. `FlowchartToLayoutGraph` builds the graph with the app's own node
   sizes, so a difference in the output is a difference in layout and
   never in measurement.
2. `tools/elk-oracle/elk_oracle.mjs` lays that graph out with elkjs using
   the settings the app uses (`spacing.nodeNode` 20,
   `nodeNodeBetweenLayers` 20, `edgeNode` 10, `edgeEdge` 10, padding 12,
   `NETWORK_SIMPLEX`, `BRANDES_KOEPF`, `GREEDY`, `ORTHOGONAL`,
   `NODES_AND_EDGES`), and writes the geometry in the golden JSON shape.
3. Goldens land in `tests/mermaid/golden-elk/`, generated, never edited.
4. The port is judged against them: node centres, then edge routes.

The graph dump is a throwaway for now and becomes a CMake target beside
`layout-parity` once there is something to compare in CI.

## Where the engine stands

Measured against real ELK on the nine chart fixtures (node centres,
points):

| fixture | max Δx | max Δy | avg Δx | avg Δy |
|---|---|---|---|---|
| 01-linear | 0.0 | 0.0 | 0.0 | 0.0 |
| 02-shapes-edges | 14.9 | 267.0 | 9.9 | 232.0 |
| 03-diamond | 24.7 | 0.0 | 12.3 | 0.0 |
| 04-crossing | 74.0 | 20.0 | 37.0 | 10.0 |
| 05-long-edge | 11.2 | 0.0 | 8.4 | 0.0 |
| 06-siblings | 53.0 | 10.0 | 13.2 | 7.5 |
| 07-lr | 0.0 | 0.0 | 0.0 | 0.0 |
| 08-rl | 0.0 | 0.0 | 0.0 | 0.0 |
| 09-bt | 0.0 | 0.0 | 0.0 | 0.0 |

So: direction handling, layering and the spacing model already agree
with ELK exactly on straight charts in all four directions. What does not
agree is where siblings and crossings are ordered, which is the crossing
minimisation and the Brandes-Koepf alignment, not the spacing.

`02-shapes-edges` differs in y by hundreds, which is a different problem:
rank assignment around shapes and self loops, not ordering. It is the
first thing to understand, because a 267 pt difference is not a tuning
delta.

### The 267, explained

The chart is one cycle: A->B->C->D->E->F->A. Two cycle breakers, two
answers, both valid DAGs:

- ours reverses F--ok-->A and keeps A first (A at y 36.5);
- ELK reverses C-.->D and keeps the long chain (D at y 36.5).

Tested directly: hand ELK the graph with A->F already reversed, so its
cycle breaker has nothing to decide, and the ranks come out
36.5 / 105.5 / 174.5 / 243.5 / 312.5, identical to ours. The 267 was the
cycle break, nothing else. What still differs on that fixture is x (67
against 86.1) and the last rank's y (411.5 against 381.5), which is where
the reversed edge's dummy chain and its room are accounted for.

So the port's first real step is ELK's greedy cycle breaker (Eades-Lin-
Smyth vertex ordering, then edges that run backwards are reversed), and
it must sit behind a parameter rather than replace dagre's breaker, or
the dagre goldens move.

### Phase 3 result

`src/mermaid/layout_elk.cpp` now runs on the ELK profile. Measured against
the same nine goldens (node centres, points):

| fixture | max Δx | max Δy | note |
|---|---|---|---|
| 01-linear | 0.0 | 0.0 | |
| 02-shapes-edges | 14.8 | 267.0 | cycle break, below |
| 03-diamond | 0.0 | 0.0 | |
| 04-crossing | 64.0 | 20.0 | order and layer gap, below |
| 05-long-edge | 0.0 | 0.0 | |
| 06-siblings | 0.0 | 10.0 | layer gap, phase 4 |
| 07-lr | 0.0 | 0.0 | |
| 08-rl | 0.0 | 0.0 | |
| 09-bt | 0.0 | 0.0 | |

What the port had to learn, and why:

- ELK's default placement is not the balanced average. With
  `favorStraightEdges` at its default, `fixedAlignment=NONE` computes the four
  alignments and keeps the smallest drawing, first one on a tie, and the list
  starts with rightdown. Probing elkjs with each fixed alignment shows
  `NONE` equal to `RIGHTDOWN` on all three fixtures that separate them, and
  `BALANCED` equal to `favorStraightEdges=false`. The port keeps the four and
  the smallest, in that order.
- Alignment happens on ports, not on node centres. A node's ports are spread
  over the side in `count + 1` equal parts, so two bottom ports sit at
  `width/6` from the centre and three at `width/4`. The inside-block shift
  moves a block until the two ports of an edge share one coordinate. This is
  what puts the diamond's A at `B + width/6` (41.33 against 34) where dagre
  centres it at 66.
- The engine doubles every rank, so each edge segment has a mid-rank dummy
  row. That row is exactly where ELK's orthogonal router bends, and the port
  model carries the alignment across it, which is why 05-long-edge now matches
  even though its long edge shares a layer with B.

Two fixtures still disagree, and both are findings rather than tuning:

- `02-shapes-edges`, the cycle break. ELK 0.9.3 picks D on the pure six cycle
  and reverses `C-.->D`; the port's `MakeAcyclic` picks the lowest model order,
  which is A, and reverses `F--ok-->A`. Both are valid greedy Eades-Lin-Smyth
  orders. ELK's documented `GreedyModelOrderCycleBreaker` also takes the
  lowest model order, so the difference is elkjs's default random tie-break.
  Probing cycles of 3 to 10 nodes gives first picks 0, 2, 0, 3, 4, 5, 6, 5,
  which no `java.util.Random` seed reproduces for all sizes (seed 1 matches
  3, 5, 6, 7, 9 and 10 but not 4 and 8), so the transpiled generator is not
  the Java one. Matching the rotation would mean guessing that generator, and
  the plan's rules say a fixture that cannot be matched is a row here. The
  ranks stay rotated until someone reproduces elkjs's generator exactly.
- `04-crossing`, the layer order. Both layer orders cross once, so a sweep
  that keeps the first best leaves the model order, D then C. ELK ends with C
  then D; probing shows the swap survives every greedy switch setting and
  disappears only when `crossingCounterNodeInfluence` is 1, so it comes from
  ELK's weighted crossing counter (crossings plus model order violations) and
  its port level counting, not from the barycenter sweep. The port implements
  the sweep and counts crossings; the counter is the piece that would decide
  this fixture and it is not ported.

The 20 point y difference on 04 and the 10 on 06 were the layer gap ELK opens
for edges that bend in the gap; phase 4 supplied that model.

### Phase 4 result

Routing is port to port: the source port leaves the bottom side, each gap
gets its own horizontal run, and the target port is entered from above. ELK
does not bend at the middle of a gap: the runs sit `edgeNode` from the source
layer and `edgeEdge` apart, which is why 06-siblings bends at 71 and 81 rather
than at the gap's middle. The gap width itself is ELK's routing width:
`(slots - 1) * edgeEdge + 2 * edgeNode`, at least the node-to-node spacing,
plus the label space when an edge label crosses the gap (which is the 30 point
gaps in 02-shapes-edges).

Measured against the goldens:

| fixture | max Δx | max Δy | max edge Δ | point counts |
|---|---|---|---|---|
| 01-linear | 0.0 | 0.0 | 0.0 | equal |
| 02-shapes-edges | 14.8 | 327.0 | 14.8 | 1 edge differs |
| 03-diamond | 0.0 | 0.0 | 0.0 | equal |
| 04-crossing | 64.0 | 20.0 | 0.0 | equal |
| 05-long-edge | 0.0 | 0.0 | 0.0 | equal |
| 06-siblings | 0.0 | 0.0 | 0.0 | equal |
| 07-lr | 0.0 | 0.0 | 0.0 | equal |
| 08-rl | 0.0 | 0.0 | 0.0 | equal |
| 09-bt | 0.0 | 0.0 | 0.0 | equal |

04-crossing's edges now match ELK's geometry; its node x is still the mirror of
ELK's because of the layer order finding above, and its 20 point y gap follows
from the order (the mirrored order leaves fewer edges bending in the gap).
02-shapes-edges is still the cycle rotation, which moves every rank.

## Phases

1. **Oracle (done).** elkjs, settings, nine fixtures, goldens committed.
2. **Understand the 267.** Find out whether ELK ranks self loops and
   shape nodes differently, and whether our fixture graph is the same
   graph ELK saw. No code change until the difference is explained.
3. **Ordering.** Move crossing minimisation and the coordinate
   assignment to ELK's rules (median/barycenter sweeps with ELK's
   tie-breaking, then its Brandes-Koepf alignment bands).
4. **Routing.** ELK's orthogonal routing along the dummy chains, with
   its edge-node and edge-edge spacings applied separately.
5. **Wire the gate.** A CI job runs the oracle and diffs the goldens, and
   the port is compared to them with a tolerance that starts loose and
   tightens only when a fixture earns it.
6. **Then, and only then,** the dagre goldens can be retired or kept as
   the fallback profile's reference.

## Rules

- Goldens are generated by ELK and never hand-edited.
- A fixture that cannot be matched is a row in this document with the
  reason, not a tolerance raised quietly.
- No JS runtime is added to the app. If a change cannot be expressed in
  C++, the port stops there.
