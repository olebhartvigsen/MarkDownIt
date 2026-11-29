# ELK layered port: an oracle first

**Status (2026-11-29): partial.**
The oracle and the explanation are in; the ELK ordering, the ELK routing, the
CI gate and the goldens' retirement are not.

- Landed, phase 1: `tools/elk-oracle/elk_oracle.mjs` with its pinned settings
  and the nine generated goldens in `tests/mermaid/golden-elk/` (`1fc3425`).
- Landed, phase 2: the 267 point difference is explained below as the cycle
  break, and recorded in `1fc3425`. No code change was made from it.
- Landed, partly, for phase 3: the engine has a greedy Eades-Lin-Smyth cycle
  breaker (`MakeAcyclic`, `src/mermaid/layout_acyclic.cpp`, `600573e`), but it
  is not ELK's tie-break, since `02-shapes-edges` still differs by 267 points
  in the plan's own table. Crossing minimisation is still dagre's DFS init and
  median/barycenter sweeps (`src/mermaid/layout_order.cpp`), and the
  coordinate assignment ports dagre's `bk.js`
  (`src/mermaid/layout_position.cpp`), not ELK's alignment bands.
- Not landed, phase 3: ELK's ordering tie-breaking. `04-crossing` still shows
  74 points of max x and `06-siblings` 53 points.
- Not landed, phase 4: routing. `src/mermaid/layout_edges.cpp` draws a
  polyline through dummy centres with a border clip, not ELK's orthogonal
  routing with separate edge-node and edge-edge spacings.
- Not landed, phase 5: no job anywhere reads `tests/mermaid/golden-elk/`.
  There is no loader and no mention in `.github/workflows/build.yml`, so the
  port is still judged by `tests/mermaid_elk_fixtures_test.cpp` properties
  alone.
- Not started, phase 6: the dagre goldens in `tests/mermaid/golden/` remain
  the only golden gate.
- Reason: the phases are ordered and work stopped after phase 2. Nothing was
  dropped.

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
