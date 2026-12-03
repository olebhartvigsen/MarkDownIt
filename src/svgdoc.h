#pragma once

// Windows paint adapter for the authoritative platform::SvgDoc scene. Parsing,
// geometry, text placement and fitting all belong to that shared scene.

// Some callers already included Win32's DrawText macro. The shared seam
// must retain the same member name/ABI as its portable implementation.
#pragma push_macro("DrawText")
#undef DrawText
#include "macos/svg_mac.h"
#pragma pop_macro("DrawText")

#include <d2d1_3.h>
#include <dwrite.h>
#include <memory>
#include <string>
#include <vector>

namespace svg {

class SvgDoc {
public:
    SvgDoc() = default;
    ~SvgDoc();

    // The vector-backed SVG cache transfers sole ownership of the scene.
    SvgDoc(SvgDoc&&) noexcept = default;
    SvgDoc& operator=(SvgDoc&&) noexcept = default;
    SvgDoc(const SvgDoc&) = delete;
    SvgDoc& operator=(const SvgDoc&) = delete;

    bool Load(ID2D1DeviceContext5* ctx, const std::string& xml);

    // The page the picture lands on, handed to the shared scene before it
    // reads the markup. Set it before Load.
    void SetAppearance(const Appearance& appearance) { appearance_ = appearance; }
    void SetHiddenIds(const std::vector<std::string>& ids) {
        if (scene_) scene_->SetHiddenIds(ids);
    }
    void SetAnimationTime(double seconds) {
        if (scene_) scene_->SetAnimationTime(seconds);
    }
    float Width() const { return scene_ ? scene_->Width() : 0.0f; }
    float Height() const { return scene_ ? scene_->Height() : 0.0f; }

    // A trace and injected metrics let CI exercise the real native adapter
    // against Mac scene commands without comparing system font metrics.
    void Draw(ID2D1DeviceContext5* ctx, IDWriteFactory* dw,
              float x, float y, float w, float h,
              platform::RenderTarget* trace = nullptr, platform::TextEngine* metrics = nullptr);
    void Release();

private:
    std::unique_ptr<platform::SvgDoc> scene_;
    Appearance appearance_;
};

}  // namespace svg
