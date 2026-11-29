// The bridge from a .json buffer to the node list the renderer draws.
//
// One row per value the reader can see, in document order, each node
// carrying the exact source bytes it draws. The fence markers and the
// indentation are not drawn text, so they are not in a row: Find, the
// caret and a click reach only the data itself, and a folded node's
// rows are simply absent from the list (jsontree::VisibleRows), the
// same rule csvdoc::BuildDocument follows for a filtered row.

#pragma once

#include <string>

#include "dom.h"
#include "jsontree.h"

namespace jsondoc {

bool IsJsonPath(const std::string& pathUtf8);

// Builds the tree document. False when the buffer is not a readable
// pretty-printed body (a malformed file the viewer kept as raw text),
// and the caller then draws the fence instead, so a syntax error is
// still on screen.
bool BuildDocument(const std::string& utf8Text,
                   const jsontree::ViewState& view, Document* out);

// The cap on the rows one .json document draws, one row per value.
constexpr std::size_t kMaxRows = 20000;

}  // namespace jsondoc
