#include <Renderer/VolumetricCloud.h>

#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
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

VolumetricCloudTraceRange ComputeVolumetricCloudTraceRange(const VolumetricCloudLayer& layer,
                                                           const Vec3d& rayOriginKm,
                                                           const Vec3d& rayDirection,
                                                           bool depthTest,
                                                           double depthDistanceCm) noexcept {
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
    if (tMax <= tMin || tMin > layer.tracingStartMaxDistanceCm) {
        return range;
    }

    if (depthTest) {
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
