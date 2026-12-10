#include <MaterialSchema/SubsurfaceProfileMath.h>

#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>

// UE 식의 계산 순서와 정밀도를 그대로 둔다(헤더 주석). 식 안의 상수는 UE 원문 그대로라 이름을
// 붙이지 않는다(근사 다항식 계수·scaling factor 계수).
namespace rocks::material {

namespace {

// UE ConvertSubsurfaceParametersFromSeparableToBurley가 MeanFreePathDistance를 자르는 범위다
// (SubsurfaceProfile.cpp:103 — MeanFreePathDistance의 ClampMax).
constexpr float LegacyMeanFreePathDistanceMin = 0.1f;
constexpr float LegacyMeanFreePathDistanceMax = 50.0f;
// UE UpgradeSeparableToBurley가 MeanFreePathDistance를 나누는 값의
// 제곱근이다(SubsurfaceProfile.cpp:112).
constexpr float SeparableToBurleyDistanceDivisor = 2.229f;
// UE UpgradeDiffuseMeanFreePathToMeanFreePath가 지키는 MFP 거리
// 하한이다(SubsurfaceProfile.cpp:129).
constexpr float MeanFreePathDistanceMin = 0.1f;

float Max3(float a, float b, float c) noexcept {
    return math::Max(math::Max(a, b), c);
}

float RatioToFloat(double numerator, double denominator) noexcept {
    return static_cast<float>(numerator / denominator);
}

} // namespace

float BurleyDiffusionProfile(float radiusMm, float albedo, float scaling, float dmfpMm) noexcept {
    if (dmfpMm <= 0.0f) {
        return 0.0f;
    }

    const float inv8Pi = 1.0f / (8 * math::Pi<float>);
    const float d = 1.0f / scaling;
    const float r = radiusMm / dmfpMm;
    const float negRbyD = -r / d;
    const float value =
        (platform::PlatformMath::Exp(negRbyD) + platform::PlatformMath::Exp(negRbyD / 3.0f)) /
        (d * dmfpMm) * inv8Pi;
    return albedo * math::Max(value, 0.0f);
}

float BurleyTransmissionProfile(float radiusMm, float albedo, float scaling,
                                float dmfpMm) noexcept {
    if (dmfpMm <= 0.0f) {
        return 0.0f;
    }

    return 0.25f * albedo *
           (platform::PlatformMath::Exp(-scaling * radiusMm / dmfpMm) +
            3.0f * platform::PlatformMath::Exp(-scaling * radiusMm / (3.0f * dmfpMm)));
}

float BurleyPerpendicularScalingFactor(float surfaceAlbedo) noexcept {
    return 1.85f - surfaceAlbedo +
           7.0f * platform::PlatformMath::Pow(math::Abs(surfaceAlbedo - 0.8f), 3.0f);
}

float BurleyDiffuseSurfaceScalingFactor(float surfaceAlbedo) noexcept {
    return 1.9f - surfaceAlbedo + 3.5f * platform::PlatformMath::Pow(surfaceAlbedo - 0.8f, 2.0f);
}

float BurleySearchLightScalingFactor(float surfaceAlbedo) noexcept {
    return 3.5f + 100.0f * platform::PlatformMath::Pow(surfaceAlbedo - 0.33f, 4.0f);
}

LinearColor BurleyMeanFreePathFromDiffuse(const LinearColor& surfaceAlbedo,
                                          const LinearColor& diffuseMeanFreePath) noexcept {
    // UE: DiffuseMeanFreePath * FLinearColor(FVector(Perpendicular) / FVector(SearchLight)) * 0.6f
    // — 비율은 double로 나눈 뒤 float로 줄이고, 곱은 float다.
    const auto channel = [](float albedo, float dmfp) noexcept {
        const float ratio = RatioToFloat(BurleyPerpendicularScalingFactor(albedo),
                                         BurleySearchLightScalingFactor(albedo));
        return dmfp * ratio * BurleyDiffuseToMeanFreePathScale;
    };
    return LinearColor(channel(surfaceAlbedo.r, diffuseMeanFreePath.r),
                       channel(surfaceAlbedo.g, diffuseMeanFreePath.g),
                       channel(surfaceAlbedo.b, diffuseMeanFreePath.b), 1.0f);
}

LinearColor BurleyDiffuseFromMeanFreePath(const LinearColor& surfaceAlbedo,
                                          const LinearColor& meanFreePath) noexcept {
    // UE: MeanFreePath * FLinearColor(FVector(SearchLight) / (FVector(Perpendicular) * 0.6f)) —
    // 분모 곱과 나눗셈이 double이다.
    const auto channel = [](float albedo, float mfp) noexcept {
        const double denominator = static_cast<double>(BurleyPerpendicularScalingFactor(albedo)) *
                                   static_cast<double>(BurleyDiffuseToMeanFreePathScale);
        const float ratio = RatioToFloat(BurleySearchLightScalingFactor(albedo), denominator);
        return mfp * ratio;
    };
    return LinearColor(channel(surfaceAlbedo.r, meanFreePath.r),
                       channel(surfaceAlbedo.g, meanFreePath.g),
                       channel(surfaceAlbedo.b, meanFreePath.b), 1.0f);
}

SubsurfaceFalloffMapping MapSubsurfaceFalloffColor(float falloffColor) noexcept {
    // UE 식의 double 상수가 float 피연산자를 double로 넓힌다(곱·합은 double, 대입에서 float).
    const float x = falloffColor;
    const float x2 = x * x;
    const float x4 = x2 * x2;
    SubsurfaceFalloffMapping mapping;
    mapping.surfaceAlbedo = static_cast<float>(0.906 * x + 0.00004);
    mapping.diffuseMeanFreePath = static_cast<float>(10.39 * x4 * x - 15.18 * x4 + 8.332 * x2 * x -
                                                     2.039 * x2 + 0.7279 * x - 0.0014);
    return mapping;
}

void UpgradeSeparableToBurley(SubsurfaceProfileLegacySettings& settings) noexcept {
    // UE ConvertSubsurfaceParametersFromSeparableToBurley.
    const SubsurfaceFalloffMapping red = MapSubsurfaceFalloffColor(settings.falloffColor.r);
    const SubsurfaceFalloffMapping green = MapSubsurfaceFalloffColor(settings.falloffColor.g);
    const SubsurfaceFalloffMapping blue = MapSubsurfaceFalloffColor(settings.falloffColor.b);
    settings.surfaceAlbedo =
        LinearColor(red.surfaceAlbedo, green.surfaceAlbedo, blue.surfaceAlbedo, 1.0f);
    LinearColor meanFreePathColor(red.diffuseMeanFreePath, green.diffuseMeanFreePath,
                                  blue.diffuseMeanFreePath, 1.0f);

    // MFP 색을 1 이하로 정규화하고 그 배율을 거리로 옮긴다.
    const float maximum = Max3(meanFreePathColor.r, meanFreePathColor.g, meanFreePathColor.b);
    if (maximum > 1.0f) {
        // UE FLinearColor::operator/=는 역수를 곱한다(Color.h:308–316 — 나눗셈과 1 ulp 다를 수
        // 있다).
        const float inverse = 1.0f / maximum;
        meanFreePathColor =
            LinearColor(meanFreePathColor.r * inverse, meanFreePathColor.g * inverse,
                        meanFreePathColor.b * inverse, 1.0f);
        settings.meanFreePathDistance =
            math::Clamp(settings.scatterRadius * maximum, LegacyMeanFreePathDistanceMin,
                        LegacyMeanFreePathDistanceMax);
    }

    settings.meanFreePathColor = meanFreePathColor;
    settings.meanFreePathDistance /=
        (SeparableToBurleyDistanceDivisor * SeparableToBurleyDistanceDivisor);
    settings.tint = settings.subsurfaceColor;
    settings.burleyEnabled = true;
}

void UpgradeDiffuseMeanFreePathToMeanFreePath(SubsurfaceProfileLegacySettings& settings) noexcept {
    // 1. DMFP를 MFP로 바꾼다.
    const float distance = settings.meanFreePathDistance;
    const LinearColor oldDmfp(settings.meanFreePathColor.r * distance,
                              settings.meanFreePathColor.g * distance,
                              settings.meanFreePathColor.b * distance, 1.0f);
    const LinearColor mfp = BurleyMeanFreePathFromDiffuse(settings.surfaceAlbedo, oldDmfp);

    float newDistance = Max3(mfp.r, mfp.g, mfp.b);
    // UE FLinearColor::operator/(float)처럼 역수를 곱한다(Color.h:298–306).
    const float inverse = 1.0f / newDistance;
    LinearColor color(mfp.r * inverse, mfp.g * inverse, mfp.b * inverse, 1.0f);

    // MFP 거리가 하한보다 작으면 색에 비율을 넣고 거리를 하한으로 둔다.
    if (newDistance < MeanFreePathDistanceMin) {
        const float scale = newDistance / MeanFreePathDistanceMin;
        color = LinearColor(color.r * scale, color.g * scale, color.b * scale, 1.0f);
        newDistance = MeanFreePathDistanceMin;
    }

    settings.meanFreePathDistance = newDistance;
    settings.meanFreePathColor = color;
    settings.meanFreePathEnabled = true;

    // 2. 옛 profile은 1/(KERNEL_SIZE / cm→mm)만큼 키워 그렸다. 같은 모양을 지키도록 그 배율을 단위
    // 배율로 옮긴다.
    settings.worldUnitScale /= (SubsurfaceLegacyKernelSize / SubsurfaceCentimetersToMillimeters);
}

SubsurfaceProfileSettings
UpgradeSubsurfaceProfile(const SubsurfaceProfileLegacySettings& legacy) noexcept {
    SubsurfaceProfileLegacySettings upgraded = legacy;
    if (!upgraded.burleyEnabled) {
        UpgradeSeparableToBurley(upgraded);
    }

    if (!upgraded.meanFreePathEnabled) {
        UpgradeDiffuseMeanFreePathToMeanFreePath(upgraded);
    }

    SubsurfaceProfileSettings settings;
    settings.surfaceAlbedo = upgraded.surfaceAlbedo;
    settings.meanFreePathColor = upgraded.meanFreePathColor;
    settings.meanFreePathDistance = upgraded.meanFreePathDistance;
    settings.worldUnitScale = upgraded.worldUnitScale;
    settings.tint = upgraded.tint;
    settings.boundaryColorBleed = upgraded.boundaryColorBleed;
    settings.implementation = upgraded.implementation;
    settings.extinctionScale = upgraded.extinctionScale;
    settings.normalScale = upgraded.normalScale;
    settings.distanceScale = upgraded.distanceScale;
    settings.scatteringDistribution = upgraded.scatteringDistribution;
    settings.ior = upgraded.ior;
    settings.roughness0 = upgraded.roughness0;
    settings.roughness1 = upgraded.roughness1;
    settings.lobeMix = upgraded.lobeMix;
    settings.transmissionTintColor = upgraded.transmissionTintColor;
    return settings;
}

SubsurfaceProfileSettings DefaultSkinSubsurfaceProfile() noexcept {
    SubsurfaceProfileSettings settings =
        UpgradeSubsurfaceProfile(SubsurfaceProfileLegacySettings{});
    settings.extinctionScale *= DefaultSkinExtinctionScaleFactor;
    settings.distanceScale *= DefaultSkinDistanceScaleFactor;
    const LinearColor& albedo = settings.surfaceAlbedo;
    settings.transmissionTintColor = LinearColor(settings.transmissionTintColor.r * albedo.r,
                                                 settings.transmissionTintColor.g * albedo.g,
                                                 settings.transmissionTintColor.b * albedo.b, 1.0f);
    return settings;
}

} // namespace rocks::material
