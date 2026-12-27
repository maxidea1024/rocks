#include "AnimationBlendSampleTime.h"

#include <AnimationRuntime/Blend/AnimationBlendMarkers.h>
#include <AnimationRuntime/SyncMarkerPattern.h>
#include <Core/Move.h>

namespace rocks {

Result<void> BuildAnimationBlendMarkers(Span<const AnimationBlendSample> samples,
                                        Span<const SharedAnimationClip> clips,
                                        AnimationBlendMarkers& out) noexcept {
    AnimationBlendMarkers built(out.tracks.GetAllocator());
    Array<Name> names(out.tracks.GetAllocator());
    if (auto sized = built.tracks.TryResize(clips.Size()); !sized) {
        return sized;
    }

    for (usize at = 0; at < samples.Size(); ++at) {
        const AnimationBlendSample& sample = samples[at];
        const AnimationClipData& clip = *clips[sample.clip].data;
        AnimationBlendMarkerTrack& track = built.tracks[sample.clip];
        if (!animation_blend_detail::IsMovingSample(sample, clip) || clip.syncMarkers.IsEmpty() ||
            track.count > 0) {
            continue;
        }

        track.first = static_cast<uint32>(names.Size());
        if (auto added =
                AppendSyncMarkers(clip.syncMarkers.View(), static_cast<double>(clip.playLength),
                                  Span<const Name>(), names, built.seconds);
            !added) {
            return added;
        }

        track.count = static_cast<uint32>(names.Size()) - track.first;
        const Span<const Name> own = names.View().Slice(track.first, track.count);
        if (built.period == 0) {
            built.period = FindSyncMarkerPeriod(own);
        }

        // 공통 순서는 처음 찾은 클립의 앞부분이다.
        const Optional<uint32> phase = FindSyncMarkerPhase(names.View().Left(built.period), own);
        if (!phase) {
            built.tracks.Clear();
            built.seconds.Clear();
            built.period = 0;
            built.mismatchedSample = static_cast<uint32>(at);
            break;
        }

        track.phase = *phase;
    }

    if (built.period == 0) {
        built.tracks.Clear();
    }

    out = Move(built);
    return Result<void>::Success();
}

} // namespace rocks
