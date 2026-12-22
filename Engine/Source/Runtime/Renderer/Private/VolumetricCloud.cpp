#include <Renderer/VolumetricCloud.h>

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <Renderer/RenderView.h>
#include <Renderer/VolumetricFog.h>

// 볼륨 구름의 CPU 몫이다(Docs/Design/Renderer 44.5a절 VC1).
namespace rocks::render {

namespace {

// 등방 위상(UE IsotropicPhase — 1/(4π))이다.
constexpr double CloudIsotropicPhase = 1.0 / (4.0 * 3.14159265358979323846);

// 구 교차 해 둘(가까운 것 먼저)이다(UE RayIntersectSphereSolution). 판별식이 음이면 거짓이다.
bool CloudSphereSolutions(const Vec3d& origin, const Vec3d& direction, const Vec3d& center,
                          double radius, double& nearT, double& farT) noexcept {
    const Vec3d local = origin - center;
    const double a = Dot(direction, direction);
    const double b = 2.0 * Dot(direction, local);
    const double c = Dot(local, local) - radius * radius;
    const double discriminant = b * b - 4.0 * a * c;
    if (!(discriminant >= 0.0)) {
        return false;
    }

    const double root = platform::PlatformMath::Sqrt(discriminant);
    nearT = (-b - root) / (2.0 * a);
    farT = (-b + root) / (2.0 * a);
    return true;
}

double CloudSaturate(double value) noexcept {
    return math::Clamp(value, 0.0, 1.0);
}

// 머티리얼 소멸·발광을 셰이더처럼 [0, 65000]으로 자른다.
Vec3d CloudClampCoefficient(const Vec3d& value) noexcept {
    return Vec3d(math::Clamp(value.x, 0.0, VolumetricCloudMaxCoefficient),
                 math::Clamp(value.y, 0.0, VolumetricCloudMaxCoefficient),
                 math::Clamp(value.z, 0.0, VolumetricCloudMaxCoefficient));
}

shader::ShaderFloat4 CloudFloat4(double x, double y, double z, double w) noexcept {
    return {static_cast<float>(x), static_cast<float>(y), static_cast<float>(z),
            static_cast<float>(w)};
}

shader::ShaderFloat4 CloudFloat4(const Vec3d& value, double w) noexcept {
    return CloudFloat4(value.x, value.y, value.z, w);
}

// 셰이더 상수와 같게 float로 줄인다.
double CloudFloat(double value) noexcept {
    return static_cast<double>(static_cast<float>(value));
}

// 그림자 x² ray march 끝 허용(UE ShadowT ≤ 1.00001)·jitter(UE 0.5), 앞 깊이 판정 투과율(UE 0.99),
// 깊이 출력 상한(UE MaxHalfFloat)이다.
constexpr float CloudShadowEnd = 1.00001f;
constexpr double CloudShadowJitter = 0.5;
constexpr double CloudNoCloudTransmittance = 0.99;
constexpr double CloudMaxHalfFloat = VolumetricCloudNoDepthKm;
constexpr double CloudCentimetersToKilometers = 0.00001;
// 볼륨 렌더 타깃 방식마다의 배수(UE GetMainDownsampleFactor 2·1·1·1, GetTraceDownsampleFactor
// 2·2·4·1)와 픽셀 오프셋 순서(UE OrderDithering2x2·OrderDithering4x4)다(44.5g절 VC8e1).
constexpr int32 CloudMainDownsample[VolumetricRenderTargetMaxMode + 1] = {2, 1, 1, 1};
constexpr int32 CloudTraceDownsample[VolumetricRenderTargetMaxMode + 1] = {2, 2, 4, 1};
constexpr uint32 CloudPixelOffsetOrder2x2[4] = {0u, 2u, 3u, 1u};
constexpr uint32 CloudPixelOffsetOrder4x4[16] = {0u, 8u,  2u, 10u, 12u, 4u, 14u, 6u,
                                                 3u, 11u, 1u, 9u,  15u, 7u, 13u, 5u};
// 직접 배치(44.5f절 VC6c2)의 방식(재구성 없음 — 안개는 추적 안)과 추적 픽셀 → 장면 픽셀 중심
// 치우침이다.
constexpr uint32 VolumetricCloudDirectMode = 1;
constexpr double VolumetricCloudDirectPixelCenter = 0.5;

// 층 안 정규 고도(0–1 밖이면 층 밖 — UE CloudSampleNormAltitudeInLayer)다.
double CloudNormAltitude(const VolumetricCloudLayer& layer, const Vec3d& pointKm) noexcept {
    const double radius = (pointKm - layer.centerKm).Length();
    return CloudSaturate((radius - layer.bottomRadiusKm) /
                         (layer.topRadiusKm - layer.bottomRadiusKm));
}

} // namespace

VolumetricCloudLayer VolumetricCloudLayerOf(const RenderVolumetricCloudDesc& cloud,
                                            const RenderSkyAtmosphereDesc& atmosphere) noexcept {
    VolumetricCloudLayer layer;
    if (atmosphere.present) {
        layer.planetRadiusKm = atmosphere.bottomRadiusKm;
        layer.centerKm = atmosphere.planetCenterKm;
    } else {
        layer.planetRadiusKm = cloud.planetRadiusKm;
        layer.centerKm = Vec3d(0.0, 0.0, -layer.planetRadiusKm);
    }

    layer.bottomRadiusKm = layer.planetRadiusKm + cloud.layerBottomAltitudeKm;
    layer.topRadiusKm = layer.bottomRadiusKm + cloud.layerHeightKm;
    layer.tracingStartMaxDistanceCm =
        math::Max(0.0, VolumetricCloudKilometersToCentimeters * cloud.tracingStartMaxDistanceKm);
    layer.tracingStartDistanceFromCameraCm = math::Max(
        0.0, VolumetricCloudKilometersToCentimeters * cloud.tracingStartDistanceFromCameraKm);
    layer.tracingMaxDistanceCm =
        math::Max(0.0, VolumetricCloudKilometersToCentimeters * cloud.tracingMaxDistanceKm);
    layer.tracingMaxDistanceMode = cloud.tracingMaxDistanceMode;
    return layer;
}

VolumetricCloudTraceRange
ComputeVolumetricCloudTraceRange(const VolumetricCloudLayer& layer, const Vec3d& rayOriginKm,
                                 const Vec3d& rayDirection, bool depthTest, double depthDistanceCm,
                                 bool orthographic, double orthoFarPlaneCm) noexcept {
    VolumetricCloudTraceRange range;
    // 층 꼭대기·바닥 구와의 해다(UE tTop2·tBottom2 — 바닥과 만나지 않으면 −1).
    double topNear = -1.0;
    double topFar = -1.0;
    double bottomNear = -1.0;
    double bottomFar = -1.0;
    if (!CloudSphereSolutions(rayOriginKm, rayDirection, layer.centerKm, layer.topRadiusKm, topNear,
                              topFar)) {
        return range;
    }

    double tMin = 0.0;
    double tMax = 0.0;
    const bool bottomHit = CloudSphereSolutions(rayOriginKm, rayDirection, layer.centerKm,
                                                layer.bottomRadiusKm, bottomNear, bottomFar);
    const bool bottomAhead = bottomHit && bottomNear > 0.0 && bottomFar > 0.0;
    if (bottomHit) {
        // 두 해가 모두 앞이면 가까운 것, 아니면 먼 것이다. 바닥이 앞에 보이면 꼭대기는 카메라나
        // 가까운 꼭대기 해다.
        double top =
            topNear > 0.0 && topFar > 0.0 ? math::Min(topNear, topFar) : math::Max(topNear, topFar);
        const double bottom =
            bottomAhead ? math::Min(bottomNear, bottomFar) : math::Max(bottomNear, bottomFar);
        if (bottomAhead) {
            top = math::Max(0.0, math::Min(topNear, topFar));
        }

        tMin = math::Min(bottom, top);
        tMax = math::Max(bottom, top);
    } else {
        tMin = topNear;
        tMax = topFar;
    }

    tMin = math::Max(0.0, tMin) * VolumetricCloudKilometersToCentimeters;
    tMax = math::Max(0.0, tMax) * VolumetricCloudKilometersToCentimeters;
    // 직교 view는 먼 평면까지 그리므로 꼭대기 구 안의 원점은 앞을 모두 자른다(UE :563–569).
    if (orthographic && depthTest && (rayOriginKm - layer.centerKm).Length() < layer.topRadiusKm) {
        return range;
    }

    if (tMax <= tMin || tMin > layer.tracingStartMaxDistanceCm) {
        return range;
    }

    if (depthTest && (!orthographic || tMax < orthoFarPlaneCm)) {
        if (depthDistanceCm < tMin) {
            return range;
        }

        tMax = math::Min(tMax, depthDistanceCm);
    }

    if (layer.tracingMaxDistanceMode ==
        RenderVolumetricCloudTracingMaxDistanceMode::DistanceFromCloudLayerEntryPoint) {
        // 층 진입점에서 최대 거리까지다.
        tMax = tMin + math::Min(layer.tracingMaxDistanceCm, tMax - tMin);
    } else {
        // 카메라에서 최대 거리까지다. 바닥 두 해가 앞이고 먼 바닥이 최대 거리 안이면 층을 나갔다
        // 다시 드는 구간도 추적한다(꼭대기 먼 해까지, 깊이 버퍼 먼 값으로 자름).
        tMin = math::Min(layer.tracingMaxDistanceCm, tMin);
        const double maxBottom =
            math::Max(bottomNear, bottomFar) * VolumetricCloudKilometersToCentimeters;
        if (bottomAhead && maxBottom <= layer.tracingMaxDistanceCm) {
            tMax = math::Min(layer.tracingMaxDistanceCm,
                             math::Max(topNear, topFar) * VolumetricCloudKilometersToCentimeters);
            if (depthTest) {
                tMax = math::Min(tMax, depthDistanceCm);
            }
        } else {
            tMax = math::Min(tMax, layer.tracingMaxDistanceCm);
        }

        if (tMax - tMin <= 0.0) {
            return range;
        }
    }

    tMin = math::Max(tMin, layer.tracingStartDistanceFromCameraCm);
    tMax = math::Max(tMin, tMax);
    range.trace = true;
    range.tMinCm = tMin;
    range.tMaxCm = tMax;
    return range;
}

double VolumetricCloudSampleCountMax(const VolumetricCloudSettings& settings,
                                     const RenderVolumetricCloudDesc& cloud,
                                     bool reflection) noexcept {
    const double scale =
        reflection ? cloud.reflectionViewSampleCountScale : cloud.viewSampleCountScale;
    const double maximum =
        reflection ? settings.reflectionRaySampleMaxCount : settings.viewRaySampleMaxCount;
    return math::Max(
        static_cast<double>(VolumetricCloudMinSampleCountMax),
        math::Min(static_cast<double>(VolumetricCloudBaseViewRaySampleCount) * scale, maximum));
}

VolumetricCloudSampleCounts VolumetricCloudSampleCount(double rangeCm,
                                                       const VolumetricCloudSettings& settings,
                                                       double sampleCountMax) noexcept {
    // UE는 거리 km × 1e5를 1 이상으로 자른 역수를 곱한다.
    const double distanceCm = math::Max(VolumetricCloudMinDistanceToSampleMaxCountCm,
                                        VolumetricCloudKilometersToCentimeters *
                                            static_cast<double>(settings.distanceToSampleMaxCount));
    // float 32비트 셰이더 값과 같게 float로 계산해 uint로 내린다.
    const float evaluated =
        math::Max(static_cast<float>(settings.sampleMinCount),
                  static_cast<float>(sampleCountMax) *
                      static_cast<float>(CloudSaturate(rangeCm * (1.0 / distanceCm))));
    VolumetricCloudSampleCounts counts;
    counts.evaluated = static_cast<uint32>(evaluated);
    counts.traced = math::Min(counts.evaluated, settings.sampleClampCount);
    return counts;
}

double VolumetricCloudPhase(double cosTheta, double g, double g2, double blend) noexcept {
    const double first = VolumetricFogPhase(
        math::Clamp(g, -VolumetricCloudMaxPhaseG, VolumetricCloudMaxPhaseG), -cosTheta);
    const double second = VolumetricFogPhase(
        math::Clamp(g2, -VolumetricCloudMaxPhaseG, VolumetricCloudMaxPhaseG), -cosTheta);
    return first + CloudSaturate(blend) * (second - first);
}

VolumetricCloudOctaves ComputeVolumetricCloudOctaves(const Vec3d& albedo, const Vec3d& extinction,
                                                     double multiScatteringScattering,
                                                     double multiScatteringExtinction,
                                                     double multiScatteringPhase,
                                                     uint32 octaveCount,
                                                     double basePhase) noexcept {
    VolumetricCloudOctaves out;
    out.count = 1 + math::Min(octaveCount, VolumetricCloudMaxOctaveCount - 1);
    out.octaves[0].scattering = albedo * extinction;
    out.octaves[0].extinction = extinction;
    out.octaves[0].phase = basePhase;
    double scatteringFactor = multiScatteringScattering;
    double extinctionFactor = multiScatteringExtinction;
    double phaseFactor = multiScatteringPhase;
    for (uint32 octave = 1; octave < out.count; ++octave) {
        out.octaves[octave].scattering = out.octaves[octave - 1].scattering * scatteringFactor;
        out.octaves[octave].extinction = out.octaves[octave - 1].extinction * extinctionFactor;
        out.octaves[octave].phase =
            CloudIsotropicPhase + (basePhase - CloudIsotropicPhase) * phaseFactor;
        scatteringFactor *= scatteringFactor;
        extinctionFactor *= extinctionFactor;
        phaseFactor *= phaseFactor;
    }

    return out;
}

double VolumetricCloudShadowSampleCount(const VolumetricCloudSettings& settings,
                                        const RenderVolumetricCloudDesc& cloud,
                                        bool reflection) noexcept {
    const double scale =
        reflection ? cloud.shadowReflectionViewSampleCountScale : cloud.shadowViewSampleCountScale;
    const double maximum = reflection ? settings.shadowReflectionRaySampleMaxCount
                                      : settings.shadowViewRaySampleMaxCount;
    return math::Max(
        static_cast<double>(VolumetricCloudMinSampleCountMax),
        math::Min(static_cast<double>(VolumetricCloudBaseShadowRaySampleCount) * scale, maximum));
}

IntVec2 VolumetricCloudTraceSize(const IntVec2& viewSize) noexcept {
    return IntVec2((math::Max(viewSize.x, 0) + 1) / 2, (math::Max(viewSize.y, 0) + 1) / 2);
}

uint32 VolumetricCloudRenderTargetMode(uint32 requested) noexcept {
    return math::Min(requested, VolumetricRenderTargetMaxMode);
}

VolumetricCloudRenderTarget VolumetricCloudRenderTargetOf(const IntVec2& viewRectMin,
                                                          const IntVec2& viewSize, uint32 mode,
                                                          uint32 previousFrameId,
                                                          float scale) noexcept {
    VolumetricCloudRenderTarget target;
    target.mode = VolumetricCloudRenderTargetMode(mode);
    const IntVec2 view(math::Max(viewSize.x, 0), math::Max(viewSize.y, 0));
    const bool reconstruct = VolumetricCloudRenderTargetReconstructs(target.mode);
    const int32 traceDownsample = CloudTraceDownsample[target.mode];
    // 재구성(합성 원본) 크기와 장면 픽셀 ÷ (UE 재구성) 픽셀 배율 rd(축마다 — Mode 2는 view ÷ v′)다.
    // Mode 1의 합성 원본은 추적 결과다.
    const double main = static_cast<double>(CloudMainDownsample[target.mode]);
    Vec2d downsample(main, main);
    double inverseScale = 1.0;
    switch (target.mode) {
    case 0:
        target.reconstructSize = VolumetricCloudTraceSize(view);
        target.traceSize = VolumetricCloudTraceSize(target.reconstructSize);
        break;
    case 1:
        target.reconstructSize = VolumetricCloudTraceSize(view);
        target.traceSize = target.reconstructSize;
        break;
    case 2: {
        // UE ComputeVolumetricBufferResolution(RoundToInt)·GetTracingCoordToZbufferCoordScaleBias
        // (round(1 ÷ Scale))다.
        const double low = static_cast<double>(VolumetricRenderTargetMinScale);
        const double clamped = math::Clamp(static_cast<double>(scale), low, 1.0);
        inverseScale = math::Floor(1.0 / clamped + 0.5);
        const auto scaled = [clamped](int32 size) noexcept {
            return size > 0 ? math::Max(1, static_cast<int32>(math::Floor(size * clamped + 0.5)))
                            : 0;
        };
        target.reconstructSize = IntVec2(scaled(view.x), scaled(view.y));
        const auto traced = [traceDownsample](int32 size) noexcept {
            return (size + traceDownsample - 1) / traceDownsample;
        };
        target.traceSize =
            IntVec2(traced(target.reconstructSize.x), traced(target.reconstructSize.y));
        downsample = Vec2d(
            target.reconstructSize.x > 0 ? static_cast<double>(view.x) / target.reconstructSize.x
                                         : 1.0,
            target.reconstructSize.y > 0 ? static_cast<double>(view.y) / target.reconstructSize.y
                                         : 1.0);
        break;
    }
    default:
        target.reconstructSize = view;
        target.traceSize = view;
        break;
    }

    const uint32 cycle = static_cast<uint32>(traceDownsample * traceDownsample);
    target.frameId = (previousFrameId + 1u) % cycle;
    if (reconstruct) {
        target.reconstructDownsample = static_cast<uint32>(traceDownsample);
        const uint32 order = traceDownsample == 2 ? CloudPixelOffsetOrder2x2[target.frameId]
                                                  : CloudPixelOffsetOrder4x4[target.frameId];
        const uint32 side = static_cast<uint32>(traceDownsample);
        target.pixelOffset =
            IntVec2(static_cast<int32>(order % side), static_cast<int32>(order / side));
    }

    // 추적 광선은 재구성 픽셀 중심이다(재구성이 없으면 추적 픽셀이 덮는 장면 블록 중심).
    target.traceScale = Vec2d(traceDownsample * downsample.x, traceDownsample * downsample.y);
    target.traceBias = reconstruct ? Vec2d((target.pixelOffset.x + 0.5) * downsample.x,
                                           (target.pixelOffset.y + 0.5) * downsample.y)
                                   : Vec2d(0.5 * target.traceScale.x, 0.5 * target.traceScale.y);
    if (target.mode <= 1) {
        // 1/2 깊이(view 기준 — UE HalfResolutionDepthCheckerboardMinMaxTexture)다.
        target.depthScale =
            static_cast<uint32>(CloudMainDownsample[target.mode] * traceDownsample / 2);
        target.depthBias = target.pixelOffset;
        const IntVec2 halfSize = VolumetricCloudTraceSize(view);
        target.depthLast = IntVec2(math::Max(halfSize.x - 1, 0), math::Max(halfSize.y - 1, 0));
    } else {
        // 장면 깊이(UE SceneDepthZ — 배율 round(1 ÷ Scale) × 배수, 바이어스 오프셋 + view 원점)다.
        target.fullResolutionDepth = true;
        target.depthScale =
            static_cast<uint32>(inverseScale) * static_cast<uint32>(traceDownsample);
        target.depthBias = target.pixelOffset + viewRectMin;
        target.depthLast = IntVec2(math::Max(viewRectMin.x + view.x - 1, 0),
                                   math::Max(viewRectMin.y + view.y - 1, 0));
    }

    return target;
}

VolumetricCloudRenderTarget VolumetricCloudDirectTargetOf(const IntVec2& viewRectMin,
                                                          const IntVec2& viewSize) noexcept {
    VolumetricCloudRenderTarget target;
    target.mode = VolumetricCloudDirectMode;
    target.direct = true;
    target.reconstructSize = IntVec2(math::Max(viewSize.x, 0), math::Max(viewSize.y, 0));
    target.traceSize = target.reconstructSize;
    target.frameId = 0;
    target.traceScale = Vec2d(1.0, 1.0);
    target.traceBias = Vec2d(VolumetricCloudDirectPixelCenter, VolumetricCloudDirectPixelCenter);
    target.depthScale = 1;
    target.depthBias = viewRectMin;
    target.depthLast = IntVec2(math::Max(viewRectMin.x + target.traceSize.x - 1, 0),
                               math::Max(viewRectMin.y + target.traceSize.y - 1, 0));
    target.fullResolutionDepth = true;
    return target;
}

void ApplyVolumetricCloudRenderTarget(VolumetricCloudConstants& constants,
                                      const VolumetricCloudRenderTarget& target,
                                      const VolumetricCloudSettings& settings,
                                      const VolumetricCloudReconstructInputs& inputs) noexcept {
    const auto sizeOf = [](const IntVec2& size) noexcept {
        const double width = math::Max(size.x, 1);
        const double height = math::Max(size.y, 1);
        return CloudFloat4(width, height, 1.0 / width, 1.0 / height);
    };
    constants.cloudTraceSize = sizeOf(target.traceSize);
    constants.cloudReconstructSize = sizeOf(target.reconstructSize);
    constants.cloudTraceMap = CloudFloat4(target.traceScale.x, target.traceScale.y,
                                          target.traceBias.x, target.traceBias.y);
    constants.cloudTraceDepthMap = {target.depthScale, static_cast<uint32>(target.depthBias.x),
                                    static_cast<uint32>(target.depthBias.y),
                                    inputs.jitter ? 1u : 0u};
    constants.cloudTraceLayout = {static_cast<uint32>(target.depthLast.x),
                                  static_cast<uint32>(target.depthLast.y),
                                  target.reconstructDownsample, inputs.forwardShading ? 1u : 0u};
    constants.cloudReconstructControl = {
        static_cast<uint32>(target.pixelOffset.x), static_cast<uint32>(target.pixelOffset.y),
        inputs.historyValid ? 1u : 0u, settings.reprojectionBoxConstraint ? 1u : 0u};
    constants.cloudReconstructHistory = CloudFloat4(
        inputs.preExposureCorrection,
        math::Max(0.0, static_cast<double>(settings.minDistanceKmToEnableReprojection)),
        math::Max(0.0, static_cast<double>(settings.minDistanceKmToDisableDisocclusion)), 0.0);
    constants.cloudClipToPrevClip = ToShaderMatrix(inputs.clipToPrevClip);
    constants.cloudClipToTranslatedWorld = ToShaderMatrix(inputs.clipToTranslatedWorld);
}

void ApplyVolumetricCloudFog(VolumetricCloudConstants& constants,
                             const VolumetricCloudSettings& settings, bool heightFog, bool fog,
                             bool volumetricFog, uint32 mode) noexcept {
    const bool late = VolumetricCloudAppliesFogLate(settings.applyFogLate, mode);
    double enableHeightFog = 0.0;
    if (heightFog && !late) {
        enableHeightFog = settings.applyFogOnAllPixel ? 2.0 : 1.0;
    }

    constants.cloudFog = CloudFloat4(enableHeightFog, volumetricFog && !late ? 1.0 : 0.0,
                                     late && fog ? 1.0 : 0.0, 0.0);
}

bool VolumetricCloudUsesHighQualityAerialPerspective(const VolumetricCloudSettings& settings,
                                                     bool atmospherePresent,
                                                     bool reflectionCapture) noexcept {
    return settings.aerialPerspectiveSampling && atmospherePresent &&
           settings.highQualityAerialPerspective && !reflectionCapture;
}

void ApplyVolumetricCloudHighQualityAerialPerspective(VolumetricCloudConstants& constants,
                                                      bool skyInMainPass) noexcept {
    constants.cloudAerialPerspective.x = 0.0f;
    constants.cloudFog.x = 0.0f;
    constants.cloudFog.y = 0.0f;
    constants.cloudHighQuality = CloudFloat4(1.0, skyInMainPass ? 1.0 : 0.0, 0.0, 0.0);
}

float VolumetricCloudLocalLightsShadowSampleCount(
    const VolumetricCloudSettings& settings) noexcept {
    return math::Clamp(settings.localLightsShadowSampleCount, 0.0f,
                       VolumetricCloudMaxLocalLightsShadowSampleCount);
}

double
VolumetricCloudEmptySpaceSkippingSliceDepthCm(const VolumetricCloudSettings& settings) noexcept {
    const double volumeKm =
        math::Max(static_cast<double>(VolumetricCloudMinEmptySpaceSkippingVolumeDepthKm),
                  static_cast<double>(settings.emptySpaceSkippingVolumeDepthKm));
    return volumeKm * VolumetricCloudKilometersToCentimeters /
           static_cast<double>(VolumetricCloudEmptySpaceSkippingSliceCount);
}

void ApplyVolumetricCloudTraceOutput(VolumetricCloudConstants& constants, bool blendSceneColor,
                                     bool localFogVolumes, bool accumulateHoldout) noexcept {
    // w는 local 광원 그림자 표본 수(44.5h절 VC7b — ComputeVolumetricCloudConstants)라 둔다.
    constants.cloudTraceOutput = CloudFloat4(
        blendSceneColor ? 1.0 : 0.0, localFogVolumes ? 1.0 : 0.0, accumulateHoldout ? 1.0 : 0.0,
        static_cast<double>(constants.cloudTraceOutput.w));
}

bool VolumetricCloudFogsCloudOnTranslucent(const VolumetricCloudSettings& settings,
                                           const VolumetricCloudConstants& constants) noexcept {
    return settings.applyFogLateCloudOnTranslucent && constants.cloudFog.z > 0.0f;
}

void ApplyVolumetricCloudOnTranslucent(HeightFogConstants& constants,
                                       const VolumetricCloudSettings& settings,
                                       const IntVec2& cloudSize, bool vrt) noexcept {
    const double soft = math::Max(settings.softBlendingDistanceOnTranslucentKm,
                                  VolumetricCloudMinSoftBlendingDistanceOnTranslucentKm);
    if (!vrt) {
        constants.cloudOnTranslucent = CloudFloat4(0.0, soft, 1.0, 1.0);
        return;
    }

    // 구름 버퍼 크기(합성 원본 — 44.5g절 VC8e1)의 UV 상한이다(UE GetVolumetricTracingUVMax·
    // GetDstVolumetricReconstructUVMax — UV 배율은 1).
    const IntVec2 size = cloudSize;
    const auto uvMax = [](int32 texels) noexcept {
        const double n = static_cast<double>(math::Max(texels, 1));
        return math::Max(n - VolumetricCloudOnTranslucentUvMargin, 0.0) / n;
    };
    constants.cloudOnTranslucent = CloudFloat4(1.0, soft, uvMax(size.x), uvMax(size.y));
}

Vec4d VolumetricCloudOverTranslucentFog(const Vec4d& fog, const Vec4d& cloud, double cloudFrontKm,
                                        double distanceKm, double softKm) noexcept {
    const double inside = distanceKm - cloudFrontKm;
    if (!(inside > 0.0)) {
        return fog;
    }

    const double blend = math::Clamp(inside / softKm, 0.0, 1.0);
    // 위 = lerp((0, 0, 0, 1), 구름, 섞음)이고, 다른 안개는 구름 아래에 둔다(구름 버퍼에는 이미
    // 안개·AP가 들었다 — UE 근사).
    const Vec4d over(cloud.x * blend, cloud.y * blend, cloud.z * blend,
                     1.0 + (cloud.w - 1.0) * blend);
    return Vec4d(over.x + fog.x * over.w, over.y + fog.y * over.w, over.z + fog.z * over.w,
                 over.w * fog.w);
}

double VolumetricCloudAerialPerspectiveFadeInverse(float fadeKm) noexcept {
    return 1.0 / math::Max(static_cast<double>(fadeKm), VolumetricCloudMinAerialPerspectiveFadeKm);
}

bool VolumetricCloudWantsSeparatedAerialPerspective(
    const RenderVolumetricCloudDesc& cloud, const VolumetricCloudSettings& settings) noexcept {
    return cloud.present && settings.enabled &&
           (cloud.aerialPerspectiveMieScatteringStartDistanceKm > 0.0f ||
            cloud.aerialPerspectiveRayleighScatteringStartDistanceKm > 0.0f);
}

bool VolumetricCloudUsesPerSampleAtmosphere(const RenderVolumetricCloudDesc& cloud,
                                            const RenderSkyAtmosphereDesc& atmosphere) noexcept {
    return cloud.usePerSampleAtmosphericLightTransmittance && atmosphere.present;
}

VolumetricCloudLight MakeVolumetricCloudLight(const RenderLightDesc& light,
                                              const Vec3d& rawIlluminance,
                                              const VolumetricCloudSettings& settings) noexcept {
    VolumetricCloudLight out;
    out.enabled = true;
    out.toLight = light.direction;
    out.rawIlluminance = rawIlluminance;
    out.illuminance = settings.atmosphericLightsSampling
                          ? rawIlluminance * light.cloudScatteredLuminanceScale
                          : Vec3d();
    return out;
}

VolumetricCloudConstants ComputeVolumetricCloudConstants(
    const RenderVolumetricCloudDesc& cloud, const RenderSkyAtmosphereDesc& atmosphere,
    const VolumetricCloudSettings& settings, const VolumetricCloudViewInputs& view) noexcept {
    const VolumetricCloudLayer layer = VolumetricCloudLayerOf(cloud, atmosphere);
    VolumetricCloudConstants constants;
    const Vec3d center = layer.centerKm - view.cameraLocationCm * CloudCentimetersToKilometers;
    constants.cloudLayerCenterKm = CloudFloat4(center, layer.planetRadiusKm);
    constants.cloudLayerRadiiKm =
        CloudFloat4(layer.bottomRadiusKm, layer.topRadiusKm, layer.tracingStartMaxDistanceCm,
                    layer.tracingStartDistanceFromCameraCm);
    const double distanceCm = math::Max(VolumetricCloudMinDistanceToSampleMaxCountCm,
                                        VolumetricCloudKilometersToCentimeters *
                                            static_cast<double>(settings.distanceToSampleMaxCount));
    constants.cloudTracing = CloudFloat4(
        layer.tracingMaxDistanceCm, VolumetricCloudSampleCountMax(settings, cloud, view.reflection),
        1.0 / distanceCm,
        math::Clamp(static_cast<double>(cloud.stopTracingTransmittanceThreshold), 0.0, 1.0));
    const double shadowDistanceCm = VolumetricCloudKilometersToCentimeters *
                                    math::Max(VolumetricCloudMinShadowTracingDistanceKm,
                                              static_cast<double>(cloud.shadowTracingDistanceKm));
    constants.cloudShadow = CloudFloat4(
        shadowDistanceCm, VolumetricCloudShadowSampleCount(settings, cloud, view.reflection),
        1.0 - static_cast<double>(cloud.skyLightCloudBottomOcclusion),
        atmosphere.present ? 1.0 : 0.0);
    constants.cloudControl = {static_cast<uint32>(cloud.tracingMaxDistanceMode),
                              settings.sampleMinCount, settings.sampleClampCount,
                              math::Max(settings.stepSizeOnZeroConservativeDensity, 1u)};
    // 빈 공간 건너뛰기(44.5h절 VC7a)의 slice 깊이·시작 bias·모서리 표본이다. 켬과 무관하게
    // 싣는다(추적 주 행진의 머티리얼 구 반지름 — UE도 늘 싣는다).
    constants.cloudEmptySpaceSkipping =
        CloudFloat4(VolumetricCloudEmptySpaceSkippingSliceDepthCm(settings),
                    static_cast<double>(settings.emptySpaceSkippingStartTracingSliceBias),
                    settings.emptySpaceSkippingSampleCorners ? 1.0 : 0.0, 0.0);
    // 추적 출력 칸은 렌더러가 갈래마다 ApplyVolumetricCloudTraceOutput으로 xyz를 채운다. w는 local
    // 광원 그림자 표본 수다(44.5h절 VC7b — local 광원 퍼뮤테이션만 읽는다).
    constants.cloudTraceOutput = CloudFloat4(
        0.0, 0.0, 0.0, static_cast<double>(VolumetricCloudLocalLightsShadowSampleCount(settings)));
    constants.cloudGroundAlbedo = CloudFloat4(cloud.groundAlbedo, 0.0);
    constants.cloudLight0Direction =
        CloudFloat4(view.lights[0].toLight, view.lights[0].enabled ? 1.0 : 0.0);
    constants.cloudLight1Direction =
        CloudFloat4(view.lights[1].toLight, view.lights[1].enabled ? 1.0 : 0.0);
    constants.cloudLight0Illuminance = CloudFloat4(view.lights[0].illuminance, 0.0);
    constants.cloudLight1Illuminance = CloudFloat4(view.lights[1].illuminance, 0.0);
    constants.cloudDistantSkyLuminance =
        CloudFloat4(0.0, 0.0, 0.0, settings.distantSkyLightSampling ? 1.0 : 0.0);
    // 분리 공중 원근(44.5f절 VC6a2 — UE :2369–2372)이다. 분리 켬은 SkyAtmosphere 마커가 정한다(AP
    // CS가 분리 볼륨을 만든 view만 켜진다).
    constants.cloudAerialPerspective =
        CloudFloat4(settings.aerialPerspectiveSampling ? 1.0 : 0.0, 0.0, 0.0, 0.0);
    constants.cloudAerialPerspectiveDistances =
        CloudFloat4(static_cast<double>(cloud.aerialPerspectiveRayleighScatteringStartDistanceKm),
                    VolumetricCloudAerialPerspectiveFadeInverse(
                        cloud.aerialPerspectiveRayleighScatteringFadeDistanceKm),
                    static_cast<double>(cloud.aerialPerspectiveMieScatteringStartDistanceKm),
                    VolumetricCloudAerialPerspectiveFadeInverse(
                        cloud.aerialPerspectiveMieScatteringFadeDistanceKm));
    const double width = math::Max(view.traceSize.x, 1);
    const double height = math::Max(view.traceSize.y, 1);
    constants.cloudTraceSize = CloudFloat4(width, height, 1.0 / width, 1.0 / height);
    // 투영(44.5f절 VC6e)이다.
    const double orthoFarPlaneCm = view.orthographic ? view.orthoFarPlaneCm : 0.0;
    constants.cloudProjection =
        CloudFloat4(view.orthographic ? 1.0 : 0.0, orthoFarPlaneCm, 0.0, 0.0);
    // raw 조도와 표본마다 대기 투과율(44.5f절 VC6f)이다.
    constants.cloudLight0RawIlluminance = CloudFloat4(
        view.lights[0].rawIlluminance, view.perSampleAtmosphereTransmittance ? 1.0 : 0.0);
    constants.cloudLight1RawIlluminance = CloudFloat4(view.lights[1].rawIlluminance, 0.0);
    return constants;
}

double VolumetricCloudShadowMapOctaveTransmittance(double opticalDepth, double extinctionFactor,
                                                   uint32 octave) noexcept {
    double factor = 1.0;
    for (uint32 index = 0; index < octave; ++index) {
        factor *= extinctionFactor;
    }

    return platform::PlatformMath::Exp(-opticalDepth * factor);
}

VolumetricCloudLayerReferenceResult
EvaluateVolumetricCloudLayerReference(const VolumetricCloudLayerReferenceInput& input) noexcept {
    if (input.lightTransmittance == VolumetricCloudLightTransmittance::ShadowMap &&
        input.shadowOpticalDepth == nullptr) {
        const double invalid = platform::PlatformMath::QuietNaN<double>();
        VolumetricCloudLayerReferenceResult rejected;
        rejected.color = Vec4d(invalid, invalid, invalid, invalid);
        return rejected;
    }

    const Vec3d extinction = CloudClampCoefficient(input.extinction);
    const Vec3d emissive = CloudClampCoefficient(input.emissive);
    VolumetricCloudLayerReferenceResult result;
    result.depthKm = Vec2d(CloudMaxHalfFloat, CloudMaxHalfFloat);
    const double depthKm =
        math::Min(input.depthCm * CloudCentimetersToKilometers, CloudMaxHalfFloat);
    const double depthCm = depthKm * VolumetricCloudKilometersToCentimeters;
    // 깊이 버퍼를 읽는 단계에 이르면(층과 만나고 시작 최대 거리 안 — 최대 거리 방식·시작 거리 전)
    // 깊이 출력은 깊이 거리다.
    VolumetricCloudLayer layerNoLimits = input.layer;
    layerNoLimits.tracingMaxDistanceMode =
        RenderVolumetricCloudTracingMaxDistanceMode::DistanceFromCloudLayerEntryPoint;
    layerNoLimits.tracingMaxDistanceCm = NumericLimits<double>::Max();
    layerNoLimits.tracingStartDistanceFromCameraCm = 0.0;
    // 직교 원점이 꼭대기 구 안이면 깊이 버퍼를 읽기 전에 끝난다(44.5f절 VC6e — UE :566).
    const double originRadiusKm = (input.cameraKm - input.layer.centerKm).Length();
    const bool orthoInside = input.orthographic && originRadiusKm < input.layer.topRadiusKm;
    if (!orthoInside &&
        ComputeVolumetricCloudTraceRange(layerNoLimits, input.cameraKm, input.direction, false, 0.0)
            .trace) {
        result.depthKm = Vec2d(depthKm, depthKm);
    }

    const VolumetricCloudTraceRange range =
        ComputeVolumetricCloudTraceRange(input.layer, input.cameraKm, input.direction, true,
                                         depthCm, input.orthographic, input.orthoFarPlaneCm);
    if (!range.trace) {
        return result;
    }

    const VolumetricCloudSampleCounts counts = VolumetricCloudSampleCount(
        range.tMaxCm - range.tMinCm, input.settings, CloudFloat(input.sampleCountMax));
    const double stepCm = (range.tMaxCm - range.tMinCm) / static_cast<double>(counts.evaluated);
    const double stepMeters = stepCm * VolumetricCloudCentimetersToMeters;
    const double scatteringFactor = input.advanced ? input.multiScatteringScattering : 1.0;
    const double extinctionFactor =
        input.advanced ? CloudSaturate(input.multiScatteringExtinction) : 1.0;
    const double phaseFactor = input.advanced ? CloudSaturate(input.multiScatteringPhase) : 1.0;
    const uint32 octaves = input.advanced ? input.octaveCount : 0u;
    double phases[RenderAtmosphereLightCount] = {};
    VolumetricCloudOctaves media[RenderAtmosphereLightCount];
    for (uint32 light = 0; light < RenderAtmosphereLightCount; ++light) {
        const double cosTheta = Dot(input.lights[light].toLight, input.direction);
        phases[light] = input.advanced ? VolumetricCloudPhase(cosTheta, input.phaseG, input.phaseG2,
                                                              input.phaseBlend)
                                       : VolumetricCloudPhase(0.0, 0.0, 0.0, 0.0);
        media[light] =
            ComputeVolumetricCloudOctaves(input.albedo, extinction, scatteringFactor,
                                          extinctionFactor, phaseFactor, octaves, phases[light]);
    }

    const bool scatters = input.albedo.x * extinction.x > 0.0 ||
                          input.albedo.y * extinction.y > 0.0 ||
                          input.albedo.z * extinction.z > 0.0;
    const bool extinguishes = extinction.x > 0.0 || extinction.y > 0.0 || extinction.z > 0.0;
    const float invShadowCount = 1.0f / static_cast<float>(input.shadowSampleCount);
    const double shadowMeters = input.shadowTracingDistanceCm * VolumetricCloudCentimetersToMeters;
    Vec3d luminance;
    Vec3d transmittance(1.0, 1.0, 1.0);
    double weightedT = 0.0;
    double weights = 0.0;
    double t = range.tMinCm + input.jitter * stepCm;
    for (uint32 sample = 0; sample < counts.traced; ++sample, t += stepCm) {
        const Vec3d pointKm = input.cameraKm + input.direction * (t * CloudCentimetersToKilometers);
        const double radius = (pointKm - input.layer.centerKm).Length();
        const double inLayer = (radius - input.layer.bottomRadiusKm) /
                               (input.layer.topRadiusKm - input.layer.bottomRadiusKm);
        if (!(inLayer > 0.0 && inLayer < 1.0)) {
            continue;
        }

        // 광원마다 그림자 광학 깊이(x² 분포, 층을 나가면 멈춤)다.
        Vec3d shadow[RenderAtmosphereLightCount][VolumetricCloudMaxOctaveCount];
        for (uint32 light = 0; light < RenderAtmosphereLightCount; ++light) {
            for (uint32 octave = 0; octave < VolumetricCloudMaxOctaveCount; ++octave) {
                shadow[light][octave] = Vec3d(1.0, 1.0, 1.0);
            }

            if (!scatters || !input.lights[light].enabled ||
                input.lightTransmittance == VolumetricCloudLightTransmittance::None) {
                continue;
            }

            if (input.lightTransmittance == VolumetricCloudLightTransmittance::ShadowMap) {
                // 그림자 맵 경로(44.5d절 VC4b — GPU처럼 translated = 방향 × 거리 cm, 회색 광학
                // 깊이)다.
                const double opticalDepth =
                    input.shadowOpticalDepth(light, input.direction * t, input.shadowContext);
                for (uint32 octave = 0; octave < media[light].count; ++octave) {
                    const double value = VolumetricCloudShadowMapOctaveTransmittance(
                        opticalDepth, extinctionFactor, octave);
                    shadow[light][octave] = Vec3d(value, value, value);
                }

                continue;
            }

            double opticalSum = 0.0;
            float previous = 0.0f;
            for (float shadowT = invShadowCount; shadowT <= CloudShadowEnd;
                 shadowT += invShadowCount) {
                const float current = shadowT * shadowT;
                const double delta = static_cast<double>(current - previous);
                const double distanceCm =
                    input.shadowTracingDistanceCm *
                    (static_cast<double>(previous) + delta * CloudShadowJitter);
                previous = current;
                const double shadowAltitude = CloudNormAltitude(
                    input.layer, pointKm + input.lights[light].toLight *
                                               (distanceCm * CloudCentimetersToKilometers));
                if (shadowAltitude <= 0.0 || shadowAltitude >= 1.0) {
                    break;
                }

                opticalSum += delta;
            }

            for (uint32 octave = 0; octave < media[light].count; ++octave) {
                const Vec3d& extinction = media[light].octaves[octave].extinction;
                shadow[light][octave] =
                    Vec3d(platform::PlatformMath::Exp(-extinction.x * opticalSum * shadowMeters),
                          platform::PlatformMath::Exp(-extinction.y * opticalSum * shadowMeters),
                          platform::PlatformMath::Exp(-extinction.z * opticalSum * shadowMeters));
            }
        }

        // 대기 광원 0의 불투명 그림자(44.5d절 VC4b2 — UE :1038–1058, 산란 있는 표본만)다.
        if (scatters && input.opaqueShadow != nullptr) {
            const double opaque =
                input.opaqueShadow(input.direction * t, input.opaqueShadowContext);
            for (uint32 octave = 0; octave < VolumetricCloudMaxOctaveCount; ++octave) {
                shadow[0][octave] = shadow[0][octave] * opaque;
            }
        }

        // 표본마다 대기 투과율(44.5f절 VC6f — UE :922–944)을 켜진 광원의 모든 항에 곱한다.
        const Vec3d planetPositionKm = pointKm - input.layer.centerKm;
        Vec3d atmosphere[RenderAtmosphereLightCount];
        for (uint32 light = 0; light < RenderAtmosphereLightCount; ++light) {
            atmosphere[light] = Vec3d(1.0, 1.0, 1.0);
            if (input.atmosphereTransmittance == nullptr || !input.lights[light].enabled) {
                continue;
            }

            atmosphere[light] = input.atmosphereTransmittance(light, planetPositionKm,
                                                              input.atmosphereTransmittanceContext);
            for (uint32 octave = 0; octave < VolumetricCloudMaxOctaveCount; ++octave) {
                shadow[light][octave] = shadow[light][octave] * atmosphere[light];
            }
        }

        Vec3d sky = input.distantSkyLuminance *
                    CloudSaturate(input.skyLightBottomVisibility + CloudSaturate(inLayer));
        // 지면 기여(44.5f절 VC6f — UE :967–1036): 지면 쪽 x² 다섯 표본의 광학 깊이(균일 매질)로
        // 줄인 광원 raw 조도의 Lambert 지면 반사다.
        const double maxTransmittance =
            math::Max(transmittance.x, math::Max(transmittance.y, transmittance.z));
        if (input.groundContribution && scatters &&
            maxTransmittance > VolumetricCloudGroundMinTransmittance) {
            const double altitudeInLayerCm =
                (radius - input.layer.bottomRadiusKm) * VolumetricCloudKilometersToCentimeters;
            const double lengthMeters =
                math::Min(VolumetricCloudGroundMaxDistanceCm, altitudeInLayerCm) *
                VolumetricCloudCentimetersToMeters;
            double deltaSum = 0.0;
            double previousT = 0.0;
            for (uint32 step = 1; step <= VolumetricCloudGroundSampleCount; ++step) {
                const double groundT = static_cast<double>(step) / VolumetricCloudGroundSampleCount;
                deltaSum += groundT * groundT - previousT;
                previousT = groundT * groundT;
            }

            const Vec3d normal = planetPositionKm * (1.0 / radius);
            const double brdf = CloudSaturate(Dot(input.lights[0].toLight, normal)) /
                                math::Pi<double> * VolumetricCloudGroundHemisphereIsotropic;
            Vec3d scattered;
            for (uint32 light = 0; light < RenderAtmosphereLightCount; ++light) {
                if (input.lights[light].enabled) {
                    scattered += atmosphere[light] * input.lights[light].rawIlluminance;
                }
            }

            scattered = scattered * input.groundAlbedo * brdf;
            sky += Vec3d(
                scattered.x * platform::PlatformMath::Exp(-extinction.x * lengthMeters * deltaSum),
                scattered.y * platform::PlatformMath::Exp(-extinction.y * lengthMeters * deltaSum),
                scattered.z * platform::PlatformMath::Exp(-extinction.z * lengthMeters * deltaSum));
        }

        Vec3d segment0(1.0, 1.0, 1.0);
        for (uint32 index = media[0].count; index-- > 0;) {
            Vec3d sunSky;
            for (uint32 light = 0; light < RenderAtmosphereLightCount; ++light) {
                if (input.lights[light].enabled) {
                    sunSky += shadow[light][index] * input.lights[light].illuminance *
                              media[light].octaves[index].phase;
                }
            }

            if (index == 0) {
                sunSky += sky;
            }

            const VolumetricCloudOctave& octave = media[0].octaves[index];
            const Vec3d scattered = sunSky * octave.scattering + emissive;
            const Vec3d safe(math::Max(VolumetricCloudSafeExtinction, octave.extinction.x),
                             math::Max(VolumetricCloudSafeExtinction, octave.extinction.y),
                             math::Max(VolumetricCloudSafeExtinction, octave.extinction.z));
            const Vec3d segment(platform::PlatformMath::Exp(-safe.x * stepMeters),
                                platform::PlatformMath::Exp(-safe.y * stepMeters),
                                platform::PlatformMath::Exp(-safe.z * stepMeters));
            luminance += transmittance * Vec3d((scattered.x - scattered.x * segment.x) / safe.x,
                                               (scattered.y - scattered.y * segment.y) / safe.y,
                                               (scattered.z - scattered.z * segment.z) / safe.z);
            segment0 = segment;
        }

        if (extinguishes) {
            const double weight =
                math::Min(transmittance.x, math::Min(transmittance.y, transmittance.z));
            weightedT += t * weight;
            weights += weight;
        }

        transmittance = transmittance * segment0;
        if (transmittance.x < input.stopTracingTransmittanceThreshold &&
            transmittance.y < input.stopTracingTransmittanceThreshold &&
            transmittance.z < input.stopTracingTransmittanceThreshold) {
            break;
        }
    }

    const double mean = (transmittance.x + transmittance.y + transmittance.z) / 3.0;
    const double gray = mean < input.stopTracingTransmittanceThreshold ? 0.0 : mean;
    const double tAp = weights == 0.0 ? range.tMaxCm : weightedT / math::Max(1.0e-10, weights);
    // 공중 원근(44.5f절 VC6a — UE :1516–1541): tAP 한 점의 AP를 구름 휘도 위에 덮는다.
    if (input.aerialPerspective != nullptr && weights > 0.0) {
        const Vec4d ap =
            input.aerialPerspective(input.direction * tAp, input.aerialPerspectiveContext);
        luminance = Vec3d(ap.x, ap.y, ap.z) * (1.0 - mean) + luminance * ap.w;
    }

    result.color = Vec4d(luminance.x, luminance.y, luminance.z, gray);
    result.depthKm = Vec2d((gray > CloudNoCloudTransmittance ? range.tMaxCm : tAp) *
                               CloudCentimetersToKilometers,
                           depthKm);
    return result;
}

VolumetricCloudSlabResult
EvaluateVolumetricCloudSlab(const VolumetricCloudSlabInput& input) noexcept {
    VolumetricCloudSlabResult result;
    if (input.sampleCount == 0 || !(input.tMaxCm > input.tMinCm)) {
        return result;
    }

    const double phase = VolumetricCloudPhase(Dot(input.toLight, input.direction), input.phaseG,
                                              input.phaseG2, input.phaseBlend);
    const VolumetricCloudOctaves media = ComputeVolumetricCloudOctaves(
        input.albedo, input.extinction, input.multiScatteringScattering,
        input.multiScatteringExtinction, input.multiScatteringPhase, input.octaveCount, phase);
    const double stepCm = (input.tMaxCm - input.tMinCm) / static_cast<double>(input.sampleCount);
    const double stepMeters = stepCm * VolumetricCloudCentimetersToMeters;
    const uint32 traced = input.tracedSampleCount == 0
                              ? input.sampleCount
                              : math::Min(input.tracedSampleCount, input.sampleCount);
    double t = input.tMinCm + 0.5 * stepCm;
    for (uint32 sample = 0; sample < traced; ++sample, t += stepCm) {
        const Vec3d position = input.originCm + input.direction * t;
        if (position.z < input.bottomCm || position.z > input.topCm) {
            continue;
        }

        // 광원 쪽 거리(m)다 — 광원이 수평 아래면 무한(투과율 0)이다.
        const bool lit = input.toLight.z > 0.0;
        const double lightMeters =
            lit ? (input.topCm - position.z) / input.toLight.z * VolumetricCloudCentimetersToMeters
                : 0.0;
        // 셰이더처럼 높은 항부터 0으로 내려온다(항 0에서 광선 투과율을 갱신한다).
        for (uint32 index = media.count; index-- > 0;) {
            const VolumetricCloudOctave& octave = media.octaves[index];
            const Vec3d& scattering = octave.scattering;
            const Vec3d& extinction = octave.extinction;
            Vec3d lightTransmittance;
            if (lit) {
                lightTransmittance =
                    Vec3d(platform::PlatformMath::Exp(-extinction.x * lightMeters),
                          platform::PlatformMath::Exp(-extinction.y * lightMeters),
                          platform::PlatformMath::Exp(-extinction.z * lightMeters));
            }

            const Vec3d scattered =
                lightTransmittance * input.lightIlluminance * octave.phase * scattering +
                input.emissive;
            const Vec3d safe(math::Max(VolumetricCloudSafeExtinction, extinction.x),
                             math::Max(VolumetricCloudSafeExtinction, extinction.y),
                             math::Max(VolumetricCloudSafeExtinction, extinction.z));
            const Vec3d segment(platform::PlatformMath::Exp(-safe.x * stepMeters),
                                platform::PlatformMath::Exp(-safe.y * stepMeters),
                                platform::PlatformMath::Exp(-safe.z * stepMeters));
            const Vec3d integral((scattered.x - scattered.x * segment.x) / safe.x,
                                 (scattered.y - scattered.y * segment.y) / safe.y,
                                 (scattered.z - scattered.z * segment.z) / safe.z);
            result.luminance += result.transmittance * integral;
            if (index == 0) {
                result.transmittance = result.transmittance * segment;
            }
        }

        if (result.transmittance.x < input.stopTracingTransmittanceThreshold &&
            result.transmittance.y < input.stopTracingTransmittanceThreshold &&
            result.transmittance.z < input.stopTracingTransmittanceThreshold) {
            break;
        }
    }

    return result;
}

} // namespace rocks::render
