#include "AnimationSyncMarkerTable.h"

#include "AnimationSyncGroup.h"

#include <AnimationRuntime/AnimationClipData.h>
#include <AnimationRuntime/ClipTravel.h>
#include <AnimationRuntime/SyncMarkerPattern.h>
#include <Base/NumericLimits.h>
#include <Core/Assert.h>

namespace rocks {
namespace animation_sync_marker_table {

bool HasMarker(Span<const ClipSyncMarker> markers, Name name) noexcept {
    for (const ClipSyncMarker& marker : markers) {
        if (marker.name == name) {
            return true;
        }
    }

    return false;
}

// travel이 time초의 마커를 지났거나 거기에 닿았는지다. 떠난 자리의 마커는 앞 갱신이 셌다.
bool Passes(const ClipTravel& travel, double playLength, bool loop, double time) noexcept {
    const double start = travel.startSeconds;
    if (!loop) {
        return (time > start && time <= travel.endSeconds) ||
               (time < start && time >= travel.endSeconds);
    }

    // 바퀴를 펴서, 떠난 자리를 처음 벗어나는 마커가 끝 안에 있는지 본다.
    const double end = travel.endSeconds + static_cast<double>(travel.loops) * playLength;
    double at = time;
    if (end > start) {
        while (at <= start) {
            at += playLength;
        }

        return at <= end;
    }

    while (at >= start) {
        at -= playLength;
    }

    return at >= end;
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

void AnimationSyncMarkerTable::KeepCommon(Span<const ClipSyncMarker> markers) noexcept {
    usize kept = 0;
    for (usize at = 0; at < common_.Size(); ++at) {
        if (animation_sync_marker_table::HasMarker(markers, common_[at])) {
            common_[kept] = common_[at];
            ++kept;
        }
    }

    while (common_.Size() > kept) {
        (void)common_.TryPopBack();
    }
}

void AnimationSyncMarkerTable::Locate(const AnimationClipData& clip, const ClipTravel& travel,
                                      bool loop, AnimationSyncGroup& group) const noexcept {
    const double playLength = clip.playLength;
    ROCKS_ASSERT(playLength > 0.0 && group.passed.Capacity() >= common_.Size());
    // 반복하면 클립의 끝과 처음은 같은 지점이다.
    const double end = loop && travel.endSeconds >= playLength ? 0.0 : travel.endSeconds;
    const ClipSyncMarker* first = nullptr;
    const ClipSyncMarker* last = nullptr;
    const ClipSyncMarker* previous = nullptr;
    const ClipSyncMarker* next = nullptr;
    group.passed.Clear();
    for (const ClipSyncMarker& marker : clip.syncMarkers) {
        if (!common_.Contains(marker.name)) {
            continue;
        }

        const double time = marker.time;
        first = first != nullptr ? first : &marker;
        last = &marker;
        if (time <= end) {
            previous = &marker;
        } else if (next == nullptr) {
            next = &marker;
        }

        if (travel.Moved() && !group.passed.Contains(marker.name) &&
            animation_sync_marker_table::Passes(travel, playLength, loop, time)) {
            (void)group.passed.TryPushBack(marker.name);
        }
    }

    AnimationSyncPoint& point = group.point;
    point = AnimationSyncPoint();
    point.usesMarkers = true;
    double previousLap = 0.0;
    double nextLap = 0.0;
    if (loop && previous == nullptr) {
        previous = last;
        previousLap = -playLength;
    }

    if (loop && next == nullptr) {
        next = first;
        nextLap = playLength;
    }

    if (previous != nullptr) {
        point.previous = previous->name;
        point.previousSeconds = static_cast<float>(previous->time + previousLap - end);
    }

    if (next != nullptr) {
        point.next = next->name;
        point.nextSeconds = static_cast<float>(next->time + nextLap - end);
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

Result<AnimationSyncMarkerTable::Track>
AnimationSyncMarkerTable::AddRun(Span<const ClipSyncMarker> markers, double time) noexcept {
    ROCKS_ASSERT(period_ > 0);
    Track track;
    track.first = static_cast<uint32>(names_.Size());
    // 반복하지 않으므로 처음과 끝에 놓인 같은 이름을 하나로 보지 않게 길이를 두지 않는다.
    if (auto added = AppendSyncMarkers(markers, NumericLimits<double>::Max(), common_.View(),
                                       names_, seconds_);
        !added) {
        return Result<Track>::Failure(added.Error());
    }

    const uint32 count = static_cast<uint32>(names_.Size()) - track.first;
    const Span<const Name> names = names_.View().Slice(track.first, count);
    const Span<const double> seconds = seconds_.View().Slice(track.first, count);
    SyncMarkerRun best;
    for (uint32 edge = 0; edge + 1 < count; ++edge) {
        // 마커에 딱 놓였으면 앞의 구간과 뒤의 구간을 모두 본다.
        if (seconds[edge] > time || seconds[edge + 1] < time) {
            continue;
        }

        const SyncMarkerRun run = FindSyncMarkerRun(names_.View().Left(period_), names, edge);
        if (run.count > best.count) {
            best = run;
        }
    }

    // 모든 마커가 0초에 겹쳐 있으면 간 거리를 잴 수 없다.
    if (best.count > 0 && seconds[best.first + best.count - 1] > 0.0) {
        track.first += best.first;
        track.count = best.count;
        track.phase = static_cast<double>(best.phase);
        track.playLength = seconds[best.first + best.count - 1];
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
