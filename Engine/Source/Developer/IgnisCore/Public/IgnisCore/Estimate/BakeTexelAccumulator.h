#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector3.h>
#include <IgnisCore/Estimate/BakePathSample.h>
#include <IgnisCore/Lightmap/GatheredLightmapSample.h>

namespace rocks::ignis {

// texel 반구 하나의 누적 값이다(Docs/Design/Ignis 7.6·14.10.10절). 양면 할당은 texel마다 둘이다.
// 더하는 순서가 float 결과를 바꾸므로 표본 번호 순서로 더한다.
//
// 나누는 수: direct는 sampleCount, 나머지 셋은 sampleCount − backfaceCount다(결정 IGD74).
struct BakeTexelAccumulator {
    // 표본 하나를 더한다. 쓸 수 없는 표본이나 합이 넘치는 표본은 통째로 버리고 센다(IGN020).
    ROCKS_IGNISCORE_API void Add(const BakePathSample& sample) noexcept;

    // 끝난 표본 수다. 목표에 닿으면 수렴이다.
    uint32 FinishedSamples() const noexcept {
        return sampleCount + rejectedCount;
    }

    // 표본이 없거나 절반 넘게 첫 광선이 뒷면에 닿았다. 벽 안에 묻힌 texel이다.
    bool IsInvalid() const noexcept {
        return sampleCount == 0 || static_cast<uint64>(backfaceCount) * 2 > sampleCount;
    }

    GatheredLightmapSample direct;
    GatheredLightmapSample gathered;
    GatheredLightmapSample stationarySky;
    Vec3 skyVisibility;
    uint32 sampleCount = 0;
    uint32 backfaceCount = 0;
    uint32 laterBackfaceCount = 0;
    uint32 rejectedCount = 0;
};

} // namespace rocks::ignis
