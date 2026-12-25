#include "AnimationSyncMarkerTable.h"

#include <AnimationRuntime/AnimationClipData.h>
#include <AnimationRuntime/SyncMarkerPattern.h>
#include <Core/Assert.h>

namespace rocks {
namespace animation_sync_marker_table {

bool HasMarker(const AnimationClipData& clip, Name name) noexcept {
    for (const ClipSyncMarker& marker : clip.syncMarkers) {
        if (marker.name == name) {
            return true;
        }
    }

    return false;
}

} // namespace animation_sync_marker_table

Result<void> AnimationSyncMarkerTable::Begin(const AnimationClipData& clip) noexcept {
    common_.Clear();
    names_.Clear();
    seconds_.Clear();
    period_ = 0;
    for (const ClipSyncMarker& marker : clip.syncMarkers) {
        if (common_.Contains(marker.name)) {
            continue;
        }

        if (auto pushed = common_.TryPushBack(marker.name); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

void AnimationSyncMarkerTable::KeepCommon(const AnimationClipData& clip) noexcept {
    usize kept = 0;
    for (usize at = 0; at < common_.Size(); ++at) {
        if (animation_sync_marker_table::HasMarker(clip, common_[at])) {
            common_[kept] = common_[at];
            ++kept;
        }
    }

    while (common_.Size() > kept) {
        (void)common_.TryPopBack();
    }
}

Result<AnimationSyncMarkerTable::Track>
AnimationSyncMarkerTable::Add(const AnimationClipData& clip) noexcept {
    ROCKS_ASSERT(HasCommon());
    Track track;
    track.first = static_cast<uint32>(names_.Size());
    track.playLength = clip.playLength;
    if (auto added = AppendSyncMarkers(clip.syncMarkers.View(), track.playLength, common_.View(),
                                       names_, seconds_);
        !added) {
        return Result<Track>::Failure(added.Error());
    }

    track.count = static_cast<uint32>(names_.Size()) - track.first;
    const Span<const Name> names = names_.View().Slice(track.first, track.count);
    if (track.first == 0) {
        period_ = FindSyncMarkerPeriod(names);
        ROCKS_ASSERT(period_ > 0);
    }

    // 기준은 처음 더한 클립의 앞부분이다.
    if (const Optional<uint32> phase = FindSyncMarkerPhase(names_.View().Left(period_), names)) {
        track.phase = static_cast<double>(*phase);
        track.matches = true;
    }

    return Result<Track>::Success(track);
}

SyncMarkerTimes AnimationSyncMarkerTable::Times(const Track& track, bool loop) const noexcept {
    SyncMarkerTimes times;
    times.seconds = seconds_.View().Slice(track.first, track.count);
    times.playLength = track.playLength;
    times.loop = loop;
    return times;
}

} // namespace rocks
