// The DirectWrite engine behind the text seam, plan task 2.2. The runs
// of a paragraph go into one DirectWrite layout with word wrapping,
// the same shape the Core Text twin gives its typesetter, and every
// line answers the runs it holds a slice of. Offsets are answered in
// UTF-8 bytes, the seam's contract unit; the UTF-16 mapping is
// DirectWrite's native position grid.

#include "windows/text_engine_win.h"

#include <dwrite.h>
#include <windows.h>

#include "textlayout.h"
#include "textenc.h"

#include <algorithm>
#include <utility>

namespace platform {
namespace {

// UTF-8 to UTF-16, self contained so no locale can move the answer.
std::wstring ToUtf16(const std::string& text) {
    std::wstring out;
    out.reserve(text.size());
    size_t i = 0;
    while (i < text.size()) {
        unsigned char c = (unsigned char)text[i];
        unsigned int cp = 0;
        size_t extra = 0;
        if (c < 0x80) {
            cp = c;
        } else if ((c & 0xE0) == 0xC0) {
            cp = c & 0x1Fu;
            extra = 1;
        } else if ((c & 0xF0) == 0xE0) {
            cp = c & 0x0Fu;
            extra = 2;
        } else if ((c & 0xF8) == 0xF0) {
            cp = c & 0x07u;
            extra = 3;
        } else {
            cp = 0xFFFDu;  // a stray byte is one replacement character
            extra = 0;
        }
        for (size_t k = 0; k < extra && i + 1 + k < text.size(); ++k) {
            unsigned char cc = (unsigned char)text[i + 1 + k];
            if ((cc & 0xC0) != 0x80) {
                extra = k;
                break;
            }
            cp = (cp << 6) | (cc & 0x3Fu);
        }
        i += 1 + extra;
        if (cp > 0x10FFFFu) cp = 0xFFFDu;
        if (cp < 0x10000u) {
            out.push_back((wchar_t)cp);
        } else {
            cp -= 0x10000u;
            out.push_back((wchar_t)(0xD800u + (cp >> 10)));
            out.push_back((wchar_t)(0xDC00u + (cp & 0x3FFu)));
        }
    }
    return out;
}

// The theme names fonts by role; Windows needs a real family.
std::wstring FamilyFor(const std::string& family) {
    std::string f = family;
    std::transform(f.begin(), f.end(), f.begin(),
                   [](unsigned char c) { return (char)tolower(c); });
    // The theme's own code face. Both the washes behind inline code and
    // the glyphs must name the same family, or the pill is measured in
    // one face and the text drawn in another.
    if (f == "cascadia mono" || f == "cascadia code") return L"Cascadia Mono";
    if (f == "code" || f == "mono" || f == "consolas") return L"Consolas";
    if (f == "serif" || f == "georgia") return L"Georgia";
    return L"Segoe UI";  // body, headings, ui and anything unknown
}

// The theme spells semibold as a family of its own. Runner images and
// stripped installs may lack that face, so ask Segoe UI for weight 600
// instead: the same look, and DirectWrite always has it.
int WeightFor(const FontSpec& font) {
    if (font.bold) return DWRITE_FONT_WEIGHT_BOLD;
    if (font.semibold) return DWRITE_FONT_WEIGHT_SEMI_BOLD;
    std::string f = font.family;
    std::transform(f.begin(), f.end(), f.begin(),
                   [](unsigned char c) { return (char)tolower(c); });
    return f == "segoe ui semibold" ? DWRITE_FONT_WEIGHT_SEMI_BOLD
                                    : DWRITE_FONT_WEIGHT_NORMAL;
}

float WidestLineHeight(const std::vector<GlyphRun>& runs) {
    float h = 0.0f;
    for (const GlyphRun& run : runs) {
        float rh = run.font.size > 0.0f ? run.font.size * 1.5f : 12.0f;
        h = (std::max)(h, rh);
    }
    return h > 0.0f ? h : 12.0f;  // an empty line still needs a height
}


// Maps every UTF-16 code unit of the run's UTF-8 bytes onto the byte
// offset of the character it belongs to, and one past the end onto the
// total length: the unit contract of the seam's hit test, answered in
// the bytes of run.text. A low surrogate names its pair's lead byte.
std::vector<uint32_t> U16ToByte(const std::string& text) {
    std::vector<uint32_t> map;
    map.reserve(text.size() + 1);
    size_t i = 0;
    while (i < text.size()) {
        const unsigned char c = (unsigned char)text[i];
        size_t len = 1;
        if ((c & 0xE0) == 0xC0) len = 2;
        else if ((c & 0xF0) == 0xE0) len = 3;
        else if ((c & 0xF8) == 0xF0) len = 4;
        const uint32_t lead = (uint32_t)i;
        for (size_t k = 0; k < len; ++k) map.push_back(lead);
        i += len;
    }
    map.push_back((uint32_t)text.size());
    return map;
}

}  // namespace

DWriteEngine::DWriteEngine() {
    if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED,
                                   __uuidof(IDWriteFactory),
                                   reinterpret_cast<IUnknown**>(&factory_)))) {
        factory_ = nullptr;  // every later call degrades to empty text
    }
}

DWriteEngine::~DWriteEngine() {
    for (auto& entry : formats_) {
        if (entry.second) entry.second->Release();
    }
    for (auto& entry : blockFormats_) {
        if (entry.second) entry.second->Release();
    }
    for (auto& entry : measureFormats_) {
        if (entry.second) entry.second->Release();
    }
    if (factory_) factory_->Release();
}

void DWriteEngine::BeginLayout() {
    // Formats stay cached; DirectWrite layouts are created fresh per
    // measure, so there is no state to reset.
}

float DWriteEngine::LineHeight(const FontSpec& font) const {
    return font.size > 0.0f ? font.size * 1.5f : 12.0f;
}

bool DWriteEngine::FontBox(const FontSpec& font, float* natural,
                           float* ascent) const {
    if (!factory_ || font.family.empty() || !(font.size > 0.0f)) return false;
    IDWriteFontCollection* coll = nullptr;
    if (FAILED(factory_->GetSystemFontCollection(&coll, FALSE)) || !coll) {
        return false;
    }
    // The walk the renderer used to do itself: the family by name, its
    // face at the weight and slant the spec names, then the face's own
    // metrics scaled from design units to the spec's size.
    const std::wstring family = ToUtf16(font.family);
    UINT32 index = 0;
    BOOL exists = FALSE;
    if (FAILED(coll->FindFamilyName(family.c_str(), &index, &exists)) ||
        !exists) {
        coll->Release();
        return false;
    }
    IDWriteFontFamily* found = nullptr;
    if (FAILED(coll->GetFontFamily(index, &found)) || !found) {
        coll->Release();
        return false;
    }
    IDWriteFont* face = nullptr;
    const bool ok = SUCCEEDED(found->GetFirstMatchingFont(
        static_cast<DWRITE_FONT_WEIGHT>(WeightFor(font)),
        DWRITE_FONT_STRETCH_NORMAL,
        font.italic ? DWRITE_FONT_STYLE_ITALIC : DWRITE_FONT_STYLE_NORMAL,
        &face)) && face;
    bool answered = false;
    if (ok) {
        DWRITE_FONT_METRICS metrics = {};
        face->GetMetrics(&metrics);
        const float units =
            static_cast<float>(metrics.ascent + metrics.descent +
                               metrics.lineGap);
        const float design = static_cast<float>(metrics.designUnitsPerEm);
        if (design > 0.0f && units > 0.0f) {
            if (natural) *natural = font.size * units / design;
            if (ascent) {
                *ascent = font.size * static_cast<float>(metrics.ascent) /
                          design;
            }
            answered = true;
        }
        face->Release();
    }
    found->Release();
    coll->Release();
    return answered;
}

std::vector<std::string> DWriteEngine::FontFamilies() const {
    std::vector<std::string> names;
    if (!factory_) return names;
    IDWriteFontCollection* coll = nullptr;
    if (FAILED(factory_->GetSystemFontCollection(&coll, FALSE)) || !coll) {
        return names;
    }
    const UINT32 count = coll->GetFontFamilyCount();
    names.reserve(count);
    for (UINT32 i = 0; i < count; ++i) {
        IDWriteFontFamily* family = nullptr;
        if (FAILED(coll->GetFontFamily(i, &family)) || !family) continue;
        IDWriteLocalizedStrings* strings = nullptr;
        if (SUCCEEDED(family->GetFamilyNames(&strings)) && strings) {
            UINT32 index = 0;
            BOOL exists = FALSE;
            if (FAILED(strings->FindLocaleName(L"en-us", &index, &exists)) ||
                !exists) {
                index = 0;
            }
            UINT32 length = 0;
            if (SUCCEEDED(strings->GetStringLength(index, &length)) &&
                length > 0) {
                std::vector<wchar_t> buffer(static_cast<size_t>(length) + 1,
                                            L'\0');
                if (SUCCEEDED(strings->GetString(index, buffer.data(),
                                                 length + 1))) {
                    names.push_back(textenc::WideToUtf8(
                        std::wstring(buffer.data(), length)));
                }
            }
            strings->Release();
        }
        family->Release();
    }
    coll->Release();
    std::sort(names.begin(), names.end());
    names.erase(std::unique(names.begin(), names.end()), names.end());
    return names;
}

DWriteTextLayout::DWriteTextLayout(IDWriteTextLayout* layout, float width,
                                   float height,
                                   std::vector<ColorSpan> colorSpans)
    : layout_(layout), width_(width), height_(height),
      colorSpans_(std::move(colorSpans)) {
    if (layout_) layout_->AddRef();
}

DWriteTextLayout::~DWriteTextLayout() {
    if (layout_) layout_->Release();
}

// The caret's questions. textlayout:: holds the DirectWrite queries the
// shared layout cache has always asked, and this block is the one that
// owns the object they need, so the answers pass straight through. The
// seam's caller sees a handle and never the IDWriteTextLayout behind it.

uint32_t DWriteTextLayout::LineCount() const {
    return textlayout::LineCount(layout_);
}

float DWriteTextLayout::LineHeightAt(uint32_t lineIndex) const {
    return textlayout::LineHeight(layout_, lineIndex);
}

bool DWriteTextLayout::LineTextRange(uint32_t lineIndex, float layoutWidth,
                                     uint32_t* outStart,
                                     uint32_t* outEnd) const {
    return textlayout::LineTextRange(layout_, lineIndex, layoutWidth, outStart,
                                     outEnd);
}

TextHit DWriteTextLayout::HitTestPoint(float x, float y) const {
    const textlayout::Hit answer =
        textlayout::HitTestPoint(layout_, x, y, nullptr);
    TextHit hit;
    hit.textPosition = answer.textPosition;
    hit.height = answer.height;
    hit.trailing = answer.trailing;
    hit.inside = answer.inside;
    return hit;
}

TextHit DWriteTextLayout::CaretAtOffset(uint32_t textPosition) const {
    textPosition = SnapCaretOffset(textPosition);
    float x = 0.0f;
    float y = 0.0f;
    const textlayout::Hit answer =
        textlayout::HitTestTextPosition(layout_, textPosition, &x, &y);
    TextHit hit;
    hit.textPosition = answer.textPosition;
    hit.x = x;
    hit.y = y;
    hit.height = answer.height;
    hit.inside = true;
    return hit;
}

uint32_t DWriteTextLayout::SnapCaretOffset(uint32_t textPosition) const {
    if (!layout_) return textPosition;
    UINT32 count = 0;
    if (FAILED(layout_->GetClusterMetrics(nullptr, 0, &count))) return textPosition;
    if (count == 0) return textPosition;
    std::vector<DWRITE_CLUSTER_METRICS> clusters(count);
    UINT32 actual = 0;
    if (FAILED(layout_->GetClusterMetrics(clusters.data(), count, &actual)) || actual == 0)
        return textPosition;
    UINT32 start = 0;
    for (UINT32 i = 0; i < actual; ++i) {
        const UINT32 end = start + clusters[i].length;
        if (textPosition > start && textPosition < end)
            return start;
        start = end;
    }
    return textPosition;
}

TextLayoutHandle DWriteEngine::BuildLayout(
        const std::vector<GlyphRun>& runs, float maxWidth, TextAlign align) {
    // The fallback is the seam's portable block over the lines
    // MeasureWrapped answers, so a factory that will not build the layout
    // still leaves the caller something to draw.
    const auto fallback = [&]() {
        return TextEngine::BuildLayout(runs, maxWidth, align);
    };
    if (!factory_ || runs.empty() || !(maxWidth > 0.0f)) return fallback();

    // The paragraph: every run's text, and the run's own UTF-16 range so
    // its face and its decorations land on exactly its characters.
    struct Span {
        UINT32 start;
        UINT32 length;
        size_t run;
    };
    std::vector<Span> spans;
    std::vector<DWriteTextLayout::ColorSpan> colorSpans;
    std::wstring text;
    for (size_t r = 0; r < runs.size(); ++r) {
        const std::wstring part = ToUtf16(runs[r].text);
        spans.push_back(Span{(UINT32)text.size(), (UINT32)part.size(), r});
        if (!part.empty()) {
            DWriteTextLayout::ColorSpan ink;
            ink.start = (UINT32)text.size();
            ink.length = (UINT32)part.size();
            ink.color = runs[r].color;
            colorSpans.push_back(ink);
        }
        text += part;
    }
    if (text.empty()) return fallback();

    // The first run with text owns the base format; every run dresses its
    // own span, the same order MeasureWrapped applies.
    size_t base = 0;
    while (base < runs.size() && runs[base].text.empty()) ++base;
    IDWriteTextFormat* format =
        base < runs.size() ? FormatFor(runs[base].font) : nullptr;
    if (!format) return fallback();

    IDWriteTextLayout* layout = nullptr;
    if (FAILED(factory_->CreateTextLayout(text.c_str(), (UINT32)text.size(),
                                          format, maxWidth, 100000.0f,
                                          &layout)) ||
        !layout) {
        return fallback();
    }
    layout->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);
    switch (align) {
        case TextAlign::Center:
            layout->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
            break;
        case TextAlign::Right:
            layout->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_TRAILING);
            break;
        case TextAlign::Left:
            layout->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
            break;
    }
    for (const Span& span : spans) {
        if (span.length == 0) continue;
        const GlyphRun& run = runs[span.run];
        const DWRITE_TEXT_RANGE range = {span.start, span.length};
        const std::wstring family = FamilyFor(run.font.family);
        layout->SetFontFamilyName(family.c_str(), range);
        layout->SetFontSize(run.font.size > 0.0f ? run.font.size : 14.0f,
                            range);
        if (WeightFor(run.font) != DWRITE_FONT_WEIGHT_NORMAL)
            layout->SetFontWeight(
                static_cast<DWRITE_FONT_WEIGHT>(WeightFor(run.font)), range);
        if (run.font.italic)
            layout->SetFontStyle(DWRITE_FONT_STYLE_ITALIC, range);
        if (run.underline) layout->SetUnderline(TRUE, range);
        if (run.strike) layout->SetStrikethrough(TRUE, range);
    }

    DWRITE_TEXT_METRICS metrics = {};
    if (FAILED(layout->GetMetrics(&metrics))) {
        layout->Release();
        return fallback();
    }
    // The column is the width the caller asked for, even when the words
    // stop short of it: the alignment is measured against the column, and
    // that is the box the target clips the block to.
    const float height = metrics.height > 0.0f ? metrics.height : 0.0f;
    return std::make_shared<DWriteTextLayout>(layout, maxWidth, height,
                                              std::move(colorSpans));
}

// The seam's own constructors for a caret block. Both live here because
// only this adapter can name the type the block wraps.

TextLayoutHandle AdoptTextLayout(IDWriteTextLayout* layout, float width,
                                 float height) {
    if (!layout) return nullptr;
    return std::make_shared<DWriteTextLayout>(
        layout, width, height, std::vector<DWriteTextLayout::ColorSpan>{});
}

TextLayoutHandle MakeTextLayout(IDWriteFactory* factory,
                                const std::u16string& text,
                                IDWriteTextFormat* format, float maxWidth,
                                const std::vector<TextRangeStyle>& styles,
                                TextAlign align) {
    if (!factory || !format || !(maxWidth > 0.0f)) {
        return nullptr;
    }
    IDWriteTextLayout* layout = nullptr;
    if (FAILED(factory->CreateTextLayout(
            reinterpret_cast<const WCHAR*>(text.data()),
            static_cast<UINT32>(text.size()), format, maxWidth, 1.0e9f,
            &layout)) ||
        !layout) {
        return nullptr;
    }
    switch (align) {
        case TextAlign::Center:
            layout->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
            break;
        case TextAlign::Right:
            layout->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_TRAILING);
            break;
        case TextAlign::Left:
            break;  // DirectWrite's own default
    }
    for (const TextRangeStyle& style : styles) {
        if (style.length == 0) continue;
        const DWRITE_TEXT_RANGE range = {style.start, style.length};
        if (style.weight > 0) {
            layout->SetFontWeight(
                static_cast<DWRITE_FONT_WEIGHT>(style.weight), range);
        }
        if (style.italic) {
            layout->SetFontStyle(DWRITE_FONT_STYLE_ITALIC, range);
        }
        if (!style.family.empty()) {
            const std::wstring family = textenc::Utf8ToWide(style.family);
            layout->SetFontFamilyName(family.c_str(), range);
        }
        if (style.size > 0.0f) layout->SetFontSize(style.size, range);
        if (style.underline) layout->SetUnderline(TRUE, range);
        if (style.strike) layout->SetStrikethrough(TRUE, range);
    }
    DWRITE_TEXT_METRICS metrics = {};
    if (FAILED(layout->GetMetrics(&metrics))) {
        layout->Release();
        return nullptr;
    }
    const float height = metrics.height > 0.0f ? metrics.height : 0.0f;
    // The column is the width the caller asked for, the box the alignment
    // and the clip are measured against, the same answer BuildLayout gives.
    TextLayoutHandle handle = std::make_shared<DWriteTextLayout>(
        layout, maxWidth, height, std::vector<DWriteTextLayout::ColorSpan>{});
    layout->Release();
    return handle;
}

IDWriteTextFormat* DWriteEngine::BlockFormatFor(
    const BlockStyle& style) const {
    if (!factory_) return nullptr;
    // The requested family, not the theme's mapping: these formats are
    // the roles the renderer used to create itself, and a missing face
    // has always been DirectWrite's silent substitution.
    const std::wstring family = ToUtf16(style.font.family);
    const float size = style.font.size > 0.0f ? style.font.size : 14.0f;
    const int weight = WeightFor(style.font);
    const int slant = style.font.italic ? 1 : 0;
    const int wrap = style.wholeWordWrap ? 1 : 0;
    const BlockFormatKey key(family, size, weight, slant, wrap,
                             style.lineHeightEm);
    auto it = blockFormats_.find(key);
    if (it != blockFormats_.end()) return it->second;
    IDWriteTextFormat* format = nullptr;
    if (FAILED(factory_->CreateTextFormat(
            family.c_str(), nullptr,
            static_cast<DWRITE_FONT_WEIGHT>(weight),
            slant ? DWRITE_FONT_STYLE_ITALIC : DWRITE_FONT_STYLE_NORMAL,
            DWRITE_FONT_STRETCH_NORMAL, size, L"", &format))) {
        format = nullptr;
    }
    if (format) {
        format->SetWordWrapping(wrap ? DWRITE_WORD_WRAPPING_WHOLE_WORD
                                     : DWRITE_WORD_WRAPPING_WRAP);
        format->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
        if (style.lineHeightEm > 0.0f) {
            // The CSS line box: the box is lineHeightEm times the size,
            // and the glyphs are centred in it with half leading.
            float natural = 0.0f;
            float ascent = 0.0f;
            if (FontBox(style.font, &natural, &ascent) && natural > 0.0f) {
                const float height = style.lineHeightEm * size;
                const float baseline = (height - natural) * 0.5f + ascent;
                format->SetLineSpacing(DWRITE_LINE_SPACING_METHOD_UNIFORM,
                                       height, baseline);
            }
        }
    }
    blockFormats_[key] = format;
    return format;
}

IDWriteTextFormat* DWriteEngine::MeasureFormatFor(
    const FontSpec& font, const LineBox& box) const {
    if (!factory_) return nullptr;
    const std::wstring family = ToUtf16(font.family);
    const float size = font.size > 0.0f ? font.size : 14.0f;
    const MeasureFormatKey key(family, size, box.heightEm, box.baselineEm);
    auto it = measureFormats_.find(key);
    if (it != measureFormats_.end()) return it->second;
    IDWriteTextFormat* format = nullptr;
    if (FAILED(factory_->CreateTextFormat(
            family.c_str(), nullptr, DWRITE_FONT_WEIGHT_REGULAR,
            DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, size, L"",
            &format))) {
        format = nullptr;
    }
    if (format && box.heightEm > 0.0f) {
        // The diagram label box: proportional spacing, the pair the
        // diagram measure format has always set.
        format->SetLineSpacing(DWRITE_LINE_SPACING_METHOD_PROPORTIONAL,
                               box.heightEm, box.baselineEm);
    }
    measureFormats_[key] = format;
    return format;
}

TextMeasure DWriteEngine::MeasureText(const std::string& text,
                                      const FontSpec& font, float maxWidth,
                                      const LineBox& box) {
    TextMeasure out;
    if (!factory_ || text.empty()) return out;
    IDWriteTextFormat* format = MeasureFormatFor(font, box);
    if (!format) return out;
    const std::wstring wide = ToUtf16(text);
    if (wide.empty() && !text.empty()) return out;
    IDWriteTextLayout* layout = nullptr;
    if (FAILED(factory_->CreateTextLayout(
            wide.c_str(), static_cast<UINT32>(wide.size()), format,
            maxWidth > 0.0f ? maxWidth : 1.0e6f, 1.0e6f, &layout)) ||
        !layout) {
        return out;
    }
    DWRITE_TEXT_METRICS metrics = {};
    if (SUCCEEDED(layout->GetMetrics(&metrics))) {
        out.width = metrics.widthIncludingTrailingWhitespace;
        out.height = metrics.height;
    }
    layout->Release();
    return out;
}

TextLayoutHandle DWriteEngine::BuildBlock(
    const std::u16string& text, const std::vector<TextRangeStyle>& styles,
    const BlockStyle& style) {
    // An empty text is a legal block: the old per role layout accepted it
    // and answered a zero height, and a table cell or an empty fence
    // reaches this with no text at all.
    if (!factory_ || !(style.maxWidth > 0.0f)) return nullptr;
    IDWriteTextFormat* format = BlockFormatFor(style);
    if (!format) return nullptr;
    IDWriteTextLayout* layout = nullptr;
    if (FAILED(factory_->CreateTextLayout(
            reinterpret_cast<const WCHAR*>(text.data()),
            static_cast<UINT32>(text.size()), format, style.maxWidth, 1.0e9f,
            &layout)) ||
        !layout) {
        return nullptr;
    }
    switch (style.align) {
        case TextAlign::Center:
            layout->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
            break;
        case TextAlign::Right:
            layout->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_TRAILING);
            break;
        case TextAlign::Left:
            break;  // DirectWrite's own default
    }
    for (const TextRangeStyle& span : styles) {
        if (span.length == 0) continue;
        const DWRITE_TEXT_RANGE range = {span.start, span.length};
        if (span.weight > 0) {
            layout->SetFontWeight(
                static_cast<DWRITE_FONT_WEIGHT>(span.weight), range);
        }
        if (span.italic) layout->SetFontStyle(DWRITE_FONT_STYLE_ITALIC, range);
        if (!span.family.empty()) {
            const std::wstring family = textenc::Utf8ToWide(span.family);
            layout->SetFontFamilyName(family.c_str(), range);
        }
        if (span.size > 0.0f) layout->SetFontSize(span.size, range);
        if (span.underline) layout->SetUnderline(TRUE, range);
        if (span.strike) layout->SetStrikethrough(TRUE, range);
    }
    DWRITE_TEXT_METRICS metrics = {};
    if (FAILED(layout->GetMetrics(&metrics))) {
        layout->Release();
        return nullptr;
    }
    const float height = metrics.height > 0.0f ? metrics.height : 0.0f;
    // The column is the width the caller asked for, the box the alignment
    // and the clip are measured against, the same answer BuildLayout gives.
    TextLayoutHandle handle = std::make_shared<DWriteTextLayout>(
        layout, style.maxWidth, height,
        std::vector<DWriteTextLayout::ColorSpan>{});
    layout->Release();
    return handle;
}

IDWriteTextFormat* DWriteEngine::FormatFor(const FontSpec& font) const {
    if (!factory_) return nullptr;
    const std::wstring family = FamilyFor(font.family);
    const float size = font.size > 0.0f ? font.size : 14.0f;
    // Weight and slant belong to the format, or a bold run is measured
    // regular and drawn wider than the room it was given.
    const int weight = WeightFor(font);
    const int style = font.italic ? DWRITE_FONT_STYLE_ITALIC
                                  : DWRITE_FONT_STYLE_NORMAL;
    const FormatKey key(family, size, weight, style);
    auto it = formats_.find(key);
    if (it != formats_.end()) return it->second;
    IDWriteTextFormat* format = nullptr;
    if (FAILED(factory_->CreateTextFormat(family.c_str(), nullptr,
                                          static_cast<DWRITE_FONT_WEIGHT>(weight),
                                          static_cast<DWRITE_FONT_STYLE>(style),
                                          DWRITE_FONT_STRETCH_NORMAL,
                                          size, L"",
                                          &format))) {
        format = nullptr;
    }
    if (format) {
        format->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        format->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
    }
    formats_[key] = format;
    return format;
}

float DWriteEngine::MeasureRun(const GlyphRun& run,
                               float maxWidth) const {
    IDWriteTextFormat* format = FormatFor(run.font);
    if (!format || run.text.empty()) return 0.0f;
    const std::wstring text = ToUtf16(run.text);
    IDWriteTextLayout* layout = nullptr;
    if (FAILED(factory_->CreateTextLayout(
            text.c_str(), (UINT32)text.size(), format,
            maxWidth > 0.0f ? maxWidth : 100000.0f, 1000.0f, &layout))) {
        return 0.0f;
    }
    DWRITE_TEXT_METRICS metrics = {};
    float width = 0.0f;
    if (SUCCEEDED(layout->GetMetrics(&metrics))) {
        width = metrics.width;
    }
    layout->Release();
    return width;
}

float DWriteEngine::PositionInRun(const GlyphRun& run, float maxWidth,
                                  uint32_t utf16Offset) const {
    IDWriteTextFormat* format = FormatFor(run.font);
    if (!format || run.text.empty()) return 0.0f;
    const std::wstring text = ToUtf16(run.text);
    if (utf16Offset > text.size()) utf16Offset = (uint32_t)text.size();
    IDWriteTextLayout* layout = nullptr;
    if (FAILED(factory_->CreateTextLayout(
            text.c_str(), (UINT32)text.size(), format,
            maxWidth > 0.0f ? maxWidth : 100000.0f, 1000.0f, &layout))) {
        return 0.0f;
    }
    float x = 0.0f;
    float y = 0.0f;
    DWRITE_HIT_TEST_METRICS hit = {};
    if (FAILED(layout->HitTestTextPosition(utf16Offset, false,
                                           &x, &y, &hit))) {
        x = 0.0f;
    }
    layout->Release();
    return x;
}

float DWriteEngine::MeasureRunTrailing(const GlyphRun& run,
                                       float maxWidth) const {
    // The advance the run costs its line, trailing spaces included:
    // DWRITE_TEXT_METRICS.width stops before trailing whitespace, and
    // a composer that adds that trimmed width moves the next run
    // right on top of where the spaces should carry it, gluing words.
    IDWriteTextFormat* format = FormatFor(run.font);
    if (!format || run.text.empty()) return 0.0f;
    const std::wstring text = ToUtf16(run.text);
    IDWriteTextLayout* layout = nullptr;
    if (FAILED(factory_->CreateTextLayout(
            text.c_str(), (UINT32)text.size(), format,
            maxWidth > 0.0f ? maxWidth : 100000.0f, 1000.0f, &layout))) {
        return 0.0f;
    }
    DWRITE_TEXT_METRICS metrics = {};
    float width = 0.0f;
    if (SUCCEEDED(layout->GetMetrics(&metrics))) {
        width = metrics.widthIncludingTrailingWhitespace;
    }
    layout->Release();
    return width;
}

std::vector<TextLine> DWriteEngine::MeasureWrapped(
        const std::vector<GlyphRun>& runs,
        float maxWidth, float lineSpacing) {
    (void)lineSpacing;  // spacing rides LayoutMetrics, not the engine
    // One layout over the whole run list, the shape the Core Text
    // twin gives its typesetter: the words wrap at the width inside
    // the engine, a run shows a slice on every line it lands on, and
    // the break bytes stay with the line they end so the byte account
    // survives the wrap. If the account ever fails, the answer falls
    // back to the old run-glide composition, which never loses a
    // byte, and the mismatch shows up as drift to referee.
    const auto glideCompose = [&]() {
        std::vector<TextLine> out;
        TextLine line;
        line.height = WidestLineHeight(runs);
        float x = 0.0f;
        for (const GlyphRun& run : runs) {
            const float w = MeasureRunTrailing(run, maxWidth);
            // A run never breaks inside itself; a full run moves to
            // the next line when it no longer fits, and a first run
            // stays on the line even when too wide, the shared wrap
            // rule.
            if (maxWidth > 0.0f && x > 0.0f && x + w > maxWidth) {
                line.width = x;
                line.measuredKey = ++nextKey_;
                out.push_back(std::move(line));
                line = TextLine();
                line.height = WidestLineHeight(runs);
                x = 0.0f;
            }
            GlyphRun onLine = run;
            onLine.x = x;
            x += w;
            line.runs.push_back(std::move(onLine));
        }
        line.width = x;
        if (line.runs.empty() || x > 0.0f) {
            line.measuredKey = ++nextKey_;
            out.push_back(std::move(line));
        }
        if (out.empty()) {
            line = TextLine();
            line.height = WidestLineHeight(runs);
            line.measuredKey = ++nextKey_;
            out.push_back(std::move(line));
        }
        return out;
    };

    // The spans: one per run, in order, with the run's own UTF-16 to
    // byte map so a slice can name its source bytes.
    struct Span {
        size_t runIndex;
        UINT32 u16Start;
        UINT32 u16Length;
        std::vector<uint32_t> u16ToByte;
    };
    std::vector<Span> spans;
    std::wstring text;
    size_t byteTotal = 0;
    for (size_t r = 0; r < runs.size(); ++r) {
        Span span;
        span.runIndex = r;
        span.u16Start = (UINT32)text.size();
        span.u16ToByte = U16ToByte(runs[r].text);
        const std::wstring part = ToUtf16(runs[r].text);
        span.u16Length = (UINT32)part.size();
        text += part;
        byteTotal += runs[r].text.size();
        spans.push_back(std::move(span));
    }
    if (!factory_ || spans.empty() || text.empty() || byteTotal == 0) {
        TextLine line;
        line.height = WidestLineHeight(runs);
        std::vector<TextLine> out;
        out.push_back(std::move(line));
        return out;
    }

    // The first run with text owns the base format; every run dresses
    // its own span with its family, size, weight and decorations.
    size_t base = 0;
    while (base < runs.size() && runs[base].text.empty()) ++base;
    IDWriteTextFormat* format = base < runs.size()
        ? FormatFor(runs[base].font) : nullptr;
    IDWriteTextLayout* layout = nullptr;
    const bool wrap = maxWidth > 0.0f;
    if (!format || FAILED(factory_->CreateTextLayout(
            text.c_str(), (UINT32)text.size(), format,
            wrap ? maxWidth : 100000.0f, 100000.0f, &layout)) || !layout) {
        return glideCompose();
    }
    layout->SetWordWrapping(wrap ? DWRITE_WORD_WRAPPING_WRAP
                                 : DWRITE_WORD_WRAPPING_NO_WRAP);
    for (size_t r = 0; r < runs.size(); ++r) {
        if (runs[r].text.empty()) continue;
        const DWRITE_TEXT_RANGE range = {spans[r].u16Start,
                                         spans[r].u16Length};
        const std::wstring family = FamilyFor(runs[r].font.family);
        layout->SetFontFamilyName(family.c_str(), range);
        layout->SetFontSize(
            runs[r].font.size > 0.0f ? runs[r].font.size : 14.0f, range);
        if (WeightFor(runs[r].font) != DWRITE_FONT_WEIGHT_NORMAL)
            layout->SetFontWeight(
                static_cast<DWRITE_FONT_WEIGHT>(WeightFor(runs[r].font)),
                range);
        if (runs[r].font.italic)
            layout->SetFontStyle(DWRITE_FONT_STYLE_ITALIC, range);
        if (runs[r].underline) layout->SetUnderline(TRUE, range);
        if (runs[r].strike) layout->SetStrikethrough(TRUE, range);
    }

    // The lines DirectWrite broke, sliced back onto the runs.
    UINT32 lineCount = 0;
    if (FAILED(layout->GetLineMetrics(nullptr, 0, &lineCount)) ||
        lineCount == 0) {
        layout->Release();
        return glideCompose();
    }
    std::vector<DWRITE_LINE_METRICS> lineMetrics(lineCount);
    UINT32 got = 0;
    if (FAILED(layout->GetLineMetrics(lineMetrics.data(), lineCount, &got)) ||
        got == 0) {
        layout->Release();
        return glideCompose();
    }
    lineMetrics.resize(got);

    std::vector<TextLine> lines;
    UINT32 cursor = 0;  // the UTF-16 index the current line starts at
    size_t slicedBytes = 0;
    for (const DWRITE_LINE_METRICS& m : lineMetrics) {
        // DirectWrite's length stops before the line's tail: the
        // trailing whitespace and the newline bytes come named by
        // their own counts. Whichever way the SDK tallies the
        // newline inside the whitespace tail, the whole tail is
        // charged once, never twice, because the byte account must
        // land every tail code unit in exactly one slice, the same
        // piece the fake keeps them with. The wrap spaces that word
        // wrapping breaks at are tail: they ride the line that ends.
        const UINT32 tail =
            (m.trailingWhitespaceLength >= m.newlineLength)
                ? m.trailingWhitespaceLength
                : (m.trailingWhitespaceLength + m.newlineLength);
        const UINT32 start = cursor;
        const UINT32 end = start + m.length + tail;
        cursor = end;
        TextLine out;
        out.height = m.height > 0.0f ? m.height : WidestLineHeight(runs);
        out.ascent = m.baseline;
        float lastX = 0.0f;
        for (const Span& span : spans) {
            const UINT32 rs = span.u16Start;
            const UINT32 re = rs + span.u16Length;
            if (re <= start) continue;
            if (rs >= end) break;
            const UINT32 a = rs > start ? rs : start;
            const UINT32 b = re < end ? re : end;
            if (b <= a) continue;
            GlyphRun slice = runs[span.runIndex];
            const UINT32 byteA = span.u16ToByte[a - rs];
            const UINT32 byteB = span.u16ToByte[b - rs];
            slice.text = slice.text.substr(byteA, byteB - byteA);
            float hx = 0.0f;
            float hy = 0.0f;
            DWRITE_HIT_TEST_METRICS hit = {};
            if (FAILED(layout->HitTestTextPosition(a, false, &hx, &hy,
                                                   &hit))) {
                hx = lastX;
            }
            slice.x = hx;
            out.runs.push_back(std::move(slice));
            lastX = hx;
            slicedBytes += byteB - byteA;
        }
        if (!out.runs.empty()) {
            const GlyphRun& last = out.runs.back();
            out.width = last.x + MeasureRun(last, 100000.0f);
        }
        out.measuredKey = ++nextKey_;
        lines.push_back(std::move(out));
    }
    layout->Release();
    if (slicedBytes != byteTotal) return glideCompose();
    return lines;
}

uint32_t DWriteEngine::HitTestOffset(const TextLine& line, float x,
                                     bool* outTrailing) const {
    if (outTrailing) *outTrailing = false;
    // Walk the runs with DirectWrite's own positions: every run
    // starts at run.x, and the end of a run is the start plus the
    // advance width DirectWrite measured for its text. Offsets are
    // answered in UTF-8 bytes, the seam's contract unit.
    uint32_t seenBytes = 0;
    for (const GlyphRun& run : line.runs) {
        const std::wstring text = ToUtf16(run.text);
        if (text.empty()) continue;
        const float runStart = run.x;
        const float runWidth = MeasureRun(run, 100000.0f);
        if (x < runStart + runWidth) {
            // Find the code unit whose position first reaches x, then
            // name it in bytes through the mapping above.
            const std::vector<uint32_t> u16ToByte =
                U16ToByte(run.text);
            float prev = runStart;
            for (uint32_t u = 1; u <= text.size(); ++u) {
                const float pos = runStart + PositionInRun(run,
                                                            100000.0f, u);
                if (pos >= x) {
                    if (outTrailing)
                        *outTrailing = (x - prev) > ((pos - prev) * 0.5f);
                    return seenBytes + u16ToByte[u];
                }
                prev = pos;
            }
            return seenBytes + (uint32_t)run.text.size();
        }
        seenBytes += (uint32_t)run.text.size();
    }
    return seenBytes;
}

Rect DWriteEngine::OffsetToRect(const TextLine& line,
                                uint32_t offset) const {
    Rect rect;
    rect.height = line.height;
    // The offset names a byte in run.text. Find the run, then the
    // code unit whose byte the offset is, and answer its position.
    uint32_t seenBytes = 0;
    for (const GlyphRun& run : line.runs) {
        if (offset < seenBytes + run.text.size()) {
            const std::vector<uint32_t> u16ToByte =
                U16ToByte(run.text);
            for (uint32_t u = 0; u + 1 < u16ToByte.size(); ++u) {
                if (u16ToByte[u] > offset - seenBytes) break;
                if (u + 1 == u16ToByte.size() - 1 ||
                    u16ToByte[u + 1] > offset - seenBytes) {
                    const float inside = PositionInRun(run, 100000.0f, u);
                    rect.x = run.x + inside;
                    rect.width = 1.0f;  // a caret's sliver
                    return rect;
                }
            }
        }
        seenBytes += (uint32_t)run.text.size();
    }
    // At or past the end: the trailing edge of the last run.
    float endX = 0.0f;
    for (const GlyphRun& run : line.runs) {
        endX = run.x + MeasureRun(run, 100000.0f);
    }
    rect.x = endX;
    rect.width = 1.0f;
    return rect;
}

}  // namespace platform
