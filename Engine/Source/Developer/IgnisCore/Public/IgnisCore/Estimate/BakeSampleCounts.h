#pragma once

#include <Base/NumericLimits.h>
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

// 품질 등급마다 면적 그림자 하나의 표본 수다(7.7절).
constexpr uint32 BakeQualityShadowSamples(LightBakeQuality quality) noexcept {
    constexpr uint32 Counts[] = {32, 64, 128, 256};
    return Counts[static_cast<uint32>(quality)];
}

// texel 하나가 면적 그림자 광원마다 쏘는 표본 수다. 설정의 stationaryLightShadowSamples가 0이면
// 등급 값이다. 크기가 없는 광원은 이 값과 관계없이 하나다.
constexpr uint32 BakeShadowSamples(const BakeSceneSettings& settings) noexcept {
    return settings.stationaryLightShadowSamples > 0
               ? static_cast<uint32>(settings.stationaryLightShadowSamples)
               : BakeQualityShadowSamples(settings.quality);
}

// 품질 등급마다 볼륨 표본점의 경로 수가 texel 경로 수의 몇 배인지다(7.7절).
constexpr float BakeQualityVolumeMultiplier(LightBakeQuality quality) noexcept {
    constexpr float Multipliers[] = {2.0f, 4.0f, 4.0f, 8.0f};
    return Multipliers[static_cast<uint32>(quality)];
}

// 볼륨 라이트맵의 표본점이 반구마다 쏘는 경로 수다. 설정의 volumeLightmapQualityMultiplier가 0이면
// 등급 값이다. 적어도 1이다.
constexpr uint32 BakeVolumeSamples(const BakeSceneSettings& settings) noexcept {
    constexpr double Largest = NumericLimits<int32>::Max();
    const double multiplier = settings.volumeLightmapQualityMultiplier > 0.0f
                                  ? settings.volumeLightmapQualityMultiplier
                                  : BakeQualityVolumeMultiplier(settings.quality);
    const double count = BakeTargetSamples(settings) * multiplier + 0.5;
    return count < 1.0 ? 1u : static_cast<uint32>(count < Largest ? count : Largest);
}

} // namespace rocks::ignis
