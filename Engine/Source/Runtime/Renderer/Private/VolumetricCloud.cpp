#include <Renderer/VolumetricCloud.h>

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <Renderer/RenderView.h>
#include <Renderer/VolumetricFog.h>
#include <Shared/VolumetricCloudNearDefinitions.h>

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

shader::ShaderFloat4 CloudFloat4(double x, double y, double z, double w) noexcept {
    return {static_cast<float>(x), static_cast<float>(y), static_cast<float>(z),
            static_cast<float>(w)};
}

shader::ShaderFloat4 CloudFloat4(const Vec3d& value, double w) noexcept {
    return CloudFloat4(value.x, value.y, value.z, w);
}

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

double VolumetricCloudNearSampleSpacingCm(const VolumetricCloudSettings& settings,
                                          bool reflection) noexcept {
    return reflection ? 0.0
                      : math::Max(static_cast<double>(settings.nearSampleSpacing), 0.0) /
                            VolumetricCloudCentimetersToMeters;
}

uint32 VolumetricCloudNearPartCount(double distanceCm, double stepCm, double spacingCm) noexcept {
    if (!(spacingCm > 0.0)) {
        return 1;
    }

    const double spacing =
        math::Max(spacingCm, distanceCm * VOLUMETRIC_CLOUD_NEAR_SPACING_PER_DISTANCE);
    return static_cast<uint32>(math::Clamp(platform::PlatformMath::Ceil(stepCm / spacing), 1.0,
                                           static_cast<double>(VOLUMETRIC_CLOUD_NEAR_MAX_PARTS)));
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

Mat4d VolumetricCloudClipToPrevClip(const Mat4d& clipToPrevClip, const Mat4d& clipToTranslatedWorld,
                                    const Mat4d& translatedWorldToClip,
                                    const Vec3d& travel) noexcept {
    if (travel == Vec3d()) {
        return clipToPrevClip;
    }

    return clipToTranslatedWorld * Mat4d::Translation(-travel) * translatedWorldToClip *
           clipToPrevClip;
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

Vec4d VolumetricCloudOverTranslucentFog(const Vec4d& fog,
                                        Span<const VolumetricCloudOnTranslucentTexel> texels,
                                        double distanceKm, double softKm) noexcept {
    Vec4d over(0.0, 0.0, 0.0, 0.0);
    for (const VolumetricCloudOnTranslucentTexel& texel : texels) {
        const double inside = distanceKm - texel.frontKm;
        double blend = 0.0;
        if (inside > 0.0) {
            // 구름 버퍼는 추적 깊이까지 쌓은 값이다. 표면이 그 끝에 가까우면 거의 다 덮는다.
            const double span = math::Max(texel.traceKm, distanceKm) - texel.frontKm;
            blend = math::Clamp(inside / math::Min(softKm, span), 0.0, 1.0);
        }

        // 텍셀의 위 = lerp((0, 0, 0, 1), 구름, 섞음)이다.
        over.x += texel.cloud.x * blend * texel.weight;
        over.y += texel.cloud.y * blend * texel.weight;
        over.z += texel.cloud.z * blend * texel.weight;
        over.w += (1.0 + (texel.cloud.w - 1.0) * blend) * texel.weight;
    }

    // 다른 안개는 구름 아래에 둔다(구름 버퍼에는 이미 안개·AP가 들었다 — UE 근사).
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
    // 빈 공간 건너뛰기(44.5h절 VC7a)의 slice 깊이·시작 bias·모서리 표본이다. w는 가까운 구름의
    // 매질을 읽는 간격(cm — 44.5g절 VC8c 21)이다. 켬과 무관하게 싣는다(추적 주 행진의 머티리얼 구
    // 반지름 — UE도 늘 싣는다).
    constants.cloudEmptySpaceSkipping =
        CloudFloat4(VolumetricCloudEmptySpaceSkippingSliceDepthCm(settings),
                    static_cast<double>(settings.emptySpaceSkippingStartTracingSliceBias),
                    settings.emptySpaceSkippingSampleCorners ? 1.0 : 0.0,
                    VolumetricCloudNearSampleSpacingCm(settings, view.reflection));
    // 추적 출력 칸은 렌더러가 갈래마다 ApplyVolumetricCloudTraceOutput으로 xyz를 채운다. w는 local
    // 광원 그림자 표본 수다(44.5h절 VC7b — local 광원 퍼뮤테이션만 읽는다).
    constants.cloudTraceOutput = CloudFloat4(
        0.0, 0.0, 0.0, static_cast<double>(VolumetricCloudLocalLightsShadowSampleCount(settings)));
    // w는 가려진 표본의 그림자 표본 수를 줄이는 몫이다(44.5g절 14항).
    constants.cloudGroundAlbedo = CloudFloat4(
        cloud.groundAlbedo,
        math::Clamp(static_cast<double>(settings.shadowOccludedSampleReduction), 0.0, 1.0));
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
