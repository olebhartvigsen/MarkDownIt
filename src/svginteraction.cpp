#include "svginteraction.h"

namespace svg {

void SvgInteraction::SetMode(SvgMode mode) {
    if (mode_ == mode) return;
    mode_ = mode;
    hiddenIds_.clear();
    targetId_.clear();
    hoveredId_.clear();
    activeId_.clear();
    focusedId_.clear();
}

bool SvgInteraction::IsVisible(const std::string& id) const {
    if (mode_ == SvgMode::Edit) return true;
    return hiddenIds_.find(id) == hiddenIds_.end();
}

void SvgInteraction::SetHidden(const std::string& id) {
    if (!id.empty()) hiddenIds_.insert(id);
}

void SvgInteraction::SetVisible(const std::string& id) {
    hiddenIds_.erase(id);
}

void SvgInteraction::Toggle(const std::string& id) {
    if (hiddenIds_.find(id) == hiddenIds_.end()) {
        SetHidden(id);
    } else {
        SetVisible(id);
    }
}

void SvgInteraction::ResetVisibility() {
    hiddenIds_.clear();
    targetId_.clear();
}

void SvgInteraction::SetTarget(const std::string& id) {
    if (mode_ == SvgMode::Edit) {
        targetId_.clear();
    } else {
        targetId_ = id;
    }
}

void SvgInteraction::SetHovered(const std::string& id) {
    hoveredId_ = mode_ == SvgMode::Edit ? std::string{} : id;
}

void SvgInteraction::SetActive(const std::string& id) {
    activeId_ = mode_ == SvgMode::Edit ? std::string{} : id;
}

void SvgInteraction::SetFocused(const std::string& id) {
    focusedId_ = mode_ == SvgMode::Edit ? std::string{} : id;
}

void SvgInteraction::AddHitRect(const std::string& id, float x, float y,
                                float width, float height) {
    hitRects_.push_back(SvgHitRect{id, x, y, width, height});
}

void SvgInteraction::ClearHitRects() {
    hitRects_.clear();
}

bool SvgInteraction::HitTest(float u, float v, SvgHit* hit) const {
    if (mode_ == SvgMode::Edit || hit == nullptr) return false;
    for (auto it = hitRects_.rbegin(); it != hitRects_.rend(); ++it) {
        if (!IsVisible(it->id)) continue;
        if (u >= it->x && u <= it->x + it->width &&
            v >= it->y && v <= it->y + it->height) {
            hit->id = it->id;
            return true;
        }
    }
    return false;
}

}  // namespace svg
