#include <AnimationRuntime/Blend/AnimationBlendInput.h>

#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>

namespace rocks {
namespace animation_blend_input {

// 범위 밖의 값을 반대쪽에서 이어지게 옮긴다. 범위의 정수 배만큼 벗어난 값은 넘어간 쪽의 끝이다
// (UE FMath::Wrap과 같다 — math::Wrap은 max를 min으로 바꾸므로 쓰지 않는다).
double WrapToRange(double value, double min, double max) noexcept {
    if (value < min) {
        const double offset = math::Fmod(min - value, max - min);
        return offset != 0.0 ? max - offset : min;
    }

    if (value > max) {
        const double offset = math::Fmod(value - max, max - min);
        return offset != 0.0 ? min + offset : max;
    }

    return value;
}

double ClampToAxis(const AnimationBlendAxis& axis, double value) noexcept {
    const double min = static_cast<double>(axis.min);
    const double max = static_cast<double>(axis.max);
    return axis.wrapInput ? WrapToRange(value, min, max) : math::Clamp(value, min, max);
}

double NormalizeToAxis(const AnimationBlendAxis& axis, double value) noexcept {
    const double min = static_cast<double>(axis.min);
    return (value - min) / (static_cast<double>(axis.max) - min);
}

} // namespace animation_blend_input

Vec2d ClampAnimationBlendInput(Span<const AnimationBlendAxis> axes, Vec2d input) noexcept {
    using namespace animation_blend_input;
    ROCKS_ASSERT(!axes.IsEmpty());
    return Vec2d(ClampToAxis(axes[0], input.x),
                 axes.Size() > 1 ? ClampToAxis(axes[1], input.y) : 0.0);
}

Vec2d NormalizeAnimationBlendInput(Span<const AnimationBlendAxis> axes, Vec2d input) noexcept {
    using namespace animation_blend_input;
    ROCKS_ASSERT(!axes.IsEmpty());
    return Vec2d(NormalizeToAxis(axes[0], input.x),
                 axes.Size() > 1 ? NormalizeToAxis(axes[1], input.y) : 0.0);
}

} // namespace rocks
