#include <AnimationRuntime/Blend/AnimationBlendRateScale.h>
#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>

namespace rocks {
namespace animation_blend_rate_scale {

// 값을 divisor로 나눈 비율이다. 거의 같거나(UE FVector::Equals의 허용 오차) 나눌 수 없으면 1이다.
double Ratio(double value, double divisor) noexcept {
    if (divisor == 0.0 || math::IsNearlyEqual(value, divisor, math::KindaSmallNumber<double>)) {
        return 1.0;
    }

    return value / divisor;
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
    // 완화한 값이 0에 아주 가까우면 비율이 무한대일 수 있다. 0과 곱해지지 않으므로 상한이 된다.
    return math::Clamp(Ratio(wanted, value) * Ratio(value, clamped), -AnimationBlendMaxRateScale,
                       AnimationBlendMaxRateScale);
}

} // namespace rocks
