#include <Animation/AnimationClip.h>
#include <AnimationRuntime/SyncMarkerQuery.h>
#include <Base/NumericLimits.h>
#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>

namespace rocks {

namespace {

bool IsValidMarkerIndex(Span<const ClipSyncMarker> markers, int32 index) noexcept {
    return index == ClipMarkerBoundary ||
           (index >= 0 && static_cast<usize>(index) < markers.Size());
}

bool ContainsMarkerName(Span<const Name> names, Name name) noexcept {
    for (const Name candidate : names) {
        if (candidate == name) {
            return true;
        }
    }

    return false;
}

// marker 번호의 시간이다(Boundary면 boundaryTime).
float SyncMarkerTime(Span<const ClipSyncMarker> markers, int32 index, float boundaryTime) noexcept {
    return index == ClipMarkerBoundary ? boundaryTime : markers[static_cast<usize>(index)].time;
}

} // namespace

Result<void> CollectUniqueMarkerNames(Span<const ClipSyncMarker> markers,
                                      Array<Name>& out) noexcept {
    out.Clear();
    for (const ClipSyncMarker& marker : markers) {
        if (ContainsMarkerName(out.View(), marker.name)) {
            continue;
        }

        if (auto pushed = out.TryPushBack(marker.name); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

void FindMarkersForTime(Span<const ClipSyncMarker> markers, float playLength, float time, bool loop,
                        Span<const Name> validNames, ClipMarkerPair& previous,
                        ClipMarkerPair& next) noexcept {
    const int32 firstLap = loop ? -1 : 0;
    const int32 endLap = loop ? 2 : 1;
    previous.markerIndex = ClipMarkerBoundary;
    previous.timeToMarker = -time;
    next.markerIndex = ClipMarkerBoundary;
    next.timeToMarker = playLength - time;
    for (int32 lap = firstLap; lap < endLap; ++lap) {
        const float lapTime = static_cast<float>(lap) * playLength;
        for (usize index = 0; index < markers.Size(); ++index) {
            if (!ContainsMarkerName(validNames, markers[index].name)) {
                continue;
            }

            const float markerTime = markers[index].time + lapTime;
            if (markerTime < time) {
                previous.markerIndex = static_cast<int32>(index);
                previous.timeToMarker = markerTime - time;
            } else {
                next.markerIndex = static_cast<int32>(index);
                next.timeToMarker = markerTime - time;
                break;
            }
        }

        if (next.markerIndex != ClipMarkerBoundary) {
            break;
        }
    }
}

MarkerSyncPosition MakeMarkerSyncPosition(Span<const ClipSyncMarker> markers, float playLength,
                                          int32 previousIndex, int32 nextIndex,
                                          float time) noexcept {
    ROCKS_ASSERT(IsValidMarkerIndex(markers, previousIndex) &&
                 IsValidMarkerIndex(markers, nextIndex));
    MarkerSyncPosition position;
    float previousTime = SyncMarkerTime(markers, previousIndex, 0.0f);
    float nextTime = SyncMarkerTime(markers, nextIndex, playLength);
    if (previousIndex != ClipMarkerBoundary) {
        position.previousMarker = markers[static_cast<usize>(previousIndex)].name;
    }

    if (nextIndex != ClipMarkerBoundary) {
        position.nextMarker = markers[static_cast<usize>(nextIndex)].name;
    }

    // 반복 넘김(UE와 같은 식).
    if (previousTime > nextTime) {
        previousTime = previousTime > time ? previousTime - playLength : previousTime;
        nextTime = nextTime < time ? nextTime + playLength : nextTime;
    } else if (previousTime > time) {
        time += playLength;
    }

    if (previousTime == nextTime) {
        previousTime -= playLength;
    }

    ROCKS_ASSERT(nextTime > previousTime);
    position.positionBetweenMarkers = (time - previousTime) / (nextTime - previousTime);
    return position;
}

float TimeFromMarkers(Span<const ClipSyncMarker> markers, float playLength,
                      ClipMarkerPair& previous, ClipMarkerPair& next, float position) noexcept {
    ROCKS_ASSERT(IsValidMarkerIndex(markers, previous.markerIndex) &&
                 IsValidMarkerIndex(markers, next.markerIndex));
    float previousTime = SyncMarkerTime(markers, previous.markerIndex, 0.0f);
    const float nextTime = SyncMarkerTime(markers, next.markerIndex, playLength);
    if (previousTime >= nextTime) {
        previousTime -= playLength;
    }

    float time = previousTime + position * (nextTime - previousTime);
    previous.timeToMarker = previousTime - time;
    next.timeToMarker = nextTime - time;
    // 역재생 반복 넘김.
    if (time < 0.0f) {
        time += playLength;
    }

    return math::Clamp(time, 0.0f, playLength);
}

void FindMarkersForPosition(Span<const ClipSyncMarker> markers, float playLength,
                            const MarkerSyncPosition& position, bool loop, ClipMarkerPair& previous,
                            ClipMarkerPair& next, float& time) noexcept {
    previous.markerIndex = ClipMarkerUninitialized;
    next.markerIndex = ClipMarkerUninitialized;
    const float ratio = position.positionBetweenMarkers;
    // 반복이 아니면(전환 중) 그 자리에 머문다. 쓸 수 있는 위치가 없을 때도 같다.
    if (!loop || (position.previousMarker.IsNone() && position.nextMarker.IsNone())) {
        previous.markerIndex = ClipMarkerBoundary;
        next.markerIndex = ClipMarkerBoundary;
        for (usize index = 0; index < markers.Size(); ++index) {
            const ClipSyncMarker& marker = markers[index];
            if (time > marker.time && marker.name == position.previousMarker) {
                previous.markerIndex = static_cast<int32>(index);
                previous.timeToMarker = marker.time - time;
            } else if (time < marker.time && marker.name == position.nextMarker) {
                next.markerIndex = static_cast<int32>(index);
                next.timeToMarker = marker.time - time;
                break;
            }
        }

        // UE ensureMsgf(:4268): 그 자리 시간은 클립 안이어야 한다.
        ROCKS_ASSERT(time >= 0.0f && time <= playLength);
        return;
    }

    if (position.previousMarker.IsNone()) {
        previous.markerIndex = ClipMarkerBoundary;
        for (usize index = 0; index < markers.Size(); ++index) {
            if (markers[index].name == position.nextMarker) {
                next.markerIndex = static_cast<int32>(index);
                time = TimeFromMarkers(markers, playLength, previous, next, ratio);
                return;
            }
        }

        ROCKS_ASSERT(false);
        return;
    }

    if (position.nextMarker.IsNone()) {
        next.markerIndex = ClipMarkerBoundary;
        for (usize index = markers.Size(); index > 0; --index) {
            if (markers[index - 1].name == position.previousMarker) {
                previous.markerIndex = static_cast<int32>(index - 1);
                time = TimeFromMarkers(markers, playLength, previous, next, ratio);
                return;
            }
        }

        ROCKS_ASSERT(false);
        return;
    }

    // 반복이고 두 이름이 있다: 입력 시간에 가장 가까운 짝을 고른다.
    const usize count = markers.Size();
    const float inputTime = time;
    float closest = NumericLimits<float>::Max();
    for (usize previousIndex = 0; previousIndex < count; ++previousIndex) {
        const ClipSyncMarker& previousMarker = markers[previousIndex];
        if (previousMarker.name != position.previousMarker) {
            continue;
        }

        for (usize step = previousIndex + 1; step < count + previousIndex + 1; ++step) {
            const usize nextIndex = step % count;
            if (markers[nextIndex].name != position.nextMarker) {
                continue;
            }

            float nextTime = markers[nextIndex].time;
            bool looped = false;
            if (nextTime < previousMarker.time) {
                nextTime += playLength;
                looped = true;
            }

            float candidate = previousMarker.time + ratio * (nextTime - previousMarker.time);
            float distance = math::Abs(candidate - inputTime);
            if (distance < closest) {
                closest = distance;
                previous.markerIndex = static_cast<int32>(previousIndex);
                next.markerIndex = static_cast<int32>(nextIndex);
                time = TimeFromMarkers(markers, playLength, previous, next, ratio);
            } else if (looped) {
                // 돌아간 짝은 끝 근처와 시작 근처 두 자리를 본다.
                candidate -= playLength;
                distance = math::Abs(candidate - inputTime);
                if (distance < closest) {
                    closest = distance;
                    previous.markerIndex = static_cast<int32>(previousIndex);
                    next.markerIndex = static_cast<int32>(nextIndex);
                    time = TimeFromMarkers(markers, playLength, previous, next, ratio);
                }
            }

            break;
        }

        // UE :4391–4405: 짝을 못 찾았으면 time 이전의 가장 가까운 marker를 앞으로 쓰고 끝낸다.
        if (previous.markerIndex == ClipMarkerUninitialized) {
            float remaining = time - previousMarker.time;
            usize use = previousIndex + 1;
            while (remaining > 0.0f && use < count) {
                remaining = time - markers[use].time;
                ++use;
            }

            previous.markerIndex = static_cast<int32>(use - 1);
            next.markerIndex = ClipMarkerBoundary;
            time = TimeFromMarkers(markers, playLength, previous, next, ratio);
            break;
        }
    }

    ROCKS_ASSERT(previous.markerIndex != ClipMarkerUninitialized &&
                 next.markerIndex != ClipMarkerUninitialized);
}

float FirstMatchingTime(Span<const ClipSyncMarker> markers,
                        const MarkerSyncPosition& position) noexcept {
    if (position.previousMarker.IsNone() || position.nextMarker.IsNone()) {
        return 0.0f;
    }

    for (usize index = 0; index + 1 < markers.Size(); ++index) {
        if (markers[index].name == position.previousMarker &&
            markers[index + 1].name == position.nextMarker) {
            return math::Lerp(markers[index].time, markers[index + 1].time,
                              position.positionBetweenMarkers);
        }
    }

    return 0.0f;
}

float NextMatchingTime(Span<const ClipSyncMarker> markers, const MarkerSyncPosition& position,
                       float start) noexcept {
    if (position.previousMarker.IsNone() || position.nextMarker.IsNone()) {
        return start;
    }

    for (usize index = 0; index + 1 < markers.Size(); ++index) {
        if (markers[index + 1].time < start) {
            continue;
        }

        if (markers[index].name == position.previousMarker &&
            markers[index + 1].name == position.nextMarker) {
            const float found = math::Lerp(markers[index].time, markers[index + 1].time,
                                           position.positionBetweenMarkers);
            if (found < start) {
                continue;
            }

            return found;
        }
    }

    return start;
}

float PreviousMatchingTime(Span<const ClipSyncMarker> markers, const MarkerSyncPosition& position,
                           float start) noexcept {
    if (position.previousMarker.IsNone() || position.nextMarker.IsNone() || markers.Size() < 2) {
        return start;
    }

    for (usize index = markers.Size() - 1; index > 0; --index) {
        const ClipSyncMarker& previousMarker = markers[index - 1];
        if (previousMarker.time > start) {
            continue;
        }

        if (previousMarker.name == position.previousMarker &&
            markers[index].name == position.nextMarker) {
            const float found = math::Lerp(previousMarker.time, markers[index].time,
                                           position.positionBetweenMarkers);
            if (found > start) {
                continue;
            }

            return found;
        }
    }

    return start;
}

} // namespace rocks
