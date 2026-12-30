#include <AnimationRuntime/Blend/AnimationBlendRateScale.h>
#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>

namespace rocks {
namespace animation_blend_rate_scale {

// 값을 divisor로 나눈 비율을 곱할지다. 거의 같거나(UE FVector::Equals의 허용 오차) 나눌 수 없으면
// 곱하지 않는다.
bool HasRatio(double value, double divisor) noexcept {
    return divisor != 0.0 && !math::IsNearlyEqual(value, divisor, math::KindaSmallNumber<double>);
}

} // namespace animation_blend_rate_scale

double AnimationBlendRateScale(Span<const AnimationBlendAxis> axes, AnimationBlendRateAxis rateAxis,
                               Vec2d input, Vec2d smoothed) noexcept {
    using namespace animation_blend_rate_scale;
    if (rateAxis == AnimationBlendRateAxis::None) {
        return 1.0;
    }

    const bool first = rateAxis == AnimationBlendRateAxis::First;
    const usize at = first ? 0 : 1;
    ROCKS_ASSERT(at < axes.Size() && !axes[at].wrapInput);
    const double wanted = first ? input.x : input.y;
    const double value = first ? smoothed.x : smoothed.y;
    const double clamped =
        math::Clamp(value, static_cast<double>(axes[at].min), static_cast<double>(axes[at].max));
    // 완화한 값이 0에 아주 가까우면 첫 비율이 무한대, 둘째 비율이 0일 수 있다. 둘 다 곱할 때는
    // 완화한 값을 지워 한 번에 나눈다.
    double scale = 1.0;
    if (HasRatio(wanted, value)) {
        scale = wanted / (HasRatio(value, clamped) ? clamped : value);
    } else if (HasRatio(value, clamped)) {
        scale = value / clamped;
    }

    return math::Clamp(scale, -AnimationBlendMaxRateScale, AnimationBlendMaxRateScale);
}

} // namespace rocks
