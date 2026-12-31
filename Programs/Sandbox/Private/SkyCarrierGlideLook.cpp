#include "SkyCarrierGlideLook.h"

#include "SkyCarrierGlidePath.h"

#include <Core/Math/Vector4.h>
#include <World/Environment/HeightFogComponent.generated.h>
#include <World/Environment/HeightFogComponent.h>
#include <World/Lights/DirectionalLightComponent.generated.h>
#include <World/Lights/DirectionalLightComponent.h>
#include <World/PostProcess/PostProcessComponent.generated.h>
#include <World/PostProcess/PostProcessComponent.h>
#include <World/World.h>

namespace sandbox {

namespace {

// 색 보정이다. 곱하는 값은 (빨강, 초록, 파랑, 모두)다.
struct Grade {
    rocks::Vec4d saturation;
    rocks::Vec4d contrast;
    rocks::Vec4d shadowSaturation;
    rocks::Vec4d shadowGain;
    // 검정을 띄우는 양이다(더한다).
    rocks::Vec4d shadowOffset;
    rocks::Vec4d midtoneSaturation;
    rocks::Vec4d highlightGain;
};

constexpr Grade Neutral = {{1.0, 1.0, 1.0, 1.0}, {1.0, 1.0, 1.0, 1.0}, {1.0, 1.0, 1.0, 1.0},
                           {1.0, 1.0, 1.0, 1.0}, {0.0, 0.0, 0.0, 0.0}, {1.0, 1.0, 1.0, 1.0},
                           {1.0, 1.0, 1.0, 1.0}};
// 맑은 아침: 그늘은 청록 쪽으로 식고 볕은 금빛이다.
constexpr Grade Morning = {{1.0, 1.0, 1.0, 1.06},  {1.0, 1.0, 1.0, 1.06}, {1.0, 1.0, 1.0, 1.0},
                           {0.93, 1.0, 1.07, 1.0}, {0.0, 0.0, 0.0, 0.0},  {1.0, 1.0, 1.0, 1.0},
                           {1.06, 1.0, 0.92, 1.0}};
// 금빛: 밝은 곳이 더 따뜻하고, 그늘은 빛이 바래고 살짝 뜬다.
constexpr Grade Gold = {{1.0, 1.0, 1.0, 1.02}, {1.0, 1.0, 1.0, 1.04},      {1.0, 1.0, 1.0, 0.82},
                        {1.02, 1.0, 1.0, 1.0}, {0.004, 0.003, 0.002, 0.0}, {1.0, 1.0, 1.0, 1.0},
                        {1.12, 1.0, 0.84, 1.0}};
// 은빛: 중간의 색을 빼고 밝은 곳은 희게 둔다.
constexpr Grade Silver = {{1.0, 1.0, 1.0, 0.95},  {1.0, 1.0, 1.0, 1.07}, {1.0, 1.0, 1.0, 0.85},
                          {0.97, 1.0, 1.04, 1.0}, {0.0, 0.0, 0.0, 0.0},  {1.0, 1.0, 1.0, 0.78},
                          {1.01, 1.0, 1.02, 1.0}};

// 골짜기의 공기다. 안개의 둘째 겹은 물과 풀밭 위에 눕는 얇은 겹이다.
struct Air {
    // 해가 볼륨 안개에 뿌리는 빛의 배율이다.
    float sunScattering;
    float fogDensity;
    float mistDensity;
    float mistFalloff;
    // 빛이 앞으로 쏠리는 정도(0–1)와 볼륨 안개의 거리(cm)다.
    float scattering;
    float distance;
};

// 레벨에 저장한 안개와 같다(ValleyShowcase SpawnFog).
constexpr Air Clear = {1.0f, 0.011f, 0.03f, 0.9f, 0.55f, 60000.0f};
// 고개 너머로 볕이 쏟아진다.
constexpr Air Pouring = {2.2f, 0.016f, 0.03f, 0.9f, 0.72f, 60000.0f};
// 골짜기 바닥 60 m를 안개가 채우고 나무 그림자가 빛줄기를 가른다. 거리를 줄여 칸을 촘촘히 한다.
constexpr Air Shafts = {3.0f, 0.012f, 0.10f, 0.35f, 0.75f, 40000.0f};

struct Look {
    const Grade& grade;
    const Air& air;
};

// SkyCarrierGlideCuts의 순서다.
constexpr Look Looks[] = {{Morning, Clear}, {Morning, Clear}, {Gold, Clear},   {Gold, Clear},
                          {Morning, Clear}, {Morning, Clear}, {Gold, Pouring}, {Morning, Clear},
                          {Gold, Shafts},   {Morning, Clear}, {Gold, Clear},   {Silver, Clear},
                          {Silver, Clear}};
static_assert(sizeof(Looks) / sizeof(Looks[0]) ==
              sizeof(SkyCarrierGlideCuts) / sizeof(SkyCarrierGlideCuts[0]));

rocks::Result<void> SetGrade(rocks::PostProcessComponent& effects, const Grade& grade,
                             bool graded) noexcept {
    rocks::PostProcessSettings settings = effects.Settings();
    settings.overrideColorSaturation = graded;
    settings.colorSaturation = grade.saturation;
    settings.overrideColorContrast = graded;
    settings.colorContrast = grade.contrast;
    settings.overrideColorSaturationShadows = graded;
    settings.colorSaturationShadows = grade.shadowSaturation;
    settings.overrideColorGainShadows = graded;
    settings.colorGainShadows = grade.shadowGain;
    settings.overrideColorOffsetShadows = graded;
    settings.colorOffsetShadows = grade.shadowOffset;
    settings.overrideColorSaturationMidtones = graded;
    settings.colorSaturationMidtones = grade.midtoneSaturation;
    settings.overrideColorGainHighlights = graded;
    settings.colorGainHighlights = grade.highlightGain;
    return effects.SetSettings(settings);
}

rocks::Result<void> SetFog(rocks::HeightFogComponent& fog, const Air& air) noexcept {
    rocks::HeightFogSettings settings = fog.Settings();
    settings.fogDensity = air.fogDensity;
    settings.secondFogData.fogDensity = air.mistDensity;
    settings.secondFogData.fogHeightFalloff = air.mistFalloff;
    settings.volumetricFogScatteringDistribution = air.scattering;
    settings.volumetricFogDistance = air.distance;
    return fog.SetSettings(settings);
}

} // namespace

rocks::Result<void> SetSkyCarrierGlideLook(rocks::World& world, const SkyCarrierSkyParts& sky,
                                           rocks::Span<const rocks::ObjectHandle> fogs,
                                           rocks::uint32 look) noexcept {
    const bool graded = look != SkyCarrierGlideNoLook;
    const bool isCut = graded && look != SkyCarrierGlideRoamingLook;
    if (isCut && look >= sizeof(Looks) / sizeof(Looks[0])) {
        return rocks::Result<void>::Failure(rocks::ErrorCode::InvalidArgument);
    }

    const Grade& grade = isCut ? Looks[look].grade : graded ? Morning : Neutral;
    const Air& air = isCut ? Looks[look].air : Clear;
    if (auto set = world.With<rocks::PostProcessComponent>(
            sky.effects,
            [&grade, graded](rocks::PostProcessComponent& effects) noexcept {
                return SetGrade(effects, grade, graded);
            });
        !set) {
        return set;
    }

    if (auto set = world.With<rocks::DirectionalLightComponent>(
            sky.sun,
            [&air](rocks::DirectionalLightComponent& sun) noexcept {
                return sun.SetVolumetricScatteringIntensity(air.sunScattering);
            });
        !set) {
        return set;
    }

    for (const rocks::ObjectHandle fog : fogs) {
        if (auto set = world.With<rocks::HeightFogComponent>(
                fog,
                [&air](rocks::HeightFogComponent& value) noexcept { return SetFog(value, air); });
            !set) {
            return set;
        }
    }

    return rocks::Result<void>::Success();
}

} // namespace sandbox
