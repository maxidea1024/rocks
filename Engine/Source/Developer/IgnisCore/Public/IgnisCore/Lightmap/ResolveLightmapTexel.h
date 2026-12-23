#pragma once

#include <Core/Containers/Span.h>
#include <IgnisCore/Estimate/BakeTexelAccumulator.h>
#include <IgnisCore/Lightmap/LightmapTexelInput.h>

namespace rocks::ignis {

// 라이트맵 texel에 표본점이 있었는지와 값을 쓸 수 있는지다.
enum class LightmapTexelState : uint8 {
    // 라이트맵 UV가 닿지 않아 표본점이 없다.
    Empty,
    // 표본점이 있지만 벽 안에 묻혔거나 쓸 표본이 없다(IGN013이 세는 texel).
    Invalid,
    Valid
};

// 반구들의 누적 값으로 texel의 상태를 정한다. hemispheres는 한면 할당이면 하나, 양면이면 둘이다.
ROCKS_IGNISCORE_API LightmapTexelState
GetLightmapTexelState(Span<const BakeTexelAccumulator> hemispheres) noexcept;

// texel의 누적 값을 라이트맵 입력으로 바꾼다(Docs/Design/Ignis 14.10.10·14.15.3절).
//
//   HQ = 직접 / n + 모음 / m, LQ = HQ + Stationary 하늘 / m, 하늘 가림 = 보이는 방향의 합 / m
//   (n = sampleCount, m = n − backfaceCount)
//
// 양면이면 쓸 수 있는 반구만 평균한다. 상태가 Valid가 아니면 모두 0이고 mapped가 거짓이다.
//
// 예:
//   const LightmapTexelInput input = ResolveLightmapTexel(
//       Span<const BakeTexelAccumulator>(&data.At(texel, 0), data.hemispheres));
//   const LightmapTexelValue value = ConvertLightmapTexel(input);
ROCKS_IGNISCORE_API LightmapTexelInput
ResolveLightmapTexel(Span<const BakeTexelAccumulator> hemispheres) noexcept;

} // namespace rocks::ignis
