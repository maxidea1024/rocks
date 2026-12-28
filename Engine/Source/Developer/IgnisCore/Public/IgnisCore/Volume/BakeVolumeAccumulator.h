#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector3.h>
#include <IgnisCore/Estimate/BakeVolumePathSample.h>
#include <IgnisCore/Estimate/BakeVolumeSh.h>
#include <StaticLighting/Volume/VolumeLightmapSample.h>

namespace rocks::ignis {

// 표본점의 반구 수다. 0이 위(+z), 1이 아래(−z)다.
inline constexpr uint32 BakeVolumeHemisphereCount = 2;

// 표본점의 반구 하나에 쌓은 값이다. 더하는 순서가 float 결과를 바꾸므로 표본 번호 순서로 더한다.
//
// 나누는 수: direct는 sampleCount, 나머지는 sampleCount − backfaceCount다(결정 IGD74).
struct BakeVolumeHemisphere {
    // 표본 하나를 더한다. 쓸 수 없는 표본이나 합이 넘치는 표본은 통째로 버리고 센다(IGN020).
    ROCKS_IGNISCORE_API void Add(const BakeVolumePathSample& sample) noexcept;

    // 끝난 표본 수다.
    uint32 FinishedSamples() const noexcept {
        return sampleCount + rejectedCount;
    }

    BakeVolumeSh direct;
    BakeVolumeSh gathered;
    Vec3 skyVisibility;
    uint32 sampleCount = 0;
    // 첫 광선이 한면 표면의 뒷면에 닿은 표본 수다.
    uint32 backfaceCount = 0;
    uint32 rejectedCount = 0;
};

// 볼륨 라이트맵 표본점 하나의 누적 값이다(Docs/Design/Ignis 14.18.5절).
struct BakeVolumeAccumulator {
    // 벽 안에 묻힌 점이다: 첫 광선의 열에 셋이 넘게 뒷면에 닿았거나(UE CPU Lightmass의 볼륨 기준)
    // 어느 반구든 나눌 수가 0이다. 후처리가 이웃 값으로 채운다.
    ROCKS_IGNISCORE_API bool IsInvalid() const noexcept;

    // 두 반구를 합친 값이다. 온 구의 적분이므로 평균하지 않고 더한다. 무효인 점에는 부르지 않는다.
    // 하늘 가림은 위 반구의 값이고, directional 가림은 표본이 없으면 1이다.
    ROCKS_IGNISCORE_API VolumeLightmapSample Resolve() const noexcept;

    BakeVolumeHemisphere hemispheres[BakeVolumeHemisphereCount];
    // Stationary directional 광원의 가림을 물은 수와 그 가운데 막히지 않은 수다.
    uint32 shadowSampleCount = 0;
    uint32 shadowOpenCount = 0;
    // 반투명 층이 넘친 광선 수다(IGN022).
    uint64 overflowRays = 0;
};

} // namespace rocks::ignis
