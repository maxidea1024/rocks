#include "../PoseMath.h"

#include <AnimationRuntime/Composition/AnimationCompositionData.h>
#include <AnimationRuntime/Composition/AnimationSlotWeights.h>
#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>

namespace rocks {

bool AnimationSlotWeights::CoversSource() const noexcept {
    return !animation_runtime_detail::IsRelevantWeight(source);
}

bool UsesAnimationSlot(const AnimationSlotPlayback& playback) noexcept {
    ROCKS_ASSERT(playback.composition != nullptr);
    ROCKS_ASSERT(playback.track < playback.composition->tracks.Size());
    return !playback.composition->tracks[playback.track].segments.IsEmpty();
}

float AnimationSlotWeights::Of(const AnimationSlotPlayback& playback) const noexcept {
    return UsesAnimationSlot(playback) ? playback.weight / divisor : 0.0f;
}

AnimationSlotWeights
ComputeAnimationSlotWeights(Span<const AnimationSlotPlayback> playbacks) noexcept {
    float total = 0.0f;
    for (const AnimationSlotPlayback& playback : playbacks) {
        ROCKS_ASSERT(math::IsFinite(playback.weight) && playback.weight >= 0.0f);
        total += UsesAnimationSlot(playback) ? playback.weight : 0.0f;
    }

    AnimationSlotWeights weights;
    weights.divisor = math::Max(total, 1.0f);
    for (const AnimationSlotPlayback& playback : playbacks) {
        const AdditiveType type = playback.composition->tracks[playback.track].additiveType;
        if (type == AdditiveType::None) {
            weights.source -= weights.Of(playback);
        }
    }

    // 나누며 생긴 반올림으로 0보다 작아질 수 있다.
    weights.source = math::Max(weights.source, 0.0f);
    return weights;
}

} // namespace rocks
