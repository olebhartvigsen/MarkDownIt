// The line-number gutter: one shared column of source line numbers for
// every viewer that shows source, whether that is the source view, the
// JSON tree or a CSV table.
//
// The component owns the column, not the document: a viewer hands in one
// Mark per drawn row (the source line it starts on, and where the row
// sits), and the component answers the column's width and the text items
// to paint. So the same arithmetic draws the numbers on both ports, and a
// new viewer supplies its own marks instead of growing a gutter.
//
// The numbers are display only. They are not document text: they carry no
// source offset and no source length, they are not in the node list and
// not in the caret records, they never reach the clipboard, and Find
// cannot match them. A number is the 1 based line of the buffer the row
// starts on, never a display index, so hiding a row or folding a node
// leaves the other numbers where they were.

#pragma once

#include <cstdint>
#include <vector>

#include "layout/displaylist.h"
#include "platform/seams.h"
#include "theme.h"

namespace linegutter {

// One drawn row that carries a number.
struct Mark {
    // The 1 based source line the row starts on.
    uint32_t line = 1;
    // The row's top in the layout's coordinates.
    float top = 0.0f;
    // The row's own line box, so the number sits on the same baseline as
    // the text beside it.
    float height = 0.0f;
    // The ascent of the row's own first text line. Zero keeps the number's
    // measured ascent. The two engines answer different natural boxes for
    // the number's face, so the row's own baseline is what keeps a number
    // level with its line on both ports.
    float ascent = 0.0f;
};

// The column: a digit count, the whole width including its gaps, and the
// gap on either side of the digits. Fixed for one document, so the text
// column does not shift while scrolling.
struct Metrics {
    int digits = 0;
    float width = 0.0f;
    float pad = 0.0f;
    float zoom = 1.0f;
};

// The decimal digits of the largest line number a document shows: 9 needs
// one, 10 needs two, and the column widens by exactly one digit then.
int DigitsFor(uint32_t maxLine);

// The column for a document whose largest line number is maxLine. A
// document with no lines answers a zero width and paints nothing.
Metrics Measure(uint32_t maxLine, const LayoutMetrics& metrics,
                platform::TextEngine* engine, float zoom);

// The marks of a source view: one per display line that begins a source
// line. A line wrapped at the column keeps no number of its own, because
// its number is the one above it; a blank source line keeps one, because
// it is a line. `lines` are the laid out display lines in order. Each
// display line's drawn text is found in the buffer after the one before
// it, so the answer does not depend on whether an engine keeps the line
// breaks in its run text: DirectWrite drops them, Core Text keeps them,
// and both number the same lines. Tops start at zero; the caller adds
// the block's own top.
std::vector<Mark> MarksForSourceLines(
    const std::string& source, const std::vector<platform::TextLine>& lines);

// One right aligned text item per mark, appended to the list in order.
void Append(const Metrics& gutter, const std::vector<Mark>& marks,
            const LayoutMetrics& metrics, const Palette& palette,
            platform::TextEngine* engine, display::DisplayList* list);

}  // namespace linegutter
