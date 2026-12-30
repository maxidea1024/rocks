#include <WorldIntegration/Rendering/RenderSkyAtmosphereReader.h>

#include <Core/Math/Color.h>
#include <Core/Math/MathUtility.h>
#include <World/Environment/SkyAtmosphereComponent.generated.h>
#include <World/Environment/SkyAtmosphereComponent.h>
#include <World/Environment/SkyAtmosphereSettings.generated.h>

namespace rocks {

namespace render_sky_atmosphere_reader {

namespace {

Vec3d ToVector(const LinearColor& color) noexcept {
    return Vec3d(color.r, color.g, color.b);
}

// 계수 색 × 배율을 [0, 1e38]로 자른다(UE FLinearColor::GetClamped — SkyAtmosphereCommonData.cpp
// InternalInit).
Vec3d ClampedCoefficients(const LinearColor& color, float scale) noexcept {
    constexpr double Max = 1.0e38;
    return Vec3d(math::Clamp(static_cast<double>(color.r) * scale, 0.0, Max),
                 math::Clamp(static_cast<double>(color.g) * scale, 0.0, Max),
                 math::Clamp(static_cast<double>(color.b) * scale, 0.0, Max));
}

} // namespace

} // namespace render_sky_atmosphere_reader

// 대기 설정을 렌더 값으로 바꾼다(Renderer 28.5절 — UE FAtmosphereSetup::InternalInit,
// SkyAtmosphereCommonData.cpp:93–147. 작업 색공간이 sRGB라 계수 색공간 변환은 항등이다).
render::RenderSkyAtmosphereDesc
MakeRenderSkyAtmosphereDesc(const SkyAtmosphereComponent& atmosphere) noexcept {
    using namespace render_sky_atmosphere_reader;
    render::RenderSkyAtmosphereDesc desc;
    // 대기 두께 하한(km — UE FMath::Max(0.1f, AtmosphereHeight))과 다중 산란 배율 상한이다.
    constexpr float MinAtmosphereHeightKm = 0.1f;
    constexpr float MaxMultiScatteringFactor = 100.0f;
    const SkyAtmosphereSettings& settings = atmosphere.Settings();
    desc.present = true;
    desc.bottomRadiusKm = settings.bottomRadius;
    desc.topRadiusKm =
        settings.bottomRadius + math::Max(MinAtmosphereHeightKm, settings.atmosphereHeight);
    desc.groundAlbedo = ToVector(LinearColor::FromSRGB(settings.groundAlbedo));
    desc.multiScatteringFactor =
        math::Clamp(settings.multiScatteringFactor, 0.0f, MaxMultiScatteringFactor);
    desc.rayleighScattering =
        ClampedCoefficients(settings.rayleighScattering, settings.rayleighScatteringScale);
    desc.rayleighDensityExpScale = -1.0f / settings.rayleighExponentialDistribution;
    desc.mieScattering = ClampedCoefficients(settings.mieScattering, settings.mieScatteringScale);
    desc.mieAbsorption = ClampedCoefficients(settings.mieAbsorption, settings.mieAbsorptionScale);
    desc.mieExtinction = desc.mieScattering + desc.mieAbsorption;
    desc.miePhaseG = settings.mieAnisotropy;
    desc.mieDensityExpScale = -1.0f / settings.mieExponentialDistribution;
    desc.absorptionExtinction =
        ClampedCoefficients(settings.otherAbsorption, settings.otherAbsorptionScale);
    // 텐트 → 두 직선(UE TentToCoefficients).
    const SkyAtmosphereTentDistribution& tent = settings.otherTentDistribution;
    if (tent.width > 0.0f && tent.tipValue > 0.0f) {
        const float slope = tent.tipValue / tent.width;
        desc.absorptionDensity0LayerWidth = tent.tipAltitude;
        desc.absorptionDensity0LinearTerm = slope;
        desc.absorptionDensity1LinearTerm = -slope;
        desc.absorptionDensity0ConstantTerm = tent.tipValue - tent.tipAltitude * slope;
        desc.absorptionDensity1ConstantTerm = tent.tipValue + tent.tipAltitude * slope;
    }

    desc.planetCenterKm = atmosphere.PlanetCenterKm();
    desc.skyLuminanceFactor = ToVector(settings.skyLuminanceFactor);
    desc.skyAndAerialPerspectiveLuminanceFactor =
        ToVector(settings.skyAndAerialPerspectiveLuminanceFactor);
    desc.aerialPerspectiveViewDistanceScale = settings.aerialPerspectiveViewDistanceScale;
    desc.heightFogContribution = math::Max(0.0f, settings.heightFogContribution);
    desc.aerialPerspectiveStartDepthKm = math::Max(0.0f, settings.aerialPerspectiveStartDepth);
    desc.traceSampleCountScale = settings.traceSampleCountScale;
    desc.transmittanceMinLightElevationAngle = settings.transmittanceMinLightElevationAngle;
    desc.renderInMainPass = settings.renderInMainPass;
    desc.holdout = settings.holdout;
    return desc;
}

} // namespace rocks
