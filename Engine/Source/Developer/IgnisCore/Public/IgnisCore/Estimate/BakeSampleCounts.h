#pragma once

#include <Base/Types.h>
#include <IgnisCore/Scene/BakeSceneSettings.h>

namespace rocks::ignis {

// 품질 등급마다 texel 하나의 경로 수다(Docs/Design/Ignis 7.7절).
constexpr uint32 BakeQualityPathCount(LightBakeQuality quality) noexcept {
    constexpr uint32 Counts[] = {64, 256, 512, 2048};
    return Counts[static_cast<uint32>(quality)];
}

// texel 반구 하나가 닿아야 하는 표본 수다. 설정의 giSamples가 0이면 등급 값이다.
//
// 예:
//   const uint32 target = BakeTargetSamples(scene.settings);
constexpr uint32 BakeTargetSamples(const BakeSceneSettings& settings) noexcept {
    return settings.giSamples > 0 ? static_cast<uint32>(settings.giSamples)
                                  : BakeQualityPathCount(settings.quality);
}

} // namespace rocks::ignis
