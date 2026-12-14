#include <Renderer/VolumetricFog.h>

#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <Renderer/PostUpscale.h>
#include <Renderer/RenderView.h>

// 볼륨 안개 view 값·상수·CPU 참조다(Docs/Design/Renderer 40.5b절 VF2).
namespace rocks::render {

namespace {

// height fog 밀도를 볼륨 안개 소멸에 맞추는 배율(UE MatchHeightFogFactor)이다.
constexpr double VolumetricFogHeightFogMatchFactor = 0.5;
// 적분의 σt 하한(UE max(σt, 1e-5))이다.
constexpr double VolumetricFogMinExtinction = 1.0e-5;
constexpr double VolumetricFogFourPi = 4.0 * 3.14159265358979323846;

} // namespace

VolumetricFogView ComputeVolumetricFogView(const RenderHeightFogDesc& fog,
                                           const VolumetricFogSettings& settings,
                                           const RenderView& view) noexcept {
    VolumetricFogView volume;
    if (!fog.present || !fog.volumetricFog || !settings.enabled ||
        !(fog.volumetricFogDistance > 0.0f)) {
        return volume;
    }

    volume.pixelSize = VolumetricFogEffectivePixelSize(view.renderSize, settings.gridPixelSize,
                                                       VolumetricFogMaxGridDimension);
    volume.grid = VolumetricFogGridSize(view.renderSize, settings.gridPixelSize, settings.gridSizeZ,
                                        VolumetricFogMaxGridDimension);
    if (volume.grid.x <= 0 || volume.grid.y <= 0 || volume.grid.z <= 0) {
        return volume;
    }

    volume.nearPlane =
        math::Max(view.nearPlane, static_cast<double>(fog.volumetricFogStartDistance));
    volume.farPlane = fog.volumetricFogDistance;
    volume.zParams = VolumetricFogGridZParams(volume.nearPlane, volume.farPlane,
                                              static_cast<uint32>(volume.grid.z),
                                              settings.depthDistributionScale);
    volume.enabled = true;
    return volume;
}

void ApplyVolumetricFogConstants(const RenderHeightFogDesc& fog,
                                 const VolumetricFogSettings& settings,
                                 const VolumetricFogView& volume,
                                 float skyVolumetricScatteringIntensity,
                                 HeightFogConstants& constants) noexcept {
    if (!volume.enabled) {
        constants.volumetricFogControls = shader::ShaderFloat4{0.0f, 0.0f, 0.0f, 0.0f};
        return;
    }

    constants.volumetricFogGridSize =
        shader::ShaderUint4{static_cast<uint32>(volume.grid.x), static_cast<uint32>(volume.grid.y),
                            static_cast<uint32>(volume.grid.z), volume.pixelSize};
    constants.volumetricFogGridZParams = shader::ShaderFloat4{
        static_cast<float>(volume.zParams.x), static_cast<float>(volume.zParams.y),
        static_cast<float>(volume.zParams.z), static_cast<float>(volume.farPlane)};
    // UV = SV 위치(view 기준) / (격자 × pixel)이고, 상한은 view 끝(격자가 넘친 몫 — UE
    // ClipRatio)이다.
    const double coveredX = static_cast<double>(volume.grid.x) * volume.pixelSize;
    const double coveredY = static_cast<double>(volume.grid.y) * volume.pixelSize;
    constants.volumetricFogSvPosToVolumeUv =
        shader::ShaderFloat4{static_cast<float>(1.0 / coveredX), static_cast<float>(1.0 / coveredY),
                             static_cast<float>((volume.grid.x - 0.5) / volume.grid.x),
                             static_cast<float>((volume.grid.y - 0.5) / volume.grid.y)};
    constants.volumetricFogAlbedo = shader::ShaderFloat4{
        static_cast<float>(fog.volumetricFogAlbedo.x),
        static_cast<float>(fog.volumetricFogAlbedo.y),
        static_cast<float>(fog.volumetricFogAlbedo.z), fog.volumetricFogExtinctionScale};
    const Vec3d emissive = settings.emissive ? fog.volumetricFogEmissive : Vec3d();
    constants.volumetricFogEmissive = shader::ShaderFloat4{
        static_cast<float>(emissive.x), static_cast<float>(emissive.y),
        static_cast<float>(emissive.z), fog.volumetricFogScatteringDistribution};
    constants.volumetricFogControls = shader::ShaderFloat4{1.0f, fog.volumetricFogStartDistance,
                                                           fog.volumetricFogNearFadeInDistanceInv,
                                                           skyVolumetricScatteringIntensity};
    constants.volumetricFogLighting = shader::ShaderFloat4{
        settings.inverseSquaredLightDistanceBiasScale,
        fog.overrideLightColorsWithFogInscatteringColors ? 1.0f : 0.0f, 0.0f, 0.0f};
}

Vec3d VolumetricFogJitterOffset(uint32 frame, uint32 sampleIndex, bool jitter) noexcept {
    if (!jitter) {
        return Vec3d(0.5, 0.5, 0.5);
    }

    const uint32 index = (frame - sampleIndex) & VolumetricFogJitterFrameMask;
    return Vec3d(PostHalton(index, VolumetricFogJitterBaseX),
                 PostHalton(index, VolumetricFogJitterBaseY),
                 PostHalton(index, VolumetricFogJitterBaseZ));
}

bool VolumetricFogHistoryUsable(const VolumetricFogSettings& settings,
                                const VolumetricFogView& volume, bool historyReset,
                                const VolumetricFogHistoryState& history) noexcept {
    return settings.temporalReprojection && volume.enabled && !historyReset && history.present &&
           history.grid == volume.grid && history.zParams == volume.zParams;
}

void ApplyVolumetricFogTemporalConstants(const VolumetricFogSettings& settings,
                                         const VolumetricFogView& volume, const RenderView& view,
                                         bool historyUsable, float historyPreExposure,
                                         bool prevConservativeDepth,
                                         HeightFogConstants& constants) noexcept {
    constants.volumetricFogClipToTranslatedWorld =
        ToShaderMatrix(view.clipToTranslatedWorldNoJitter);
    // UE: jitter는 시간 재투영과 함께만, supersample permutation도 시간 재투영일 때만이다.
    const bool temporal = settings.temporalReprojection;
    uint32 flags = 0;
    flags |= temporal ? VolumetricFogFlagTemporal : 0u;
    flags |= temporal && settings.jitter ? VolumetricFogFlagJitter : 0u;
    flags |= settings.conservativeDepth ? VolumetricFogFlagConservativeDepth : 0u;
    flags |= settings.conservativeDepth && historyUsable && prevConservativeDepth
                 ? VolumetricFogFlagPrevConservativeDepth
                 : 0u;
    const uint32 supersamples =
        temporal ? SnapVolumetricFogSupersampleCount(settings.historyMissSupersampleCount) : 1u;
    constants.volumetricFogTemporal = shader::ShaderUint4{view.frameIndex, supersamples, flags, 0u};
    const float exposureRatio =
        historyUsable && historyPreExposure > 0.0f ? view.preExposure / historyPreExposure : 1.0f;
    constants.volumetricFogHistory = shader::ShaderFloat4{
        historyUsable ? settings.historyWeight : 0.0f, exposureRatio,
        VolumetricFogGridCenterOffsetFromDepth, VolumetricFogDepthOffsetThreshold};
    const double coveredX = static_cast<double>(volume.grid.x) * volume.pixelSize;
    const double coveredY = static_cast<double>(volume.grid.y) * volume.pixelSize;
    constants.volumetricFogHistoryUv =
        shader::ShaderFloat4{static_cast<float>(view.renderSize.x / coveredX),
                             static_cast<float>(view.renderSize.y / coveredY), 0.0f, 0.0f};
}

double VolumetricFogPhase(double g, double cosTheta) noexcept {
    const double numerator = 1.0 - g * g;
    const double denominator = 1.0 + g * g + 2.0 * g * cosTheta;
    return numerator / (VolumetricFogFourPi * platform::PlatformMath::Pow(denominator, 1.5));
}

double VolumetricFogExtinction(const RenderHeightFogDesc& fog, double worldZ) noexcept {
    double density = 0.0;
    for (uint32 layer = 0; layer < 2; ++layer) {
        density +=
            fog.density[layer] * platform::PlatformMath::Pow(2.0, -fog.heightFalloff[layer] *
                                                                      (worldZ - fog.height[layer]));
    }

    return density * VolumetricFogHeightFogMatchFactor * fog.volumetricFogExtinctionScale;
}

Vec4d EvaluateVolumetricFogColumn(const RenderHeightFogDesc& fog, const VolumetricFogView& volume,
                                  const VolumetricFogColumnInputs& inputs) noexcept {
    // 격자 뒤 한 slice 깊이는 두 읽기가 모두 마지막 slice로 잘려 그 누적 값 그대로다.
    return EvaluateVolumetricFogColumnAtDepth(
        fog, volume, inputs, VolumetricFogDepthFromZSlice(volume.grid.z + 1.0, volume.zParams));
}

Vec4d EvaluateVolumetricFogColumnAtDepth(const RenderHeightFogDesc& fog,
                                         const VolumetricFogView& volume,
                                         const VolumetricFogColumnInputs& inputs,
                                         double viewDepth) noexcept {
    Vec3d scattered;
    double transmittance = 1.0;
    if (!volume.enabled || !(inputs.cosToForward > 0.0)) {
        return Vec4d(0.0, 0.0, 0.0, 1.0);
    }

    // 셰이더 VolumetricFogSliceFromDepth(인자가 0 이하면 slice 0)와 LoadTrilinear3D z 보간이다.
    const double argument = viewDepth * volume.zParams.x + volume.zParams.y;
    const double slicePosition =
        (argument > 0.0 ? platform::PlatformMath::Log2(argument) * volume.zParams.z : 0.0) - 0.5;
    const double sliceBase = math::Floor(slicePosition);
    const double fraction = slicePosition - sliceBase;
    const int32 lastSlice = volume.grid.z - 1;
    const int32 firstRead = math::Clamp(static_cast<int32>(sliceBase), 0, lastSlice);
    const int32 secondRead = math::Clamp(static_cast<int32>(sliceBase) + 1, 0, lastSlice);
    Vec4d firstValue(0.0, 0.0, 0.0, 1.0);
    Vec4d secondValue(0.0, 0.0, 0.0, 1.0);

    const double g = fog.volumetricFogScatteringDistribution;
    const double phase = VolumetricFogPhase(g, Dot(inputs.toLight, -inputs.rayDirection));
    const Vec3d emissive = inputs.emissive ? fog.volumetricFogEmissive : Vec3d();
    // UE FinalIntegrationCS: 첫 위치는 slice 0 앞면, 그 뒤는 froxel 중심이고 step은 이웃 중심 사이
    // 거리, 누적 깊이는 step의 합이다.
    double previousDistance =
        VolumetricFogDepthFromZSlice(0.0, volume.zParams) / inputs.cosToForward;
    double accumulated = 0.0;
    for (int32 slice = 0; slice <= secondRead; ++slice) {
        const double centerDistance =
            VolumetricFogDepthFromZSlice(slice + 0.5, volume.zParams) / inputs.cosToForward;
        const Vec3d position = inputs.cameraLocation + inputs.rayDirection * centerDistance;
        const double extinction = VolumetricFogExtinction(fog, position.z);
        const Vec3d scattering = fog.volumetricFogAlbedo * extinction;
        const Vec3d source =
            Vec3d(inputs.lightColor.x * scattering.x, inputs.lightColor.y * scattering.y,
                  inputs.lightColor.z * scattering.z) *
                phase +
            emissive;
        const double step = centerDistance - previousDistance;
        previousDistance = centerDistance;
        accumulated += step;
        const double sliceTransmittance = platform::PlatformMath::Exp(-extinction * step);
        const double fade =
            math::Clamp(accumulated * fog.volumetricFogNearFadeInDistanceInv, 0.0, 1.0);
        const Vec3d integral = (source - source * sliceTransmittance) /
                               math::Max(extinction, VolumetricFogMinExtinction);
        scattered = scattered + integral * (fade * transmittance);
        transmittance *= 1.0 + (sliceTransmittance - 1.0) * fade;
        const Vec4d value(scattered.x, scattered.y, scattered.z, transmittance);
        if (slice == firstRead) {
            firstValue = value;
        }

        if (slice == secondRead) {
            secondValue = value;
        }
    }

    return firstValue + (secondValue - firstValue) * fraction;
}

} // namespace rocks::render
