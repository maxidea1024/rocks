#pragma once

#include <Core/Containers/Array.h>
#include <IgnisCore/Backend/BakeShadowLight.h>
#include <IgnisCore/Backend/BakeWorkUnit.h>
#include <StaticLighting/Lightmap/LightmapConstants.h>

namespace rocks::ignis {

// 광원이 비추지 않는 texel의 값이다. 같은 채널을 쓰는 다른 광원의 자리일 수 있다.
inline constexpr float BakeShadowNotCovered = -1.0f;

// 정적 그림자 단위 하나의 결과다(Docs/Design/Ignis 14.11.9절).
//
// 예:
//   for (const BakeShadowLight& light : data.lights) {
//       if (light.state != BakeShadowState::Irrelevant) {
//           const float value = data.channels[light.channel][y * width + x];
//       }
//   }
struct BakeShadowUnitData {
    explicit BakeShadowUnitData(Allocator& allocator) noexcept
        : lights(allocator), channels{Array<float>(allocator), Array<float>(allocator),
                                      Array<float>(allocator), Array<float>(allocator)} {
        static_assert(StaticShadowChannelCount == 4);
    }

    BakeWorkUnit unit;
    // 이 할당을 비출 수 있는 광원이다(번호 순서).
    Array<BakeShadowLight> lights;
    // 채널마다의 texel 값(0–1 또는 BakeShadowNotCovered)이다. 줄 순서이고, 쓰지 않는 채널은
    // 비어 있다.
    Array<float> channels[StaticShadowChannelCount];
};

} // namespace rocks::ignis
