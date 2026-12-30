#include "../PoseMath.h"

#include <AnimationRuntime/Composition/AnimationCompositionWeight.h>
#include <AnimationRuntime/PoseBlendProfile.h>
#include <AnimationRuntime/PoseSkeleton.h>
#include <Core/Assert.h>
#include <Core/Math/Easing.h>
#include <Core/Math/MathUtility.h>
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

using BlendProfiles = InlineArray<const PoseBlendProfile*, MaxAnimationCompositionBlendSteps>;

// 모든 단계에서 재생 가중과 똑같이 가는 본인지다. 대부분의 본이 그렇다.
bool FollowsPlayWeight(const BlendProfiles& profiles, uint16 bone) noexcept {
    for (const PoseBlendProfile* profile : profiles) {
        if (profile != nullptr &&
            (profile->mode != BoneBlendProfileMode::TimeFactor ||
             !animation_runtime_detail::IsFullWeight(profile->scales[bone]))) {
            return false;
        }
    }

    return true;
}

// 가중이 value인 본을 단계 하나만큼 진행한다. endWeight는 이 단계까지 진행한 재생 가중이다.
float AdvanceBoneWeight(const AnimationCompositionBlendStep& step, const PoseBlendProfile* profile,
                        uint16 bone, float value, float endWeight) noexcept {
    const float scale = profile != nullptr ? profile->scales[bone] : 1.0f;
    if (profile != nullptr && profile->mode == BoneBlendProfileMode::WeightFactor) {
        return math::Max(endWeight * scale, animation_runtime_detail::ZeroAnimWeightThreshold);
    }

    const float alpha = animation_runtime_detail::IsRelevantWeight(scale)
                            ? step.alpha / math::Min(scale, 1.0f)
                            : 1.0f;
    const float moved = EvaluateBlendEasing(step.easing, alpha, step.customCurve);
    return math::Max(value + moved * (step.to - value),
                     animation_runtime_detail::ZeroAnimWeightThreshold);
}

} // namespace animation_composition_weight

float EvaluateBlendEasing(BlendEasing easing, float alpha,
                          const TangentCurve* customCurve) noexcept {
    ROCKS_ASSERT(!math::IsNaN(alpha));
    const float clamped = math::Clamp(alpha, 0.0f, 1.0f);
    return math::Clamp(animation_composition_weight::Ease(easing, clamped, customCurve), 0.0f,
                       1.0f);
}

float AnimationCompositionBlendAlpha(const AnimationCompositionWeightSpan& span,
                                     double time) noexcept {
    ROCKS_ASSERT(span.blendTime >= 0.0);
    return span.blendTime == 0.0 ? 1.0f
                                 : static_cast<float>(math::Clamp(
                                       (time - span.startTime) / span.blendTime, 0.0, 1.0));
}

float EvaluateAnimationCompositionWeight(const AnimationCompositionWeightSpan& span,
                                         double time) noexcept {
    ROCKS_ASSERT(span.blendTime >= 0.0);
    if (span.blendTime == 0.0) {
        return span.to;
    }

    return span.from +
           (span.to - span.from) * EvaluateBlendEasing(span.easing,
                                                       AnimationCompositionBlendAlpha(span, time),
                                                       span.customCurve);
}

void EvaluateBoneBlendWeights(const PoseSkeleton& skeleton,
                              const AnimationCompositionBlendSteps& steps, float weight,
                              Span<const uint16> bones, Span<float> out) noexcept {
    using namespace animation_composition_weight;
    ROCKS_ASSERT(out.Size() == skeleton.BoneCount());
    BlendProfiles profiles;
    for (const AnimationCompositionBlendStep& step : steps) {
        profiles.PushBack(skeleton.FindBlendProfile(step.boneProfile));
    }

    for (const uint16 bone : bones) {
        if (FollowsPlayWeight(profiles, bone)) {
            out[bone] = weight;
            continue;
        }

        float value = steps[0].from;
        for (usize index = 0; index < steps.Size(); ++index) {
            const float endWeight = index + 1 < steps.Size() ? steps[index + 1].from : weight;
            value = AdvanceBoneWeight(steps[index], profiles[index], bone, value, endWeight);
        }

        out[bone] = value;
    }
}

} // namespace rocks
