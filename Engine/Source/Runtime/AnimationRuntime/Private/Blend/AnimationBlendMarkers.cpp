#include "AnimationBlendSampleTime.h"

#include <AnimationRuntime/Blend/AnimationBlendMarkers.h>
#include <Core/Move.h>

namespace rocks {
namespace animation_blend_markers {

// 같은 순간으로 보는 두 마커의 시간 차이(초)다.
constexpr double SameMarkerSeconds = 1.0e-4;

// 클립의 마커를 겹친 것을 빼고 names와 seconds의 끝에 더한다.
Result<void> AppendMarkers(const AnimationClipData& clip, Array<Name>& names,
                           Array<double>& seconds) noexcept {
    const usize first = names.Size();
    for (const ClipSyncMarker& marker : clip.syncMarkers) {
        const double time = static_cast<double>(marker.time);
        if (names.Size() > first && names.Last() == marker.name &&
            time - seconds.Last() <= SameMarkerSeconds) {
            continue;
        }

        if (auto pushed = names.TryPushBack(marker.name); !pushed) {
            return pushed;
        }

        if (auto pushed = seconds.TryPushBack(time); !pushed) {
            return pushed;
        }
    }

    // 반복하면 클립의 끝과 처음은 같은 순간이다.
    const double wrapped =
        static_cast<double>(clip.playLength) + (names.Size() > first ? seconds[first] : 0.0);
    if (names.Size() > first + 1 && names.Last() == names[first] &&
        wrapped - seconds.Last() <= SameMarkerSeconds) {
        (void)names.TryPopBack();
        (void)seconds.TryPopBack();
    }

    return Result<void>::Success();
}

// 되풀이되는 가장 짧은 순서의 길이다. [L, R, L, R]이면 2다.
uint32 FindPeriod(Span<const Name> names) noexcept {
    const usize count = names.Size();
    for (usize period = 1; period < count; ++period) {
        if (count % period != 0) {
            continue;
        }

        usize at = period;
        while (at < count && names[at] == names[at - period]) {
            ++at;
        }

        if (at == count) {
            return static_cast<uint32>(period);
        }
    }

    return static_cast<uint32>(count);
}

// names가 공통 순서의 반복이면 첫 이름의 자리를 out에 쓴다. 공통 순서에 되풀이가 없으므로 자리는
// 하나뿐이다.
bool FindPhase(Span<const Name> common, Span<const Name> names, uint32& out) noexcept {
    if (names.Size() % common.Size() != 0) {
        return false;
    }

    for (usize phase = 0; phase < common.Size(); ++phase) {
        usize at = 0;
        while (at < names.Size() && names[at] == common[(at + phase) % common.Size()]) {
            ++at;
        }

        if (at == names.Size()) {
            out = static_cast<uint32>(phase);
            return true;
        }
    }

    return false;
}

} // namespace animation_blend_markers

Result<void> BuildAnimationBlendMarkers(Span<const AnimationBlendSample> samples,
                                        Span<const SharedAnimationClip> clips,
                                        AnimationBlendMarkers& out) noexcept {
    using namespace animation_blend_markers;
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
        if (auto added = AppendMarkers(clip, names, built.seconds); !added) {
            return added;
        }

        track.count = static_cast<uint32>(names.Size()) - track.first;
        const Span<const Name> own = names.View().Slice(track.first, track.count);
        if (built.period == 0) {
            built.period = FindPeriod(own);
        }

        // 공통 순서는 처음 찾은 클립의 앞부분이다.
        if (!FindPhase(names.View().Left(built.period), own, track.phase)) {
            built.tracks.Clear();
            built.seconds.Clear();
            built.period = 0;
            built.mismatchedSample = static_cast<uint32>(at);
            break;
        }
    }

    if (built.period == 0) {
        built.tracks.Clear();
    }

    out = Move(built);
    return Result<void>::Success();
}

} // namespace rocks
