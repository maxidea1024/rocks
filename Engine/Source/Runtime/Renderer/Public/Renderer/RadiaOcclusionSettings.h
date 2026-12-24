#pragma once

#include <Base/Types.h>

namespace rocks::render {

// 짧은 거리 AO의 설정이다(Docs/Design/Renderer 37.5n절 7·8 — CVar render.radia.short_range_ao.*,
// 괄호는 UE r.Lumen.ScreenProbeGather.ShortRangeAO.*). 세기는 view마다
// PostRadiaSettings::ambientOcclusionIntensity다.
struct RadiaOcclusionSettings {
    // 끄면 화면 probe의 간격보다 작은 틈이 밝게 남는다(ShortRangeAO).
    bool enabled = true;
    // texel 하나의 픽셀 수(1–2)다. 시간 누적을 끄면 1이다(DownsampleFactor).
    uint32 downsample = 2;
    // 픽셀마다 보는 방향의 수와, 방향마다 양쪽으로 살피는 걸음 수다(SliceCount·StepsPerSlice).
    uint32 slices = 2;
    uint32 steps = 3;
    // 깊이가 이 비율보다 많이 다른 물체는 가리지 않는 것으로 본다. 지수가 크면 가까운 것을 더
    // 남긴다(ForegroundSampleRejectDistanceFraction·ForegroundSampleRejectPower).
    float foregroundFraction = 0.3f;
    float foregroundPower = 1.0f;
    // 지난 프레임의 값을 이웃의 평균 ± 표준편차의 이 배까지로 자른다. 0이면 자르지 않는다
    // (Temporal.NeighborhoodClampScale).
    float neighborhoodClamp = 1.0f;

    bool operator==(const RadiaOcclusionSettings&) const noexcept = default;
};

} // namespace rocks::render
