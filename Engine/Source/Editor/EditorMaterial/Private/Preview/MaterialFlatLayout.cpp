#include "MaterialFlatLayout.h"

#include <Core/Math/MathUtility.h>

namespace rocks::editor {

namespace {

constexpr double FlatHalf = 0.5;

int32 PixelsOfFlatAxis(int32 units, double scale) noexcept {
    return math::Max(math::RoundToInt32(static_cast<float>(units * scale)), 1);
}

} // namespace

void MaterialFlatLayout::SetViewport(IntVec2 pixels, float scale) noexcept {
    viewport_ = {math::Max(pixels.x, 0), math::Max(pixels.y, 0)};
    if (math::IsFinite(scale) && scale > 0.0f && scale != scale_) {
        // 밀어 둔 자리도 새 배율로 센다.
        const double ratio = static_cast<double>(scale) / static_cast<double>(scale_);
        offset_ = Vec2d{offset_.x * ratio, offset_.y * ratio};
        scale_ = scale;
    }

    ClampOffset();
}

void MaterialFlatLayout::SetImageSize(IntVec2 size) noexcept {
    image_ = {math::Clamp(size.x, MaterialFlatMinSize, MaterialFlatMaxSize),
              math::Clamp(size.y, MaterialFlatMinSize, MaterialFlatMaxSize)};
    ClampOffset();
}

void MaterialFlatLayout::SetBorder(int32 pixels) noexcept {
    border_ = math::Max(pixels, 0);
    ClampOffset();
}

double MaterialFlatLayout::Zoom() const noexcept {
    return static_cast<double>(zoom_) / MaterialFlatZoomUnit;
}

IntVec2 MaterialFlatLayout::Size() const noexcept {
    const double scale = Zoom() * static_cast<double>(scale_);
    return {PixelsOfFlatAxis(image_.x, scale), PixelsOfFlatAxis(image_.y, scale)};
}

IntVec2 MaterialFlatLayout::DisplayedSize() const noexcept {
    return {PixelsOfFlatAxis(image_.x, Zoom()), PixelsOfFlatAxis(image_.y, Zoom())};
}

IntVec2 MaterialFlatLayout::Origin() const noexcept {
    const IntVec2 size = Size();
    const auto axis = [](int32 viewport, int32 drawn, double offset) noexcept {
        return math::RoundToInt32(static_cast<float>((viewport - drawn) * FlatHalf + offset));
    };
    return {axis(viewport_.x, size.x, offset_.x), axis(viewport_.y, size.y, offset_.y)};
}

bool MaterialFlatLayout::ZoomBy(int32 steps, Vec2d anchor) noexcept {
    const int32 zoom = math::Clamp(zoom_ + steps, MaterialFlatMinZoom, MaterialFlatMaxZoom);
    if (zoom == zoom_) {
        return false;
    }

    const IntVec2 before = Size();
    zoom_ = zoom;
    const IntVec2 after = Size();
    const auto axis = [](int32 viewport, int32 old, int32 now, double offset,
                         double held) noexcept {
        const double center = viewport * FlatHalf + offset;
        // 붙잡은 자리의 그림 가운데로부터의 비율이다.
        const double at = (held - center) / old;
        return held - at * now - viewport * FlatHalf;
    };
    offset_ = Vec2d{axis(viewport_.x, before.x, after.x, offset_.x, anchor.x),
                    axis(viewport_.y, before.y, after.y, offset_.y, anchor.y)};
    ClampOffset();
    return true;
}

bool MaterialFlatLayout::Pan(Vec2d delta) noexcept {
    const Vec2d before = offset_;
    offset_ = Vec2d{offset_.x + delta.x, offset_.y + delta.y};
    ClampOffset();
    return offset_.x != before.x || offset_.y != before.y;
}

bool MaterialFlatLayout::CanPan() const noexcept {
    const IntVec2 size = Size();
    const int32 around = 2 * border_;
    return size.x + around > viewport_.x || size.y + around > viewport_.y;
}

void MaterialFlatLayout::Reset() noexcept {
    zoom_ = MaterialFlatZoomUnit;
    offset_ = {};
}

bool MaterialFlatLayout::IsReset() const noexcept {
    return zoom_ == MaterialFlatZoomUnit && offset_.x == 0.0 && offset_.y == 0.0;
}

void MaterialFlatLayout::ClampOffset() noexcept {
    const IntVec2 size = Size();
    const auto axis = [this](int32 viewport, int32 drawn, double offset) noexcept {
        const double limit = math::Max((drawn + 2 * border_ - viewport) * FlatHalf, 0.0);
        return math::Clamp(offset, -limit, limit);
    };
    offset_ = Vec2d{axis(viewport_.x, size.x, offset_.x), axis(viewport_.y, size.y, offset_.y)};
}

} // namespace rocks::editor
