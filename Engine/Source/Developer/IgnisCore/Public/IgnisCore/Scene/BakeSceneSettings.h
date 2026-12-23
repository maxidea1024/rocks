#pragma once

#include <Core/Math/Color.h>
#include <StaticLightingTypes/LightBakeDenoiseMode.h>
#include <StaticLightingTypes/LightBakeDenoiser.h>
#include <StaticLightingTypes/LightBakeQuality.h>
#include <StaticLightingTypes/LightBakeWorldSettings.h>

namespace rocks {

// 굽기 결과를 바꾸는 설정만 담은 값이다(Docs/Design/Ignis 14.8.3절, 결정 IGD36). 필드 뜻·기본값은
// LightBakeWorldSettings와 같다. 실행 환경(backend·진행 표시·workload·메모리 예산·GPU dispatch
// 예산)은 담지 않으므로 그것이 바뀌어도 revision이 같다. forceVolumeLightmapsOnly는 WorldSettings의
// 값이다.
//
// 예:
//   BakeSceneSettings settings = BakeSceneSettingsFrom(world.lightBakeSettings, false);
struct BakeSceneSettings {
    LightBakeQuality quality = LightBakeQuality::Medium;
    int32 giSamples = 0;
    int32 stationaryLightShadowSamples = 0;
    float volumeLightmapQualityMultiplier = 0.0f;
    int32 maxBounces = LightBakeMaxBouncesLimit;
    LinearColor environmentColor = LinearColor::Black();
    float environmentIntensity = 1.0f;
    float volumeLightmapDetailCellSize = 200.0f;
    float volumeLightmapMaximumBrickMemoryMiB = 30.0f;
    int32 packedLightAndShadowMapTextureSize = 1024;
    bool compressLightmaps = true;
    // 프로젝트 설정이다(StaticLightingSettings). World 설정에는 없다.
    bool supportLowQualityLightmaps = true;
    LightBakeDenoiseMode denoise = LightBakeDenoiseMode::OnCompletion;
    LightBakeDenoiser denoiser = LightBakeDenoiser::Oidn;
    uint64 seed = 0;
    float maxRayDistance = 0.0f;
    bool forceVolumeLightmapsOnly = false;

    friend constexpr bool operator==(const BakeSceneSettings&,
                                     const BakeSceneSettings&) noexcept = default;
};

// World 설정에서 결과를 바꾸는 값만 옮긴다.
inline BakeSceneSettings BakeSceneSettingsFrom(const LightBakeWorldSettings& world,
                                               bool forceVolumeLightmapsOnly,
                                               bool supportLowQualityLightmaps = true) noexcept {
    BakeSceneSettings settings;
    settings.quality = world.quality;
    settings.giSamples = world.giSamples;
    settings.stationaryLightShadowSamples = world.stationaryLightShadowSamples;
    settings.volumeLightmapQualityMultiplier = world.volumeLightmapQualityMultiplier;
    settings.maxBounces = world.maxBounces;
    settings.environmentColor = world.environmentColor;
    settings.environmentIntensity = world.environmentIntensity;
    settings.volumeLightmapDetailCellSize = world.volumeLightmapDetailCellSize;
    settings.volumeLightmapMaximumBrickMemoryMiB = world.volumeLightmapMaximumBrickMemoryMiB;
    settings.packedLightAndShadowMapTextureSize = world.packedLightAndShadowMapTextureSize;
    settings.compressLightmaps = world.compressLightmaps;
    settings.denoise = world.denoise;
    settings.denoiser = world.denoiser;
    settings.seed = world.seed;
    settings.maxRayDistance = world.maxRayDistance;
    settings.forceVolumeLightmapsOnly = forceVolumeLightmapsOnly;
    settings.supportLowQualityLightmaps = supportLowQualityLightmaps;
    return settings;
}

// 담은 값을 World 설정 형으로 되돌린다(담지 않는 필드는 기본값). 범위 검사
// (ValidateLightBakeWorldSettings)를 다시 쓰려고 둔다.
inline LightBakeWorldSettings
LightBakeWorldSettingsFrom(const BakeSceneSettings& settings) noexcept {
    LightBakeWorldSettings world;
    world.quality = settings.quality;
    world.giSamples = settings.giSamples;
    world.stationaryLightShadowSamples = settings.stationaryLightShadowSamples;
    world.volumeLightmapQualityMultiplier = settings.volumeLightmapQualityMultiplier;
    world.maxBounces = settings.maxBounces;
    world.environmentColor = settings.environmentColor;
    world.environmentIntensity = settings.environmentIntensity;
    world.volumeLightmapDetailCellSize = settings.volumeLightmapDetailCellSize;
    world.volumeLightmapMaximumBrickMemoryMiB = settings.volumeLightmapMaximumBrickMemoryMiB;
    world.packedLightAndShadowMapTextureSize = settings.packedLightAndShadowMapTextureSize;
    world.compressLightmaps = settings.compressLightmaps;
    world.denoise = settings.denoise;
    world.denoiser = settings.denoiser;
    world.seed = settings.seed;
    world.maxRayDistance = settings.maxRayDistance;
    return world;
}

} // namespace rocks
