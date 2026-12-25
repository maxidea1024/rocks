#include "../ClipEventRange.h"

#include <AnimationRuntime/Blend/AnimationBlendData.h>
#include <AnimationRuntime/Blend/AnimationBlendExtraction.h>
#include <AnimationRuntime/ClipEventQueue.h>
#include <AnimationRuntime/RootMotion.h>
#include <AnimationRuntime/RootMotionAccumulator.h>
#include <AnimationRuntime/SharedAnimationClipBinding.h>
#include <Core/Assert.h>

namespace rocks {

Result<void> ExtractAnimationBlendEvents(const AnimationBlendData& data,
                                         Span<const AnimationBlendSamplePlayback> samples,
                                         Array<AnimationBlendEventHit>& out) noexcept {
    for (const AnimationBlendSamplePlayback& playback : samples) {
        if (!playback.sendsEvents) {
            continue;
        }

        const uint32 index = data.samples[playback.sample].clip;
        const AnimationClipData& clip = *data.clips[index].data;
        if (auto visited = animation_runtime_detail::VisitClipTravelEvents(
                clip.events.View(), clip.playLength, playback.travel,
                [&out, index](const ClipEventHit& hit) noexcept {
                    return out.TryPushBack({index, hit});
                });
            !visited) {
            return visited;
        }
    }

    return Result<void>::Success();
}

Result<void> QueueAnimationBlendEvents(const AnimationBlendData& data,
                                       Span<const AnimationBlendEventHit> hits,
                                       const ClipEventFilterContext& context, RandomStream& random,
                                       Array<QueuedClipEvent>& queue) noexcept {
    for (const AnimationBlendEventHit& hit : hits) {
        const AnimationClipData& clip = *data.clips[hit.clip].data;
        if (auto queued =
                QueueClipEvents(clip.events.View(), &clip, Span<const ClipEventHit>(&hit.event, 1),
                                context, random, queue);
            !queued) {
            return queued;
        }
    }

    return Result<void>::Success();
}

Optional<Transform3f>
ExtractAnimationBlendRootMotion(const AnimationBlendData& data, Span<const ClipBinding> bindings,
                                Span<const AnimationBlendSamplePlayback> samples) noexcept {
    ROCKS_ASSERT(bindings.Size() == data.clips.Size());
    if (!data.hasRootMotion) {
        return {};
    }

    RootMotionAccumulator motion;
    for (const AnimationBlendSamplePlayback& playback : samples) {
        const uint32 index = data.samples[playback.sample].clip;
        const AnimationClipData& clip = *data.clips[index].data;
        if (!playback.travel.Moved() || !clip.rootMotion.enable ||
            !(playback.weight > ZeroAnimationBlendWeight)) {
            continue;
        }

        ClipPoseContext context;
        context.interpolation = clip.interpolation;
        context.rootMotion = clip.rootMotion;
        const bool additive = clip.additiveType != AdditiveType::None;
        const AdditiveClipInput input =
            additive ? SharedAnimationClipAdditiveInput(data.clips.View(), bindings, index)
                     : AdditiveClipInput{};
        motion.AccumulateWithBlend(ExtractRootMotion(bindings[index], clip.playback, context,
                                                     playback.travel, additive ? &input : nullptr),
                                   playback.weight);
    }

    if (!motion.HasRootMotion()) {
        return {};
    }

    motion.MakeUpToFullWeight();
    return motion.Transform();
}

} // namespace rocks
