#pragma once

#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace svg {

class SvgSelector;

enum class SvgPointerEvents {
    All,
    Auto,
    VisiblePainted,
    VisibleFill,
    VisibleStroke,
    Visible,
    Painted,
    Fill,
    Stroke,
    BoundingBox,
    None,
};

enum class SvgHitShapeKind {
    Rect,
    Ellipse,
    Line,
    Polygon,
};

struct SvgHitRect {
    std::string id;
    float x = 0.0f;
    float y = 0.0f;
    float width = 0.0f;
    float height = 0.0f;
};

struct SvgHitShape {
    std::string id;
    SvgHitShapeKind kind = SvgHitShapeKind::Rect;
    SvgPointerEvents pointerEvents = SvgPointerEvents::VisiblePainted;
    bool hasFill = false;
    bool hasStroke = false;
    float strokeWidth = 1.0f;
    float x = 0.0f;
    float y = 0.0f;
    float width = 0.0f;
    float height = 0.0f;
    float cx = 0.0f;
    float cy = 0.0f;
    float rx = 0.0f;
    float ry = 0.0f;
    float x1 = 0.0f;
    float y1 = 0.0f;
    float x2 = 0.0f;
    float y2 = 0.0f;
    std::vector<float> points;
};

struct SvgHit {
    std::string id;
};

struct SvgFocusable {
    std::string id;
    int tabindex = 0;
    std::size_t documentIndex = 0;
    std::string title;
    std::string description;
    bool isLink = false;
};

struct SvgCssContext {
    std::string tag;
    std::string id;
    std::string classes;
    std::string attributes;
    std::string state;
};

enum class SvgMode {
    View,
    Edit,
};

struct SvgSelectorElement {
    std::string tag;
    std::string id;
    std::string classes;
    std::string attributes;
    std::vector<std::string> siblingIds;
};

enum class SvgSelectorCombinator {
    Descendant,
    Child,
    AdjacentSibling,
    GeneralSibling,
};

struct SvgSelectorChainStep {
    SvgSelectorElement element;
    SvgSelectorCombinator combinator = SvgSelectorCombinator::Descendant;
};

class SvgSelector {
public:
    bool Parse(const std::string& text);
    bool ParseChain(const std::string& text);
    bool MatchesChain(const std::vector<SvgSelectorElement>& path) const;
    bool Matches(const std::string& tag,
                 const std::string& id,
                 const std::string& classes,
                 const std::string& attributes) const;
    bool MatchesState(const std::string& tag,
                      const std::string& id,
                      const std::string& classes,
                      const std::string& state) const;
    unsigned Specificity() const { return specificity_; }

private:
    std::string tag_;
    std::string id_;
    std::vector<std::string> classes_;
    std::vector<std::string> attributes_;
    std::string state_;
    unsigned specificity_ = 0;
    std::vector<SvgSelectorChainStep> chain_;
};

struct SvgCssRule {
    SvgSelector selector;
    std::string property;
    std::string value;
    unsigned specificity = 0;
};

struct SvgDirtyRect {
    bool valid = false;
    float x = 0.0f;
    float y = 0.0f;
    float width = 0.0f;
    float height = 0.0f;
};

struct SvgRestyle {
    bool changed = false;
    std::string property;
    std::string value;
    SvgDirtyRect dirty;
};

class SvgCssCascade {
public:
    void SetPresentation(const std::string& property,
                         const std::string& value);
    void AddAuthorRule(const std::string& selectorText,
                       const std::string& property,
                       const std::string& value,
                       unsigned specificity);
    std::string Resolve(const std::string& property,
                        const SvgCssContext& context,
                        const std::string& inlineValue) const;
    SvgRestyle ResolveRestyle(const std::string& property,
                              const SvgCssContext& context,
                              const std::string& inlineValue,
                              const std::string& oldValue,
                              float x, float y,
                              float width, float height) const;

private:
    std::unordered_map<std::string,std::string> presentation_;
    std::vector<SvgCssRule> authorRules_;
};

class SvgInteraction {
public:
    SvgMode Mode() const { return mode_; }
    void SetMode(SvgMode mode);

    bool IsVisible(const std::string& id) const;
    void SetHidden(const std::string& id);
    void SetVisible(const std::string& id);
    void Toggle(const std::string& id);
    void ResetVisibility();
    std::vector<std::string> HiddenIds() const;

    const std::string& TargetId() const { return targetId_; }
    std::size_t FilterWorkCount() const { return filterWorkCount_; }
    void ResetFilterWorkCount() { filterWorkCount_ = 0u; }
    void RecompactStoryCards(float gap);
    void ApplyTargetFilter(const std::string& targetId,
                           const std::vector<std::string>& siblings);
    void SetTarget(const std::string& id);

    const std::string& HoveredId() const { return hoveredId_; }
    const std::string& ActiveId() const { return activeId_; }
    const std::string& FocusedId() const { return focusedId_; }
    void SetHovered(const std::string& id);
    void SetActive(const std::string& id);
    void SetFocused(const std::string& id);

    bool SetElement(const std::string& id,
                    const std::string& tag,
                    const std::string& classes);
    bool MatchesSelector(const std::string& tag,
                         const std::string& classes,
                         const std::string& id) const;
    bool MatchesStateSelector(const std::string& state) const;

    void AddHitRect(const std::string& id, float x, float y,
                    float width, float height);
    void AddHitRect(const std::string& id, float x, float y,
                    float width, float height, bool hasFill,
                    bool hasStroke, SvgPointerEvents pointerEvents);
    void AddHitEllipse(const std::string& id, float cx, float cy,
                       float rx, float ry, bool hasFill, bool hasStroke,
                       SvgPointerEvents pointerEvents);
    void AddHitLine(const std::string& id, float x1, float y1,
                    float x2, float y2, bool hasFill,
                    bool hasStroke, float strokeWidth);
    void AddHitPolygon(const std::string& id,
                       const std::vector<float>& points,
                       bool hasFill, bool hasStroke,
                       bool closed);
    void ClearFocusables();
    void AddFocusable(const std::string& id, int tabindex,
                      std::size_t documentIndex,
                      const std::string& title,
                      const std::string& description,
                      bool isLink=false);
    std::vector<std::string> FocusableIds() const;
    std::string FocusNext();
    std::string FocusPrevious();
    bool ActivateFocused(bool enter, std::string* id);
    std::string Tooltip(const std::string& id) const;
    void ClearHitRects();
    bool HitTest(float u, float v, SvgHit* hit) const;

private:
    SvgMode mode_ = SvgMode::View;
    std::unordered_set<std::string> hiddenIds_;
    std::unordered_set<std::string> targetHiddenIds_;
    std::size_t filterWorkCount_ = 0u;
    std::string targetId_;
    std::string hoveredId_;
    std::string activeId_;
    std::string focusedId_;
    std::vector<SvgHitRect> hitRects_;
    std::vector<SvgHitShape> hitShapes_;
    std::vector<SvgHitRect> baseHitRects_;
    std::vector<SvgHitShape> baseHitShapes_;
    std::vector<SvgFocusable> focusables_;
    std::string elementId_;
    std::string elementTag_;
    std::string elementClasses_;
};

}  // namespace svg
