// The JSON view as a tree: the rows a standalone .json document draws,
// which of them the reader has folded away, and the source bytes behind
// every row.
//
// The buffer of a .json document holds the pretty-printed text inside a
// synthetic ```json fence (documentfile.cpp), and that stays true: the
// clipboard, the JSON Editor Online hand-off and the round-trip to disk
// all read the buffer. The tree is a second reading of the same bytes:
// this module finds the fence body, walks the pretty text (which is the
// viewer's own two-space shape, so one value per line and no line has
// more than one opener) and records a row per value, each with the byte
// range it draws. Nothing here is a platform fact, and nothing here
// knows a window exists.
//
// Collapse state lives beside the view, not in the document: a set of
// paths in jsontree::ViewState, held by DocumentController. A reparse
// keeps it, because the paths name positions in the value tree and the
// tree is rebuilt from the same buffer; loading another file drops it,
// the way the table filters are dropped. It is not written to disk, so
// a .json file on disk is never changed by folding a node.

#pragma once

#include <cstdint>
#include <set>
#include <string>
#include <vector>

#include "json.h"

namespace jsontree {

// The fence body of a .json buffer: the bytes between the synthetic
// opening fence and the closing one, or the whole text when there is no
// fence at the top (a hand-written file the viewer did not wrap).
bool FenceBody(const std::string& text, uint32_t* start, uint32_t* end);

// One row: a value the reader sees as a line. A container's row is the
// line that opens it, so folding a container removes every row below
// it and never a row of its own.
struct Row {
    // The identity of the value in the tree, "/key" and "[n]" steps
    // (JSON Pointer escaping for "~" and "/" in a key). The root is "".
    std::string path;
    // The row that holds this one, -1 for the root.
    int parent = -1;
    int depth = 0;
    // The byte range of the drawn text in the buffer: the line's first
    // non-space byte through its last, with the indentation left out.
    uint32_t start = 0;
    uint32_t end = 0;
    // An object or an array, and one the reader can fold: a container
    // that holds at least one child.
    bool container = false;
    bool canCollapse = false;
};

struct Tree {
    bool ok = false;
    std::vector<Row> rows;
    // Every token of the fence body, in order, covering its bytes with
    // no gap and no overlap. A row's drawn bytes are cut from these.
    std::vector<json::Token> tokens;
};

// Walks the pretty-printed body of a .json buffer. A body the scanner
// cannot read (a malformed file the viewer kept as raw text) answers
// ok=false, and the caller keeps drawing the fence.
Tree Scan(const std::string& text);

// The rows a reader sees under a fold state, in document order: a row
// under a collapsed container is left out of the list entirely, the
// same rule a filtered CSV row follows, so Find cannot count it.
std::vector<Row> VisibleRows(const Tree& tree, const std::set<std::string>& collapsed);

// The fold state of the view: the paths the reader has closed. A view
// fact, owned by DocumentController, kept across a reparse.
struct ViewState {
    std::set<std::string> collapsed;

    bool Collapsed(const std::string& path) const {
        return collapsed.find(path) != collapsed.end();
    }
    void Toggle(const std::string& path) {
        if (collapsed.erase(path) == 0) collapsed.insert(path);
    }
    // Set the state rather than flip it, for a caller that must land on a
    // known shape (a QA walk that revisits the same file).
    void SetCollapsed(const std::string& path, bool isCollapsed) {
        if (isCollapsed) collapsed.insert(path);
        else collapsed.erase(path);
    }
    void Clear() { collapsed.clear(); }
    bool Empty() const { return collapsed.empty(); }
    // Drops every path that is no longer in the tree, after an edit that
    // removed a member or renamed a key. A dead path left in the set would
    // reopen a container the reader had closed if a later edit recreated
    // the same path (plan 2026-11-29, §2.2). A new path is simply absent,
    // so it starts open, which is what a renamed key should do.
    void PruneTo(const std::set<std::string>& livePaths) {
        for (auto it = collapsed.begin(); it != collapsed.end();) {
            if (livePaths.count(*it) == 0) it = collapsed.erase(it);
            else ++it;
        }
    }
};

}  // namespace jsontree
