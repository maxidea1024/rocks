#include "Blend/AnimationBlendSampleTime.h"

#include <AnimationRuntime/SyncMarkerPlace.h>
#include <Base/NumericLimits.h>
#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>

namespace rocks {

SyncMarkerPlace PlaceSyncMarker(const SyncMarkerTimes& times, double coordinate) noexcept {
    const double count = static_cast<double>(times.seconds.Size());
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
