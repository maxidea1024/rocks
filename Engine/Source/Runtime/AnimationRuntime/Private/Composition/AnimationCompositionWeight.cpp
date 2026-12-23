#include <AnimationRuntime/Composition/AnimationCompositionWeight.h>
#include <Core/Assert.h>
#include <Core/Math/Easing.h>
#include <Curves/TangentCurve.h>

namespace rocks {
namespace animation_composition_weight {

// InOut 곡선의 지수다(UE와 같다).
constexpr float QuadraticExponent = 2.0f;
constexpr float CubicExponent = 3.0f;
constexpr float QuarticExponent = 4.0f;
constexpr float QuinticExponent = 5.0f;

float EvaluateCustom(float alpha, const TangentCurve* curve) noexcept {
    ROCKS_ASSERT(curve != nullptr);
    const auto range = curve->TryGetTimeRange();
    ROCKS_ASSERT(range.IsOk());
    return curve->Evaluate(range.Value().Interpolate(alpha));
}

float Ease(BlendEasing easing, float alpha, const TangentCurve* customCurve) noexcept {
    switch (easing) {
    case BlendEasing::Linear:
        return alpha;
    // UE CubicInterp(0, 0, 1, 0, alpha)는 SmoothStep과 같은 식이다.
    case BlendEasing::Cubic:
    case BlendEasing::Hermite:
        return math::SmoothStep(0.0f, 1.0f, alpha);
    case BlendEasing::Sinusoidal:
        return (math::Sin(alpha * math::Pi<float> - math::HalfPi<float>) + 1.0f) / 2.0f;
    case BlendEasing::QuadraticInOut:
        return math::EaseInOutAlpha(alpha, QuadraticExponent);
    case BlendEasing::CubicInOut:
        return math::EaseInOutAlpha(alpha, CubicExponent);
    case BlendEasing::QuarticInOut:
        return math::EaseInOutAlpha(alpha, QuarticExponent);
    case BlendEasing::QuinticInOut:
        return math::EaseInOutAlpha(alpha, QuinticExponent);
    case BlendEasing::CircularIn:
        return math::CircularInAlpha(alpha);
    case BlendEasing::CircularOut:
        return math::CircularOutAlpha(alpha);
    case BlendEasing::CircularInOut:
        return math::CircularInOutAlpha(alpha);
    case BlendEasing::ExponentialIn:
        return math::ExpoInAlpha(alpha);
    case BlendEasing::ExponentialOut:
        return math::ExpoOutAlpha(alpha);
    case BlendEasing::ExponentialInOut:
        return math::ExpoInOutAlpha(alpha);
    case BlendEasing::Custom:
        return EvaluateCustom(alpha, customCurve);
    }

    // 열거 밖의 값은 에셋 검증이 거부한다.
    ROCKS_ASSERT(false);
    return alpha;
}

} // namespace animation_composition_weight

float EvaluateBlendEasing(BlendEasing easing, float alpha,
                          const TangentCurve* customCurve) noexcept {
    ROCKS_ASSERT(!math::IsNaN(alpha));
    const float clamped = math::Clamp(alpha, 0.0f, 1.0f);
    return math::Clamp(animation_composition_weight::Ease(easing, clamped, customCurve), 0.0f,
                       1.0f);
}

float EvaluateAnimationCompositionWeight(const AnimationCompositionWeightSpan& span,
                                         double time) noexcept {
    ROCKS_ASSERT(span.blendTime >= 0.0f);
    if (span.blendTime == 0.0f) {
        return span.to;
    }

    const double alpha =
        math::Clamp((time - span.startTime) / static_cast<double>(span.blendTime), 0.0, 1.0);
    return span.from + (span.to - span.from) * EvaluateBlendEasing(span.easing,
                                                                   static_cast<float>(alpha),
                                                                   span.customCurve);
}

} // namespace rocks
