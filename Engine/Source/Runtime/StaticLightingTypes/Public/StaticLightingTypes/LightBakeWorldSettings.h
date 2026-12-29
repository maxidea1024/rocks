#pragma once

#include <Base/Compiler.h>
#include <Core/Math/Color.h>
#include <Meta/Annotations.h>
#include <StaticLightingTypes/LightBakeBackend.h>
#include <StaticLightingTypes/LightBakeDenoiseMode.h>
#include <StaticLightingTypes/LightBakeDenoiser.h>
#include <StaticLightingTypes/LightBakeQuality.h>
#include <StaticLightingTypes/LightBakeWorldSettingsField.h>

namespace rocks {

// 굽기 최대 반사 수의 상한이다(GPU Lightmass 셰이더 상수 32 — LightmapPathTracing.usf:124).
inline constexpr int32 LightBakeMaxBouncesLimit = 32;

// 라이트맵 atlas 한 변의 범위다(Docs/Design/Ignis 9.2절 — UE WorldSettings.cpp:890의 Clamp 범위).
inline constexpr int32 LightBakeMinPackedTextureSize = 512;
inline constexpr int32 LightBakeMaxPackedTextureSize = 4096;

// 한 맵의 굽기 설정이다(UE FLightmassWorldInfoSettings·GPU Lightmass 설정 가운데 Ignis가 쓰는 것 —
// Docs/Design/Ignis 4.2·14.8.1절). WorldSettings::lightBakeSettings(EditorOnly)와
// LevelLightingData 헤더의 굽기 때 snapshot이 이 형을 쓴다. 기본값은 4.2절 테이블이다.
//
// 범위는 ValidateLightBakeWorldSettings가 검사한다(편집 화면의 Min·Max는 같은 범위를 보여 줄 뿐
// 다른 경로의 값을 막지 않는다). 예:
//   LightBakeWorldSettings settings;
//   settings.quality = LightBakeQuality::High;
//   if (ValidateLightBakeWorldSettings(settings) != LightBakeWorldSettingsField::None) { ... }
ROCKS_STRUCT()
struct LightBakeWorldSettings {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Light Bake",
                   Help = "Bake backend. Auto uses the GPU when it meets the requirements.")
    LightBakeBackend backend = LightBakeBackend::Auto;
    ROCKS_PROPERTY(Edit, Category = "Light Bake",
                   Help = "Quality level that sets the sample counts.")
    LightBakeQuality quality = LightBakeQuality::Medium;
    ROCKS_PROPERTY(Edit, Advanced, Category = "Light Bake", DisplayName = "GI Samples", Min = 0,
                   Help = "Samples per texel for global illumination. 0 uses the quality level.")
    int32 giSamples = 0;
    ROCKS_PROPERTY(Edit, Advanced, Category = "Light Bake", Min = 0,
                   Help = "Shadow samples for stationary lights. 0 uses the quality level.")
    int32 stationaryLightShadowSamples = 0;
    ROCKS_PROPERTY(Edit, Advanced, Category = "Light Bake", Min = 0,
                   Help = "Sample count multiplier for the volumetric lightmap. 0 uses the quality "
                          "level.")
    float volumeLightmapQualityMultiplier = 0.0f;
    ROCKS_PROPERTY(Edit, Advanced, Category = "Light Bake", Min = 1, Max = 32,
                   Help = "Largest number of bounces of a path.")
    int32 maxBounces = LightBakeMaxBouncesLimit;
    ROCKS_PROPERTY(Edit, Category = "Light Bake",
                   Help = "Color of rays that escape the scene when there is no sky light.")
    LinearColor environmentColor = LinearColor::Black();
    ROCKS_PROPERTY(Edit, Category = "Light Bake", Min = 0,
                   Help = "Intensity multiplier of the environment color.")
    float environmentIntensity = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Light Bake",
                   DisplayName = "Volumetric Lightmap Detail Cell Size", Units = "Centimeters",
                   Min = 1, Help = "Size of the finest volumetric lightmap cell.")
    float volumeLightmapDetailCellSize = 200.0f;
    ROCKS_PROPERTY(Edit, Advanced, Category = "Light Bake",
                   DisplayName = "Volumetric Lightmap Maximum Brick Memory MiB", Min = 1,
                   Help = "Bricks far from geometry are culled above this memory. The "
                          "limit covers the whole map, so raise it for large streamed "
                          "levels.")
    float volumeLightmapMaximumBrickMemoryMiB = 30.0f;
    ROCKS_PROPERTY(Edit, Advanced, Category = "Light Bake", Min = 512, Max = 4096,
                   Help = "Size of the packed light and shadow map atlas. A power of two.")
    int32 packedLightAndShadowMapTextureSize = 1024;
    ROCKS_PROPERTY(Edit, Category = "Light Bake", Help = "Compress the baked lightmap textures.")
    bool compressLightmaps = true;
    ROCKS_PROPERTY(Edit, Category = "Light Bake", Help = "When to denoise the bake result.")
    LightBakeDenoiseMode denoise = LightBakeDenoiseMode::OnCompletion;
    ROCKS_PROPERTY(Edit, Category = "Light Bake", Help = "Denoiser used for the bake result.")
    LightBakeDenoiser denoiser = LightBakeDenoiser::Oidn;
    ROCKS_PROPERTY(Edit, Advanced, Category = "Light Bake", Help = "Seed of the sample sequence.")
    uint64 seed = 0;
    ROCKS_PROPERTY(Edit, Advanced, Category = "Light Bake", Units = "Centimeters", Min = 0,
                   Help = "Longest ray. 0 uses the diagonal of the scene bounds.")
    float maxRayDistance = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Light Bake",
                   Help = "Show progress bars on tiles during the interactive preview.")
    bool showProgressBars = true;
    ROCKS_PROPERTY(Edit, Advanced, Category = "Light Bake", Min = 1,
                   Help = "GPU tile passes per frame when the viewport is realtime.")
    int32 realtimeWorkloadFactor = 1;
    ROCKS_PROPERTY(Edit, Advanced, Category = "Light Bake", Min = 1,
                   Help = "GPU tile passes per frame when the viewport is not realtime.")
    int32 nonRealtimeWorkloadFactor = 8;
    ROCKS_PROPERTY(Edit, Advanced, Category = "Light Bake", DisplayName = "CPU Memory Budget MiB",
                   Min = 0, Help = "CPU memory budget of the bake. 0 is unlimited.")
    int32 cpuMemoryBudgetMiB = 0;
    ROCKS_PROPERTY(Edit, Advanced, Category = "Light Bake", DisplayName = "GPU Memory Budget MiB",
                   Min = 0, Help = "GPU memory budget of the bake. 0 is unlimited.")
    int32 gpuMemoryBudgetMiB = 0;
    ROCKS_PROPERTY(Edit, Advanced, Category = "Light Bake", DisplayName = "GPU Dispatch Budget Ms",
                   Units = "Milliseconds", Min = 1,
                   Help = "Longest GPU work per dispatch, to keep the editor responsive.")
    float gpuDispatchBudgetMs = 50.0f;

    friend bool operator==(const LightBakeWorldSettings&,
                           const LightBakeWorldSettings&) noexcept = default;
};

// settings의 범위(Docs/Design/Ignis 14.8.1절 테이블)를 테이블 순서로 검사해 첫 위반 필드를
// 돌려준다. 위반이 없으면 None이다. 실수 필드는 비유한 값도 위반이다.
// packedLightAndShadowMapTextureSize는 512–4096의 2의 거듭제곱이어야 한다(UE는 조용히 고치지만
// Ignis는 거부한다 — 15.2절). 굽기 추출이 결과를 진단 IGN026으로 낸다.
ROCKS_STATICLIGHTINGTYPES_API LightBakeWorldSettingsField
ValidateLightBakeWorldSettings(const LightBakeWorldSettings& settings) noexcept;

} // namespace rocks
