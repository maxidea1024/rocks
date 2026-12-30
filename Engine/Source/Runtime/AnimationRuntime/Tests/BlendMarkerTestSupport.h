#pragma once

#include "BlendPlayerTestSupport.h"

#include <AnimationRuntime/Blend/AnimationBlendMarkers.h>
#include <AnimationRuntime/SyncMarkerCoordinate.h>
#include <Core/Math/MathUtility.h>
#include <TestSupport/MathTestSupport.h>

// 동기 마커가 있는 블렌드를 재생하는 시험이 함께 쓰는 장면이다(Docs/Design/AnimationBlend 6.2절).
namespace rocks::test::blend_player_fixture {

// 마커의 시간은 float로 저장한다.
inline constexpr double Tolerance = 1.0e-6;

struct MarkerAt {
    const char* name;
    float time;
};

struct MarkerScene : BlendPlayerScene {
    // numerator ÷ denominator의 역수(초) 클립에 markers를 놓는다.
    bool AddMarked(uint32 numerator, uint32 denominator, Span<const MarkerAt> markers) noexcept {
        if (!AddStill(numerator, denominator)) {
            return false;
        }

        for (const MarkerAt& marker : markers) {
            if (!AddMarker(data.clips.Size() - 1, marker.name, marker.time)) {
                return false;
            }
        }

        return true;
    }

    // 표본의 마지막 구간의 끝을 공통 순서의 자리로 잰 값이다. 0에서 period 사이다.
    double Phase(uint32 sample, bool loop = true) const noexcept {
        const uint32 clip = data.samples[sample].clip;
        const AnimationBlendMarkerTrack& track = data.markers.tracks[clip];
        SyncMarkerTimes times;
        times.seconds = data.markers.seconds.View().Slice(track.first, track.count);
        times.playLength = static_cast<double>(data.clips[clip].data->playLength);
        times.loop = loop;
        const double phase = SyncMarkerCoordinate(times, Of(sample).travel.endSeconds) +
                             static_cast<double>(track.phase);
        const double period = static_cast<double>(data.markers.period);
        return phase - math::Floor(phase / period) * period;
    }

    // 두 표본이 같은 마커 지점에 있다.
    bool InPhase(uint32 a, uint32 b, bool loop = true) const noexcept {
        const double period = static_cast<double>(data.markers.period);
        const double distance = math::Abs(Phase(a, loop) - Phase(b, loop));
        return math::Min(distance, period - distance) < 1.0e-6;
    }
};

inline bool TravelIs(const AnimationBlendSamplePlayback& playback, double start, double end,
                     int32 loops) noexcept {
    return Near(playback.travel.startSeconds, start, Tolerance) &&
           Near(playback.travel.endSeconds, end, Tolerance) && playback.travel.loops == loops;
}

inline constexpr MarkerAt LeftFirst[] = {{"L", 0.25f}, {"R", 0.75f}};
inline constexpr MarkerAt RightFirst[] = {{"R", 0.5f}, {"L", 1.5f}};
inline constexpr MarkerAt FourSteps[] = {{"L", 0.25f}, {"R", 0.75f}, {"L", 1.25f}, {"R", 1.75f}};

} // namespace rocks::test::blend_player_fixture
