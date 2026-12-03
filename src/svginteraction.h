#pragma once

#include <string>
#include <unordered_set>
#include <vector>

namespace svg {

struct SvgHitRect {
    std::string id;
    float x = 0.0f;
    float y = 0.0f;
    float width = 0.0f;
    float height = 0.0f;
};

struct SvgHit {
    std::string id;
};

enum class SvgMode {
    View,
    Edit,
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
    void ClearHitRects();
    bool HitTest(float u, float v, SvgHit* hit) const;

private:
    SvgMode mode_ = SvgMode::View;
    std::unordered_set<std::string> hiddenIds_;
    std::string targetId_;
    std::string hoveredId_;
    std::string activeId_;
    std::string focusedId_;
    std::vector<SvgHitRect> hitRects_;
    std::string elementId_;
    std::string elementTag_;
    std::string elementClasses_;
};

}  // namespace svg
