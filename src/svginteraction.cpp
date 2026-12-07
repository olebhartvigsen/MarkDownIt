#include "svginteraction.h"

#include <cmath>
#include <algorithm>
#include <cctype>

namespace svg {
namespace {

bool PointInEllipse(float u, float v, const SvgHitShape& shape) {
    if (shape.rx <= 0.0f || shape.ry <= 0.0f) return false;
    const float dx = (u-shape.cx)/shape.rx;
    const float dy = (v-shape.cy)/shape.ry;
    return dx*dx + dy*dy <= 1.0f;
}

float PointSegmentDistance(float u, float v,
                           float x1, float y1, float x2, float y2) {
    const float dx = x2-x1;
    const float dy = y2-y1;
    const float lengthSquared = dx*dx + dy*dy;
    if (lengthSquared <= 0.0f)
        return std::sqrt((u-x1)*(u-x1)+(v-y1)*(v-y1));
    float t = ((u-x1)*dx+(v-y1)*dy)/lengthSquared;
    t = std::max(0.0f, std::min(1.0f, t));
    const float px = x1+t*dx;
    const float py = y1+t*dy;
    return std::sqrt((u-px)*(u-px)+(v-py)*(v-py));
}

bool PointInPolygon(float u, float v, const std::vector<float>& points) {
    bool inside = false;
    if (points.size() < 6u) return false;
    for (std::size_t i = 0, j = points.size()-2u;
         i < points.size(); j=i, i+=2u) {
        const float xi=points[i], yi=points[i+1];
        const float xj=points[j], yj=points[j+1];
        const bool crosses=((yi>v)!=(yj>v)) &&
            (u<(xj-xi)*(v-yi)/(yj-yi+0.0000001f)+xi);
        if (crosses) inside=!inside;
    }
    return inside;
}

bool PointerShapeMatches(const SvgHitShape& shape, float u, float v) {
    switch (shape.pointerEvents) {
        case SvgPointerEvents::None: return false;
        case SvgPointerEvents::Fill:
        case SvgPointerEvents::VisibleFill:
        case SvgPointerEvents::Stroke:
        case SvgPointerEvents::VisibleStroke:
        case SvgPointerEvents::Painted:
        case SvgPointerEvents::VisiblePainted:
        case SvgPointerEvents::Visible:
        case SvgPointerEvents::All:
        case SvgPointerEvents::Auto:
            break;
        case SvgPointerEvents::BoundingBox:
            if (shape.kind == SvgHitShapeKind::Rect)
                return u>=shape.x && u<=shape.x+shape.width &&
                       v>=shape.y && v<=shape.y+shape.height;
            return false;
    }

    switch (shape.kind) {
        case SvgHitShapeKind::Rect:
            if (u<shape.x || u>shape.x+shape.width ||
                v<shape.y || v>shape.y+shape.height) return false;
            if (shape.pointerEvents==SvgPointerEvents::Fill ||
                shape.pointerEvents==SvgPointerEvents::VisibleFill)
                return shape.hasFill;
            if (shape.pointerEvents==SvgPointerEvents::Stroke ||
                shape.pointerEvents==SvgPointerEvents::VisibleStroke)
                return shape.hasStroke;
            return shape.hasFill || shape.hasStroke;
        case SvgHitShapeKind::Ellipse:
            if (shape.pointerEvents==SvgPointerEvents::Fill ||
                shape.pointerEvents==SvgPointerEvents::VisibleFill)
                return shape.hasFill && PointInEllipse(u,v,shape);
            if (shape.pointerEvents==SvgPointerEvents::Stroke ||
                shape.pointerEvents==SvgPointerEvents::VisibleStroke)
                return shape.hasStroke && std::sqrt(((u-shape.cx)/shape.rx)*((u-shape.cx)/shape.rx)+((v-shape.cy)/shape.ry)*((v-shape.cy)/shape.ry)) >= 1.0f-0.1f;
            if (!shape.hasFill) return false;
            return PointInEllipse(u,v,shape);
        case SvgHitShapeKind::Line:
            if (!shape.hasStroke) return false;
            return PointSegmentDistance(u,v,shape.x1,shape.y1,
                                        shape.x2,shape.y2)<=shape.strokeWidth*0.5f;
        case SvgHitShapeKind::Polygon:
            if (shape.pointerEvents==SvgPointerEvents::Stroke &&
                shape.hasStroke) {
                for (std::size_t i=0; i+3u<shape.points.size(); i+=2u)
                    if (PointSegmentDistance(u,v,shape.points[i],shape.points[i+1],
                                             shape.points[i+2],shape.points[i+3])<=1.0f)
                        return true;
            }
            return shape.hasFill && PointInPolygon(u,v,shape.points);
    }
    return false;
}

}

bool SvgSelector::Parse(const std::string& text) {
    tag_.clear(); id_.clear(); classes_.clear(); attributes_.clear(); state_.clear(); specificity_=0;
    std::string s=text;
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.pop_back();
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.erase(s.begin());
    if (s.empty()) return false;

    std::size_t colon=s.find(':');
    if (colon!=std::string::npos) {
        state_=s.substr(colon+1); s.erase(colon); if (!state_.empty()) specificity_+=10;
    }
    while (!s.empty()) {
        if (s[0]=='#') {
            std::size_t p=1; while(p<s.size() && s[p]!='.' && s[p]!='[') ++p;
            id_=s.substr(1,p-1); s.erase(0,p); specificity_+=100;
        } else if (s[0]=='.') {
            std::size_t p=1; while(p<s.size() && s[p]!='.' && s[p]!='#' && s[p]!='[') ++p;
            classes_.push_back(s.substr(1,p-1)); s.erase(0,p); specificity_+=10;
        } else if (s[0]=='[') {
            std::size_t p=s.find(']'); if(p==std::string::npos) return false;
            attributes_.push_back(s.substr(1,p-1)); s.erase(0,p+1); specificity_+=10;
        } else {
            std::size_t p=0; while(p<s.size() && s[p]!='.' && s[p]!='#' && s[p]!='[') ++p;
            tag_=s.substr(0,p); s.erase(0,p); if(!tag_.empty()) specificity_+=1;
        }
    }
    return true;
}

bool SvgSelector::ParseChain(const std::string& text) {
    chain_.clear();
    std::string s=text;
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.erase(s.begin());
    if (s.empty()) return false;

    SvgSelectorCombinator combinator=SvgSelectorCombinator::Descendant;
    while (!s.empty()) {
        while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.erase(s.begin());
        if (s.empty()) break;
        if (s.front()=='>') {
            combinator=SvgSelectorCombinator::Child;
            s.erase(s.begin());
            while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.erase(s.begin());
            if (s.empty()) return false;
        } else if (s.front()=='+') {
            combinator=SvgSelectorCombinator::AdjacentSibling;
            s.erase(s.begin());
            while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.erase(s.begin());
            if (s.empty()) return false;
        } else if (s.front()=='~') {
            combinator=SvgSelectorCombinator::GeneralSibling;
            s.erase(s.begin());
            while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.erase(s.begin());
            if (s.empty()) return false;
        }

        std::size_t end=0;
        while (end<s.size() && !std::isspace(static_cast<unsigned char>(s[end])) && s[end]!='>') ++end;
        std::string step=s.substr(0,end);
        s.erase(0,end);
        if (step.empty()) continue;

        SvgSelector temp;
        if (!temp.Parse(step)) return false;
        SvgSelectorElement element;
        element.tag=temp.tag_=="*" ? std::string{} : temp.tag_;
        element.id=temp.id_;
        for (std::size_t i=0;i<temp.classes_.size();++i) {
            if (i) element.classes.push_back(' ');
            element.classes.append(temp.classes_[i]);
        }
        for (std::size_t i=0;i<temp.attributes_.size();++i) {
            if (i) element.attributes.push_back(' ');
            element.attributes.append(temp.attributes_[i]);
        }
        chain_.push_back(SvgSelectorChainStep{element,combinator});
        combinator=SvgSelectorCombinator::Descendant;
    }
    return !chain_.empty();
}

bool SvgSelector::MatchesChain(const std::vector<SvgSelectorElement>& path) const {
    if (chain_.empty() || path.size()<chain_.size()) return false;
    std::size_t pathIndex=path.size();

    for (std::size_t chainIndex=chain_.size(); chainIndex>0;) {
        --chainIndex;
        bool found=false;
        std::size_t searchEnd=pathIndex;
        for (std::size_t i=searchEnd;i>0;) {
            --i;
            const SvgSelectorElement& actual=path[i];
            const SvgSelectorElement& wanted=chain_[chainIndex].element;
            if ((!wanted.tag.empty() && wanted.tag!=actual.tag) ||
                (!wanted.id.empty() && wanted.id!=actual.id)) continue;
            if (!wanted.classes.empty()) {
                if ((" "+actual.classes+" ").find(" "+wanted.classes+" ")==std::string::npos) continue;
            }
            if (!wanted.attributes.empty() &&
                actual.attributes.find(wanted.attributes)==std::string::npos) continue;

            found=true;
            pathIndex=i+1;
            if (chainIndex>0 && chain_[chainIndex].combinator==SvgSelectorCombinator::Child && i+1!=searchEnd) {
                found=false;
                continue;
            }
            if (chainIndex==0 && chain_.size()>1) {
                const SvgSelectorCombinator sibling=chain_[1].combinator;
                if (sibling==SvgSelectorCombinator::AdjacentSibling ||
                    sibling==SvgSelectorCombinator::GeneralSibling) {
                    const SvgSelectorElement& right=path[path.size()-1];
                    bool siblingMatch=false;
                    for (const std::string& id : right.siblingIds) {
                        if (id==actual.id) siblingMatch=true;
                    }
                    if (!siblingMatch) {
                        found=false;
                        continue;
                    }
                    if (sibling==SvgSelectorCombinator::AdjacentSibling &&
                        (path.size()<2 || i+1!=path.size()-1)) {
                        found=false;
                        continue;
                    }
                }
            }
            break;
        }
        if (!found) return false;
    }
    return true;
}

void SvgCssCascade::SetPresentation(const std::string& property,
                                    const std::string& value) {
    presentation_[property]=value;
}

void SvgCssCascade::AddAuthorRule(const std::string& selectorText,
                                  const std::string& property,
                                  const std::string& value,
                                  unsigned specificity) {
    SvgCssRule rule;
    if (!rule.selector.Parse(selectorText)) return;
    rule.property=property;
    rule.value=value;
    rule.specificity=specificity;
    authorRules_.push_back(rule);
}

std::string SvgCssCascade::Resolve(const std::string& property,
                                   const SvgCssContext& context,
                                   const std::string& inlineValue) const {
    if (!inlineValue.empty()) return inlineValue;

    unsigned best=0;
    std::string value;
    for (const SvgCssRule& rule : authorRules_) {
        if (rule.property!=property) continue;
        if (!rule.selector.Matches(context.tag,context.id,context.classes,context.attributes)) continue;
        if (!context.state.empty() && !rule.selector.MatchesState(context.tag,context.id,context.classes,context.state)) continue;
        if (rule.specificity>=best) {
            best=rule.specificity;
            value=rule.value;
        }
    }
    if (!value.empty()) return value;
    const auto found=presentation_.find(property);
    return found==presentation_.end() ? std::string{} : found->second;
}

SvgRestyle SvgCssCascade::ResolveRestyle(const std::string& property,
                                         const SvgCssContext& context,
                                         const std::string& inlineValue,
                                         const std::string& oldValue,
                                         float x, float y,
                                         float width, float height) const {
    SvgRestyle restyle;
    restyle.property=property;
    restyle.value=Resolve(property,context,inlineValue);
    if (restyle.value==oldValue) return restyle;

    restyle.changed=true;
    restyle.dirty.valid=true;
    restyle.dirty.x=x;
    restyle.dirty.y=y;
    restyle.dirty.width=width;
    restyle.dirty.height=height;
    return restyle;
}

bool SvgSelector::Matches(const std::string& tag,
                          const std::string& id,
                          const std::string& classes,
                          const std::string& attributes) const {
    if (!tag_.empty() && tag_!=tag) return false;
    if (!id_.empty() && id_!=id) return false;
    for (const std::string& cls : classes_) {
        if ((" "+classes+" ").find(" "+cls+" ")==std::string::npos) return false;
    }
    for (const std::string& attr : attributes_) {
        if (attributes.find(attr)==std::string::npos) return false;
    }
    return true;
}

bool SvgSelector::MatchesState(const std::string& tag,
                               const std::string& id,
                               const std::string& classes,
                               const std::string& state) const {
    if (!state_.empty() && state_!=state) return false;
    return Matches(tag,id,classes,std::string{});
}

void SvgInteraction::SetMode(SvgMode mode) {
    if (mode_ == mode) return;
    mode_ = mode;
    hiddenIds_.clear();
    targetHiddenIds_.clear();
    targetId_.clear();
    hoveredId_.clear();
    activeId_.clear();
    focusedId_.clear();
}

bool SvgInteraction::IsVisible(const std::string& id) const {
    if (mode_ == SvgMode::Edit) return true;
    return hiddenIds_.find(id) == hiddenIds_.end() &&
           targetHiddenIds_.find(id) == targetHiddenIds_.end();
}

void SvgInteraction::SetHidden(const std::string& id) {
    if (id.empty()) return;
    hiddenIds_.insert(id);
    if (hoveredId_ == id) hoveredId_.clear();
    if (activeId_ == id) activeId_.clear();
    if (focusedId_ == id) focusedId_.clear();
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
    targetHiddenIds_.clear();
    targetId_.clear();
    hoveredId_.clear();
    activeId_.clear();
    focusedId_.clear();
}

std::vector<std::string> SvgInteraction::HiddenIds() const {
    std::vector<std::string> ids;
    ids.reserve(hiddenIds_.size()+targetHiddenIds_.size());
    for (const std::string& id : hiddenIds_) ids.push_back(id);
    for (const std::string& id : targetHiddenIds_) {
        if (hiddenIds_.find(id) == hiddenIds_.end()) ids.push_back(id);
    }
    return ids;
}

void SvgInteraction::ApplyTargetFilter(const std::string& targetId,
                                       const std::vector<std::string>& siblings) {
    if (mode_ == SvgMode::Edit) return;
    targetHiddenIds_.clear();
    targetId_ = targetId;
    if (targetId.empty()) return;

    bool found = false;
    for (const std::string& sibling : siblings) {
        if (sibling == targetId) found = true;
    }
    if (!found) {
        targetId_.clear();
        for (const std::string& sibling : siblings) {
            targetHiddenIds_.insert(sibling);
            ++filterWorkCount_;
            if (hoveredId_ == sibling) hoveredId_.clear();
            if (activeId_ == sibling) activeId_.clear();
            if (focusedId_ == sibling) focusedId_.clear();
        }
        return;
    }

    for (const std::string& sibling : siblings) {
        if (sibling == targetId) continue;
        targetHiddenIds_.insert(sibling);
        ++filterWorkCount_;
        if (hoveredId_ == sibling) hoveredId_.clear();
        if (activeId_ == sibling) activeId_.clear();
        if (focusedId_ == sibling) focusedId_.clear();
    }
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

bool SvgInteraction::SetElement(const std::string& id,
                                const std::string& tag,
                                const std::string& classes) {
    elementId_ = id;
    elementTag_ = tag;
    elementClasses_ = classes;
    return true;
}

bool SvgInteraction::MatchesSelector(const std::string& tag,
                                     const std::string& classes,
                                     const std::string& id) const {
    if (!tag.empty() && elementTag_ != tag) return false;
    if (!id.empty() && elementId_ != id) return false;
    if (!classes.empty()) {
        const std::string needle = " " + classes + " ";
        if ((" " + elementClasses_ + " ").find(needle) == std::string::npos) {
            return false;
        }
    }
    return true;
}

bool SvgInteraction::MatchesStateSelector(const std::string& state) const {
    if (state == "hover") return hoveredId_ == elementId_ && !elementId_.empty();
    if (state == "active") return activeId_ == elementId_ && !elementId_.empty();
    if (state == "focus" || state == "focus-visible") {
        return focusedId_ == elementId_ && !elementId_.empty();
    }
    return false;
}

void SvgInteraction::AddHitRect(const std::string& id, float x, float y,
                                float width, float height) {
    AddHitRect(id, x, y, width, height, true, false,
               SvgPointerEvents::VisiblePainted);
}

void SvgInteraction::AddHitRect(const std::string& id, float x, float y,
                                float width, float height, bool hasFill,
                                bool hasStroke,
                                SvgPointerEvents pointerEvents) {
    SvgHitShape shape;
    shape.id = id;
    shape.kind = SvgHitShapeKind::Rect;
    shape.pointerEvents = pointerEvents;
    shape.hasFill = hasFill;
    shape.hasStroke = hasStroke;
    shape.x = x;
    shape.y = y;
    shape.width = width;
    shape.height = height;
    hitShapes_.push_back(shape);
    hitRects_.push_back(SvgHitRect{id, x, y, width, height});
}

void SvgInteraction::AddHitEllipse(const std::string& id, float cx, float cy,
                                   float rx, float ry, bool hasFill,
                                   bool hasStroke,
                                   SvgPointerEvents pointerEvents) {
    SvgHitShape shape;
    shape.id = id;
    shape.kind = SvgHitShapeKind::Ellipse;
    shape.pointerEvents = pointerEvents;
    shape.hasFill = hasFill;
    shape.hasStroke = hasStroke;
    shape.cx = cx;
    shape.cy = cy;
    shape.rx = rx;
    shape.ry = ry;
    hitShapes_.push_back(shape);
    hitRects_.push_back(SvgHitRect{id, cx-rx, cy-ry, rx*2.0f, ry*2.0f});
}

void SvgInteraction::AddHitLine(const std::string& id, float x1, float y1,
                                float x2, float y2, bool hasFill,
                                bool hasStroke, float strokeWidth) {
    SvgHitShape shape;
    shape.id = id;
    shape.kind = SvgHitShapeKind::Line;
    shape.pointerEvents = SvgPointerEvents::Stroke;
    shape.hasFill = hasFill;
    shape.hasStroke = hasStroke;
    shape.strokeWidth = strokeWidth;
    shape.x1 = x1;
    shape.y1 = y1;
    shape.x2 = x2;
    shape.y2 = y2;
    hitShapes_.push_back(shape);
    hitRects_.push_back(SvgHitRect{id,
        (x1 < x2 ? x1 : x2)-strokeWidth,
        (y1 < y2 ? y1 : y2)-strokeWidth,
        std::abs(x2-x1)+strokeWidth*2.0f,
        std::abs(y2-y1)+strokeWidth*2.0f});
}

void SvgInteraction::AddHitPolygon(const std::string& id,
                                   const std::vector<float>& points,
                                   bool hasFill, bool hasStroke,
                                   bool closed) {
    SvgHitShape shape;
    shape.id = id;
    shape.kind = SvgHitShapeKind::Polygon;
    shape.pointerEvents = closed ? SvgPointerEvents::VisiblePainted
                                 : SvgPointerEvents::Stroke;
    shape.hasFill = hasFill;
    shape.hasStroke = hasStroke;
    shape.points = points;
    hitShapes_.push_back(shape);
}

void SvgInteraction::ClearHitRects() {
    hitRects_.clear();
    hitShapes_.clear();
    baseHitRects_.clear();
    baseHitShapes_.clear();
}

void SvgInteraction::RecompactStoryCards(float gap) {
    if (baseHitRects_.empty() && !hitRects_.empty()) {
        baseHitRects_ = hitRects_;
    }
    if (baseHitShapes_.empty() && !hitShapes_.empty()) {
        baseHitShapes_ = hitShapes_;
    }
    hitRects_ = baseHitRects_;
    hitShapes_ = baseHitShapes_;

    struct CardBase {
        std::string id;
        float x;
        float y;
        float height;
    };
    std::vector<CardBase> cards;
    for (const SvgHitRect& rect : baseHitRects_) {
        if (rect.id.rfind("story-", 0) != 0) continue;
        if (rect.width < 100.0f) continue;
        cards.push_back({rect.id, rect.x, rect.y, rect.height});
    }
    if (cards.empty()) return;

    std::unordered_map<std::string, float> offsets;
    std::unordered_map<float, std::vector<CardBase*>> columns;
    std::vector<CardBase> columnCards;
    for (CardBase& card : cards) columnCards.push_back(card);
    for (size_t i=0;i<columnCards.size();++i) {
        columns[std::round(columnCards[i].x)].push_back(&columnCards[i]);
    }
    for (auto& entry : columns) {
        std::sort(entry.second.begin(), entry.second.end(),
                  [](const CardBase* a, const CardBase* b){ return a->y < b->y; });
        float y = entry.second.front()->y;
        for (CardBase* card : entry.second) {
            if (IsVisible(card->id)) {
                offsets[card->id] = y - card->y;
                y += card->height + gap;
            }
        }
    }

    for (SvgHitRect& rect : hitRects_) {
        auto it = offsets.find(rect.id);
        if (it != offsets.end()) rect.y += it->second;
    }
    for (SvgHitShape& shape : hitShapes_) {
        auto it = offsets.find(shape.id);
        if (it == offsets.end()) continue;
        switch (shape.kind) {
            case SvgHitShapeKind::Rect:
            case SvgHitShapeKind::Ellipse:
                shape.y += it->second;
                shape.cy += it->second;
                break;
            case SvgHitShapeKind::Line:
                shape.y1 += it->second;
                shape.y2 += it->second;
                break;
            case SvgHitShapeKind::Polygon:
                for (size_t i=1;i<shape.points.size();i+=2) shape.points[i]+=it->second;
                break;
        }
    }
}

void SvgInteraction::ClearFocusables() {
    focusables_.clear();
}

void SvgInteraction::AddFocusable(const std::string& id, int tabindex,
                                  std::size_t documentIndex,
                                  const std::string& title,
                                  const std::string& description,
                                  bool isLink) {
    if (id.empty()) return;
    focusables_.push_back(SvgFocusable{id, tabindex, documentIndex, title, description, isLink});
}

std::vector<std::string> SvgInteraction::FocusableIds() const {
    if (mode_ == SvgMode::Edit) return {};
    std::vector<SvgFocusable> positive;
    std::vector<SvgFocusable> document;
    for (const SvgFocusable& item : focusables_) {
        if (item.tabindex < 0 || !IsVisible(item.id)) continue;
        if (item.tabindex > 0) positive.push_back(item);
        else document.push_back(item);
    }
    std::sort(positive.begin(), positive.end(),
              [](const SvgFocusable& a, const SvgFocusable& b) {
                  if (a.tabindex != b.tabindex) return a.tabindex < b.tabindex;
                  return a.documentIndex < b.documentIndex;
              });
    std::sort(document.begin(), document.end(),
              [](const SvgFocusable& a, const SvgFocusable& b) {
                  return a.documentIndex < b.documentIndex;
              });
    std::vector<std::string> result;
    result.reserve(positive.size()+document.size());
    for (const SvgFocusable& item : positive) result.push_back(item.id);
    for (const SvgFocusable& item : document) result.push_back(item.id);
    return result;
}

std::string SvgInteraction::FocusNext() {
    const std::vector<std::string> ids=FocusableIds();
    if (ids.empty()) { SetFocused(""); return {}; }
    std::size_t index=0;
    for (std::size_t i=0;i<ids.size();++i) {
        if (ids[i]==focusedId_) { index=i+1; break; }
        if (focusedId_.empty() && i+1==ids.size()) index=0;
    }
    if (index>=ids.size()) index=0;
    SetFocused(ids[index]);
    return focusedId_;
}

std::string SvgInteraction::FocusPrevious() {
    const std::vector<std::string> ids=FocusableIds();
    if (ids.empty()) { SetFocused(""); return {}; }
    std::size_t index=ids.size()-1;
    for (std::size_t i=0;i<ids.size();++i) {
        if (ids[i]==focusedId_) {
            index=i==0 ? ids.size()-1 : i-1;
            break;
        }
    }
    if (focusedId_.empty()) index=ids.size()-1;
    SetFocused(ids[index]);
    return focusedId_;
}

bool SvgInteraction::ActivateFocused(bool enter, std::string* id) {
    if (mode_==SvgMode::Edit || focusedId_.empty()) return false;
    for (const SvgFocusable& item : focusables_) {
        if (item.id!=focusedId_) continue;
        if ((enter && item.isLink) || (!enter && !item.isLink)) {
            if (id) *id=focusedId_;
            return true;
        }
        return false;
    }
    return false;
}

std::string SvgInteraction::Tooltip(const std::string& id) const {
    for (const SvgFocusable& item : focusables_) {
        if (item.id != id) continue;
        return item.title.empty() ? item.description : item.title;
    }
    return {};
}

bool SvgInteraction::HitTest(float u, float v, SvgHit* hit) const {
    if (mode_ == SvgMode::Edit || hit == nullptr) return false;
    if (!hitShapes_.empty()) {
        for (auto it = hitShapes_.rbegin(); it != hitShapes_.rend(); ++it) {
            if (!IsVisible(it->id)) continue;
            if (PointerShapeMatches(*it, u, v)) {
                hit->id = it->id;
                return true;
            }
        }
        return false;
    }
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
