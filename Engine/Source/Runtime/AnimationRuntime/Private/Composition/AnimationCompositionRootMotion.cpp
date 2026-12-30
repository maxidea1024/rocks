#include "AnimationCompositionSegmentLoops.h"

#include <AnimationRuntime/Composition/AnimationCompositionBinding.h>
#include <AnimationRuntime/Composition/AnimationCompositionData.h>
#include <AnimationRuntime/Composition/AnimationCompositionExtraction.h>
#include <AnimationRuntime/RootMotion.h>
#include <AnimationRuntime/RootMotionAccumulator.h>
#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>

namespace rocks {

namespace animation_composition_detail {

// 타임라인 begin에서 end까지 가운데 세그먼트 하나를 지나는 부분을 반복마다 나눠 motion에 이어
// 붙인다. begin > end면 역재생이다.
void AccumulateAnimationCompositionSegment(const AnimationCompositionData& composition,
                                           const AnimationCompositionBinding& binding,
                                           const AnimationCompositionPlacedSegment& segment,
                                           double begin, double end,
                                           RootMotionAccumulator& motion) noexcept {
    const bool forward = begin <= end;
    const double low = math::Min(begin, end);
    const double high = math::Max(begin, end);
    if (high <= segment.start || low >= segment.start + segment.length) {
        return;
    }

    const AnimationClipData& clip = *composition.clips[segment.clip].data;
    if (!clip.rootMotion.enable) {
        return;
    }

    ClipPoseContext context;
    context.interpolation = clip.interpolation;
    context.rootMotion = clip.rootMotion;
    const bool additive = clip.additiveType != AdditiveType::None;
    const AdditiveClipInput additiveInput =
        additive ? AnimationCompositionAdditiveInput(composition, binding, segment.clip)
                 : AdditiveClipInput{};

    const AnimationCompositionSegmentLoops loops(segment);
    const uint32 first = loops.First(low);
    const uint32 count = loops.Last(high) - first + 1;
    for (uint32 index = 0; index < count; ++index) {
        const uint32 loop = forward ? first + index : first + (count - 1 - index);
        const double pieceBegin = math::Clamp(begin, loops.Start(loop), loops.End(loop));
        const double pieceEnd = math::Clamp(end, loops.Start(loop), loops.End(loop));
        if (pieceBegin == pieceEnd) {
            continue;
        }

        motion.Accumulate(ExtractRootMotionFromRange(
            binding.clips[segment.clip], clip.playback, loops.ClipTime(loop, pieceBegin),
            loops.ClipTime(loop, pieceEnd), context, additive ? &additiveInput : nullptr));
    }
}

} // namespace animation_composition_detail

Transform3f
ExtractAnimationCompositionRootMotion(const AnimationCompositionData& composition,
                                      const AnimationCompositionBinding& binding,
                                      Span<const AnimationCompositionRange> ranges) noexcept {
    ROCKS_ASSERT(binding.clips.Size() == composition.clips.Size());
    if (!composition.hasRootMotion) {
        return Transform3f::Identity();
    }

    const Array<AnimationCompositionPlacedSegment>& segments = composition.tracks[0].segments;
    RootMotionAccumulator motion;
    for (const AnimationCompositionRange& range : ranges) {
        const bool forward = range.begin <= range.end;
        for (usize index = 0; index < segments.Size(); ++index) {
            const usize at = forward ? index : segments.Size() - 1 - index;
            animation_composition_detail::AccumulateAnimationCompositionSegment(
                composition, binding, segments[at], static_cast<double>(range.begin),
                static_cast<double>(range.end), motion);
        }
    }

    return motion.Transform();
}

} // namespace rocks
