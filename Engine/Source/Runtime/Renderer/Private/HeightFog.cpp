#include <Renderer/HeightFog.h>

#include <Core/Math/MathUtility.h>

#include <Platform/PlatformMath.h>
#include <Base/NumericLimits.h>

// height fog view 상수와 CPU 참조다(Docs/Design/Renderer 28.2절 RS5a·28.8절 RS5g).
namespace rocks::render {

namespace {

// UE FLT_EPSILON2(Taylor 분기 경계)다.
constexpr double FogLineIntegralEpsilon = 0.01;
// 거리 제곱 하한(UE rsqrt(max(·, 0.00000001)))이다.
constexpr double FogMinLengthSquared = 0.00000001;
// exp2 지수 하한(UE max(−127, ·) — GLSL exp2 보호)이다.
constexpr double FogMinExponent = -127.0;
// UE FLinearColor::GetLuminance 계수다.
constexpr double LuminanceRed = 0.3;
constexpr double LuminanceGreen = 0.59;
constexpr double LuminanceBlue = 0.11;

double FogExp2(double value) noexcept {
    return platform::PlatformMath::Pow(2.0, value);
}

double FogSaturate(double value) noexcept {
    return value < 0.0 ? 0.0 : (value > 1.0 ? 1.0 : value);
}

shader::ShaderFloat4 FogFloat4(const Vec3d& value, double w) noexcept {
    return {static_cast<float>(value.x), static_cast<float>(value.y), static_cast<float>(value.z),
            static_cast<float>(w)};
}

Vec3d FogVector(const shader::ShaderFloat4& value) noexcept {
    return Vec3d(value.x, value.y, value.z);
}

// 방향성 lobe 하나다: 색 × pow(saturate(cos), exponent) × 1/(4π)다.
Vec3d FogDirectionalLobe(const Vec3d& color, const Vec3d& direction, const Vec3d& lightDirection,
                         double exponent) noexcept {
    const double cosine = FogSaturate(Dot(direction, lightDirection));
    return color * (platform::PlatformMath::Pow(cosine, exponent) * HeightFogUniformPhase);
}

// UE CalculateLineIntegralShared다.
double LineIntegralShared(double falloff, double rayDirectionZ, double rayOriginTerms) noexcept {
    const double scaled = math::Max(FogMinExponent, falloff * rayDirectionZ);
    const double ln2 = platform::PlatformMath::Log(2.0);
    // 셰이더와 같게 Taylor 갈래면 분모를 1로 둔다(0으로 나누지 않는다).
    const bool taylorBranch = !(math::Abs(scaled) > FogLineIntegralEpsilon);
    const double integral = (1.0 - FogExp2(-scaled)) / (taylorBranch ? 1.0 : scaled);
    const double taylor = ln2 - (0.5 * ln2 * ln2) * scaled;
    return rayOriginTerms * (taylorBranch ? taylor : integral);
}

} // namespace

HeightFogConstants ComputeHeightFogConstants(const RenderHeightFogDesc& fog, double cameraZ,
                                             const RenderLightDesc* sun,
                                             const HeightFogAtmosphereInputs& atmosphere) noexcept {
    HeightFogConstants constants;
    if (!fog.present) {
        return NoHeightFogConstants();
    }

    // 밀도 있는 층만 관측 높이를 제한한다(UE: 없으면 float 최댓값).
    double maxObserverHeight = static_cast<double>(NumericLimits<float>::Max());
    for (uint32 layer = 0; layer < 2; ++layer) {
        if (fog.density[layer] > 0.0f) {
            maxObserverHeight = math::Min(maxObserverHeight,
                                          fog.height[layer] + HeightFogMaxObserverHeightDifference);
        }
    }

    // UE는 float로 자른다(FMath::Min<float>).
    const double observerHeight =
        static_cast<double>(static_cast<float>(math::Min(cameraZ, maxObserverHeight)));
    float collapsed[2] = {};
    for (uint32 layer = 0; layer < 2; ++layer) {
        const double power = math::Clamp(-static_cast<double>(fog.heightFalloff[layer]) *
                                             (observerHeight - fog.height[layer]),
                                         HeightFogMinCollapsedPower, HeightFogMaxCollapsedPower);
        collapsed[layer] =
            static_cast<float>(fog.density[layer] * platform::PlatformMath::Pow(2.0, power));
    }

    constants.exponentialFogParameters = {collapsed[0], fog.heightFalloff[0],
                                          static_cast<float>(maxObserverHeight), fog.startDistance};
    constants.exponentialFogParameters2 = {collapsed[1], fog.heightFalloff[1], fog.density[1],
                                           static_cast<float>(fog.height[1])};
    constants.exponentialFogParameters3 = {fog.density[0], static_cast<float>(fog.height[0]), 0.0f,
                                           fog.cutoffDistance};
    constants.exponentialFogColorParameter = {
        static_cast<float>(fog.inscatteringColor.x), static_cast<float>(fog.inscatteringColor.y),
        static_cast<float>(fog.inscatteringColor.z), 1.0f - fog.maxOpacity};
    constants.inscatteringLightDirection = {0.0f, 0.0f, 0.0f, HeightFogNoDirectionalInscattering};
    const float exponent = static_cast<float>(
        math::Clamp(static_cast<double>(fog.directionalInscatteringExponent),
                    HeightFogMinDirectionalExponent, HeightFogMaxDirectionalExponent));
    constants.directionalInscatteringColor = {0.0f, 0.0f, 0.0f, exponent};
    if (sun != nullptr) {
        // desc.direction은 이미 −GetDirection(광원 쪽)이다(UE InscatteringLightDirection).
        const double luminance = sun->color.x * LuminanceRed + sun->color.y * LuminanceGreen +
                                 sun->color.z * LuminanceBlue;
        constants.inscatteringLightDirection = {
            static_cast<float>(sun->direction.x), static_cast<float>(sun->direction.y),
            static_cast<float>(sun->direction.z),
            math::Max(0.0f, fog.directionalInscatteringStartDistance)};
        constants.directionalInscatteringColor = {
            static_cast<float>(fog.directionalInscatteringColor.x * luminance),
            static_cast<float>(fog.directionalInscatteringColor.y * luminance),
            static_cast<float>(fog.directionalInscatteringColor.z * luminance), exponent};
    }

    constants.fogDistances = {fog.endDistance, static_cast<float>(HeightFogSkyDistance),
                              static_cast<float>(cameraZ), 0.0f};
    // 대기 몫(28.8절 RS5g — UE GetInscatteringColor SkyAmbient·방향성 대기 광원 둘)이다.
    const double contribution = math::Max(0.0, atmosphere.heightFogContribution);
    constants.skyAtmosphereAmbient =
        FogFloat4(fog.skyAtmosphereAmbientContributionColorScale * contribution, 0.0);
    constants.atmosphereLightInscattering0 =
        atmosphere.lightPresent[0]
            ? FogFloat4(atmosphere.lightIlluminanceOnGround[0] * contribution, 1.0)
            : FogFloat4(Vec3d(), 0.0);
    constants.atmosphereLightInscattering1 =
        atmosphere.lightPresent[1]
            ? FogFloat4(atmosphere.lightIlluminanceOnGround[1] * contribution, 1.0)
            : FogFloat4(Vec3d(), 0.0);
    constants.atmosphereLightDirection1 = FogFloat4(atmosphere.lightDirection[1], 0.0);
    return constants;
}

bool HeightFogRenderedInView(const RenderHeightFogDesc& fog, bool reflectionCapture) noexcept {
    return fog.renderInMainPass || reflectionCapture;
}

void ApplyHeightFogVisibility(HeightFogConstants& constants, const RenderHeightFogDesc& fog,
                              bool reflectionCapture) noexcept {
    constants.fogDistances.w =
        HeightFogRenderedInView(fog, reflectionCapture) ? 0.0f : HeightFogHiddenInView;
}

HeightFogSample EvaluateHeightFog(const HeightFogConstants& constants,
                                  const Vec3d& cameraToReceiverIn,
                                  const Vec3d& distantSkyLight) noexcept {
    if (constants.fogDistances.w > 0.0f) {
        return HeightFogSample{};
    }

    const shader::ShaderFloat4& p1 = constants.exponentialFogParameters;
    const shader::ShaderFloat4& p2 = constants.exponentialFogParameters2;
    const shader::ShaderFloat4& p3 = constants.exponentialFogParameters3;
    const shader::ShaderFloat4& color = constants.exponentialFogColorParameter;
    const shader::ShaderFloat4& lightDirection = constants.inscatteringLightDirection;
    const shader::ShaderFloat4& directionalColor = constants.directionalInscatteringColor;
    const double endDistance = constants.fogDistances.x;
    const double cameraZ = constants.fogDistances.z;

    const double minFogOpacity = color.w;
    const double observerZ = math::Min(cameraZ, static_cast<double>(p1.z));
    Vec3d cameraToReceiver = cameraToReceiverIn;
    const double lengthXySquared =
        cameraToReceiver.x * cameraToReceiver.x + cameraToReceiver.y * cameraToReceiver.y;
    if (endDistance > 0.0 && lengthXySquared > endDistance * endDistance) {
        cameraToReceiver =
            cameraToReceiver * (endDistance / math::Sqrt(math::Max(1.0, lengthXySquared)));
    }

    // 관측 높이를 잘랐으면 벡터를 보정한다.
    cameraToReceiver.z += cameraZ - observerZ;
    const double lengthSquared = Dot(cameraToReceiver, cameraToReceiver);
    const double lengthInv = 1.0 / math::Sqrt(math::Max(lengthSquared, FogMinLengthSquared));
    const double length = lengthSquared * lengthInv;
    const Vec3d direction = cameraToReceiver * lengthInv;

    double rayOriginTerms = p1.x;
    double rayOriginTermsSecond = p2.x;
    double rayLength = length;
    double rayDirectionZ = cameraToReceiver.z;
    const double excludeDistance = math::Max(0.0, static_cast<double>(p1.w));
    if (excludeDistance > 0.0) {
        const double excludeTime = excludeDistance * lengthInv;
        const double cameraToExclusionZ = excludeTime * cameraToReceiver.z;
        const double exclusionZ = observerZ + cameraToExclusionZ;
        rayLength = (1.0 - excludeTime) * length;
        rayDirectionZ = cameraToReceiver.z - cameraToExclusionZ;
        const double exponent = math::Max(FogMinExponent, p1.y * (exclusionZ - p3.y));
        rayOriginTerms = p3.x * FogExp2(-exponent);
        const double exponentSecond = math::Max(FogMinExponent, p2.y * (exclusionZ - p2.w));
        rayOriginTermsSecond = p2.z * FogExp2(-exponentSecond);
    }

    const double shared = LineIntegralShared(p1.y, rayDirectionZ, rayOriginTerms) +
                          LineIntegralShared(p2.y, rayDirectionZ, rayOriginTermsSecond);
    const double integral = shared * rayLength;

    Vec3d directional;
    if (lightDirection.w >= 0.0f) {
        // UE: (안개 방향성 색 + 대기 기여 × 지면 뒤 조도)·pow(cos, exponent)·1/(4π), 광원 1은 a >
        // 0일 때만이다.
        const double exponent = directionalColor.w;
        const Vec3d fogColor = FogVector(directionalColor);
        Vec3d inscattering =
            FogDirectionalLobe(fogColor + FogVector(constants.atmosphereLightInscattering0),
                               direction, FogVector(lightDirection), exponent);
        if (constants.atmosphereLightInscattering1.w > 0.0f) {
            inscattering = inscattering +
                           FogDirectionalLobe(
                               fogColor + FogVector(constants.atmosphereLightInscattering1),
                               direction, FogVector(constants.atmosphereLightDirection1), exponent);
        }

        const double directionalIntegral =
            shared * math::Max(rayLength - static_cast<double>(lightDirection.w), 0.0);
        directional = inscattering * (1.0 - FogSaturate(FogExp2(-directionalIntegral)));
    }

    double factor = math::Max(FogSaturate(FogExp2(-integral)), minFogOpacity);
    if (p3.w > 0.0f && length > static_cast<double>(p3.w)) {
        factor = 1.0;
        directional = Vec3d();
    }

    // 하늘 ambient(UE SkyAmbient — 배율 × 먼 하늘빛 LUT)를 안개 색에 더한다.
    const Vec3d skyAmbient = FogVector(constants.skyAtmosphereAmbient);
    const Vec3d inscatteringColor =
        FogVector(color) + Vec3d(skyAmbient.x * distantSkyLight.x, skyAmbient.y * distantSkyLight.y,
                                 skyAmbient.z * distantSkyLight.z);
    HeightFogSample sample;
    sample.color = inscatteringColor * (1.0 - factor) + directional;
    sample.transmittance = factor;
    return sample;
}

} // namespace rocks::render
