#include "MaterialFlatPixels.h"

#include <Core/Math/MathUtility.h>

namespace rocks::editor {

float MaterialFlatScaleOf(const ui::Geometry& geometry) noexcept {
    const ui::AffineTransform2D& layout = geometry.layout;
    const float scale = math::Sqrt(layout.m00 * layout.m00 + layout.m10 * layout.m10);
    return math::IsFinite(scale) && scale > 0.0f ? scale : 1.0f;
}

MaterialFlatPixels::MaterialFlatPixels(const ui::Geometry& geometry) noexcept
    : geometry_(geometry), scale_(MaterialFlatScaleOf(geometry)) {
    const Vec2 corner = geometry.render.Apply({});
    snap_ = Vec2{(math::Round(corner.x) - corner.x) / scale_,
                 (math::Round(corner.y) - corner.y) / scale_};
}

IntVec2 MaterialFlatPixels::Size() const noexcept {
    return {math::Max(math::RoundToInt32(geometry_.size.x * scale_), 0),
            math::Max(math::RoundToInt32(geometry_.size.y * scale_), 0)};
}

ui::Geometry MaterialFlatPixels::Rect(IntVec2 origin, IntVec2 size) const noexcept {
    const Vec2 at{static_cast<float>(origin.x) / scale_ + snap_.x,
                  static_cast<float>(origin.y) / scale_ + snap_.y};
    return geometry_.MakeChild(
        {static_cast<float>(size.x) / scale_, static_cast<float>(size.y) / scale_},
        ui::AffineTransform2D{1, 0, 0, 1, at.x, at.y}, {}, {});
}

} // namespace rocks::editor
