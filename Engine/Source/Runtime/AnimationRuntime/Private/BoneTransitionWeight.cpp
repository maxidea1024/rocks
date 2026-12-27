#include "PoseMath.h"

#include <AnimationRuntime/BoneTransitionWeight.h>
#include <AnimationRuntime/Composition/AnimationCompositionWeight.h>
#include <AnimationRuntime/PoseBlendProfile.h>
#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>

namespace rocks {

float EvaluateBoneBlendEasing(const BoneTransitionProgress& progress, float scale) noexcept {
    float alpha = 1.0f;
    if (animation_runtime_detail::IsFullWeight(scale)) {
        alpha = progress.alpha;
    } else if (animation_runtime_detail::IsRelevantWeight(scale)) {
        alpha = progress.alpha / scale;
    }

    return EvaluateBlendEasing(progress.easing, alpha, progress.customCurve);
}

float ScaleIncomingBoneWeight(float weight, float scale) noexcept {
    return math::Max(weight * scale, animation_runtime_detail::ZeroAnimWeightThreshold);
}

float ScaleOutgoingBoneWeight(float weight, float scale) noexcept {
    const float scaled = animation_runtime_detail::IsRelevantWeight(scale) ? weight / scale : 1.0f;
    return math::Max(scaled, animation_runtime_detail::ZeroAnimWeightThreshold);
}

void EvaluateBoneTransitionWeights(const PoseBlendProfile& profile,
                                   const BoneTransitionProgress& progress, Span<const uint16> bones,
                                   Span<float> out) noexcept {
    ROCKS_ASSERT(out.Size() == profile.scales.Size());
    constexpr float FullScale = 1.0f;
    // 대부분의 본은 배율이 1이다.
    const float weight = EvaluateBoneBlendEasing(progress, FullScale);
    for (const uint16 bone : bones) {
        const float scale = profile.scales[bone];
        if (scale == FullScale) {
            out[bone] = weight;
        } else if (profile.mode == BoneBlendProfileMode::TimeFactor) {
            out[bone] = EvaluateBoneBlendEasing(progress, scale);
        } else {
            const float incoming = ScaleIncomingBoneWeight(weight, scale);
            out[bone] = incoming / (incoming + ScaleOutgoingBoneWeight(1.0f - weight, scale));
        }
    }
}

} // namespace rocks
