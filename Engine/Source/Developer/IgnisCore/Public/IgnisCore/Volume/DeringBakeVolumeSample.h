#pragma once

#include <StaticLighting/Volume/VolumeLightmapSample.h>

namespace rocks::ignis {

// 어느 방향의 면 조도가 음수가 되는 표본에서만 SH의 울림을 줄인다(Docs/Design/Ignis 14.18.7절 2,
// 결정 IGD117). 3 band로 자른 강한 광원은 반대쪽에서 음수가 되어 검은 얼룩을 만든다.
//
// 띠 l의 계수에 1 / (1 + λ l²(l + 1)²)를 곱한다(UE FSHVector ApplyWindowing). λ는 조도가 음수가
// 되지 않는 가장 작은 값이고 색 채널 셋에 같다. 그래서 밝기의 단위가 세기를 바꾸지 않는다. 하늘
// 가림과 directional 가림은 그대로다.
//
// 예:
//   VolumeLightmapSample sample = accumulator.Resolve();
//   DeringBakeVolumeSample(sample);
ROCKS_IGNISCORE_API void DeringBakeVolumeSample(VolumeLightmapSample& sample) noexcept;

} // namespace rocks::ignis
