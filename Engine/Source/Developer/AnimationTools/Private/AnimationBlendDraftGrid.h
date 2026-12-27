#pragma once

#include <Animation/Blend/AnimationBlend.h>
#include <Animation/Blend/AnimationBlendValidation.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector2.h>

// 블렌드 초안과 놓기가 함께 쓰는 눈금 계산이다(Docs/Design/AnimationBlend 10.3.3절).
namespace rocks::animation_blend_draft {

inline float& Component(Vec2& position, usize axis) noexcept {
    return axis == 0 ? position.x : position.y;
}

inline float Component(const Vec2& position, usize axis) noexcept {
    return axis == 0 ? position.x : position.y;
}

inline bool HasUsableAxisCount(usize count) noexcept {
    return count > 0 && count <= AnimationBlendMaxAxes;
}

// 눈금을 쓸 수 있는 축인지다.
inline bool HasUsableGrid(const AnimationBlendAxis& axis) noexcept {
    return HasUsableAnimationBlendRange(axis) && axis.gridDivisions > 0;
}

inline bool IsSnapping(const AnimationBlendAxis& axis) noexcept {
    return axis.snapToGrid && HasUsableGrid(axis);
}

inline double AxisRange(const AnimationBlendAxis& axis) noexcept {
    return static_cast<double>(axis.max) - static_cast<double>(axis.min);
}

// 눈금 cells칸의 폭(축 값)이다. HasUsableGrid인 축에만 쓴다. 곱한 뒤에 나눈다. 한 칸의 폭을 먼저
// 구해 곱하면 0이어야 할 눈금이 1e-14 같은 값이 되어 범위를 벗어난다.
inline double GridWidth(const AnimationBlendAxis& axis, double cells) noexcept {
    return cells * AxisRange(axis) / static_cast<double>(axis.gridDivisions);
}

// 두 눈금의 가운데면 앞의 것이다. 범위를 넘는 번호도 그대로 준다.
inline double RoundToLine(double cells) noexcept {
    return math::Ceil(cells - 0.5);
}

// 가장 가까운 눈금의 번호다.
inline double NearestLine(double cells, uint32 divisions) noexcept {
    return math::Clamp(RoundToLine(cells), 0.0, static_cast<double>(divisions));
}

inline double InCells(const AnimationBlendAxis& axis, float value) noexcept {
    return (static_cast<double>(value) - static_cast<double>(axis.min)) *
           static_cast<double>(axis.gridDivisions) / AxisRange(axis);
}

inline float LineValue(const AnimationBlendAxis& axis, double line) noexcept {
    return static_cast<float>(static_cast<double>(axis.min) + GridWidth(axis, line));
}

// 감싸는 축에서 범위 밖의 값을 안의 같은 입력으로 바꾼다. 두 끝은 같은 입력이지만 표본을 따로 둘
// 수 있으므로 범위 안의 값은 건드리지 않는다.
inline float WrapIntoRange(const AnimationBlendAxis& axis, float value) noexcept {
    if (value >= axis.min && value <= axis.max) {
        return value;
    }

    return math::Clamp(
        static_cast<float>(math::Wrap(static_cast<double>(value), static_cast<double>(axis.min),
                                      static_cast<double>(axis.max))),
        axis.min, axis.max);
}

} // namespace rocks::animation_blend_draft
