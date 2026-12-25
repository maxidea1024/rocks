#include <AnimationGraph/AnimationBlendPlayback.h>
#include <AnimationGraph/AnimationClipPlayback.h>
#include <AnimationGraph/AnimationGraphInstance.h>
#include <AnimationRuntime/Blend/AnimationBlendExtraction.h>
#include <AnimationRuntime/Blend/AnimationBlendWeight.h>
#include <AnimationRuntime/ClipEventExtraction.h>
#include <AnimationRuntime/ClipEventQueue.h>
#include <AnimationRuntime/SharedAnimationClipEvaluation.h>

// 갱신에서 적어 둔 재생의 진행이다(Docs/Design/AnimationGraph 14.6절).
namespace rocks {

Result<void> AnimationGraphInstance::Advance() noexcept {
    rootMotion_.Reset();
    for (const AnimationPlaybackRecord& playback : playbacks_) {
        AnimationPoseRecord& record = records_[playback.node];
        auto advanced = playback.clip != nullptr ? AdvanceClip(*playback.clip, record)
                                                 : AdvanceBlend(*playback.blend, record);
        if (!advanced) {
            return advanced;
        }
    }

    return Result<void>::Success();
}

Result<void> AnimationGraphInstance::AdvanceClip(AnimationClipPlayback& playback,
                                                 AnimationPoseRecord& record) noexcept {
    const AnimationGraphData& data = binding_->Data();
    playback.Advance(data, step_.deltaSeconds);
    const AnimationClipData& clip = *data.clips[playback.Clip()].data;
    record.remaining = playback.RemainingTime(clip);
    const PlaybackShare share{record.weight * playback.weight_,
                              record.rootMotion * playback.rootMotion_, record.inactive};
    if (ExtractsRootMotion(share) && clip.rootMotion.enable && playback.Travel().Moved()) {
        rootMotion_.AccumulateWithBlend(
            ExtractSharedAnimationClipRootMotion(data.clips.View(), binding_->Clips(),
                                                 playback.Clip(), playback.Travel()),
            share.rootMotion);
    }

    if (step_.events == nullptr) {
        return Result<void>::Success();
    }

    clipHits_.Clear();
    if (auto found =
            ExtractClipEvents(clip.events.View(), clip.playLength, playback.Travel(), clipHits_);
        !found) {
        return found;
    }

    return QueueClipEvents(clip.events.View(), &clip, clipHits_.View(), EventFilter(share),
                           step_.events->random, events_);
}

Result<void> AnimationGraphInstance::AdvanceBlend(AnimationBlendPlayback& playback,
                                                  AnimationPoseRecord& record) noexcept {
    const AnimationBlendData& data = *binding_->Data().blends[playback.Blend()];
    playback.Advance(data, step_.deltaSeconds);
    record.remaining = playback.RemainingTime();
    const Span<const AnimationBlendSamplePlayback> samples = playback.Player().Samples();
    const PlaybackShare share{record.weight, record.rootMotion, record.inactive};
    if (ExtractsRootMotion(share)) {
        const Optional<Transform3f> moved =
            ExtractAnimationBlendRootMotion(data, binding_->BlendClips(playback.Blend()), samples);
        if (moved) {
            rootMotion_.AccumulateWithBlend(*moved, share.rootMotion);
        }
    }

    if (step_.events == nullptr) {
        return Result<void>::Success();
    }

    blendHits_.Clear();
    if (auto found = ExtractAnimationBlendEvents(data, samples, blendHits_); !found) {
        return found;
    }

    return QueueAnimationBlendEvents(data, blendHits_.View(), EventFilter(share),
                                     step_.events->random, events_);
}

ClipEventFilterContext
AnimationGraphInstance::EventFilter(const PlaybackShare& share) const noexcept {
    ClipEventFilterContext filter;
    filter.dedicatedServer = step_.events->dedicatedServer;
    filter.instanceWeight = share.weight;
    filter.predictedLod = step_.events->predictedLod;
    filter.inactive = share.inactive;
    return filter;
}

bool AnimationGraphInstance::ExtractsRootMotion(const PlaybackShare& share) const noexcept {
    return step_.extractRootMotion && share.rootMotion > ZeroAnimationBlendWeight;
}

} // namespace rocks
