#include "AnimationBlendGridTransform.h"

#include <Animation/Blend/AnimationBlendValidation.h>
#include <Core/Math/MathUtility.h>

namespace rocks::editor {

namespace animation_blend_grid_transform {

// 0(min)에서 1(max)로 본 자리를 low에서 high로 옮기고 bounds로 자른다.
float Place(double fraction, float low, float high, float boundLow, float boundHigh) noexcept {
    const double at = static_cast<double>(low) +
                      (static_cast<double>(high) - static_cast<double>(low)) * fraction;
    return static_cast<float>(
        math::Clamp(at, static_cast<double>(boundLow), static_cast<double>(boundHigh)));
}

double FractionAt(float at, float low, float high) noexcept {
    return high > low ? (static_cast<double>(at) - static_cast<double>(low)) /
                            (static_cast<double>(high) - static_cast<double>(low))
                      : 0.5;
}

} // namespace animation_blend_grid_transform

namespace animation_blend_grid_transform {

// 눈금을 나눌 수 있는 축과 값인지다.
bool HasLines(const AnimationBlendAxis& axis, double value) noexcept {
    return HasUsableAnimationBlendRange(axis) && axis.gridDivisions > 0 && math::IsFinite(value);
}

} // namespace animation_blend_grid_transform

double SnapAnimationBlendValue(const AnimationBlendAxis& axis, double value) noexcept {
    if (!animation_blend_grid_transform::HasLines(axis, value)) {
        return value;
    }

    const double low = static_cast<double>(axis.min);
    const double width = static_cast<double>(axis.max) - low;
    const double divisions = static_cast<double>(axis.gridDivisions);
    const double line = math::Clamp(math::Round((value - low) / width * divisions), 0.0, divisions);
    return low + line * width / divisions;
}

double StepAnimationBlendValue(const AnimationBlendAxis& axis, double value, bool up) noexcept {
    // 저장한 값은 float라 눈금에서 조금 벗어나 있다. 이만큼(칸)은 눈금 위로 본다.
    constexpr double OnLineTolerance = 1.0e-3;
    if (!animation_blend_grid_transform::HasLines(axis, value)) {
        return value;
    }

    const double low = static_cast<double>(axis.min);
    const double width = static_cast<double>(axis.max) - low;
    const double divisions = static_cast<double>(axis.gridDivisions);
    const double at = (value - low) / width * divisions;
    const double line =
        up ? math::Floor(at + OnLineTolerance) + 1.0 : math::Ceil(at - OnLineTolerance) - 1.0;
    return low + math::Clamp(line, 0.0, divisions) * width / divisions;
}

double PlaceAnimationBlendValue(const AnimationBlendAxis& axis, double value, bool snaps) noexcept {
    if (!HasUsableAnimationBlendRange(axis)) {
        return value;
    }

    const double placed =
        math::Clamp(value, static_cast<double>(axis.min), static_cast<double>(axis.max));
    return snaps || axis.snapToGrid ? SnapAnimationBlendValue(axis, placed) : placed;
}

AnimationBlendGridTransform::AnimationBlendGridTransform(Span<const AnimationBlendAxis> axes,
                                                         Vec2 size,
                                                         const AnimationBlendGridMargin& margin,
                                                         bool stretches) noexcept
    : axisCount_(
          static_cast<uint32>(math::Min(axes.Size(), static_cast<usize>(AnimationBlendGridAxes)))) {
    for (uint32 i = 0; i < axisCount_; ++i) {
        axes_[i] = {.min = static_cast<double>(axes[i].min),
                    .max = static_cast<double>(axes[i].max),
                    .usable = HasUsableAnimationBlendRange(axes[i])};
    }

    area_.min = {margin.left, margin.top};
    area_.max = {math::Max(size.x - margin.right, margin.left),
                 math::Max(size.y - margin.bottom, margin.top)};
    if (!stretches && axisCount_ == AnimationBlendGridAxes) {
        const Vec2 room = area_.max - area_.min;
        const float side = math::Min(room.x, room.y);
        area_.min = area_.min + (room - Vec2{side, side}) * 0.5f;
        area_.max = area_.min + Vec2{side, side};
    }
}

Vec2 AnimationBlendGridTransform::ToLocal(Vec2d value, const Box2<float>& bounds) const noexcept {
    using animation_blend_grid_transform::Place;
    const auto fraction = [this](uint32 axis, double at) noexcept {
        return IsUsable(axis) && math::IsFinite(at)
                   ? (at - axes_[axis].min) / (axes_[axis].max - axes_[axis].min)
                   : 0.5;
    };
    return {Place(fraction(0, value.x), area_.min.x, area_.max.x, bounds.min.x, bounds.max.x),
            Place(fraction(1, value.y), area_.max.y, area_.min.y, bounds.min.y, bounds.max.y)};
}

Vec2d AnimationBlendGridTransform::ToValue(Vec2 local) const noexcept {
    using animation_blend_grid_transform::FractionAt;
    const auto at = [this](uint32 axis, double fraction) noexcept {
        return IsUsable(axis) ? axes_[axis].min + (axes_[axis].max - axes_[axis].min) * fraction
                              : 0.0;
    };
    return {at(0, FractionAt(local.x, area_.min.x, area_.max.x)),
            at(1, 1.0 - FractionAt(local.y, area_.min.y, area_.max.y))};
}

} // namespace rocks::editor
