#include <Renderer/VolumetricFog.h>
#include <Renderer/LocalFogVolume.h>

#include <Core/Assert.h>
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

// 셰이더 LoadTrilinear3D와 같은 Load 삼선형(clamp)이다.
Vec4d VolumetricFogLoadTrilinearReference(Span<const Vec4d> values, const IntVec3& grid,
                                          const Vec3d& uvw) noexcept {
    const double position[3] = {uvw.x * grid.x - 0.5, uvw.y * grid.y - 0.5, uvw.z * grid.z - 0.5};
    const int32 size[3] = {grid.x, grid.y, grid.z};
    int32 low[3];
    int32 high[3];
    double fraction[3];
    for (int32 axis = 0; axis < 3; ++axis) {
        const double base = math::Floor(position[axis]);
        fraction[axis] = position[axis] - base;
        low[axis] = math::Clamp(static_cast<int32>(base), 0, size[axis] - 1);
        high[axis] = math::Clamp(static_cast<int32>(base) + 1, 0, size[axis] - 1);
    }

    const auto at = [&](int32 x, int32 y, int32 z) noexcept {
        return values[(static_cast<usize>(z) * grid.y + y) * grid.x + x];
    };
    const auto lerp = [](const Vec4d& a, const Vec4d& b, double t) noexcept {
        return a + (b - a) * t;
    };
    const Vec4d front = lerp(
        lerp(at(low[0], low[1], low[2]), at(high[0], low[1], low[2]), fraction[0]),
        lerp(at(low[0], high[1], low[2]), at(high[0], high[1], low[2]), fraction[0]), fraction[1]);
    const Vec4d back =
        lerp(lerp(at(low[0], low[1], high[2]), at(high[0], low[1], high[2]), fraction[0]),
             lerp(at(low[0], high[1], high[2]), at(high[0], high[1], high[2]), fraction[0]),
             fraction[1]);
    return lerp(front, back, fraction[2]);
}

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
    constants.volumetricFogLighting =
        shader::ShaderFloat4{settings.inverseSquaredLightDistanceBiasScale,
                             fog.overrideLightColorsWithFogInscatteringColors ? 1.0f : 0.0f,
                             fog.volumetricFogStaticLightingScatteringIntensity, 0.0f};
}

void ApplyVolumetricFogVolumeLightmap(bool hasVolumeLightmap, RenderSkyLightDiffuse skyDiffuse,
                                      bool skyCastsShadows,
                                      HeightFogConstants& constants) noexcept {
    if (!hasVolumeLightmap) {
        constants.volumetricFogLighting.z = 0.0f;
    }

    const bool isStationarySky = skyDiffuse == RenderSkyLightDiffuse::BakedInLightmap ||
                                 skyDiffuse == RenderSkyLightDiffuse::OccludedInLightmap;
    constants.volumetricFogLighting.w =
        hasVolumeLightmap && isStationarySky && skyCastsShadows ? 1.0f : 0.0f;
}

Vec4d VolumetricFogBakedPhase(double g, const Vec3d& direction) noexcept {
    return Vec4d(1.0, -g * direction.y, g * direction.z, -g * direction.x);
}

Vec3d EvaluateVolumetricFogBakedLight(Span<const Vec3> shCoefficients, double g,
                                      const Vec3d& direction, double intensity) noexcept {
    ROCKS_ASSERT(shCoefficients.Size() >= VolumetricFogBakedCoefficientCount);
    const Vec4d phase = VolumetricFogBakedPhase(g, direction);
    const double weights[VolumetricFogBakedCoefficientCount] = {phase.x, phase.y, phase.z, phase.w};
    Vec3d light;
    for (uint32 index = 0; index < VolumetricFogBakedCoefficientCount; ++index) {
        const Vec3& coefficient = shCoefficients[index];
        light =
            light + Vec3d(static_cast<double>(coefficient.x), static_cast<double>(coefficient.y),
                          static_cast<double>(coefficient.z)) *
                        weights[index];
    }

    return Vec3d(math::Max(light.x, 0.0), math::Max(light.y, 0.0), math::Max(light.z, 0.0)) *
           (intensity / math::Pi<double>);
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
    constants.volumetricFogTemporal =
        shader::ShaderUint4{view.frameIndex, supersamples, flags,
                            math::Min(settings.filteringQuality, VolumetricFogMaxFilteringQuality)};
    const float exposureRatio =
        historyUsable && historyPreExposure > 0.0f ? view.preExposure / historyPreExposure : 1.0f;
    constants.volumetricFogHistory = shader::ShaderFloat4{
        historyUsable ? settings.historyWeight : 0.0f, exposureRatio,
        settings.gridCenterOffsetFromDepth, settings.offsetThresholdToAcceptDepthOffset};
    const double coveredX = static_cast<double>(volume.grid.x) * volume.pixelSize;
    const double coveredY = static_cast<double>(volume.grid.y) * volume.pixelSize;
    constants.volumetricFogHistoryUv =
        shader::ShaderFloat4{static_cast<float>(view.renderSize.x / coveredX),
                             static_cast<float>(view.renderSize.y / coveredY), 0.0f, 0.0f};
}

double VolumetricFogConstrainDepthOffset(const VolumetricFogSettings& settings, double cellZ,
                                         double offsetZ, double depthSlice) noexcept {
    if (settings.gridCenterOffsetFromDepth < 0.0f) {
        return offsetZ;
    }

    const double delta = depthSlice - settings.gridCenterOffsetFromDepth - (cellZ + offsetZ);
    return delta < 0.0 && -delta < settings.offsetThresholdToAcceptDepthOffset ? offsetZ + delta
                                                                               : offsetZ;
}

Vec4d SampleVolumetricFogFilteredReference(Span<const Vec4d> values, const IntVec3& grid,
                                           const Vec3d& uvw, double uvMaxX, double uvMaxY,
                                           uint32 quality) noexcept {
    if (grid.x <= 0 || grid.y <= 0 || grid.z <= 0 ||
        values.Size() < static_cast<usize>(grid.x) * grid.y * grid.z) {
        return Vec4d(0.0, 0.0, 0.0, 1.0);
    }

    if (quality == 0) {
        return VolumetricFogLoadTrilinearReference(values, grid, uvw);
    }

    // UE SampleVolumetricFogFiltered: 3차 B-스플라인 가중을 삼선형 두 탭(축마다)으로 나눈다.
    const double size[3] = {static_cast<double>(grid.x), static_cast<double>(grid.y),
                            static_cast<double>(grid.z)};
    const double coordinate[3] = {uvw.x, uvw.y, uvw.z};
    double h0[3];
    double h1[3];
    double g0[3];
    for (int32 axis = 0; axis < 3; ++axis) {
        const double pixel = coordinate[axis] * size[axis] + 0.5;
        const double base = math::Floor(pixel);
        const double t = pixel - base;
        const double s = 1.0 - t;
        const double w0 = 1.0 / 6.0 * s * s * s;
        const double w1 = 2.0 / 3.0 - 0.5 * t * t * (2.0 - t);
        const double w2 = 2.0 / 3.0 - 0.5 * s * s * (2.0 - s);
        const double w3 = 1.0 / 6.0 * t * t * t;
        g0[axis] = w0 + w1;
        const double g1 = w2 + w3;
        h0[axis] = ((w1 / g0[axis]) - 1.5 + base) / size[axis];
        h1[axis] = ((w3 / g1) + 0.5 + base) / size[axis];
    }

    h1[0] = math::Min(h1[0], uvMaxX);
    h1[1] = math::Min(h1[1], uvMaxY);
    h0[2] = uvw.z;
    const auto sample = [&](double x, double y, double z) noexcept {
        return VolumetricFogLoadTrilinearReference(values, grid, Vec3d(x, y, z));
    };
    const auto lerp = [](const Vec4d& a, const Vec4d& b, double t) noexcept {
        return a + (b - a) * t;
    };
    Vec4d tex000 = sample(h0[0], h0[1], h0[2]);
    tex000 = lerp(sample(h1[0], h0[1], h0[2]), tex000, g0[0]);
    Vec4d tex010 = sample(h0[0], h1[1], h0[2]);
    tex010 = lerp(sample(h1[0], h1[1], h0[2]), tex010, g0[0]);
    tex000 = lerp(tex010, tex000, g0[1]);
    if (quality == 1) {
        return tex000;
    }

    Vec4d tex001 = sample(h0[0], h0[1], h1[2]);
    tex001 = lerp(sample(h1[0], h0[1], h1[2]), tex001, g0[0]);
    Vec4d tex011 = sample(h0[0], h1[1], h1[2]);
    tex011 = lerp(sample(h1[0], h1[1], h1[2]), tex011, g0[0]);
    tex001 = lerp(tex011, tex001, g0[1]);
    return lerp(tex001, tex000, g0[2]);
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
        double extinction = VolumetricFogExtinction(fog, position.z);
        Vec3d scattering = fog.volumetricFogAlbedo * extinction;
        Vec3d sliceEmissive = emissive;
        // 지역 안개 볼륨 주입(40.5f절 LFV2): froxel 앞·뒤 면은 slice 경계까지 광선 거리다.
        if (inputs.localFogVolumes != nullptr && inputs.localFogVolumes->intoVolumetricFog) {
            const LocalFogVolumeView& local = *inputs.localFogVolumes;
            const LocalFogVolumeMedium medium = EvaluateLocalFogVolumeFroxelMedium(
                local.instances.View(), inputs.rayDirection * centerDistance,
                VolumetricFogDepthFromZSlice(slice, volume.zParams) / inputs.cosToForward,
                VolumetricFogDepthFromZSlice(slice + 1.0, volume.zParams) / inputs.cosToForward,
                local.globalStartDistance, local.maxDensityIntoVolumetricFog, inputs.emissive);
            extinction += medium.extinction;
            scattering = scattering + medium.scattering;
            sliceEmissive = sliceEmissive + medium.emissive;
        }

        // 볼륨 머티리얼 상자(40.5i절 VF5 — voxel화 PS와 같이 froxel 중심이 상자 안이면 더한다).
        for (const VolumetricFogVolumeBox& box : inputs.volumeBoxes) {
            const Vec3d offset = position - box.center;
            if (math::Abs(offset.x) <= box.halfExtent.x &&
                math::Abs(offset.y) <= box.halfExtent.y &&
                math::Abs(offset.z) <= box.halfExtent.z) {
                extinction += box.extinction;
                scattering = scattering + box.albedo * box.extinction;
                if (inputs.emissive) {
                    sliceEmissive = sliceEmissive + box.emissive;
                }
            }
        }

        // Volume 머티리얼 입자의 구(53.13d절 FU13d — froxel 중심이 구 안이면 더한다).
        for (const VolumetricFogVolumeSphere& sphere : inputs.volumeSpheres) {
            if ((position - sphere.center).LengthSquared() <= sphere.radius * sphere.radius) {
                extinction += sphere.extinction;
                scattering = scattering + sphere.albedo * sphere.extinction;
                if (inputs.emissive) {
                    sliceEmissive = sliceEmissive + sphere.emissive;
                }
            }
        }

        // 산란광 = 광원 색 × 위상 + sky(40.5b절 VF2r — 위상 없음) × 가림 + 구운 빛(30.7.3절)이다.
        const usize cell = static_cast<usize>(slice);
        const VolumetricFogBakedCell baked =
            cell < inputs.bakedCells.Size() ? inputs.bakedCells[cell] : VolumetricFogBakedCell();
        const Vec3d lighting = inputs.lightColor * (phase * baked.sunVisibility) +
                               inputs.skyLighting * baked.skyVisibility + baked.light;
        const Vec3d source =
            Vec3d(lighting.x * scattering.x, lighting.y * scattering.y, lighting.z * scattering.z) +
            sliceEmissive;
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
