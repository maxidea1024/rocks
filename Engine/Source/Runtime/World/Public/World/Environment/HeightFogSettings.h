#pragma once

#include <Core/Math/Color.h>
#include <Meta/Annotations.h>

namespace rocks {

// 안개 한 겹이다(UE FExponentialHeightFogData — ExponentialHeightFogData.h:12). 높이 offset은
// 컴포넌트 Z 기준 cm다.
ROCKS_STRUCT()
struct HeightFogData {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Exponential Height Fog Component", Min = 0, Max = 10,
                   SliderMax = 0.05)
    float fogDensity = 0.02f;
    ROCKS_PROPERTY(Edit, Category = "Exponential Height Fog Component", Min = 0, Max = 2,
                   SliderMin = 0.001, Help = "How fast the density falls off with height.")
    float fogHeightFalloff = 0.2f;
    ROCKS_PROPERTY(Edit, Category = "Exponential Height Fog Component", Units = "Centimeters",
                   Help = "Height offset of the layer.")
    float fogHeightOffset = 0.0f;

    friend constexpr bool operator==(const HeightFogData&, const HeightFogData&) noexcept = default;
};

// 높이 안개 설정이다(UE UExponentialHeightFogComponent 속성 — Docs/Design/EngineRuntime 27.3절).
// 거리는 cm다. 기본은 UE 생성자(ExponentialHeightFogComponent.cpp:72–119)다.
ROCKS_STRUCT()
struct HeightFogSettings {
    ROCKS_GENERATED_BODY()

    // 둘째 겹 기본(밀도 0 — UE 생성자 :95)이다.
    static constexpr HeightFogData DefaultSecondFog() noexcept {
        HeightFogData data;
        data.fogDensity = 0.0f;
        return data;
    }

    ROCKS_PROPERTY(Edit, Category = "Exponential Height Fog Component", Min = 0, Max = 10,
                   SliderMax = 0.05)
    float fogDensity = 0.02f;
    ROCKS_PROPERTY(Edit, Category = "Exponential Height Fog Component", Min = 0, Max = 2,
                   SliderMin = 0.001, Help = "How fast the density falls off with height.")
    float fogHeightFalloff = 0.2f;
    ROCKS_PROPERTY(Edit, Category = "Exponential Height Fog Component", Help = "Second fog layer.")
    HeightFogData secondFogData = DefaultSecondFog();
    ROCKS_PROPERTY(Edit, Category = "Exponential Height Fog Component",
                   DisplayName = "Fog Inscattering Color",
                   Help = "Color of light scattered toward the camera by the fog.")
    LinearColor fogInscatteringLuminance = LinearColor::Black();
    ROCKS_PROPERTY(Edit, Category = "Exponential Height Fog Component")
    LinearColor skyAtmosphereAmbientContributionColorScale = LinearColor::White();
    ROCKS_PROPERTY(Edit, Category = "Inscattering Texture", Min = 0, SliderMax = 1,
                   DisplayName = "Sky Light Capture In-Scattering Strength")
    float skyLightCaptureAffectsHeightFogStrength = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Inscattering Texture", Min = 0, Max = 1,
                   EnableIf = "skyLightCaptureAffectsHeightFogStrength > 0",
                   DisplayName = "Sky Light Capture In-Scattering Roughness")
    float skyLightCaptureAffectsHeightFogRoughness = 0.15f;
    ROCKS_PROPERTY(Edit, Category = "Inscattering Texture", Min = 0, Max = 360, Units = "Degrees")
    float inscatteringColorCubemapAngle = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Inscattering Texture")
    LinearColor inscatteringTextureTint = LinearColor::White();
    ROCKS_PROPERTY(Edit, Category = "Inscattering Texture", Min = 0, Max = 8796093022208,
                   SliderMin = 1000, SliderMax = 1000000, Units = "Centimeters")
    float fullyDirectionalInscatteringColorDistance = 100000.0f;
    ROCKS_PROPERTY(Edit, Category = "Inscattering Texture", Min = 0, Max = 8796093022208,
                   SliderMin = 1000, SliderMax = 1000000, Units = "Centimeters",
                   Help = "Must not exceed the fully directional distance.")
    float nonDirectionalInscatteringColorDistance = 1000.0f;
    ROCKS_PROPERTY(Edit, Category = "Directional Inscattering", SliderMin = 2, SliderMax = 64,
                   Help = "Sharpness of the directional inscattering lobe.")
    float directionalInscatteringExponent = 4.0f;
    ROCKS_PROPERTY(Edit, Category = "Directional Inscattering", Units = "Centimeters",
                   Help = "Distance from the camera where directional inscattering starts.")
    float directionalInscatteringStartDistance = 10000.0f;
    ROCKS_PROPERTY(Edit, Category = "Directional Inscattering",
                   DisplayName = "Directional Inscattering Color")
    LinearColor directionalInscatteringLuminance = LinearColor::Black();
    ROCKS_PROPERTY(Edit, Category = "Exponential Height Fog Component", Min = 0, Max = 1,
                   Help = "Maximum opacity of the fog.")
    float fogMaxOpacity = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Exponential Height Fog Component", Min = 0,
                   Max = 8796093022208, SliderMax = 5000, Units = "Centimeters",
                   Help = "Distance from the camera where the fog starts.")
    float startDistance = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Exponential Height Fog Component", Min = 0,
                   Max = 87960930222080, SliderMax = 500000, Units = "Centimeters",
                   Help = "Distance from the camera where the fog stops. Zero means no limit.")
    float endDistance = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Exponential Height Fog Component", Min = 0,
                   Max = 87960930222080, SliderMin = 100000, SliderMax = 20000000,
                   Units = "Centimeters",
                   Help = "Scene depth beyond which fog is not applied. Zero means no cutoff.")
    float fogCutoffDistance = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Volumetric Fog", DisplayName = "Volumetric Fog")
    bool enableVolumetricFog = false;
    ROCKS_PROPERTY(Edit, Category = "Volumetric Fog", SliderMin = -0.9, SliderMax = 0.9,
                   DisplayName = "Scattering Distribution",
                   Help = "Forward or backward scattering. Zero is even.")
    float volumetricFogScatteringDistribution = 0.2f;
    ROCKS_PROPERTY(Edit, Category = "Volumetric Fog", DisplayName = "Albedo")
    Color volumetricFogAlbedo = Color::White();
    ROCKS_PROPERTY(Edit, Category = "Volumetric Fog", DisplayName = "Emissive")
    LinearColor volumetricFogEmissive = LinearColor::Black();
    ROCKS_PROPERTY(Edit, Category = "Volumetric Fog", SliderMin = 0.1, SliderMax = 10,
                   DisplayName = "Extinction Scale")
    float volumetricFogExtinctionScale = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Volumetric Fog", SliderMin = 1000, SliderMax = 10000,
                   Units = "Centimeters", DisplayName = "View Distance")
    float volumetricFogDistance = 6000.0f;
    ROCKS_PROPERTY(Edit, Category = "Volumetric Fog", SliderMin = 0, SliderMax = 5000,
                   Units = "Centimeters", DisplayName = "Start Distance")
    float volumetricFogStartDistance = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Volumetric Fog", SliderMin = 0, SliderMax = 1000,
                   Units = "Centimeters", DisplayName = "Near Fade In Distance")
    float volumetricFogNearFadeInDistance = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Volumetric Fog", SliderMin = 0, SliderMax = 10,
                   DisplayName = "Static Lighting Scattering Intensity")
    float volumetricFogStaticLightingScatteringIntensity = 1.0f;
    ROCKS_PROPERTY(Edit, Advanced, Category = "Volumetric Fog")
    bool overrideLightColorsWithFogInscatteringColors = false;
    ROCKS_PROPERTY(Edit, Advanced, Category = "Rendering") bool holdout = false;
    ROCKS_PROPERTY(Edit, Advanced, Category = "Rendering") bool renderInMainPass = true;
    ROCKS_PROPERTY(Edit, Advanced, Category = "Rendering") bool visibleInReflectionCaptures = true;
    ROCKS_PROPERTY(Edit, Advanced, Category = "Rendering") bool visibleInRealTimeSkyCaptures = true;

    friend bool operator==(const HeightFogSettings&, const HeightFogSettings&) noexcept = default;
};

// UE clamp 범위 안인지다(27.3절 — 비유한 값은 거짓).
ROCKS_WORLD_API bool IsValidHeightFogSettings(const HeightFogSettings& settings) noexcept;

// 범위를 벗어난 유한 값을 가까운 끝으로 옮긴다(편집한 값에 쓴다 — UE PostEditChangeProperty·
// ClampMin·ClampMax). 비유한 값과 enum은 그대로 둔다.
ROCKS_WORLD_API void ClampHeightFogSettings(HeightFogSettings& settings) noexcept;

} // namespace rocks
