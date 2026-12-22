#pragma once

// All layout spacing, font sizes, and colors live here as named tokens.
// Both Measure and Render read from LayoutMetrics so the two passes
// can never drift apart. Create one via ComputeMetrics(zoom).
//
// The file is shared between the Windows and the macOS build. The
// Windows build hands the palette straight to Direct2D and the font
// names straight to DirectWrite, so on Windows ThemeColor is
// D2D1_COLOR_F and ThemeFontName is a wide string. Elsewhere the same
// names refer to a plain 4-float RGBA struct and a UTF-8 string, so no
// macOS translation unit has to include <d2d1.h>.

#include "markdown_style.h"
#include "thememode.h"
#include "theme_aliases.h"

#ifdef _WIN32
#include <d2d1.h>
#include <string>
#else
#include <cstdint>
#include <string>
#endif

// A colour in the palette.
//
// On Windows this is D2D1_COLOR_F, so a palette entry can be passed
// straight to ID2D1RenderTarget::CreateSolidColorBrush. Everywhere else
// it is the same four floats under the same names.
#ifdef _WIN32
using ThemeColor = D2D1_COLOR_F;
#else
struct ThemeColor {
    float r;
    float g;
    float b;
    float a;
};
#endif

// A font family name.
//
// On Windows this is a wide string, which is what
// IDWriteFactory::CreateTextFormat expects. Everywhere else it is a
// UTF-8 string, which the Core Text layer converts when it builds a
// CTFont.
#ifdef _WIN32
using ThemeFontName = const wchar_t*;
#else
using ThemeFontName = std::string;
#endif

// Build a colour from a 0xRRGGBB value with the given alpha.
inline ThemeColor MakeColor(uint32_t rgb, float alpha = 1.0f) {
#ifdef _WIN32
    return D2D1::ColorF(rgb, alpha);
#else
    ThemeColor c;
    c.r = static_cast<float>((rgb >> 16) & 0xFF) / 255.0f;
    c.g = static_cast<float>((rgb >> 8) & 0xFF) / 255.0f;
    c.b = static_cast<float>(rgb & 0xFF) / 255.0f;
    c.a = alpha;
    return c;
#endif
}

// A palette colour as a 0xRRGGBB value, for the places that speak a
// plain integer: the SVG transform, which rewrites markup, and any
// token that has to cross a seam that carries no float colours.
//
// The mapping is theme::Rgb24Of (src/theme_aliases.h), which has no
// platform type, so portable code can ask for it without a ThemeColor.
// This wrapper is the theme's own spelling and stays as it was.
inline uint32_t Rgb24(const ThemeColor& c) {
    return theme::Rgb24Of(c.r, c.g, c.b);
}

// A theme font name as UTF-8, which is the form the text seam's
// FontSpec family carries. The conversion is theme::FamilyUtf8
// (src/theme_aliases.h): a pass-through on the UTF-8 alias and the
// shared wide conversion on the wide one.
inline std::string ThemeFamilyUtf8(const ThemeFontName& name) {
    return theme::FamilyUtf8(name);
}


// The default font family names. Both platforms ask for the same
// faces. The mac engine draws these names with the platform's own
// system faces and keeps the bundled metric compatible stand-ins
// (Selawik for Segoe UI, Cascadia Mono) for a comparison or a future
// setting, so a document can still be laid out the same way on both
// systems.
#ifdef _WIN32
#define THEME_BODY_FONT L"Segoe UI"
#define THEME_CODE_FONT L"Cascadia Mono"
#else
#define THEME_BODY_FONT "Segoe UI"
// The family the heading runs ask for. The Windows build draws
// headings with the semibold weight of the body face; the mac
// build spells that intent as this name, which its engine maps
// onto the system face's semibold weight.
#define THEME_BODY_FONT_SEMIBOLD "Segoe UI Semibold"
#define THEME_CODE_FONT "Cascadia Mono"
#endif

struct SettingsMetrics {
    float windowWidth;
    float windowHeight;
    float sidebarWidth;
    float rowHeight;
    float cardRadius;
    float padding;
};

inline constexpr SettingsMetrics kSettingsMetrics = {
    720.0f, 480.0f, 180.0f, 44.0f, 10.0f, 20.0f,
};

struct LayoutMetrics {
    // Side gutter and top padding.
    float padX;
    float padTop;

    // Windows width cap. The mac renderer deliberately ignores it and
    // follows the pane; paragraphs wider than this are centered and
    // capped only on Windows.
    float maxContentWidth;

    // Line height multipliers (relative to font size).
    float bodyLineHeight;
    float headingLineHeight;
    float codeLineHeight;

    // Block spacing.
    float paraGap;
    float headingGapBefore;       // above any heading
    float headingGapAfter;        // below any heading
    float listItemGap;            // between items in one list
    float listGap;                // around a whole list
    float codeBlockGap;           // around a fenced block
    float ruleGapAbove;           // HR line under H1/H2
    float ruleGapBelow;           // space below the HR line

    // Code block.
    float codePad;
    float inlineCodePadX;   // the inline code wash's side padding, in code ems
    float codeRadius;

    // Blockquote.
    float quoteIndent;   // per depth level
    float quoteBarWidth;

    // List.
    float listIndent;    // per depth level
    float markerGutter;  // extra space after marker
    float markerRatio;   // marker x = listIndent * this + markerGutter

    // Task checkbox edge, in the already-scaled paint space: the paint
    // pass derives it from the marker width, so it does not ride the
    // zoom scaling in ScaleMetrics.
    float taskBoxInset;  // space between box edge and the marker edge
    float taskBoxMin;    // smallest drawn edge
    float taskBoxMax;    // largest drawn edge

    // Heading rule (the line under H1 and H2). The pad ratio rides the
    // heading font size; the thickness is zoomed at the paint site.
    float headingRulePadRatio;
    float headingRuleThickness;

    // Table.
    float cellPadX;
    float cellPadY;
    // The room a header cell gives the filter button at its right edge, and
    // the size of the button's mark. A data table has a button per column, so
    // the space comes out of the cell's text width, not out of the column.
    // Defaults live here rather than in each style: a data table asks for the
    // same gutter whatever prose style the reader chose.
    float tableFilterGutter = 16.0f;
    float tableFilterMark = 7.0f;
    // The width of the button's target at the header's right end. The mark is
    // seven points, and a seven point mark is a hard thing to hit, so the
    // target reaches further in than the gutter the text keeps clear. The
    // target runs the header row's whole height.
    float tableFilterHit = 28.0f;

    // Font sizes in points (pre-zoom, pre-DIP conversion).
    float bodyFontSize;
    float codeFontSize;
    float headingSizes[7];  // index 0 unused

    // Font family names.
    ThemeFontName bodyFont;
    ThemeFontName codeFont;

    // Style switches. The shared layout reads these instead of
    // assuming one style, so a profile in BaseMetrics(style) is the
    // whole difference between two looks.
    //
    // Heading face per level, UTF-8 (index 0 unused). nullptr means
    // the semibold body face; a name takes that family, with
    // headingBold[level] choosing its weight.
    const char* headingFamily[7];
    bool headingBold[7];
    bool linkUnderline;          // links underline at rest
    float thematicBreakThickness;  // the <hr> bar, DIP at zoom 1
    float codeBorderWidth;       // 0 draws the fenced card borderless
    bool tableHeaderFill;        // header row takes palette.tableHeaderBg
    bool tableZebra;             // every second body row takes tableRowAlt
    bool tableBodyFill;          // every body row takes tableRowAlt
    bool tableHeaderCenter;      // header cells without a mark center
    bool tableVerticalLines;     // false: hairlines between rows only

    // Information boxes. A quote whose text starts with "Note:",
    // "Warning:" and so on becomes a tinted box with a coloured label.
    // The label word stays in the text, so the source maps one to one
    // and the meaning never rests on colour alone.
    bool calloutBoxes;
    float calloutPadX;           // inner side padding, DIP at zoom 1
    float calloutPadY;           // inner top and bottom padding
    float calloutRadius;

};

// The four information boxes.
enum class CalloutKind { Info = 0, Warning = 1, Danger = 2, Success = 3 };

// The unordered list marker glyphs, one table for both renderers so
// the cycling cannot drift between the ports: a filled bullet, a
// hollow bullet, a small square. U+2022, U+25E6, U+25AA.
inline constexpr char16_t kListBulletGlyphs[3] = {
    u'\u2022', u'\u25E6', u'\u25AA',
};

inline int ListBulletIndex(int depth) { return ((depth % 3) + 3) % 3; }

// The marker the Windows paint pass draws, UTF-16 for DirectWrite.
inline std::u16string ListMarker16(int depth) {
    std::u16string s;
    s += kListBulletGlyphs[ListBulletIndex(depth)];
    s += u' ';
    return s;
}

// The same marker for the Windows measure pass, UTF-32, which reserves
// one extra space after the glyph.
inline std::u32string ListMarker32(int depth) {
    std::u32string s;
    s += static_cast<char32_t>(kListBulletGlyphs[ListBulletIndex(depth)]);
    s += U' ';
    s += U' ';
    return s;
}

// The same marker for the mac paint pass, UTF-8 for Core Text. Every
// glyph sits in the three-byte UTF-8 range, so no wide encoder is
// needed.
inline std::string ListMarkerUtf8(int depth) {
    std::string s;
    const char16_t cp = kListBulletGlyphs[ListBulletIndex(depth)];
    s += static_cast<char>(0xE0 | (cp >> 12));
    s += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
    s += static_cast<char>(0x80 | (cp & 0x3F));
    s += ' ';
    return s;
}

struct Palette {
    // The paper the page is painted on, and the ink the caret is drawn
    // in. Before these existed the page was cleared with a literal white
    // and the caret came from the system, which broke the moment the
    // paper stopped being white.
    ThemeColor pageBg;
    ThemeColor caretInk;
    ThemeColor textPrimary;
    ThemeColor textMuted;
    ThemeColor heading;
    ThemeColor link;
    ThemeColor codeBg;
    ThemeColor codeBorder;
    ThemeColor mermaidNodeFill;
    ThemeColor mermaidNodeBorder;
    ThemeColor mermaidText;
    // The rest of the diagram's own palette: edges, the subgraph bands,
    // the label backing, and the sequence diagram's actor, note, lifeline
    // and activation colours. They live here so a diagram follows the
    // appearance through the same tokens the document does, instead of
    // each painter keeping a private set of constants.
    ThemeColor mermaidEdge;
    ThemeColor mermaidClusterBg;
    ThemeColor mermaidClusterBorder;
    ThemeColor mermaidLabelBg;
    ThemeColor mermaidActorFill;
    ThemeColor mermaidActorStroke;
    ThemeColor mermaidNoteFill;
    ThemeColor mermaidNoteStroke;
    ThemeColor mermaidLifeline;
    ThemeColor mermaidActivationFill;
    ThemeColor mermaidActivationStroke;
    ThemeColor mermaidLoopFill;
    // Whether this palette is the dark one. The SVG reader needs it to
    // pick the dark branch of a light-dark() colour, and asking the
    // palette keeps that answer in step with the inks around it.
    bool dark = false;
    ThemeColor inlineCodeBg;
    ThemeColor quoteBar;
    ThemeColor quoteText;
    ThemeColor rule;
    ThemeColor tableBorder;
    ThemeColor tableHeaderBg;
    ThemeColor tableRowAlt;
    ThemeColor selectionBg;
    ThemeColor selectionText;
    // Search-result highlight fills. findMatchBg marks every other match and
    // stays clearly weaker than selectionBg so a long result list does not
    // compete with the text. findCurrentMatchBg marks the match find is
    // standing on and carries close to selectionBg weight, so "Enter jumps
    // here" is visible at a glance.
    ThemeColor findMatchBg;
    ThemeColor findCurrentMatchBg;
    // Marker annotation layer: a warm highlighter fill drawn behind the
    // text plus a darker line along the bottom edge of each marked range,
    // so a mark never relies on colour alone.
    ThemeColor markerBg;
    ThemeColor markerLine;
    // Information boxes, indexed by CalloutKind: the tint behind the
    // box and the colour of its label word.
    ThemeColor calloutBg[4];
    ThemeColor calloutLabel[4];
    // JSON fence syntax colours (a .json file's read-only view, and any
    // ```json fence): object keys, string values, numbers, and the
    // true/false/null literals. Each kind gets its own vivid hue so a
    // key and its value read apart at a glance: blue keys, green
    // string values, orange numbers, red literals. Punctuation and
    // whitespace keep textPrimary, the same ink every other code
    // fence uses.
    ThemeColor jsonKey;
    ThemeColor jsonString;
    ThemeColor jsonNumber;
    ThemeColor jsonLiteral;
};

inline LayoutMetrics GitHubMetrics() {
    LayoutMetrics m = {};
    m.padX = 56.0f;
    m.padTop = 32.0f;
    m.maxContentWidth = 800.0f;
    // GitHub's markdown scale, in em multiples of the 16px body.
    // The line heights are the CSS line-height values, not a
    // multiplier of the font's natural box: 16px body at 1.5, a
    // heading at 1.25 and a code line at 1.45.
    m.bodyLineHeight = 1.5f;
    m.headingLineHeight = 1.25f;
    m.codeLineHeight = 1.45f;
    // GitHub's collapsed vertical margins: a paragraph keeps 1rem,
    // a heading 1.5rem above and 1rem below, a list, a quote, a
    // table and a fenced block 1rem below and nothing above, and a
    // thematic break 1.5rem on each side.
    m.paraGap = 16.0f;
    m.headingGapBefore = 24.0f;
    m.headingGapAfter = 16.0f;
    m.listItemGap = 4.0f;
    m.listGap = 16.0f;
    m.codeBlockGap = 16.0f;
    m.ruleGapAbove = 24.0f;
    m.ruleGapBelow = 24.0f;
    // The fenced block's 1rem padding and 6px corner radius.
    m.codePad = 16.0f;
    m.inlineCodePadX = 0.12f;
    m.codeRadius = 6.0f;
    // .25em bar plus 1em of padding at the body size.
    m.quoteIndent = 20.0f;
    m.quoteBarWidth = 4.0f;
    // GitHub's list padding is 2em to the text. The renderer puts
    // the marker at 1.25em and reserves a 1em marker box inside the
    // indent, so the text edge lands at 2.25em, four DIP wider than
    // GitHub's 2em. The extra gutter is what keeps a wrapped line
    // clear of the bullet.
    m.listIndent = 20.0f;
    m.markerGutter = 4.0f;
    // The marker sits 0.6 of the indent in from the text edge, and the
    // task checkbox runs 9 to 13 DIP centred on the first line.
    m.markerRatio = 0.6f;
    m.taskBoxInset = 3.0f;
    m.taskBoxMin = 9.0f;
    m.taskBoxMax = 13.0f;
    // The heading rule pads 0.3 of the heading size above it and rides
    // a 1 DIP stroke.
    m.headingRulePadRatio = 0.3f;
    m.headingRuleThickness = 1.0f;
    // GitHub's table cells: 6px above and below, 13px at the sides.
    m.cellPadX = 13.0f;
    m.cellPadY = 6.0f;
    // GitHub's type scale in points: 16px body and 13.6px code at
    // 96/72, and the 2 / 1.5 / 1.25 / 1 / .875 / .85 em headings.
    m.bodyFontSize = 12.0f;
    m.codeFontSize = 10.2f;  // 13.6 px, GitHub's 85% code size
    m.headingSizes[0] = 0.0f;
    m.headingSizes[1] = 24.0f;
    m.headingSizes[2] = 18.0f;
    m.headingSizes[3] = 15.0f;
    m.headingSizes[4] = 12.0f;
    m.headingSizes[5] = 10.5f;
    m.headingSizes[6] = 10.2f;
    m.bodyFont = THEME_BODY_FONT;
    m.codeFont = THEME_CODE_FONT;
    // Headings are the semibold body face at every level.
    for (int i = 0; i < 7; ++i) {
        m.headingFamily[i] = nullptr;
        m.headingBold[i] = false;
    }
    m.linkUnderline = true;
    m.thematicBreakThickness = 4.0f;  // GitHub's .25em bar
    m.codeBorderWidth = 0.0f;
    m.tableHeaderFill = false;
    m.tableZebra = true;
    m.tableBodyFill = false;
    m.tableHeaderCenter = false;
    m.tableVerticalLines = true;
    m.calloutBoxes = false;
    m.calloutPadX = 0.0f;
    m.calloutPadY = 0.0f;
    m.calloutRadius = 0.0f;
    return m;
}

// The Wikipedia article look. The numbers come from the Vector skin's
// own stylesheet (skins.vector.styles.legacy, mediawiki.skinning), not
// from guesswork: a 14px body at line-height 1.6, h1 1.8em and h2
// 1.5em in the serif stack at normal weight with a 1px rule under
// them, h3 to h6 bold in the sans face, paragraphs 0.5em apart,
// lists indented 1.6em with 0.1em between items, a .wikitable cell
// of 0.2em by 0.4em, a quote with a 4px bar and 32px of padding.
// Points are px times 0.75. The Manual of Style itself is editorial,
// so what it adds here is the structure it asks for: a real heading
// hierarchy, quotations set off by indentation instead of marks, and
// colour never the only carrier of meaning (the link keeps its
// distinct hue and the table header keeps its bold weight).
inline LayoutMetrics WikipediaMetrics() {
    LayoutMetrics m = GitHubMetrics();
    m.bodyLineHeight = 1.6f;
    m.headingLineHeight = 1.375f;
    m.codeLineHeight = 1.3f;
    m.paraGap = 7.0f;
    m.headingGapBefore = 18.0f;
    m.headingGapAfter = 5.0f;
    m.listItemGap = 1.4f;
    m.listGap = 7.0f;
    m.codeBlockGap = 10.0f;
    m.ruleGapAbove = 7.0f;
    m.ruleGapBelow = 7.0f;
    m.codePad = 14.0f;
    m.codeRadius = 2.0f;
    m.codeBorderWidth = 1.0f;
    m.quoteIndent = 32.0f;
    m.quoteBarWidth = 4.0f;
    m.listIndent = 14.0f;
    m.markerGutter = 3.0f;
    m.headingRulePadRatio = 0.05f;
    m.headingRuleThickness = 1.0f;
    m.cellPadX = 5.6f;
    m.cellPadY = 2.8f;
    m.bodyFontSize = 10.5f;   // 14 px
    m.codeFontSize = 9.75f;   // 13 px, the browser's monospace rule
    m.headingSizes[1] = 18.9f;   // 1.8em
    m.headingSizes[2] = 15.75f;  // 1.5em
    m.headingSizes[3] = 12.6f;   // 1.2em
    m.headingSizes[4] = 10.5f;
    m.headingSizes[5] = 10.5f;
    m.headingSizes[6] = 10.5f;
    m.headingFamily[1] = "Georgia";
    m.headingFamily[2] = "Georgia";
    for (int i = 3; i <= 6; ++i) {
        m.headingFamily[i] = "Segoe UI";
        m.headingBold[i] = true;
    }
    m.linkUnderline = false;
    m.thematicBreakThickness = 1.0f;
    m.tableHeaderFill = true;
    m.tableZebra = false;
    m.tableBodyFill = true;
    m.tableHeaderCenter = true;  // .wikitable th { text-align: center }
    return m;
}

// The Apple-inspired documentation look. It takes its principles from
// Apple's DocC and Human Interface Guidelines and copies none of the
// artwork: one calm sans face, generous space, large semibold headings
// without rules, hairlines instead of grids, soft tinted surfaces with
// rounded corners, and one blue for everything you can act on. The
// type scale is the DocC article scale (17 px body, 40 px title) and
// the colours are Apple's neutral greys. See
// references/apple-wiki-style-guide.md.
inline LayoutMetrics AppleMetrics() {
    LayoutMetrics m = GitHubMetrics();
    m.maxContentWidth = 720.0f;
    m.bodyFontSize = 12.75f;   // 17 px
    m.codeFontSize = 11.25f;   // 15 px
    m.bodyLineHeight = 1.47f;
    m.headingLineHeight = 1.2f;
    m.codeLineHeight = 1.5f;
    m.paraGap = 15.0f;
    m.headingGapBefore = 32.0f;
    m.headingGapAfter = 12.0f;
    m.listItemGap = 6.0f;
    m.listGap = 15.0f;
    m.codeBlockGap = 18.0f;
    m.ruleGapAbove = 24.0f;
    m.ruleGapBelow = 24.0f;
    m.codePad = 16.0f;
    m.codeRadius = 8.0f;
    m.codeBorderWidth = 1.0f;
    m.quoteIndent = 20.0f;
    m.quoteBarWidth = 3.0f;
    // A hairline under H1 and H2, in the style's own rule colour.
    m.headingRulePadRatio = 0.2f;
    m.headingRuleThickness = 1.0f;
    m.cellPadX = 12.0f;
    m.cellPadY = 9.0f;
    m.headingSizes[1] = 30.0f;    // 40 px title
    m.headingSizes[2] = 21.0f;    // 28 px
    m.headingSizes[3] = 16.5f;    // 22 px
    m.headingSizes[4] = 14.25f;   // 19 px
    m.headingSizes[5] = 12.75f;
    m.headingSizes[6] = 12.75f;
    m.headingFamily[1] = "Segoe UI";   // the title is full bold,
    m.headingBold[1] = true;           // the rest semibold
    m.linkUnderline = false;
    m.thematicBreakThickness = 1.0f;
    m.tableHeaderFill = false;
    m.tableZebra = false;
    m.tableBodyFill = false;
    m.tableVerticalLines = false;
    m.calloutBoxes = true;
    m.calloutPadX = 16.0f;
    m.calloutPadY = 12.0f;
    m.calloutRadius = 10.0f;
    return m;
}

// Heading sizes relative to the body, on the screen and on paper alike. A
// screen style with a large title reads the same way on a sheet, so the cap
// belongs to the theme rather than to the print path.
inline void CapHeadingsToBody(LayoutMetrics& m) {
    // H1 through H6.
    static const float kHeadingBodyRatio[7] =
        {0.0f, 1.8f, 1.45f, 1.2f, 1.1f, 1.0f, 1.0f};
    for (int level = 1; level <= 6; ++level) {
        m.headingSizes[level] = (std::min)(
            m.headingSizes[level], m.bodyFontSize * kHeadingBodyRatio[level]);
    }
}

inline LayoutMetrics BaseMetrics(MarkdownStyle style = ActiveMarkdownStyle()) {
    LayoutMetrics m;
    switch (style) {
        case MarkdownStyle::Wikipedia: m = WikipediaMetrics(); break;
        case MarkdownStyle::Apple: m = AppleMetrics(); break;
        default: m = GitHubMetrics(); break;
    }
    CapHeadingsToBody(m);
    return m;
}

inline LayoutMetrics ScaleMetrics(const LayoutMetrics& base, float zoom) {
    LayoutMetrics m = base;
    m.padX *= zoom;
    m.padTop *= zoom;
    m.maxContentWidth *= zoom;
    m.paraGap *= zoom;
    m.headingGapBefore *= zoom;
    m.headingGapAfter *= zoom;
    m.listItemGap *= zoom;
    m.listGap *= zoom;
    m.codeBlockGap *= zoom;
    m.ruleGapAbove *= zoom;
    m.ruleGapBelow *= zoom;
    m.codePad *= zoom;
    m.codeRadius *= zoom;
    m.quoteIndent *= zoom;
    m.quoteBarWidth *= zoom;
    m.codeBorderWidth *= zoom;
    m.calloutPadX *= zoom;
    m.calloutPadY *= zoom;
    m.calloutRadius *= zoom;
    m.listIndent *= zoom;
    m.markerGutter *= zoom;
    // The remaining list constants are ratios, or already live in the
    // scaled paint space where the renderers apply their own zoom, so
    // they hold their value here.
    m.cellPadX *= zoom;
    m.cellPadY *= zoom;
    // Line height multipliers are unitless ratios, not DIPs.
    // Font sizes are in points and are multiplied by zoom elsewhere
    // (Init applies zoom_ during CreateTextFormat).
    return m;
}

// The sizes a printed page wants.
//
// Paper is not a window. The reading view's sizes are tuned for a screen at
// arm's length: a 12 pt body and a 24 pt H1, which on A4 at a 2 cm margin set
// a line of about seventy-five characters and shout the headings. Five sixths
// of the body and spacing sizes, with the spacing that belongs to it, reads
// like a document and carries about a fifth more text per page.
//
// A flat scale is not enough on its own. The screen's own cap keeps the
// hierarchy readable there; applying the same rule to the scaled body puts
// the paper's headings in the same proportion. The page's own width is the
// walk's contentWidth, so no column cap applies.
inline LayoutMetrics PaperMetricsScaled(const LayoutMetrics& base,
                                         float printScale);

inline LayoutMetrics PaperMetrics(const LayoutMetrics& base) {
    return PaperMetricsScaled(base, 1.0f);
}

inline LayoutMetrics PaperMetricsScaled(const LayoutMetrics& base,
                                         float printScale) {
    if (!(printScale > 0.0f)) printScale = 1.0f;
    if (printScale < 0.5f) printScale = 0.5f;
    if (printScale > 2.0f) printScale = 2.0f;
    const float kPaperScale = (5.0f / 6.0f) * printScale;
    LayoutMetrics m = ScaleMetrics(base, kPaperScale);
    m.bodyFontSize = base.bodyFontSize * kPaperScale;
    m.codeFontSize = base.codeFontSize * kPaperScale;
    for (int level = 1; level <= 6; ++level) {
        m.headingSizes[level] = base.headingSizes[level] * kPaperScale;
    }
    CapHeadingsToBody(m);
    m.maxContentWidth = 100000.0f;
    return m;
}

inline Palette GitHubPalette() {
    Palette p = {};
    // GitHub's current markdown palette (light): the default ink, the
    // muted ink its quote and H6 rules use, the accent link, the muted
    // code and table surface, and the border colour that draws the
    // tables, the code cards and the heading rules.
    p.pageBg = MakeColor(0xFFFFFF);
    p.caretInk = MakeColor(0x1F2328);
    p.textPrimary = MakeColor(0x1F2328);
    p.textMuted = MakeColor(0x59636E);
    p.heading = MakeColor(0x1F2328);
    p.link = MakeColor(0x0969DA);
    p.codeBg = MakeColor(0xF6F8FA);
    p.codeBorder = MakeColor(0xD1D9E0);
    p.mermaidNodeFill = MakeColor(0xECECFF);
    p.mermaidNodeBorder = MakeColor(0x9370DB);
    p.mermaidText = MakeColor(0x333333);
    // mermaid's own default theme, the one the light diagrams already
    // matched: ink and lines #333, clusters #ffffde and #aaaa33, a white
    // edge label, and the "neo" actor look of the sequence diagram.
    p.mermaidEdge = MakeColor(0x333333);
    p.mermaidClusterBg = MakeColor(0xFFFFDE);
    p.mermaidClusterBorder = MakeColor(0xAAAA33);
    p.mermaidLabelBg = MakeColor(0xFFFFFF);
    p.mermaidActorFill = MakeColor(0xEAEAEA);
    p.mermaidActorStroke = MakeColor(0x666666);
    p.mermaidNoteFill = MakeColor(0xFFF5AD);
    p.mermaidNoteStroke = MakeColor(0xAAAA33);
    p.mermaidLifeline = MakeColor(0x666666);
    p.mermaidActivationFill = MakeColor(0xF4F4F4);
    p.mermaidActivationStroke = MakeColor(0x666666);
    p.mermaidLoopFill = MakeColor(0xEDEDED);
    p.inlineCodeBg = MakeColor(0xEFF1F3);
    p.quoteBar = MakeColor(0xD1D9E0);
    p.quoteText = MakeColor(0x59636E);
    p.rule = MakeColor(0xD1D9E0);
    p.tableBorder = MakeColor(0xD1D9E0);
    // A markdown table's header row is the page's own paper; the
    // border and the semibold weight carry the header.
    p.tableHeaderBg = MakeColor(0xFFFFFF);
    p.tableRowAlt = MakeColor(0xF6F8FA);
    p.selectionBg = MakeColor(0xB4D5FE);
    p.selectionText = MakeColor(0x000000);
    p.findMatchBg = MakeColor(0xFFF6D6);
    p.findCurrentMatchBg = MakeColor(0xFFE08A);
    p.markerBg = MakeColor(0xFFD54A);
    p.markerLine = MakeColor(0xB8860B);
    // Vivid, clearly separated JSON fence colours, from GitHub's own
    // semantic hues: blue object keys, green string values, orange
    // numbers and red true/false/null literals, so a key and its
    // value (and a string from a number) read apart at a glance.
    p.jsonKey = MakeColor(0x0969DA);
    p.jsonString = MakeColor(0x1A7F37);
    p.jsonNumber = MakeColor(0xB35900);
    p.jsonLiteral = MakeColor(0xCF222E);
    return p;
}

// Wikipedia's article colours (Vector light): base ink 202122, subtle
// ink 54595d, link 3366cc, the neutral surface f8f9fa and its darker
// step eaecf0, and the base border a2a9b1 that draws the heading
// rules, the thematic break and the wikitable grid. The editor's own
// selection, find and marker colours stay as the GitHub palette has
// them, because they are app chrome and not article style.
inline Palette WikipediaPalette() {
    Palette p = GitHubPalette();
    p.pageBg = MakeColor(0xFFFFFF);
    p.caretInk = MakeColor(0x202122);
    p.textPrimary = MakeColor(0x202122);
    p.textMuted = MakeColor(0x54595D);
    p.heading = MakeColor(0x101418);
    p.link = MakeColor(0x3366CC);
    p.codeBg = MakeColor(0xF8F9FA);
    p.codeBorder = MakeColor(0xEAECF0);
    p.inlineCodeBg = MakeColor(0xF8F9FA);
    p.quoteBar = MakeColor(0xEAECF0);
    p.quoteText = MakeColor(0x202122);  // a Wikipedia quote is body ink
    p.rule = MakeColor(0xA2A9B1);
    p.tableBorder = MakeColor(0xA2A9B1);
    p.tableHeaderBg = MakeColor(0xEAECF0);
    p.tableRowAlt = MakeColor(0xF8F9FA);
    return p;
}

// Apple's neutral greys on white paper: ink 1d1d1f, secondary ink
// 6e6e73, hairlines d2d2d7, the soft surface f5f5f7 and the link blue
// 0066cc that DocC uses. The four information boxes use a pale tint
// of the system colours behind a darker label, so the label passes
// 4.5:1 on its own tint. Selection, find and marker colours stay as
// the GitHub palette has them (app chrome, not article style).
inline Palette ApplePalette() {
    Palette p = GitHubPalette();
    p.pageBg = MakeColor(0xFFFFFF);
    p.caretInk = MakeColor(0x1D1D1F);
    p.textPrimary = MakeColor(0x1D1D1F);
    p.textMuted = MakeColor(0x6E6E73);
    p.heading = MakeColor(0x1D1D1F);
    p.link = MakeColor(0x0066CC);
    p.codeBg = MakeColor(0xF5F5F7);
    p.codeBorder = MakeColor(0xE5E5EA);
    p.inlineCodeBg = MakeColor(0xF0F0F3);
    p.quoteBar = MakeColor(0xD2D2D7);
    p.quoteText = MakeColor(0x6E6E73);
    p.rule = MakeColor(0xD2D2D7);
    p.tableBorder = MakeColor(0xD2D2D7);
    p.tableHeaderBg = MakeColor(0xF5F5F7);
    p.tableRowAlt = MakeColor(0xF5F5F7);
    p.mermaidNodeFill = MakeColor(0xF5F5F7);
    p.mermaidNodeBorder = MakeColor(0xC7C7CC);
    p.mermaidText = MakeColor(0x1D1D1F);
    p.calloutBg[0] = MakeColor(0xE8F1FC);     // info
    p.calloutBg[1] = MakeColor(0xFFF3E0);     // warning
    p.calloutBg[2] = MakeColor(0xFDECEA);     // danger
    p.calloutBg[3] = MakeColor(0xE8F6EC);     // success
    p.calloutLabel[0] = MakeColor(0x0055AA);
    p.calloutLabel[1] = MakeColor(0x8A4A00);
    p.calloutLabel[2] = MakeColor(0xB00020);
    p.calloutLabel[3] = MakeColor(0x1A6E2E);
    return p;
}

inline Palette BasePalette(MarkdownStyle style = ActiveMarkdownStyle()) {
    switch (style) {
        case MarkdownStyle::Wikipedia: return WikipediaPalette();
        case MarkdownStyle::Apple: return ApplePalette();
        default: return GitHubPalette();
    }
}

// The dark counterparts, per style.
//
// Each one is written from its own style's ground rather than by
// inverting the light palette: an inverted hue turns a red danger label
// cyan and a link purple, and the reference guide forbids exactly that.
// The values below follow the published dark palettes of the three
// styles (Primer dark for GitHub, Vector night for Wikipedia, the
// system neutrals for Apple), then every ink/surface pair was checked
// against the WCAG ratio the contrast test enforces.
//
// Surfaces step instead of inverting: the page is the darkest value, a
// code card or a table header one step up, a zebra row one step up from
// that. That is Material's elevation rule expressed with the tokens the
// layout already has.
// The colours that are app chrome rather than article style: the
// selection, the find and marker washes, and the JSON syntax hues. They
// are the same in all three dark palettes, so they are set once here
// instead of three times.
//
// Each is a dark-surface value, checked against the card it is painted
// on: the four syntax hues clear 4.4:1 on the code surface, and the
// selection keeps white text readable.
inline void ApplyDarkUiColours(Palette* p) {
    p->selectionBg = MakeColor(0x264F78);
    p->selectionText = MakeColor(0xFFFFFF);
    p->findMatchBg = MakeColor(0x4A3C00);
    p->findCurrentMatchBg = MakeColor(0x7A5E00);
    p->markerBg = MakeColor(0x6B5A00);
    p->markerLine = MakeColor(0xD29922);
    p->jsonKey = MakeColor(0x79C0FF);
    p->jsonString = MakeColor(0x7EE787);
    p->jsonNumber = MakeColor(0xFFA657);
    p->jsonLiteral = MakeColor(0xFF7B72);
}

inline Palette GitHubDarkPalette() {
    Palette p = GitHubPalette();
    p.pageBg = MakeColor(0x0D1117);
    p.caretInk = MakeColor(0xE6EDF3);
    p.textPrimary = MakeColor(0xE6EDF3);
    p.textMuted = MakeColor(0x9198A1);
    p.heading = MakeColor(0xE6EDF3);
    p.link = MakeColor(0x4493F8);
    p.codeBg = MakeColor(0x161B22);
    p.codeBorder = MakeColor(0x30363D);
    p.inlineCodeBg = MakeColor(0x262C36);
    p.quoteBar = MakeColor(0x3D444D);
    p.quoteText = MakeColor(0x9198A1);
    p.rule = MakeColor(0x3D444D);
    p.tableBorder = MakeColor(0x3D444D);
    p.tableHeaderBg = MakeColor(0x161B22);
    p.tableRowAlt = MakeColor(0x161B22);
    // mermaid's own dark theme: nodes #1f2020 one step off the paper,
    // lines and labels #ccc, cluster bands #302f3d with a #ccc edge.
    p.dark = true;
    p.mermaidNodeFill = MakeColor(0x1F2020);
    p.mermaidNodeBorder = MakeColor(0xCCCCCC);
    p.mermaidText = MakeColor(0xCCCCCC);
    p.mermaidEdge = MakeColor(0xCCCCCC);
    p.mermaidClusterBg = MakeColor(0x302F3D);
    p.mermaidClusterBorder = MakeColor(0xCCCCCC);
    p.mermaidLabelBg = MakeColor(0x333333);
    p.mermaidActorFill = MakeColor(0x4B4B4B);
    p.mermaidActorStroke = MakeColor(0xCCCCCC);
    p.mermaidNoteFill = MakeColor(0x3A3520);
    p.mermaidNoteStroke = MakeColor(0xAAAA33);
    p.mermaidLifeline = MakeColor(0xCCCCCC);
    p.mermaidActivationFill = MakeColor(0x333333);
    p.mermaidActivationStroke = MakeColor(0xCCCCCC);
    p.mermaidLoopFill = MakeColor(0x2A2A2A);
    ApplyDarkUiColours(&p);
    return p;
}

inline Palette WikipediaDarkPalette() {
    Palette p = WikipediaPalette();
    p.pageBg = MakeColor(0x101418);
    p.caretInk = MakeColor(0xEAECF0);
    p.textPrimary = MakeColor(0xEAECF0);
    p.textMuted = MakeColor(0xA2A9B1);
    p.heading = MakeColor(0xFFFFFF);
    p.link = MakeColor(0x6699FF);
    p.codeBg = MakeColor(0x27292D);
    p.codeBorder = MakeColor(0x404244);
    p.inlineCodeBg = MakeColor(0x27292D);
    p.quoteBar = MakeColor(0x404244);
    p.quoteText = MakeColor(0xEAECF0);
    p.rule = MakeColor(0x404244);
    p.tableBorder = MakeColor(0x72777D);
    p.tableHeaderBg = MakeColor(0x27292D);
    p.tableRowAlt = MakeColor(0x27292D);
    p.dark = true;
    p.mermaidNodeFill = MakeColor(0x27292D);
    p.mermaidNodeBorder = MakeColor(0xA2A9B1);
    p.mermaidText = MakeColor(0xEAECF0);
    p.mermaidEdge = MakeColor(0xA2A9B1);
    p.mermaidClusterBg = MakeColor(0x1B1E22);
    p.mermaidClusterBorder = MakeColor(0xA2A9B1);
    p.mermaidLabelBg = MakeColor(0x101418);
    p.mermaidActorFill = MakeColor(0x2C2F34);
    p.mermaidActorStroke = MakeColor(0xA2A9B1);
    p.mermaidNoteFill = MakeColor(0x3A3520);
    p.mermaidNoteStroke = MakeColor(0xAAAA33);
    p.mermaidLifeline = MakeColor(0xA2A9B1);
    p.mermaidActivationFill = MakeColor(0x2C2F34);
    p.mermaidActivationStroke = MakeColor(0xA2A9B1);
    p.mermaidLoopFill = MakeColor(0x1B1E22);
    ApplyDarkUiColours(&p);
    return p;
}

inline Palette AppleDarkPalette() {
    Palette p = ApplePalette();
    p.pageBg = MakeColor(0x1C1C1E);
    p.caretInk = MakeColor(0xF5F5F7);
    p.textPrimary = MakeColor(0xF5F5F7);
    p.textMuted = MakeColor(0xA1A1A6);
    p.heading = MakeColor(0xF5F5F7);
    p.link = MakeColor(0x409CFF);
    p.codeBg = MakeColor(0x2C2C2E);
    p.codeBorder = MakeColor(0x3A3A3C);
    p.inlineCodeBg = MakeColor(0x2C2C2E);
    p.quoteBar = MakeColor(0x3A3A3C);
    p.quoteText = MakeColor(0xA1A1A6);
    p.rule = MakeColor(0x3A3A3C);
    p.tableBorder = MakeColor(0x48484A);
    p.tableHeaderBg = MakeColor(0x2C2C2E);
    p.tableRowAlt = MakeColor(0x232325);
    p.dark = true;
    p.mermaidNodeFill = MakeColor(0x2C2C2E);
    p.mermaidNodeBorder = MakeColor(0xA1A1A6);
    p.mermaidText = MakeColor(0xF5F5F7);
    p.mermaidEdge = MakeColor(0xA1A1A6);
    p.mermaidClusterBg = MakeColor(0x232325);
    p.mermaidClusterBorder = MakeColor(0x8E8E93);
    p.mermaidLabelBg = MakeColor(0x1C1C1E);
    p.mermaidActorFill = MakeColor(0x3A3A3C);
    p.mermaidActorStroke = MakeColor(0x8E8E93);
    p.mermaidNoteFill = MakeColor(0x3A3320);
    p.mermaidNoteStroke = MakeColor(0xE3A008);
    p.mermaidLifeline = MakeColor(0x8E8E93);
    p.mermaidActivationFill = MakeColor(0x3A3A3C);
    p.mermaidActivationStroke = MakeColor(0x8E8E93);
    p.mermaidLoopFill = MakeColor(0x242426);
    // The four information boxes keep their meaning: a dark tint of the
    // same hue, with a label that still clears the ratio on its tint.
    p.calloutBg[0] = MakeColor(0x0E2A47);
    p.calloutBg[1] = MakeColor(0x3A2A0A);
    p.calloutBg[2] = MakeColor(0x3A1214);
    p.calloutBg[3] = MakeColor(0x0F2E1A);
    p.calloutLabel[0] = MakeColor(0x79B8FF);
    p.calloutLabel[1] = MakeColor(0xE3A008);
    p.calloutLabel[2] = MakeColor(0xFF7B72);
    p.calloutLabel[3] = MakeColor(0x56D364);
    ApplyDarkUiColours(&p);
    return p;
}

// The document palette for an appearance. BasePalette() keeps meaning
// "light", so the print path that asks for it is untouched.
inline Palette DarkPalette(MarkdownStyle style = ActiveMarkdownStyle()) {
    switch (style) {
        case MarkdownStyle::Wikipedia: return WikipediaDarkPalette();
        case MarkdownStyle::Apple: return AppleDarkPalette();
        default: return GitHubDarkPalette();
    }
}

inline Palette PaletteFor(MarkdownStyle style, theme::Appearance appearance) {
    if (theme::IsDark(appearance)) return DarkPalette(style);
    return BasePalette(style);
}

// The chrome palette: the surfaces the app draws around the document,
// the outline pane and the command strip. One source for both builds,
// so the two platforms keep the same look. The light values are the
// ones the Windows build has always painted; the strip follows the
// Windows ribbon's own theme (its light grey panel, the blue File tab
// and the pale blue pressed pills).
struct ChromePalette {
    ThemeColor paneBg;
    ThemeColor paneSep;
    ThemeColor paneText;
    ThemeColor paneTextMuted;
    ThemeColor paneActiveBg;
    ThemeColor paneActiveText;
    ThemeColor paneHoverBg;
    ThemeColor paneArrow;
    ThemeColor stripBg;
    ThemeColor stripLine;
    ThemeColor stripLineSoft;
    ThemeColor groupLabel;
    ThemeColor tabFileBg;
    ThemeColor tabFileText;
    ThemeColor tabActiveBg;
    ThemeColor tabActiveText;
    ThemeColor tabInactiveText;
    ThemeColor pillBg;
    ThemeColor pillBorder;
};

inline ChromePalette BaseChromePalette() {
    ChromePalette c = {};
    c.paneBg = MakeColor(0xFAF6F1);
    c.paneSep = MakeColor(0xE0D6CC);
    c.paneText = MakeColor(0x3A342C);
    c.paneTextMuted = MakeColor(0x8A8072);
    c.paneActiveBg = MakeColor(0xE8DCC8);
    c.paneActiveText = MakeColor(0x2A2118);
    c.paneHoverBg = MakeColor(0xF0E9DF);
    c.paneArrow = MakeColor(0x6B6154);
    c.stripBg = MakeColor(0xF5F6F7);
    c.stripLine = MakeColor(0xDADBDC);
    c.stripLineSoft = MakeColor(0xE3E4E5);
    c.groupLabel = MakeColor(0x5A5A5A);
    c.tabFileBg = MakeColor(0x1979CA);
    c.tabFileText = MakeColor(0xFFFFFF);
    c.tabActiveBg = MakeColor(0xFFFFFF);
    // Both tab captions are dark; the card behind the active tab is
    // what marks it, the way the ribbon does it.
    c.tabActiveText = MakeColor(0x3C3C3C);
    c.tabInactiveText = MakeColor(0x333333);
    c.pillBg = MakeColor(0xC9E0F7);
    c.pillBorder = MakeColor(0x62A2E4);
    return c;
}

// The dark counterparts. The Windows build is light only, so these are
// the mac's warm-dark neutrals: the same shapes and accents, kept
// readable in Dark Mode.
inline ChromePalette DarkChromePalette() {
    ChromePalette c = {};
    c.paneBg = MakeColor(0x2A2622);
    c.paneSep = MakeColor(0x494139);
    c.paneText = MakeColor(0xE6DED2);
    c.paneTextMuted = MakeColor(0x9C9083);
    c.paneActiveBg = MakeColor(0x4A3E2E);
    c.paneActiveText = MakeColor(0xFFF3E2);
    c.paneHoverBg = MakeColor(0x363029);
    c.paneArrow = MakeColor(0xB8AC9C);
    c.stripBg = MakeColor(0x2B2B2B);
    c.stripLine = MakeColor(0x3D3D3D);
    c.stripLineSoft = MakeColor(0x383838);
    c.groupLabel = MakeColor(0x9A9A9A);
    c.tabFileBg = MakeColor(0x1979CA);
    c.tabFileText = MakeColor(0xFFFFFF);
    c.tabActiveBg = MakeColor(0x3A3A3A);
    c.tabActiveText = MakeColor(0x9DB0D0);
    c.tabInactiveText = MakeColor(0xD8D8D8);
    c.pillBg = MakeColor(0x2F4A66);
    c.pillBorder = MakeColor(0x4A86C8);
    return c;
}

// The chrome palette for an appearance, one answer for both ports.
inline ChromePalette ChromePaletteFor(theme::Appearance appearance) {
    return theme::IsDark(appearance) ? DarkChromePalette() : BaseChromePalette();
}

// The chrome palette for the surfaces that sit beside the page, which is
// the outline pane. In dark the pane is not a grey panel next to a black
// page: it takes the page colour, so the two read as one surface. In
// light it keeps the warm chrome it has always had.
inline ChromePalette SidePanePaletteFor(theme::Appearance appearance,
                                        MarkdownStyle style) {
    ChromePalette c = ChromePaletteFor(appearance);
    if (theme::IsDark(appearance)) {
        c.paneBg = PaletteFor(style, appearance).pageBg;
    }
    return c;
}
