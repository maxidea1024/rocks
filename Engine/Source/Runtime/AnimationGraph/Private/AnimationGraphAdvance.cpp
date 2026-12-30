#include "AnimationGraphUnit.h"
#include "AnimationSyncGroups.h"

#include <AnimationGraph/AnimationBlendPlayback.h>
#include <AnimationGraph/AnimationClipPlayback.h>
#include <AnimationGraph/AnimationGraphInstance.h>
#include <AnimationRuntime/Blend/AnimationBlendExtraction.h>
#include <AnimationRuntime/Blend/AnimationBlendWeight.h>
#include <AnimationRuntime/ClipEventExtraction.h>
#include <AnimationRuntime/ClipEventQueue.h>
#include <AnimationRuntime/SharedAnimationClipEvaluation.h>

// 갱신에서 적어 둔 재생의 진행이다(Docs/Design/AnimationGraph 14.6, 18.3절).
namespace rocks {

Result<void> AnimationGraphInstance::Advance() noexcept {
    rootMotion_.Reset();
    AnimationSyncUpdate update;
    update.playbacks = playbacks_.View();
    update.update = update_;
    update.succeeded = succeeded_;
    update.deltaSeconds = step_.deltaSeconds;
    update.compositions = step_.compositions;
    update.warnings = &syncWarnings_;
    if (auto advanced = syncGroups_->Advance(update); !advanced) {
        return advanced;
    }

    // 시간을 모두 옮긴 뒤에 적은 순서대로 뽑는다. 그룹이 있어도 이벤트의 순서가 같다.
    for (const AnimationPlaybackRecord& playback : playbacks_) {
        const AnimationGraphBinding& binding = playback.unit->Binding();
        AnimationPoseRecord& record = playback.unit->Record(playback.node);
        auto collected = playback.clip != nullptr ? CollectClip(binding, *playback.clip, record)
                                                  : CollectBlend(binding, *playback.blend, record);
        if (!collected) {
            return collected;
        }
    }

    // 바깥 단위가 앞에 있다. 안쪽부터 적어야 두 겹 안의 재생도 올라온다.
    for (usize index = units_.Size(); index > 0; --index) {
        units_[index - 1]->PassRemainingTime();
    }

    return Result<void>::Success();
}

Result<void> AnimationGraphInstance::CollectClip(const AnimationGraphBinding& binding,
                                                 const AnimationClipPlayback& playback,
                                                 AnimationPoseRecord& record) noexcept {
    const AnimationGraphData& data = binding.Data();
    const AnimationClipData& clip = *data.clips[playback.Clip()].data;
    record.remaining = playback.RemainingTime(clip);
    const PlaybackShare share{record.weight * playback.weight_,
                              record.rootMotion * playback.rootMotion_, record.inactive};
    if (ExtractsRootMotion(share) && clip.rootMotion.enable && playback.Travel().Moved()) {
        rootMotion_.AccumulateWithBlend(
            ExtractSharedAnimationClipRootMotion(data.clips.View(), binding.Clips(),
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

Result<void> AnimationGraphInstance::CollectBlend(const AnimationGraphBinding& binding,
                                                  const AnimationBlendPlayback& playback,
                                                  AnimationPoseRecord& record) noexcept {
    const AnimationBlendData& data = *binding.Data().blends[playback.Blend()];
    record.remaining = playback.RemainingTime();
    const Span<const AnimationBlendSamplePlayback> samples = playback.Player().Samples();
    const PlaybackShare share{record.weight, record.rootMotion, record.inactive};
    if (ExtractsRootMotion(share)) {
        const Optional<Transform3f> moved =
            ExtractAnimationBlendRootMotion(data, binding.BlendClips(playback.Blend()), samples);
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
