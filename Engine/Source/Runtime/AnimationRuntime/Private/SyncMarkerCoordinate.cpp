#include <AnimationRuntime/SyncMarkerCoordinate.h>
#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>

namespace rocks {
namespace sync_marker_coordinate {

bool IsValid(const SyncMarkerTimes& times) noexcept {
    return !times.seconds.IsEmpty() && times.playLength > 0.0;
}

// index번 마커에서 다음 마커까지의 구간이다. index가 −1이면 첫 마커의 앞이다.
struct MarkerSegment {
    double start = 0.0;
    double end = 0.0;
};

MarkerSegment SegmentAt(const SyncMarkerTimes& times, int64 index) noexcept {
    const int64 count = static_cast<int64>(times.seconds.Size());
    MarkerSegment segment;
    if (index >= 0) {
        segment.start = times.seconds[static_cast<usize>(index)];
    } else {
        segment.start = times.loop ? times.seconds.Last() - times.playLength : 0.0;
    }

    if (index + 1 < count) {
        segment.end = times.seconds[static_cast<usize>(index + 1)];
    } else {
        segment.end = times.loop ? times.seconds[0] + times.playLength : times.playLength;
    }

    return segment;
}

} // namespace sync_marker_coordinate

double SyncMarkerCoordinate(const SyncMarkerTimes& times, double seconds) noexcept {
    ROCKS_ASSERT(sync_marker_coordinate::IsValid(times));
    ROCKS_ASSERT(seconds >= 0.0 && seconds <= times.playLength);
    int64 index = -1;
    for (const double marker : times.seconds) {
        if (marker > seconds) {
            break;
        }

        ++index;
    }

    const auto segment = sync_marker_coordinate::SegmentAt(times, index);
    const double length = segment.end - segment.start;
    return static_cast<double>(index) + (length > 0.0 ? (seconds - segment.start) / length : 0.0);
}

double SyncMarkerSeconds(const SyncMarkerTimes& times, double coordinate) noexcept {
    ROCKS_ASSERT(sync_marker_coordinate::IsValid(times));
    ROCKS_ASSERT(math::IsFinite(coordinate));
    const double count = static_cast<double>(times.seconds.Size());
    double lapSeconds = 0.0;
    if (times.loop) {
        const double lap = math::Floor(coordinate / count);
        lapSeconds = lap * times.playLength;
        // 반올림으로 마커 수에 닿으면 마지막 구간의 끝으로 본다(아래의 번호).
        coordinate = math::Clamp(coordinate - lap * count, 0.0, count);
    } else if (coordinate <= -1.0) {
        return 0.0;
    } else if (coordinate >= count) {
        return times.playLength;
    }

    const double index = math::Min(math::Floor(coordinate), count - 1.0);
    const auto segment = sync_marker_coordinate::SegmentAt(times, static_cast<int64>(index));
    return lapSeconds + math::Lerp(segment.start, segment.end, coordinate - index);
}

} // namespace rocks
