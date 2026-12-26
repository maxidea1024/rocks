#include "Blend/AnimationBlendSampleTime.h"

#include <AnimationRuntime/SyncMarkerPlace.h>
#include <Base/NumericLimits.h>
#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>

namespace rocks {

SyncMarkerPlace PlaceSyncMarker(const SyncMarkerTimes& times, double coordinate) noexcept {
    const double count = static_cast<double>(times.seconds.Size());
    const double lap = times.loop ? math::Floor(coordinate / count) : 0.0;
    const double marker = coordinate - lap * count;
    if (marker == math::Floor(marker) && marker >= 0.0 && marker < count) {
        // 바퀴를 더하고 빼면 반올림으로 마커 바로 앞에 놓일 수 있다. 그러면 그 마커를 다시 지난다.
        // 클립의 처음과 끝은 아래에서도 정확하다.
        const double seconds = times.seconds[static_cast<usize>(marker)];
        if (seconds > 0.0 && seconds < times.playLength) {
            return {seconds, lap, marker};
        }
    }

    const animation_blend_detail::WrappedValue wrapped = animation_blend_detail::WrapToLength(
        SyncMarkerSeconds(times, coordinate), times.playLength, times.loop);
    return {wrapped.value, wrapped.laps, coordinate - wrapped.laps * count};
}

SyncMarkerPlace FindNearestSyncMarker(const SyncMarkerTimes& times, uint32 period, double phase,
                                      double near) noexcept {
    ROCKS_ASSERT(period > 0 && times.seconds.Size() % period == 0);
    ROCKS_ASSERT(near >= 0.0 && near <= times.playLength);
    const double count = static_cast<double>(times.seconds.Size());
    const double step = static_cast<double>(period);
    // 반복이 아니면 클립 안의 좌표는 −1에서 마커 수까지다. 그 폭이 순서보다 길므로 하나는 들어간다.
    // 반올림으로 벗어난 값의 시간은 SyncMarkerSeconds가 자른다.
    double coordinate = phase + math::Ceil((-1.0 - phase) / step) * step;
    const double end = times.loop ? coordinate + count - 0.5 * step : count;
    SyncMarkerPlace nearest;
    double best = NumericLimits<double>::Max();
    for (; coordinate <= end; coordinate += step) {
        const SyncMarkerPlace place = PlaceSyncMarker(times, coordinate);
        double distance = math::Abs(place.seconds - near);
        if (times.loop) {
            distance = math::Min(distance, times.playLength - distance);
        }

        if (distance < best) {
            best = distance;
            nearest = place;
        }
    }

    return nearest;
}

} // namespace rocks
