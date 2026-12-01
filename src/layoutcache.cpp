#include "layoutcache.h"
#include "editcontroller.h"
#include "platform/seams.h"
#include <algorithm>
#include <cmath>

LayoutCache::~LayoutCache() {
    Clear();
}

void LayoutCache::Clear() {
    // The blocks own their layouts through the seam's handle, so dropping
    // the vector releases them.
    blocks_.clear();
    spanIndexBuilt_ = false;
}

void LayoutCache::Add(BlockLayout bl) {
    blocks_.push_back(bl);
    spanIndexBuilt_ = false;
}

void LayoutCache::EnsureSpanIndex() const {
    if (spanIndexBuilt_) return;
    spanIndexBuilt_ = true;
    spanIndexUsable_ = false;
    spanIndex_.clear();

    size_t total = 0;
    for (const auto& bl : blocks_) total += bl.u16ToSrc.size();
    if (total == 0) return;

    spanIndex_.reserve(total);
    // Blocks are added in document order and their mappings ascend, so the
    // collected spans are usually already sorted; the sort is only paid
    // when some block breaks that order.
    bool sorted = true;
    uint64_t previous = 0;
    for (const auto& bl : blocks_) {
        for (size_t i = 0; i < bl.u16ToSrc.size(); ++i) {
            const uint32_t start = bl.u16ToSrc[i];
            const uint32_t end = i < bl.u16ToSrcEnd.size()
                ? bl.u16ToSrcEnd[i] : start + 1;
            if (end <= start) continue;
            const uint64_t packed =
                (static_cast<uint64_t>(start) << 32) | end;
            if (!spanIndex_.empty() && packed < previous) sorted = false;
            previous = packed;
            spanIndex_.push_back(packed);
        }
    }
    if (!sorted) {
        std::sort(spanIndex_.begin(), spanIndex_.end());
    }
    // Overlapping spans would make "the" containing span ambiguous, and the
    // scan this replaces resolved that by block order. Refuse the index
    // when that happens so results cannot change.
    for (size_t i = 1; i < spanIndex_.size(); ++i) {
        const uint32_t previousEnd =
            static_cast<uint32_t>(spanIndex_[i - 1] & 0xFFFFFFFFu);
        const uint32_t currentStart = static_cast<uint32_t>(spanIndex_[i] >> 32);
        if (currentStart < previousEnd) return;
    }
    spanIndexUsable_ = true;
}

int LayoutCache::HitTestBlock(float x, float y) const {
    for (size_t i = 0; i < blocks_.size(); ++i) {
        const auto& bl = blocks_[i];
        if (x >= bl.x && x < bl.x + bl.width &&
            y >= bl.y && y < bl.y + bl.height) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

int LayoutCache::FindNearestBlockInRow(float x, float y) const {
    // All blocks sharing the y band are candidates (table row cells,
    // parallel columns). Nearest by horizontal distance keeps padding
    // and side whitespace inside the clicked column's cell.
    int best = -1;
    float bestDist = 0.0f;
    for (size_t i = 0; i < blocks_.size(); ++i) {
        const auto& bl = blocks_[i];
        if (y < bl.y || y >= bl.y + bl.height) continue;
        const float dist =
            x < bl.x ? bl.x - x :
            x >= bl.x + bl.width ? x - (bl.x + bl.width) : 0.0f;
        if (best < 0 || dist < bestDist) {
            best = static_cast<int>(i);
            bestDist = dist;
        }
    }
    return best;
}

int LayoutCache::FindBlockAtY(float y) const {
    // Find the topmost block whose y-range contains y.
    // Do NOT snap to nearest block; if y is in a gap between blocks,
    // return -1 so the caller can clear the selection.
    for (size_t i = 0; i < blocks_.size(); ++i) {
        const auto& bl = blocks_[i];
        if (y >= bl.y && y < bl.y + bl.height) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

bool LayoutCache::GetLineRangeAtY(int blockIndex, float y,
                                  uint32_t* outStart, uint32_t* outEnd,
                                  float* outLineTop) const {
    if (blockIndex < 0 || blockIndex >= static_cast<int>(blocks_.size()))
        return false;
    const auto& bl = blocks_[blockIndex];
    if (!bl.layout) return false;

    // Get the line metrics from the layout. The count has to be queried
    // first: a fixed-size buffer silently truncates for layouts with more
    // lines, which broke line selection in long code blocks.
    const uint32_t lineCount = bl.layout->LineCount();
    if (lineCount == 0) return false;

    // Convert y to layout-local coordinate.
    float localY = y - bl.y;

    // Find which visual line contains localY.
    float lineTop = 0.0f;
    float lineBottom = 0.0f;
    int lineIdx = 0;
    for (uint32_t i = 0; i < lineCount; ++i) {
        lineBottom = lineTop + bl.layout->LineHeightAt(i);
        if (localY >= lineTop && localY < lineBottom) {
            lineIdx = static_cast<int>(i);
            break;
        }
        lineTop = lineBottom;
    }
    // If y is beyond the last line, clamp to last line.
    if (localY >= lineBottom) {
        lineIdx = static_cast<int>(lineCount) - 1;
        // Recompute lineTop for the last line
        lineTop = 0.0f;
        for (uint32_t i = 0; i + 1 < lineCount; ++i)
            lineTop += bl.layout->LineHeightAt(i);
    }

    if (outLineTop) *outLineTop = lineTop;

    // Now find the text position range of this visual line. The layout
    // knows which text each line covers; on Windows that range is
    // recovered by hit testing the line's edges, which the seam handles.
    uint32_t u16Start = 0;
    uint32_t u16End = 0;
    if (!bl.layout->LineTextRange(static_cast<uint32_t>(lineIdx), bl.width,
                                  &u16Start, &u16End))
        return false;

    // Convert UTF-16 positions to UTF-8 source offsets via u16ToSrc.
    if (!bl.u16ToSrc.empty()) {
        if (u16Start < bl.u16ToSrc.size())
            *outStart = bl.u16ToSrc[u16Start];
        else
            *outStart = bl.srcOffset + bl.srcLength;

        if (u16End < bl.u16ToSrc.size())
            *outEnd = bl.u16ToSrc[u16End];
        else if (u16End > 0 && u16End - 1 < bl.u16ToSrc.size()) {
            uint32_t lastStart = bl.u16ToSrc[u16End - 1];
            if (srcText_ && lastStart < srcText_->size())
                *outEnd = NextGraphemeBoundary(*srcText_, lastStart);
            else
                *outEnd = bl.srcOffset + bl.srcLength;
        } else
            *outEnd = bl.srcOffset + bl.srcLength;
    } else {
        // Fallback: linear approximation.
        *outStart = bl.textStartOffset + u16Start;
        *outEnd = bl.textStartOffset + u16End;
    }

    return true;
}

int LayoutCache::BlockForOffset(uint32_t offset) const {
    // The narrowest span wins, because a table cell's extended span sits
    // inside the row's text and a nested span is the real owner of the
    // byte. A span of no length is a position with no bytes at all: the
    // padding a short record is filled out with. Two records then hold
    // one offset, the last real field's end and the padding's own point,
    // and the padding is not a place a caret can be (the edit path
    // refuses it). Drawing there put the caret of a short row's last
    // field in an empty column to its right, so a drawn span answers
    // first and a bare point only when nothing else holds the offset.
    int best = -1;
    int bare = -1;
    uint32_t bestLen = 0xFFFFFFFF;
    for (size_t i = 0; i < blocks_.size(); ++i) {
        const auto& bl = blocks_[i];
        uint32_t startOff = (bl.srcCellStart < bl.srcOffset && bl.srcCellStart > 0)
            ? bl.srcCellStart : bl.srcOffset;
        uint32_t endOff = (bl.srcCellEnd > bl.srcOffset + bl.srcLength)
            ? bl.srcCellEnd : bl.srcOffset + bl.srcLength;
        if (offset >= startOff && offset <= endOff) {
            uint32_t len = endOff - startOff;
            if (len == 0) {
                if (bare < 0) bare = static_cast<int>(i);
            } else if (len < bestLen) {
                bestLen = len;
                best = static_cast<int>(i);
            }
        }
    }
    return best >= 0 ? best : bare;
}

bool LayoutCache::OffsetIsRendered(uint32_t offset) const {
    // Only offsets explicitly present in the UTF-16-to-source map are
    // rendered. A block's source interval also contains Markdown syntax,
    // list prefixes and fence markers, so the interval itself is not enough.
    for (const auto& bl : blocks_) {
        for (uint32_t srcOff : bl.u16ToSrc) {
            if (srcOff == offset) return true;
            if (srcOff > offset) break;
        }
    }
    return false;
}

bool LayoutCache::RangeIsRendered(uint32_t start, uint32_t length) const {
    const uint32_t end = start + length;
    if (length == 0 || end < start) return false;

    // No source mapping means the visible layout is not ready. Callers must
    // repaint synchronously before filtering matches.
    bool hasMapping = false;
    for (const auto& bl : blocks_) {
        if (!bl.u16ToSrc.empty()) {
            hasMapping = true;
            break;
        }
    }
    if (!hasMapping) return false;
    if (!srcText_ || end > srcText_->size()) return false;

    // Find operations call this once per candidate match, so the per-byte
    // work has to be logarithmic, not a scan of every block.
    EnsureSpanIndex();
    if (spanIndexUsable_) {
        for (uint32_t offset = start; offset < end; ++offset) {
            const unsigned char byte =
                static_cast<unsigned char>((*srcText_)[offset]);
            if ((byte & 0xC0u) == 0x80u) continue;
            // The span containing offset is the last one starting at or
            // before it; the usable index holds at most one per start.
            const uint64_t key =
                (static_cast<uint64_t>(offset) << 32) | 0xFFFFFFFFu;
            auto it = std::upper_bound(spanIndex_.begin(), spanIndex_.end(),
                                       key);
            if (it == spanIndex_.begin()) return false;
            --it;
            const uint32_t spanStart = static_cast<uint32_t>(*it >> 32);
            const uint32_t spanEnd = static_cast<uint32_t>(*it & 0xFFFFFFFFu);
            if (offset < spanStart || offset >= spanEnd) return false;
            if (start > spanStart || end < spanEnd) return false;
        }
        return true;
    }

    for (uint32_t offset = start; offset < end; ++offset) {
        const unsigned char byte =
            static_cast<unsigned char>((*srcText_)[offset]);
        if ((byte & 0xC0u) == 0x80u) continue;
        bool covered = false;
        for (const auto& bl : blocks_) {
            for (size_t i = 0; i < bl.u16ToSrc.size(); ++i) {
                const uint32_t spanStart = bl.u16ToSrc[i];
                const uint32_t spanEnd = i < bl.u16ToSrcEnd.size()
                    ? bl.u16ToSrcEnd[i] : spanStart + 1;
                if (spanStart <= offset && offset < spanEnd) {
                    if (start > spanStart || end < spanEnd) return false;
                    covered = true;
                    break;
                }
            }
            if (covered) break;
        }
        if (!covered) return false;
    }
    return true;
}

bool LayoutCache::ClipToRendered(uint32_t start, uint32_t length,
                                 uint32_t* outStart,
                                 uint32_t* outEnd) const {
    if (!outStart || !outEnd) return false;
    const uint32_t end = start + length;
    if (length == 0 || end < start) return false;
    if (!srcText_ || end > srcText_->size()) return false;

    EnsureSpanIndex();
    if (!spanIndexUsable_) {
        // Without the index the range cannot be tightened cheaply. The
        // draw path still paints only mapped bytes, so the raw range is
        // the best answer available.
        *outStart = start;
        *outEnd = end;
        return true;
    }

    // The spans are sorted and non-overlapping: step to the first one
    // that reaches into the range, then forward to the last one that
    // still starts inside it.
    auto it = std::upper_bound(spanIndex_.begin(), spanIndex_.end(),
        (static_cast<uint64_t>(start) << 32) | 0xFFFFFFFFu);
    if (it != spanIndex_.begin()) --it;
    while (it != spanIndex_.end()) {
        const uint32_t spanEnd = static_cast<uint32_t>(*it & 0xFFFFFFFFu);
        if (spanEnd > start) break;
        ++it;
    }
    if (it == spanIndex_.end()) return false;
    const uint32_t firstStart = static_cast<uint32_t>(*it >> 32);
    if (firstStart >= end) return false;

    uint32_t lastEnd = static_cast<uint32_t>(*it & 0xFFFFFFFFu);
    for (++it; it != spanIndex_.end(); ++it) {
        const uint32_t spanStart = static_cast<uint32_t>(*it >> 32);
        if (spanStart >= end) break;
        const uint32_t spanEnd = static_cast<uint32_t>(*it & 0xFFFFFFFFu);
        if (spanEnd > lastEnd) lastEnd = spanEnd;
    }
    *outStart = firstStart;
    *outEnd = lastEnd;
    return true;
}

bool LayoutCache::GetRenderedBlockRange(int blockIndex,
                                         uint32_t* outStart,
                                         uint32_t* outEnd) const {
    if (blockIndex < 0 || static_cast<size_t>(blockIndex) >= blocks_.size() ||
        !outStart || !outEnd) return false;
    const auto& bl = blocks_[static_cast<size_t>(blockIndex)];
    if (bl.u16ToSrc.empty()) return false;
    *outStart = bl.u16ToSrc.front();
    if (!bl.u16ToSrcEnd.empty()) {
        *outEnd = bl.u16ToSrcEnd.back();
    } else {
        *outEnd = bl.u16ToSrc.back() + 1;
    }
    if (srcText_ && *outEnd < srcText_->size()) {
        if ((*srcText_)[*outEnd] == '\r') ++*outEnd;
        if (*outEnd < srcText_->size() && (*srcText_)[*outEnd] == '\n') ++*outEnd;
    }
    return *outStart <= *outEnd;
}

uint32_t LayoutCache::NormalizeToRenderedCaret(uint32_t offset) const {
    uint32_t previous = UINT32_MAX;
    uint32_t next = UINT32_MAX;
    for (const auto& bl : blocks_) {
        for (size_t i = 0; i < bl.u16ToSrc.size(); ++i) {
            const uint32_t start = bl.u16ToSrc[i];
            const uint32_t end = i < bl.u16ToSrcEnd.size()
                ? bl.u16ToSrcEnd[i] : start + 1;
            if (offset == start) return offset;
            if (offset == end) {
                uint32_t normalized = end;
                if (srcText_ && !syntaxRevealed_) {
                    while (normalized < srcText_->size() &&
                           ((*srcText_)[normalized] == '*' ||
                            (*srcText_)[normalized] == '_' ||
                            (*srcText_)[normalized] == '`' ||
                            (*srcText_)[normalized] == '~')) {
                        ++normalized;
                    }
                    // Link text ends before `](destination)`. Keep a click at
                    // that visual end outside the hidden link syntax as well.
                    if (normalized + 1 < srcText_->size() &&
                        (*srcText_)[normalized] == ']' &&
                        (*srcText_)[normalized + 1] == '(') {
                        uint32_t cursor = normalized + 2;
                        int depth = 1;
                        while (cursor < srcText_->size() && depth > 0) {
                            const char c = (*srcText_)[cursor++];
                            if (c == '\\' && cursor < srcText_->size()) {
                                ++cursor;
                            } else if (c == '(') {
                                ++depth;
                            } else if (c == ')') {
                                --depth;
                            }
                        }
                        if (depth == 0) normalized = cursor;
                    }
                }
                return normalized;
            }
            if (offset > start && offset < end) return end;
            if (end < offset && (previous == UINT32_MAX || end > previous))
                previous = end;
            if (start > offset && (next == UINT32_MAX || start < next))
                next = start;
        }
    }
    uint32_t snapped;
    if (previous == UINT32_MAX) snapped = next;
    else if (next == UINT32_MAX) snapped = previous;
    else snapped = offset - previous <= next - offset ? previous : next;

    // Table-cell guard: a cell owns the full byte span between its pipes,
    // rendered or not. An empty cell renders no text, so its map holds
    // one sentinel position and nothing else, and the snapped nearest
    // rendered text lives in a DIFFERENT cell; keeping it would move the
    // caret out of the clicked cell. A click (or any normalized caret)
    // never crosses a cell boundary: it is clamped back to the cell's
    // own edge, and a cell with no rendered text at all parks at its own
    // sentinel position (table guideline 7).
    for (const auto& bl : blocks_) {
        if (!bl.isTableCell) continue;
        // The renderer always sets srcCellStart/srcCellEnd for cell
        // blocks; both zero means it never ran (defensive).
        const uint32_t cellStart = bl.srcCellStart;
        const uint32_t cellEnd = std::max(bl.srcCellEnd,
                                          bl.srcOffset + bl.srcLength);
        if (cellStart == 0 && cellEnd == 0) continue;
        if (offset < cellStart || offset > cellEnd) continue;
        if (bl.u16ToSrc.size() <= 1) {
            // The sentinel: one addressable position, the cell's own
            // start. Anything else was snapped into a neighbour.
            return bl.u16ToSrc.empty() ? bl.srcOffset : bl.u16ToSrc.front();
        }
        if (snapped < cellStart) return cellStart;
        if (snapped > cellEnd) return cellEnd;
        return snapped;
    }
    return snapped;
}

uint32_t LayoutCache::PointToOffset(float x, float y) const {
    const int idx = HitTestBlock(x, y);
    return idx < 0 ? UINT32_MAX : PointToOffsetInBlock(idx, x, y);
}

uint32_t LayoutCache::PointToOffsetAtOrAfterBlock(float x, float y) const {
    // Sibling blocks can share one y band (table cells of a row), so
    // the y lookup alone always lands on the leftmost column. Resolve
    // the x-span first and keep the row only as a fallback for clicks
    // in the whitespace beside the block.
    int idx = HitTestBlock(x, y);
    if (idx < 0) {
        // Between/around sibling spans: the click belongs to the block
        // it is nearest to (cell padding belongs to that cell, not to
        // the leftmost neighbor).
        idx = FindNearestBlockInRow(x, y);
        if (idx < 0) return UINT32_MAX;
        if (x < blocks_[static_cast<size_t>(idx)].x) {
            return UINT32_MAX;
        }
    }
    const uint32_t candidate = PointToOffsetInBlock(idx, x, y);
    if (candidate == UINT32_MAX) return UINT32_MAX;
    const uint32_t normalized = NormalizeToRenderedCaret(candidate);
    return normalized == UINT32_MAX ? candidate : normalized;
}

uint32_t LayoutCache::PointToOffsetInBlock(int blockIndex, float x,
                                            float y) const {
    if (blockIndex < 0 || blockIndex >= static_cast<int>(blocks_.size()))
        return UINT32_MAX;
    const auto& bl = blocks_[static_cast<size_t>(blockIndex)];
    if (!bl.layout) return bl.textStartOffset;

    // DirectWrite clamps a point beyond a visual line to that line's final
    // insertion position. This preserves a paragraph-end click instead of
    // treating right-side whitespace as a left-margin line selection.
    const float localX = x - bl.x;
    const float localY = y - bl.y;

    const platform::TextHit hit = bl.layout->HitTestPoint(localX, localY);
    const bool isTrailingHit = hit.trailing;

    // hit.textPosition is a UTF-16 code-unit position within the layout.
    // Use the u16ToSrc mapping to convert to a UTF-8 source offset.
    if (!bl.u16ToSrc.empty()) {
        const size_t pos = std::min<size_t>(hit.textPosition,
                                             bl.u16ToSrc.size() - 1);
        const uint32_t srcOff = bl.u16ToSrc[pos];
        if (hit.textPosition >= bl.u16ToSrc.size() || isTrailingHit) {
            if (pos < bl.u16ToSrcEnd.size())
                return bl.u16ToSrcEnd[pos];
            if (pos + 1 < bl.u16ToSrc.size() &&
                bl.u16ToSrc[pos + 1] > srcOff)
                return bl.u16ToSrc[pos + 1];
        }
        return srcOff;
    }
    // Fallback: linear approximation (for blocks without mapping).
    return bl.textStartOffset + hit.textPosition;
}

bool LayoutCache::OffsetToCaretRect(uint32_t offset,
                                     float* outX, float* outY,
                                     float* outH) const {
    const int idx = BlockForOffset(offset);
    if (idx >= 0) return OffsetToCaretRectIn(idx, offset, outX, outY, outH);

    // A position between two drawn blocks, a blank line or the end of
    // the document, is where a caret can sit but where nothing is drawn.
    // Answer with the nearest block's own edge: the start of the first
    // block below it, or the end of the last block above it, so every
    // vertical move and every scroll still has an answer.
    int below = -1;
    int above = -1;
    for (size_t i = 0; i < blocks_.size(); ++i) {
        const auto& bl = blocks_[i];
        if (bl.srcOffset > offset) {
            if (below < 0 || bl.srcOffset < blocks_[static_cast<size_t>(below)].srcOffset)
                below = static_cast<int>(i);
        }
        const uint32_t end = std::max(bl.srcCellEnd, bl.srcOffset + bl.srcLength);
        if (end < offset) {
            if (above < 0 || end > std::max(blocks_[static_cast<size_t>(above)].srcCellEnd,
                                            blocks_[static_cast<size_t>(above)].srcOffset +
                                                blocks_[static_cast<size_t>(above)].srcLength))
                above = static_cast<int>(i);
        }
    }
    const int pick = below >= 0 ? below : above;
    if (pick < 0) return false;
    const auto& bl = blocks_[static_cast<size_t>(pick)];
    const uint32_t at = below >= 0
        ? (bl.u16ToSrc.empty() ? offset : bl.u16ToSrc.front())
        : (bl.u16ToSrc.empty() ? offset : bl.u16ToSrc.back());
    return OffsetToCaretRectIn(pick, at, outX, outY, outH);
}

// True when the boundary at a UTF-16 position follows a line break in the
// source. Such a boundary begins a new source line, so it has no upper
// side for the model to draw the caret on: a hard break is not a soft
// wrap. A record with no source text, or a position whose map does not
// name a byte, keeps the model's own answer.
static bool BoundaryFollowsBreak(const BlockLayout& bl,
                                 const std::string* source,
                                 uint32_t position) {
    if (!source || position == 0 || position > bl.u16ToSrcEnd.size()) {
        return false;
    }
    const uint32_t end = bl.u16ToSrcEnd[position - 1];
    if (end == 0 || end > source->size()) return false;
    const char last = (*source)[end - 1];
    return last == '\n' || last == '\r';
}

bool LayoutCache::OffsetToCaretRectOnLowerLine(uint32_t offset,
                                               float* outX, float* outY,
                                               float* outH) const {
    const bool saved = caretOnLowerLine_;
    caretOnLowerLine_ = true;
    const bool ok = OffsetToCaretRect(offset, outX, outY, outH);
    caretOnLowerLine_ = saved;
    return ok;
}

bool LayoutCache::OffsetToCaretRectIn(int blockIndex, uint32_t offset,
                                       float* outX, float* outY,
                                       float* outH) const {
    if (blockIndex < 0 || static_cast<size_t>(blockIndex) >= blocks_.size())
        return false;

    const auto& bl = blocks_[static_cast<size_t>(blockIndex)];
    if (!bl.layout) return false;

    // Convert source offset to UTF-16 position within this layout
    // using the u16ToSrc mapping (reverse lookup). Source offsets inside
    // a UTF-8 character or between surrogate/ligature cluster units are
    // never insertion gaps; normalize to the nearest grapheme boundary
    // before querying the platform for a glyph edge.
    if (srcText_ && offset <= srcText_->size() &&
        !IsGraphemeBoundary(*srcText_, offset)) {
        const uint32_t prev = PrevGraphemeBoundary(*srcText_, offset);
        const uint32_t next = NextGraphemeBoundary(*srcText_, offset);
        offset = offset - prev <= next - offset ? prev : next;
    }

    uint32_t u16Pos = 0;
    if (!bl.u16ToSrc.empty()) {
        bool exact = false;
        // Repeated entries are common for surrogate units and styled/Markdown
        // run seams. Prefer the exact source-byte entry: an ASCII m at source
        // offset i belongs to UTF-16 run index i, not to marker/run start.
        for (size_t i = 0; i < bl.u16ToSrc.size(); ++i) {
            if (bl.u16ToSrc[i] == offset) {
                u16Pos = static_cast<uint32_t>(i);
                exact = true;
                break;
            }
        }
        if (!exact) {
            size_t lo = 0, hi = bl.u16ToSrc.size();
            while (lo < hi) {
                size_t mid = (lo + hi) / 2;
                if (bl.u16ToSrc[mid] < offset) lo = mid + 1;
                else hi = mid;
            }
            u16Pos = (lo < bl.u16ToSrc.size())
                ? static_cast<uint32_t>(lo)
                : static_cast<uint32_t>(bl.u16ToSrc.size());
        }
    } else {
        // Fallback: linear approximation.
        u16Pos = (offset >= bl.textStartOffset)
            ? offset - bl.textStartOffset : 0;
    }
    float caretX = 0.0f, caretY = 0.0f;

    // A position at a soft wrap is drawn on the upper line as well as the
    // lower one, and the model's flag says which. The lower side is the
    // seam's own answer. The upper side is the end of the line whose text
    // stops at this position: exact when the layout keeps its line
    // records, which the portable block both ports build blocks with,
    // and otherwise the seam's answer stands.
    //
    // A table cell has no upper home. Each of its lines is its own box in
    // the row, drawn at its own top, and the reader reaches a cell's line
    // by clicking it or by typing in it, never by walking off the end of
    // the line above. The flag's answer is a prose rule, so a cell record
    // always follows the line that starts at the offset. Before this, a
    // caret typed at the start of a wrapped cell's lower line was drawn at
    // the end of the upper one, a line above the words it edited.
    bool onUpperLine = false;
    if (!caretOnLowerLine_ && !bl.isTableCell) {
        const std::vector<platform::TextLine>* lines = bl.layout->Lines();
        const float lineWidth = bl.width > 0.0f ? bl.width : bl.layout->Width();
        if (lines) {
            float top = 0.0f;
            for (uint32_t i = 0; i < lines->size(); ++i) {
                uint32_t lineStart = 0;
                uint32_t lineEnd = 0;
                const float height = bl.layout->LineHeightAt(i);
                if (bl.layout->LineTextRange(i, lineWidth, &lineStart,
                                             &lineEnd) &&
                    lineEnd == u16Pos && lineStart < u16Pos &&
                    !BoundaryFollowsBreak(bl, srcText_, lineEnd)) {
                    const platform::TextLine& line = (*lines)[i];
                    caretX = bl.layout->LineX(line) + line.width;
                    caretY = top;
                    onUpperLine = true;
                }
                top += height;
            }
        }
    }

    float caretH = 0.0f;
    if (!onUpperLine) {
        const platform::TextHit hit = bl.layout->CaretAtOffset(u16Pos);
        caretX = hit.x;
        caretY = hit.y;
        caretH = hit.height;
    } else {
        const uint32_t count = bl.layout->LineCount();
        const float lineWidth = bl.width > 0.0f ? bl.width : bl.layout->Width();
        for (uint32_t i = 0; i < count; ++i) {
            uint32_t lineStart = 0;
            uint32_t lineEnd = 0;
            if (bl.layout->LineTextRange(i, lineWidth, &lineStart, &lineEnd) &&
                lineEnd == u16Pos) {
                caretH = bl.layout->LineHeightAt(i);
            }
        }
    }

    // Native engines may answer an insertion position inside a glyph instead
    // of at an advance boundary (Core Text/DirectWrite differ at ligatures
    // and repeated glyph runs). Query exact UTF-16 boundaries and snap only
    // when this answer is demonstrably in the glyph between two boundaries;
    // never snap to a run/marker start. The mapping above has already kept
    // the plain-text run index exact.
    if (bl.layout) {
        const uint32_t boundaryCount = static_cast<uint32_t>(bl.u16ToSrc.size() + 1u);
        if (boundaryCount > u16Pos) {
            const platform::TextHit exactHit = bl.layout->CaretAtOffset(u16Pos);
            const float exactX = exactHit.x;
            if (std::fabs(caretX - exactX) > 0.01f) {
                const uint32_t prevPos = u16Pos > 0 ? u16Pos - 1u : u16Pos;
                const uint32_t nextPos = u16Pos + 1u < boundaryCount
                    ? u16Pos + 1u : u16Pos;
                const float prevX = bl.layout->CaretAtOffset(prevPos).x;
                const float nextX = bl.layout->CaretAtOffset(nextPos).x;
                const float low = std::min(prevX, std::min(exactX, nextX));
                const float high = std::max(prevX, std::max(exactX, nextX));
                if (caretX > low + 0.01f && caretX < high - 0.01f) {
                    caretX = exactX;
                }
            }
        }
    }

    // Vertically center the caret on the text within the line.
    // caretY is the top of the line; the text occupies roughly the
    // em-height portion, centered by the line-spacing/baseline ratio.
    if (outY) {
        const float height = (bl.fontHeight > 0.0f) ? bl.fontHeight : caretH;
        const float lineH = caretH;
        *outY = bl.y + caretY + (lineH - height) * 0.5f;
    }
    // Caret height: the font's natural line height (ascent+descent+
    // lineGap, set by the renderer), not the em size of one character
    // and not the rendered line box either (that one also carries the
    // app's line spacing). Fallback when metrics were unavailable.
    if (outH) *outH = (bl.fontHeight > 0.0f) ? bl.fontHeight : caretH;
    return true;
}

// --- The nearest line, and the rendered step ---

namespace {

// The box of a table cell record: the column's own edges. The record
// carries the column's left edge as its track and its text inset as the
// gap between that edge and the drawn text, so the box is the text span
// widened by one inset on each side. A record whose filler left the track
// unset (no column edge to give) stands on its text span alone.
struct CellBox {
    float left = 0.0f;
    float right = 0.0f;
};

CellBox CellBoxOf(const BlockLayout& cell) {
    const float inset =
        cell.trackX >= 0.0f && cell.x > cell.trackX ? cell.x - cell.trackX : 0.0f;
    CellBox box;
    box.left = cell.x - inset;
    box.right = cell.x + cell.width + inset;
    return box;
}

}  // namespace

uint32_t LayoutCache::PointToOffsetNearestLine(float x, float y) const {
    int bestBlock = -1;
    uint32_t bestLine = 0;
    int bestScore = -1;
    float bestDistance = 0.0f;
    float bestTop = 0.0f;
    float bestHeight = 0.0f;

    for (size_t b = 0; b < blocks_.size(); ++b) {
        const auto& bl = blocks_[b];
        const bool inX = x >= bl.x && x <= bl.x + bl.width;
        const uint32_t lineCount =
            bl.layout ? bl.layout->LineCount() : 0;
        if (lineCount == 0) {
            // A block with no drawn line still owns its box: an empty
            // table cell keeps one addressable band.
            const float bottom = bl.y + bl.height;
            const float distance = y < bl.y ? bl.y - y
                                            : (y > bottom ? y - bottom : 0.0f);
            const int score = (distance == 0.0f ? 2 : 0) + (inX ? 1 : 0);
            if (score > bestScore ||
                (score == bestScore && distance < bestDistance)) {
                bestScore = score;
                bestDistance = distance;
                bestBlock = static_cast<int>(b);
                bestLine = 0;
                bestTop = bl.y;
                bestHeight = bl.height;
            }
            continue;
        }
        float top = bl.y;
        for (uint32_t i = 0; i < lineCount; ++i) {
            const float height = bl.layout->LineHeightAt(i);
            const float bottom = top + height;
            const float distance = y < top ? top - y
                                           : (y > bottom ? y - bottom : 0.0f);
            const int score = (distance == 0.0f ? 2 : 0) + (inX ? 1 : 0);
            // Ties go to the line below: a point between two bands is on
            // its way down the page, so a click under a heading lands on
            // the next line instead of the one above.
            if (score > bestScore ||
                (score == bestScore && distance <= bestDistance)) {
                bestScore = score;
                bestDistance = distance;
                bestBlock = static_cast<int>(b);
                bestLine = i;
                bestTop = top;
                bestHeight = height;
            }
            top = bottom;
        }
    }
    if (bestBlock < 0) return UINT32_MAX;

    int chosen = bestBlock;
    const auto& found = blocks_[static_cast<size_t>(bestBlock)];
    if (found.isTableCell) {
        // The cells of one row share one y band, so the vertical score
        // above cannot tell the columns apart: a click that missed a
        // cell's drawn glyphs (its padding, the empty tail of a wide
        // column) scored the same for every cell in the row and the tie
        // fell to whichever cell came last in the walk, so a click in the
        // second or third column edited the first or the last. The column
        // is the cell box the click's own x sits in.
        float rowLeft = 0.0f;
        float rowRight = 0.0f;
        bool haveRow = false;
        int nearest = -1;
        float nearestDistance = 0.0f;
        for (size_t b = 0; b < blocks_.size(); ++b) {
            const auto& cell = blocks_[b];
            if (!cell.isTableCell) continue;
            // One row: the walk places every cell of a row on its own
            // top, so a different y is a different row.
            if (std::fabs(cell.y - found.y) > 0.5f) continue;
            const CellBox box = CellBoxOf(cell);
            if (!haveRow) {
                rowLeft = box.left;
                rowRight = box.right;
                haveRow = true;
            } else {
                rowLeft = (std::min)(rowLeft, box.left);
                rowRight = (std::max)(rowRight, box.right);
            }
            const float distance = x < box.left ? box.left - x
                                  : x > box.right ? x - box.right
                                                  : 0.0f;
            if (chosen == bestBlock && distance == 0.0f)
                chosen = static_cast<int>(b);
            if (nearest < 0 || distance < nearestDistance) {
                nearest = static_cast<int>(b);
                nearestDistance = distance;
            }
        }
        // Left of the row's first cell is the line-number gutter or the
        // page margin, and right of its last cell is past the table: no
        // cell owns that point, so the hit test answers nothing.
        if (haveRow && (x < rowLeft || x > rowRight)) return UINT32_MAX;
        if (chosen == bestBlock && nearest >= 0) chosen = nearest;
    }

    const auto& bl = blocks_[static_cast<size_t>(chosen)];
    // A point left of the block's own track is the column's margin, not
    // a caret; a table cell owns its whole box, padding included.
    const float track = bl.trackX >= 0.0f ? bl.trackX : bl.x;
    if (!bl.isTableCell && x < track) return UINT32_MAX;

    float hitX = x;
    if (hitX > bl.x + bl.width) hitX = bl.x + bl.width;
    // The point sits in the middle of the chosen line's band, so the
    // block's own hit test cannot drift into a neighbouring line. A cell
    // is entered at the click's own y, clamped to the cell, so a cell
    // with wrapped lines keeps the line the reader pointed at.
    if (bestHeight <= 0.0f) bestHeight = 1.0f;
    const float bandTop = chosen == bestBlock ? bestTop : bl.y;
    float hitY = bandTop + bestHeight * 0.5f;
    if (bl.isTableCell) {
        const float bottom = bl.y + (bl.height > 0.0f ? bl.height : 1.0f);
        hitY = y < bl.y ? bl.y : (y > bottom ? bottom : y);
    }
    return PointToOffsetInBlock(chosen, hitX, hitY);
}

uint32_t LayoutCache::StepRendered(uint32_t offset, bool left) const {
    const uint32_t clamped = NormalizeToRenderedCaret(offset);
    const int blockIndex = BlockForOffset(clamped);
    if (blockIndex < 0) return clamped;
    const auto& bl = blocks_[static_cast<size_t>(blockIndex)];

    // A table cell is a wall: the step stays inside the clicked cell.
    const bool walled = bl.isTableCell;

    // The drawn spans of the block, and of the whole page for the step
    // across a marker gap at a block's edge.
    uint32_t previousEnd = UINT32_MAX;
    uint32_t nextStart = UINT32_MAX;
    uint32_t previousStart = UINT32_MAX;
    uint32_t spanEndAtOffset = UINT32_MAX;
    for (size_t bi = 0; bi < blocks_.size(); ++bi) {
        const auto& other = blocks_[bi];
        if (walled && static_cast<int>(bi) != blockIndex) continue;
        for (size_t i = 0; i < other.u16ToSrc.size(); ++i) {
            const uint32_t start = other.u16ToSrc[i];
            const uint32_t end = i < other.u16ToSrcEnd.size()
                ? other.u16ToSrcEnd[i] : start + 1;
            if (end <= start) continue;
            if (start == clamped) {
                if (spanEndAtOffset == UINT32_MAX || end > spanEndAtOffset)
                    spanEndAtOffset = end;
            }
            if (start < clamped && (previousStart == UINT32_MAX ||
                                    start > previousStart))
                previousStart = start;
            if (end < clamped && (previousEnd == UINT32_MAX || end > previousEnd))
                previousEnd = end;
            if (start > clamped && (nextStart == UINT32_MAX || start < nextStart))
                nextStart = start;
        }
    }

    if (!left) {
        // One step right is the end of the cluster the caret sits at the
        // start of, or the next drawn cluster when it sits at one's end.
        if (spanEndAtOffset != UINT32_MAX) return NormalizeToRenderedCaret(spanEndAtOffset);
        if (nextStart != UINT32_MAX) return NormalizeToRenderedCaret(nextStart);
        return clamped;
    }
    // One step left is the start of the cluster the caret sits at the
    // end of, or the end of the nearest drawn cluster before it.
    if (previousStart != UINT32_MAX) {
        // The cluster that ends at the caret, if any, is the one it
        // steps to the start of; otherwise the nearest start before it.
        return previousStart;
    }
    if (previousEnd != UINT32_MAX) return NormalizeToRenderedCaret(previousEnd);
    return clamped;
}

// --- UTF-8 / UTF-16 conversion helpers ---

// Count UTF-16 code units needed for the first byteOffset bytes of s.
uint32_t Utf8OffsetToUtf16(const std::string& s, uint32_t byteOffset) {
    uint32_t u16 = 0;
    uint32_t i = 0;
    while (i < byteOffset && i < s.size()) {
        unsigned char b = static_cast<unsigned char>(s[i]);
        if (b < 0x80) {
            i += 1;
        } else if ((b & 0xE0) == 0xC0) {
            i += 2;
        } else if ((b & 0xF0) == 0xE0) {
            i += 3;
        } else if ((b & 0xF8) == 0xF0) {
            // Surrogate pair: 4 UTF-8 bytes -> 2 UTF-16 code units.
            i += 4;
            u16++; // account for the extra UTF-16 unit
        } else {
            i += 1;
        }
        u16++;
    }
    return u16;
}

// Convert a UTF-16 code-unit offset back to a UTF-8 byte offset in s.
uint32_t Utf16OffsetToUtf8(const std::string& s, uint32_t u16Offset) {
    uint32_t u16 = 0;
    uint32_t i = 0;
    while (u16 < u16Offset && i < s.size()) {
        unsigned char b = static_cast<unsigned char>(s[i]);
        if (b < 0x80) {
            i += 1;
        } else if ((b & 0xE0) == 0xC0) {
            i += 2;
        } else if ((b & 0xF0) == 0xE0) {
            i += 3;
        } else if ((b & 0xF8) == 0xF0) {
            i += 4;
            u16++; // surrogate pair: 2 UTF-16 units
        } else {
            i += 1;
        }
        u16++;
    }
    return i;
}
