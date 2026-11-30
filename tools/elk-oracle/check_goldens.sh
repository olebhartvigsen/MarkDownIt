#!/usr/bin/env bash
# Regenerate the ELK goldens from the current fixtures and diff them against
# tests/mermaid/golden-elk/. The goldens are ELK's output, so the gate that
# holds the port to them only means something while they still are ELK's.
# Run from the repository root; CI runs it on ubuntu-latest after npm ci in
# tools/elk-oracle.
set -euo pipefail

if [ ! -d tools/elk-oracle/node_modules/elkjs ]; then
  echo "check_goldens: run npm ci in tools/elk-oracle first" >&2
  exit 2
fi

tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

c++ -std=c++17 -O1 -Isrc -o "$tmp/graph_dump" \
  tools/elk-oracle/graph_dump.cpp \
  src/mermaid/layout.cpp \
  src/mermaid/layout_acyclic.cpp \
  src/mermaid/layout_edges.cpp \
  src/mermaid/layout_elk.cpp \
  src/mermaid/layout_normalize.cpp \
  src/mermaid/layout_order.cpp \
  src/mermaid/layout_position.cpp \
  src/mermaid/layout_rank.cpp \
  src/mermaid/parse.cpp \
  src/mermaid/swimlanes.cpp

status=0
for name in 01-linear 02-shapes-edges 03-diamond 04-crossing 05-long-edge \
            06-siblings 07-lr 08-rl 09-bt; do
  fixture="tests/mermaid/fixtures/$name.mmd"
  golden="tests/mermaid/golden-elk/$name.json"
  # The first line of a Mermaid flowchart names its direction.
  dir=$(awk 'NR == 1 { print $2 }' "$fixture")
  "$tmp/graph_dump" "$fixture" > "$tmp/$name.graph.json"
  ( cd tools/elk-oracle && node elk_oracle.mjs "$tmp/$name.graph.json" "$tmp/$name.json" "$dir" > /dev/null )
  if ! diff -u "$golden" "$tmp/$name.json"; then
    echo "check_goldens: $name no longer matches what ELK produces" >&2
    status=1
  fi
done

if [ "$status" -eq 0 ]; then
  echo "check_goldens: the nine ELK goldens are still ELK's output"
fi
exit "$status"
