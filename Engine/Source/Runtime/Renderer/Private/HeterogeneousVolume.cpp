#include <Renderer/HeterogeneousVolume.h>
#include <Base/NumericLimits.h>
#include <Core/Math/IntersectionContainment.h>
#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <RenderData/RenderHeterogeneousVolumeDesc.h>
#include <RenderData/RenderLightDesc.h>
#include <Renderer/RenderHeterogeneousVolumeTable.h>
#include <Renderer/RenderLightTable.h>
#include <Renderer/RenderView.h>
#include <RendererShaders/RendererShaderParameters.h>

// 이종 볼륨 CPU 몫이다(Docs/Design/Renderer 47.5a절 HV1). 식은 공개 헤더 주석을 따른다.
namespace rocks::render {

namespace {

using platform::PlatformMath;

// 등방 위상(1/(4π))이다(UE IsotropicPhase).
constexpr float HeterogeneousVolumeIsotropicPhase = 1.0f / (4.0f * math::Pi<float>);

float Component(const Vec3& value, int axis) noexcept {
    return axis == 0 ? value.x : (axis == 1 ? value.y : value.z);
}

int32 ResolutionComponent(const IntVec3& value, int axis) noexcept {
    return axis == 0 ? value.x : (axis == 1 ? value.y : value.z);
}

Vec3 SaturateVec3(const Vec3& value) noexcept {
    return Vec3(math::Clamp(value.x, 0.0f, 1.0f), math::Clamp(value.y, 0.0f, 1.0f),
                math::Clamp(value.z, 0.0f, 1.0f));
}

Vec3 ExpNegative(const Vec3& opticalDepth) noexcept {
    return Vec3(PlatformMath::Exp(-opticalDepth.x), PlatformMath::Exp(-opticalDepth.y),
                PlatformMath::Exp(-opticalDepth.z));
}

// 소멸·발광 한 값의 표본 자르기다(UE LiveShadingUtils.ush:36–74).
Vec3 ClampSampleValue(const Vec3& value) noexcept {
    return Vec3(math::Clamp(value.x, 0.0f, HeterogeneousVolumeSampleMax),
                math::Clamp(value.y, 0.0f, HeterogeneousVolumeSampleMax),
                math::Clamp(value.z, 0.0f, HeterogeneousVolumeSampleMax));
}

bool BelowEpsilon(const Vec3& transmittance) noexcept {
    return transmittance.x < HeterogeneousVolumeTransmittanceEpsilon &&
           transmittance.y < HeterogeneousVolumeTransmittanceEpsilon &&
           transmittance.z < HeterogeneousVolumeTransmittanceEpsilon;
}

// 참조 캐시 bias(local)다(UE CalcShadowBias — world 배율 1).
float ReferenceCacheBias(const Vec3& boundsExtent,
                         const HeterogeneousVolumeReferenceCache& cache) noexcept {
    if (cache.mode == HeterogeneousVolumeLightingCache::Off || cache.resolution.x <= 0 ||
        cache.resolution.y <= 0 || cache.resolution.z <= 0) {
        return 0.0f;
    }

    const Vec3 voxel(2.0f * boundsExtent.x / static_cast<float>(cache.resolution.x),
                     2.0f * boundsExtent.y / static_cast<float>(cache.resolution.y),
                     2.0f * boundsExtent.z / static_cast<float>(cache.resolution.z));
    return voxel.Length() * cache.voxelBias;
}

// 셰이더 DecodeEqualAreaOctahedral과 같은 구의 방향이다([0, 1]², 같은 넓이는 같은 입체각).
Vec3 EqualAreaDirection(float u, float v) noexcept {
    const float x = u * 2.0f - 1.0f;
    const float y = v * 2.0f - 1.0f;
    const float signedDistance = 1.0f - (math::Abs(x) + math::Abs(y));
    const float radius = 1.0f - math::Abs(signedDistance);
    const float turn = (math::Abs(y) - math::Abs(x)) / math::Max(radius, 1.0e-7f) + 1.0f;
    const float phi = math::Pi<float> * 0.25f * turn;
    const float planar = radius * math::Sqrt(math::Max(2.0f - radius * radius, 0.0f));
    return Vec3(planar * PlatformMath::Cos(phi) * (x < 0.0f ? -1.0f : 1.0f),
                planar * PlatformMath::Sin(phi) * (y < 0.0f ? -1.0f : 1.0f),
                (signedDistance < 0.0f ? -1.0f : 1.0f) * (1.0f - radius * radius));
}

bool LightKindEnabled(const HeterogeneousVolumeSettings& settings, RenderLightKind kind) noexcept {
    switch (kind) {
    case RenderLightKind::Directional:
        return settings.lightTypeDirectional;
    case RenderLightKind::Point:
        return settings.lightTypePoint;
    case RenderLightKind::Spot:
        return settings.lightTypeSpot;
    case RenderLightKind::Rect:
        return settings.lightTypeRect;
    }

    return false;
}

Result<void> AddLightIfAffects(const RenderLightTable& table, uint32 row, uint32 index,
                               const HeterogeneousVolumeSettings& settings,
                               const RenderHeterogeneousVolumeDesc& volume,
                               const HeterogeneousVolumeBounds& worldBounds,
                               Array<uint32>& out) noexcept {
    const RenderLightDesc& light = table.Desc(row);
    if (!LightKindEnabled(settings, light.kind) ||
        (light.lightingChannels & volume.lightingChannels) == 0 ||
        !HeterogeneousVolumeLightAffectsBounds(light, worldBounds)) {
        return Result<void>::Success();
    }

    return out.TryPushBack(index);
}

} // namespace

HeterogeneousVolumeBounds HeterogeneousVolumeLocalBounds(const IntVec3& resolution,
                                                         bool pivotAtCentroid) noexcept {
    HeterogeneousVolumeBounds bounds;
    bounds.extent = Vec3d(static_cast<double>(resolution.x), static_cast<double>(resolution.y),
                          static_cast<double>(resolution.z)) *
                    0.5;
    bounds.origin = pivotAtCentroid ? Vec3d(0.0, 0.0, 0.0) : bounds.extent;
    return bounds;
}

HeterogeneousVolumeBounds HeterogeneousVolumeWorldBounds(const HeterogeneousVolumeBounds& local,
                                                         const Mat4d& instanceToLocal,
                                                         const Mat4d& localToWorld) noexcept {
    // A × B는 A를 먼저 적용한다(Matrix4 규약 — UE FrameTransform × LocalToWorld).
    const Mat4d instanceToWorld = instanceToLocal * localToWorld;
    Vec3d minimum(NumericLimits<double>::Max(), NumericLimits<double>::Max(),
                  NumericLimits<double>::Max());
    Vec3d maximum = -minimum;
    for (uint32 corner = 0; corner < 8; ++corner) {
        const Vec3d sign((corner & 1u) != 0 ? 1.0 : -1.0, (corner & 2u) != 0 ? 1.0 : -1.0,
                         (corner & 4u) != 0 ? 1.0 : -1.0);
        const Vec3d point = instanceToWorld.TransformPoint(local.origin + local.extent * sign);
        minimum = Vec3d(math::Min(minimum.x, point.x), math::Min(minimum.y, point.y),
                        math::Min(minimum.z, point.z));
        maximum = Vec3d(math::Max(maximum.x, point.x), math::Max(maximum.y, point.y),
                        math::Max(maximum.z, point.z));
    }

    HeterogeneousVolumeBounds world;
    world.origin = (minimum + maximum) * 0.5;
    world.extent = (maximum - minimum) * 0.5;
    // UE TransformBy: 열 길이 최대 × local 구 반경, 비균일 scale이면 box 반 크기 길이로 자른다.
    double column = 0.0;
    for (uint32 axis = 0; axis < 3; ++axis) {
        const double length = instanceToWorld.m[axis] * instanceToWorld.m[axis] +
                              instanceToWorld.m[4 + axis] * instanceToWorld.m[4 + axis] +
                              instanceToWorld.m[8 + axis] * instanceToWorld.m[8 + axis];
        column = math::Max(column, length);
    }

    world.sphereRadius =
        math::Min(PlatformMath::Sqrt(column) * local.extent.Length(), world.extent.Length());
    return world;
}

float HeterogeneousVolumeMinimumVoxelSize(const Vec3d& worldExtent,
                                          const IntVec3& resolution) noexcept {
    const double x = 2.0 * worldExtent.x / static_cast<double>(math::Max(resolution.x, 1));
    const double y = 2.0 * worldExtent.y / static_cast<double>(math::Max(resolution.y, 1));
    const double z = 2.0 * worldExtent.z / static_cast<double>(math::Max(resolution.z, 1));
    const double smallest = math::Min(x, math::Min(y, z));
    return static_cast<float>(
        math::Max(smallest, static_cast<double>(HeterogeneousVolumeMinVoxelSize)));
}

float HeterogeneousVolumeStepSize(const Vec3& localDirection, float stepSize, float stepFactor,
                                  const Vec3& localExtent, const IntVec3& resolution) noexcept {
    float size = stepSize;
    if (size <= 0.0f) {
        // UE는 반 크기 ÷ 해상도를 voxel로 쓴다(반 voxel — RayMarchingTypes.ush:151).
        float smallest = NumericLimits<float>::Max();
        for (int axis = 0; axis < 3; ++axis) {
            const float direction = math::Abs(Component(localDirection, axis));
            if (direction > 0.0f) {
                const float voxel = Component(localExtent, axis) /
                                    static_cast<float>(ResolutionComponent(resolution, axis));
                smallest = math::Min(smallest, voxel / direction);
            }
        }

        size = smallest * stepFactor;
    }

    return math::Max(size, HeterogeneousVolumeMinStepSize);
}

HeterogeneousVolumeSteps HeterogeneousVolumeStepCount(float localTMin, float localTMax,
                                                      float stepSize, const Vec3& localExtent,
                                                      int32 maxStepCount) noexcept {
    HeterogeneousVolumeSteps steps;
    const float diagonal = (localExtent * 2.0f).Length();
    const int32 maximum = math::Max(maxStepCount, 1);
    // UE는 대각선 ÷ step을 uint로 내려 max(·, 1)과 비교한다(:177).
    const float ratio = diagonal / stepSize;
    const uint32 diagonalSteps = ratio >= 1.0f ? static_cast<uint32>(ratio) : 1u;
    steps.stepSize = diagonalSteps > static_cast<uint32>(maximum)
                         ? diagonal / static_cast<float>(maximum)
                         : stepSize;
    const float span = math::Abs(localTMax - localTMin);
    const int32 count = PlatformMath::CeilToInt32(span / steps.stepSize);
    steps.count = static_cast<uint32>(math::Max(count, 1));
    return steps;
}

HeterogeneousVolumeHit IntersectHeterogeneousVolumeBox(const Vec3& origin, const Vec3& direction,
                                                       const Vec3& boundsOrigin,
                                                       const Vec3& boundsExtent) noexcept {
    HeterogeneousVolumeHit hit;
    float tEnter = -NumericLimits<float>::Max();
    float tExit = NumericLimits<float>::Max();
    for (int axis = 0; axis < 3; ++axis) {
        const float o = Component(origin, axis);
        const float d = Component(direction, axis);
        const float low = Component(boundsOrigin, axis) - Component(boundsExtent, axis);
        const float high = Component(boundsOrigin, axis) + Component(boundsExtent, axis);
        if (d == 0.0f) {
            if (o < low || o > high) {
                return hit;
            }

            continue;
        }

        const float t0 = (low - o) / d;
        const float t1 = (high - o) / d;
        tEnter = math::Max(tEnter, math::Min(t0, t1));
        tExit = math::Min(tExit, math::Max(t0, t1));
    }

    if (tExit < math::Max(tEnter, 0.0f)) {
        return hit;
    }

    hit.hit = true;
    hit.tMin = math::Max(tEnter, 0.0f);
    hit.tMax = tExit;
    return hit;
}

HeterogeneousVolumeReferenceResult EvaluateHeterogeneousVolumeBox(
    const Vec3& origin, const Vec3& direction, const Vec3& boundsOrigin, const Vec3& boundsExtent,
    const HeterogeneousVolumeReferenceMedium& medium, const HeterogeneousVolumeSteps& steps,
    float jitter, const HeterogeneousVolumeReferenceShadow& shadow) noexcept {
    return EvaluateHeterogeneousVolumeBox(origin, direction, boundsOrigin, boundsExtent, medium,
                                          steps, jitter, shadow,
                                          HeterogeneousVolumeReferenceCache{});
}

HeterogeneousVolumeReferenceResult EvaluateHeterogeneousVolumeBox(
    const Vec3& origin, const Vec3& direction, const Vec3& boundsOrigin, const Vec3& boundsExtent,
    const HeterogeneousVolumeReferenceMedium& sampled, const HeterogeneousVolumeSteps& steps,
    float jitter, const HeterogeneousVolumeReferenceShadow& shadow,
    const HeterogeneousVolumeReferenceCache& cache) noexcept {
    const HeterogeneousVolumeReferenceMedium medium = HeterogeneousVolumeClampSample(sampled);
    HeterogeneousVolumeReferenceResult result;
    const HeterogeneousVolumeHit hit =
        IntersectHeterogeneousVolumeBox(origin, direction, boundsOrigin, boundsExtent);
    if (!hit.hit) {
        return result;
    }

    const bool lit = medium.lightLuminance.x > 0.0f || medium.lightLuminance.y > 0.0f ||
                     medium.lightLuminance.z > 0.0f;
    const Vec3 scattering = medium.albedo * medium.extinction;
    const bool albedo = medium.albedo.x > 0.0f || medium.albedo.y > 0.0f || medium.albedo.z > 0.0f;
    const Vec3 boxMin = boundsOrigin - boundsExtent;
    const float bias = ReferenceCacheBias(boundsExtent, cache);
    Vec3 transmittance(1.0f, 1.0f, 1.0f);
    Vec3 radiance(0.0f, 0.0f, 0.0f);
    float stepSize = steps.stepSize;
    const float jitterSize = steps.stepSize * jitter;
    uint32 step = 0;
    for (; step < steps.count; ++step) {
        const float t = hit.tMin + steps.stepSize * (jitter + static_cast<float>(step));
        // 마지막 step은 tMax까지로 줄인다(UE :421–426).
        if (step == steps.count - 1) {
            stepSize = hit.tMax - (t - jitterSize);
        }

        radiance += medium.emission * stepSize * transmittance;
        const bool extinct =
            medium.extinction.x > 0.0f || medium.extinction.y > 0.0f || medium.extinction.z > 0.0f;
        const Vec3 position = origin + direction * t;
        if (cache.mode == HeterogeneousVolumeLightingCache::Inscattering && extinct && albedo) {
            const Vec3 uvw = SaturateVec3((position - boxMin) / (boundsExtent * 2.0f));
            const Vec3 incoming = SampleHeterogeneousVolumeReferenceCache(
                uvw, boundsOrigin, boundsExtent, medium, shadow, cache);
            radiance += incoming * scattering * HeterogeneousVolumeIsotropicPhase * transmittance *
                        stepSize;
        } else if (cache.mode != HeterogeneousVolumeLightingCache::Inscattering && lit && extinct) {
            Vec3 incoming = medium.lightLuminance;
            if (medium.shadowTransmittance &&
                cache.mode == HeterogeneousVolumeLightingCache::Transmittance) {
                const Vec3 biased = position + medium.toLight * bias;
                const Vec3 uvw = SaturateVec3((biased - boxMin) / (boundsExtent * 2.0f));
                incoming = incoming * SampleHeterogeneousVolumeReferenceCache(
                                          uvw, boundsOrigin, boundsExtent, medium, shadow, cache);
            } else if (medium.shadowTransmittance) {
                incoming = incoming * HeterogeneousVolumeReferenceShadowTransmittance(
                                          position, medium.toLight, boundsOrigin, boundsExtent,
                                          medium.extinction, shadow);
            }

            radiance += incoming * scattering * HeterogeneousVolumeIsotropicPhase * transmittance *
                        stepSize;
        }

        // 간접광은 방향이 고르므로 위상 함수를 곱한 뒤의 값이다(47.5h절 HV4).
        radiance += medium.indirect * scattering * transmittance * stepSize;
        transmittance = transmittance * ExpNegative(medium.extinction * stepSize);
        if (BelowEpsilon(transmittance)) {
            transmittance = Vec3(0.0f, 0.0f, 0.0f);
            ++step;
            break;
        }
    }

    result.radiance = radiance;
    result.transmittance = transmittance;
    result.steps = step;
    return result;
}

HeterogeneousVolumeReferenceMedium
HeterogeneousVolumeClampSample(const HeterogeneousVolumeReferenceMedium& medium) noexcept {
    HeterogeneousVolumeReferenceMedium clamped = medium;
    clamped.extinction = ClampSampleValue(medium.extinction);
    clamped.emission = ClampSampleValue(medium.emission);
    clamped.albedo =
        Vec3(math::Clamp(medium.albedo.x, 0.0f, 1.0f), math::Clamp(medium.albedo.y, 0.0f, 1.0f),
             math::Clamp(medium.albedo.z, 0.0f, 1.0f));
    return clamped;
}

Vec3 HeterogeneousVolumeReferenceShadowTransmittance(
    const Vec3& position, const Vec3& toLight, const Vec3& boundsOrigin, const Vec3& boundsExtent,
    const Vec3& sampledExtinction, const HeterogeneousVolumeReferenceShadow& shadow) noexcept {
    const Vec3 extinction = ClampSampleValue(sampledExtinction);
    Vec3 transmittance(1.0f, 1.0f, 1.0f);
    const HeterogeneousVolumeHit hit =
        IntersectHeterogeneousVolumeBox(position, toLight, boundsOrigin, boundsExtent);
    const float tMax = math::Min(hit.tMax, shadow.distance);
    if (!hit.hit || !(tMax - hit.tMin > 0.0f)) {
        return transmittance;
    }

    const float stepSize = HeterogeneousVolumeStepSize(toLight, shadow.stepSize, shadow.stepFactor,
                                                       boundsExtent, shadow.resolution);
    const HeterogeneousVolumeSteps steps =
        HeterogeneousVolumeStepCount(hit.tMin, tMax, stepSize, boundsExtent, shadow.maxStepCount);
    // 상수 매질이라 표본 위치(t = tMin + step × (0.5 + i))와 무관하게 step마다 같은 값을 곱한다
    // (box 밖 표본도 머티리얼이 같은 소멸을 준다 — 셰이더와 같다).
    const Vec3 perStep = ExpNegative(extinction * steps.stepSize);
    for (uint32 step = 0; step < steps.count; ++step) {
        transmittance = transmittance * perStep;
        if (BelowEpsilon(transmittance)) {
            return Vec3(0.0f, 0.0f, 0.0f);
        }
    }

    return transmittance;
}

float HeterogeneousVolumeReferenceAmbientOcclusion(
    const Vec3& position, const Vec3& boundsOrigin, const Vec3& boundsExtent,
    const Vec3& extinction, const HeterogeneousVolumeReferenceShadow& shadow,
    const HeterogeneousVolumeAmbientOcclusionRays& rays) noexcept {
    HeterogeneousVolumeReferenceShadow march = shadow;
    march.distance = rays.distance;
    march.maxStepCount = rays.maxStepCount;
    float sum = 0.0f;
    for (int32 y = 0; y < rays.count.y; ++y) {
        for (int32 x = 0; x < rays.count.x; ++x) {
            const float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(rays.count.x);
            const float v = (static_cast<float>(y) + 0.5f) / static_cast<float>(rays.count.y);
            const Vec3 through = HeterogeneousVolumeReferenceShadowTransmittance(
                position, EqualAreaDirection(u, v), boundsOrigin, boundsExtent, extinction, march);
            sum += through.x * 0.2126f + through.y * 0.7152f + through.z * 0.0722f;
        }
    }

    return sum / static_cast<float>(rays.count.x * rays.count.y);
}

Vec3 HeterogeneousVolumeReferenceCacheVoxel(
    const IntVec3& voxel, const Vec3& boundsOrigin, const Vec3& boundsExtent,
    const HeterogeneousVolumeReferenceMedium& sampled,
    const HeterogeneousVolumeReferenceShadow& shadow,
    const HeterogeneousVolumeReferenceCache& cache) noexcept {
    const HeterogeneousVolumeReferenceMedium medium = HeterogeneousVolumeClampSample(sampled);
    const bool transmittanceCache = cache.mode == HeterogeneousVolumeLightingCache::Transmittance;
    if (BelowEpsilon(medium.extinction)) {
        return transmittanceCache ? Vec3(1.0f, 1.0f, 1.0f) : Vec3(0.0f, 0.0f, 0.0f);
    }

    const IntVec3 size(math::Max(cache.resolution.x, 1), math::Max(cache.resolution.y, 1),
                       math::Max(cache.resolution.z, 1));
    const Vec3 index(static_cast<float>(math::Clamp(voxel.x, 0, size.x - 1)),
                     static_cast<float>(math::Clamp(voxel.y, 0, size.y - 1)),
                     static_cast<float>(math::Clamp(voxel.z, 0, size.z - 1)));
    const Vec3 uvw =
        (index + Vec3(0.5f, 0.5f, 0.5f)) /
        Vec3(static_cast<float>(size.x), static_cast<float>(size.y), static_cast<float>(size.z));
    const Vec3 center = uvw * boundsExtent * 2.0f + (boundsOrigin - boundsExtent);
    if (transmittanceCache) {
        HeterogeneousVolumeReferenceShadow far = shadow;
        far.distance = cache.transmittanceDistance;
        return HeterogeneousVolumeReferenceShadowTransmittance(
            center, medium.toLight, boundsOrigin, boundsExtent, medium.extinction, far);
    }

    Vec3 incoming = medium.lightLuminance;
    if (medium.shadowTransmittance) {
        const Vec3 biased = center + medium.toLight * ReferenceCacheBias(boundsExtent, cache);
        incoming = incoming * HeterogeneousVolumeReferenceShadowTransmittance(
                                  biased, medium.toLight, boundsOrigin, boundsExtent,
                                  medium.extinction, shadow);
    }

    return incoming;
}

Vec3 SampleHeterogeneousVolumeReferenceCache(
    const Vec3& uvw, const Vec3& boundsOrigin, const Vec3& boundsExtent,
    const HeterogeneousVolumeReferenceMedium& medium,
    const HeterogeneousVolumeReferenceShadow& shadow,
    const HeterogeneousVolumeReferenceCache& cache) noexcept {
    const IntVec3 size(math::Max(cache.resolution.x, 1), math::Max(cache.resolution.y, 1),
                       math::Max(cache.resolution.z, 1));
    const Vec3 position = uvw * Vec3(static_cast<float>(size.x), static_cast<float>(size.y),
                                     static_cast<float>(size.z)) -
                          Vec3(0.5f, 0.5f, 0.5f);
    const IntVec3 base(PlatformMath::FloorToInt32(position.x),
                       PlatformMath::FloorToInt32(position.y),
                       PlatformMath::FloorToInt32(position.z));
    const Vec3 fraction = position - Vec3(static_cast<float>(base.x), static_cast<float>(base.y),
                                          static_cast<float>(base.z));
    const auto voxel = [&](int32 dx, int32 dy, int32 dz) noexcept {
        const IntVec3 at(base.x + dx, base.y + dy, base.z + dz);
        return HeterogeneousVolumeReferenceCacheVoxel(at, boundsOrigin, boundsExtent, medium,
                                                      shadow, cache);
    };
    const auto mix = [](const Vec3& a, const Vec3& b, float t) noexcept { return a + (b - a) * t; };
    const Vec3 front = mix(mix(voxel(0, 0, 0), voxel(1, 0, 0), fraction.x),
                           mix(voxel(0, 1, 0), voxel(1, 1, 0), fraction.x), fraction.y);
    const Vec3 back = mix(mix(voxel(0, 0, 1), voxel(1, 0, 1), fraction.x),
                          mix(voxel(0, 1, 1), voxel(1, 1, 1), fraction.x), fraction.y);
    return mix(front, back, fraction.z);
}

bool HeterogeneousVolumesWanted(const HeterogeneousVolumeSettings& settings, const RenderView& view,
                                bool reflectionCapture) noexcept {
    return settings.enabled && view.heterogeneousVolumes && !view.pathTraced &&
           view.renderPath == RenderPath::Deferred && !reflectionCapture;
}

bool HeterogeneousVolumeLightAffectsBounds(const RenderLightDesc& light,
                                           const HeterogeneousVolumeBounds& worldBounds) noexcept {
    if (light.kind == RenderLightKind::Directional) {
        return true;
    }

    const double sphereRadius = worldBounds.extent.Length();
    const Vec3d fromLight = worldBounds.origin - light.position;
    const double reach = light.attenuationRadius + sphereRadius;
    if (fromLight.LengthSquared() > reach * reach) {
        return false;
    }

    if (light.kind != RenderLightKind::Spot) {
        return true;
    }

    // 원뿔 축은 비추는 방향(desc.direction의 반대 — UE GetDirection)이다. 꼭짓점을 구 반경 ÷
    // sin(바깥 각)만큼 뒤로 민 원뿔이 구 중심을 품는지 보고, 꼭짓점 뒤 영역이면 구가 꼭짓점을
    // 품는지 본다(UE SpotLightSceneProxy.cpp:57–78).
    const Vec3d axis = -light.direction;
    const double cosOuter = math::Clamp(static_cast<double>(light.cosOuterCone), -1.0, 1.0);
    const double sinOuter = math::Sqrt(math::Max(0.0, 1.0 - cosOuter * cosOuter));
    if (!(sinOuter > 0.0)) {
        return false;
    }

    const Vec3d apex = light.position - axis * (sphereRadius / sinOuter);
    Vec3d d = worldBounds.origin - apex;
    double dsqr = d.LengthSquared();
    double e = Dot(axis, d);
    if (!(e > 0.0 && e * e >= dsqr * cosOuter * cosOuter)) {
        return false;
    }

    d = worldBounds.origin - light.position;
    dsqr = d.LengthSquared();
    e = -Dot(axis, d);
    if (e > 0.0 && e * e >= dsqr * sinOuter * sinOuter) {
        return dsqr <= sphereRadius * sphereRadius;
    }

    return true;
}

HeterogeneousVolumeLightingCache
HeterogeneousVolumeLightingCacheMode(const HeterogeneousVolumeSettings& settings) noexcept {
    if (settings.scalability != HeterogeneousVolumeScalabilityCinematic) {
        return HeterogeneousVolumeLightingCache::Inscattering;
    }

    return static_cast<HeterogeneousVolumeLightingCache>(
        math::Clamp(settings.lightingCacheMode, 0, 2));
}

HeterogeneousVolumeIndirectLighting
HeterogeneousVolumeIndirectLightingMode(const HeterogeneousVolumeSettings& settings) noexcept {
    if (!(settings.indirectLighting > 0.0f) ||
        settings.scalability < HeterogeneousVolumeScalabilityEpic) {
        return HeterogeneousVolumeIndirectLighting::Off;
    }

    if (settings.scalability != HeterogeneousVolumeScalabilityCinematic) {
        return HeterogeneousVolumeIndirectLighting::LightingCache;
    }

    return static_cast<HeterogeneousVolumeIndirectLighting>(
        math::Clamp(settings.indirectLightingMode, 0, 2));
}

HeterogeneousVolumeFogInscattering
HeterogeneousVolumeFogInscatteringMode(const HeterogeneousVolumeSettings& settings) noexcept {
    if (settings.scalability != HeterogeneousVolumeScalabilityCinematic) {
        return HeterogeneousVolumeFogInscattering::LinearApproximation;
    }

    return static_cast<HeterogeneousVolumeFogInscattering>(
        math::Clamp(settings.fogInscatteringMode, 0, 2));
}

int32 HeterogeneousVolumeDownsampleFactor(const HeterogeneousVolumeSettings& settings) noexcept {
    // UE는 clamp한 float를 int32로 돌려준다(0 쪽으로 자름). NaN도 1이다.
    const float value = settings.downsampleFactor;
    if (!(value >= 1.0f)) {
        return 1;
    }

    return static_cast<int32>(math::Min(value, 8.0f));
}

IntVec2 HeterogeneousVolumeDownsampledSize(const IntVec2& size, int32 factor) noexcept {
    const int32 divisor = math::Max(factor, 1);
    return IntVec2((size.x + divisor - 1) / divisor, (size.y + divisor - 1) / divisor);
}

int32 HeterogeneousVolumeUpsampleMode(const HeterogeneousVolumeSettings& settings) noexcept {
    return math::Clamp(settings.upsampleMode, 0, 2);
}

int32 HeterogeneousVolumeFilterMode(const HeterogeneousVolumeSettings& settings) noexcept {
    return math::Clamp(settings.filterMode, 0, 3);
}

int32 HeterogeneousVolumeFilterWidth(const HeterogeneousVolumeSettings& settings) noexcept {
    return math::Clamp(settings.filterWidth, 0, 11);
}

HeterogeneousVolumeUpsamplePlan HeterogeneousVolumeUpsampleSteps(int32 downsampleFactor,
                                                                 int32 upsampleMode) noexcept {
    HeterogeneousVolumeUpsamplePlan plan;
    int32 factor = math::Max(downsampleFactor, 1);
    if (upsampleMode != 0) {
        while (factor > 1 && plan.stepCount < HeterogeneousVolumeMaxUpsampleSteps) {
            const int32 step = factor % 3 == 0 ? 3 : 2;
            if (factor % step != 0) {
                break;
            }

            plan.steps[plan.stepCount++] = step;
            factor /= step;
        }
    }

    plan.residualFactor = factor;
    return plan;
}

bool HeterogeneousVolumeWritesVelocity(const HeterogeneousVolumeSettings& settings) noexcept {
    return settings.velocity && settings.scalability == HeterogeneousVolumeScalabilityCinematic;
}

bool HeterogeneousVolumeOfflineRender(const HeterogeneousVolumeSettings& settings,
                                      const RenderView& view) noexcept {
    return settings.scalability == HeterogeneousVolumeScalabilityCinematic && view.offlineRender;
}

bool HeterogeneousVolumeIsHoldout(const RenderHeterogeneousVolumeDesc& volume,
                                  bool propagateAlpha) noexcept {
    return propagateAlpha && volume.holdout;
}

HeterogeneousVolumeLod HeterogeneousVolumeContinuousLod(
    const HeterogeneousVolumeSettings& settings, const RenderView& view,
    const RenderHeterogeneousVolumeDesc& volume, const HeterogeneousVolumeBounds& worldBounds,
    int32 downsampleFactor) noexcept {
    HeterogeneousVolumeLod result;
    if (!settings.continuousLod) {
        return result;
    }

    const int32 minimumResolution =
        math::Max(math::Min(volume.voxelResolution.x,
                            math::Min(volume.voxelResolution.y, volume.voxelResolution.z)),
                  1);
    const float maxLod = static_cast<float>(
        PlatformMath::Floor(PlatformMath::Log2(static_cast<double>(minimumResolution))));
    result.lod = maxLod;
    const Box<double> box(worldBounds.origin - worldBounds.extent - view.cameraLocation,
                          worldBounds.origin + worldBounds.extent - view.cameraLocation);
    const Containment containment = ClassifyContainment(view.frustum, box);
    if (containment == Containment::Inside || containment == Containment::Intersecting) {
        // near 평면에서 픽셀 하나의 폭(UE TanHalfFOV ÷ HalfViewWidth — 가로 FOV)이다.
        const double halfViewWidth = static_cast<double>(view.renderSize.x) * 0.5 /
                                     static_cast<double>(math::Max(downsampleFactor, 1));
        const double pixelWidth = view.tanHalfFov[0] / halfViewWidth;
        const double centerDistance = (worldBounds.origin - view.cameraLocation).Length();
        const double distance =
            math::Max(centerDistance - worldBounds.sphereRadius, view.nearPlane);
        const double projectedPixelWidth = distance * pixelWidth;
        const double maxExtent =
            math::Max(worldBounds.extent.x, math::Max(worldBounds.extent.y, worldBounds.extent.z));
        const double coverage = 2.0 * maxExtent / projectedPixelWidth;
        const float viewLod = math::Max(static_cast<float>(PlatformMath::Log2(
                                            static_cast<double>(minimumResolution) / coverage)),
                                        0.0f);
        result.lod = math::Min(viewLod, maxLod);
    }

    const float totalBias = volume.mipBias + settings.continuousLodBias;
    result.bias = math::Min(totalBias, maxLod - result.lod);
    return result;
}

float HeterogeneousVolumeLodFactor(float lod, float bias) noexcept {
    return PlatformMath::Pow(2.0f, lod + bias);
}

namespace {

// 해상도 ÷ 계수(0.125 이상)를 축마다 0 쪽으로 자르고(UE FIntVector(FVector ÷ 계수)) 조명 캐시의
// 상한에서 자른다.
IntVec3 DividedResolution(const IntVec3& resolution, float factor) noexcept {
    const double divisor =
        static_cast<double>(math::Max(factor, HeterogeneousVolumeLightingCacheMinDownsample));
    const auto axis = [divisor](int32 size, int32 maximum) noexcept {
        return math::Clamp(static_cast<int32>(static_cast<double>(size) / divisor), 1, maximum);
    };
    return IntVec3(axis(resolution.x, HeterogeneousVolumeLightingCacheMaxXY),
                   axis(resolution.y, HeterogeneousVolumeLightingCacheMaxXY),
                   axis(resolution.z, HeterogeneousVolumeLightingCacheMaxZ));
}

} // namespace

IntVec3
HeterogeneousVolumeLightingCacheResolution(const RenderHeterogeneousVolumeDesc& volume,
                                           const HeterogeneousVolumeSettings& settings) noexcept {
    return HeterogeneousVolumeLightingCacheResolution(volume, settings, 0.0f);
}

IntVec3 HeterogeneousVolumeLightingCacheResolution(const RenderHeterogeneousVolumeDesc& volume,
                                                   const HeterogeneousVolumeSettings& settings,
                                                   float lod) noexcept {
    const float factor =
        settings.lightingCacheDownsampleFactor > 0.0f
            ? settings.lightingCacheDownsampleFactor
            : volume.lightingDownsampleFactor * HeterogeneousVolumeLodFactor(lod, 0.0f);
    return DividedResolution(HeterogeneousVolumeResolution(volume, settings), factor);
}

IntVec3 HeterogeneousVolumeAmbientOcclusionResolution(const RenderHeterogeneousVolumeDesc& volume,
                                                      const HeterogeneousVolumeSettings& settings,
                                                      float lod) noexcept {
    const float factor = math::Clamp(settings.ambientOcclusionDownsampleFactor,
                                     HeterogeneousVolumeLightingCacheMinDownsample, 32.0f);
    return DividedResolution(HeterogeneousVolumeResolution(volume, settings),
                             factor * HeterogeneousVolumeLodFactor(lod, 0.0f));
}

HeterogeneousVolumeAmbientOcclusionRays
HeterogeneousVolumeAmbientOcclusionRaysOf(const HeterogeneousVolumeSettings& settings) noexcept {
    HeterogeneousVolumeAmbientOcclusionRays rays;
    rays.count = IntVec2(math::Clamp(settings.ambientOcclusionRayCountX, 1, 8),
                         math::Clamp(settings.ambientOcclusionRayCountY, 1, 8));
    rays.distance = math::Clamp(settings.ambientOcclusionMaxTraceDistance, 0.0f,
                                math::Max(settings.maxShadowTraceDistance, 0.0f));
    rays.maxStepCount =
        math::Clamp(settings.ambientOcclusionMaxStepCount, 1, math::Max(settings.maxStepCount, 1));
    return rays;
}

IntVec3 HeterogeneousVolumeResolution(const RenderHeterogeneousVolumeDesc& volume,
                                      const HeterogeneousVolumeSettings& settings) noexcept {
    const auto axis = [](int32 resolution, int32 forced) noexcept {
        return math::Clamp(forced > 0 ? forced : resolution, 1, 1024);
    };
    const IntVec3& forced = settings.volumeResolutionOverride;
    return IntVec3(axis(volume.voxelResolution.x, forced.x),
                   axis(volume.voxelResolution.y, forced.y),
                   axis(volume.voxelResolution.z, forced.z));
}

IntVec3 HeterogeneousVolumePreshadingResolution(const RenderHeterogeneousVolumeDesc& volume,
                                                const HeterogeneousVolumeSettings& settings,
                                                const HeterogeneousVolumeLod& lod) noexcept {
    if (settings.preshadingClod == 2) {
        return HeterogeneousVolumeLightingCacheResolution(volume, settings, lod.lod);
    }

    const IntVec3 resolution = HeterogeneousVolumeResolution(volume, settings);
    if (settings.preshadingClod != 1) {
        return resolution;
    }

    // UE FIntVector / float는 float를 int32로 잘라 정수 나눗셈한다.
    const int32 divisor =
        math::Max(static_cast<int32>(HeterogeneousVolumeLodFactor(lod.lod, lod.bias)), 1);
    return IntVec3(math::Clamp(resolution.x / divisor, 1, 1024),
                   math::Clamp(resolution.y / divisor, 1, 1024),
                   math::Clamp(resolution.z / divisor, 1, 1024));
}

graphics::PixelFormat
HeterogeneousVolumePreshadingFormat(const HeterogeneousVolumeSettings& settings) noexcept {
    switch (settings.preshadingPixelFormat) {
    case 0:
        return graphics::PixelFormat::R16Float;
    case 3:
        return graphics::PixelFormat::RGBA16Float;
    default:
        return graphics::PixelFormat::RG11B10Ufloat;
    }
}

HeterogeneousVolumeLightSphere
HeterogeneousVolumeLightBoundingSphere(const RenderLightDesc& light) noexcept {
    HeterogeneousVolumeLightSphere sphere;
    sphere.center = light.position;
    if (light.kind == RenderLightKind::Directional) {
        return sphere;
    }

    sphere.radius = light.attenuationRadius;
    if (light.kind != RenderLightKind::Spot) {
        return sphere;
    }

    // UE ComputeBoundingSphereForCone(Sphere.h:394–407 — 축은 비추는 방향 = desc.direction의
    // 반대)이다.
    constexpr double CosQuarterPi = 0.70710678118;
    const Vec3d axis = -light.direction;
    const double cosOuter = math::Clamp(static_cast<double>(light.cosOuterCone), -1.0, 1.0);
    const double sinOuter = math::Sqrt(math::Max(0.0, 1.0 - cosOuter * cosOuter));
    if (cosOuter < CosQuarterPi) {
        sphere.center = light.position + axis * (light.attenuationRadius * cosOuter);
        sphere.radius = light.attenuationRadius * sinOuter;
    } else {
        sphere.radius = light.attenuationRadius / (2.0 * cosOuter);
        sphere.center = light.position + axis * sphere.radius;
    }

    return sphere;
}

HeterogeneousVolumeVoxelRange
HeterogeneousVolumeLightingCacheVoxelRange(const RenderLightDesc& light,
                                           const RenderHeterogeneousVolumeDesc& volume,
                                           const IntVec3& resolution, bool boundsCulling) noexcept {
    HeterogeneousVolumeVoxelRange range;
    const IntVec3 last(math::Max(resolution.x, 1) - 1, math::Max(resolution.y, 1) - 1,
                       math::Max(resolution.z, 1) - 1);
    range.max = last;
    if (!boundsCulling || light.kind == RenderLightKind::Directional) {
        return range;
    }

    auto worldToInstance = (volume.instanceToLocal * volume.localToWorld).TryInverse();
    if (!worldToInstance) {
        return range;
    }

    const Mat4d& inverse = worldToInstance.Value();
    const HeterogeneousVolumeLightSphere sphere = HeterogeneousVolumeLightBoundingSphere(light);
    const Vec3d center = inverse.TransformPoint(sphere.center);
    // UE GetScaleVector: 행 i의 xyz 길이다(행 벡터 규약 — 행 i가 축 i의 상).
    const auto rowLength = [&inverse](int32 row) noexcept {
        const double* m = inverse.m;
        return math::Sqrt(m[row * 4] * m[row * 4] + m[row * 4 + 1] * m[row * 4 + 1] +
                          m[row * 4 + 2] * m[row * 4 + 2]);
    };
    const Vec3d extent = Vec3d(rowLength(0), rowLength(1), rowLength(2)) * sphere.radius;
    const Vec3d boundsOrigin(volume.localBoundsOrigin.x, volume.localBoundsOrigin.y,
                             volume.localBoundsOrigin.z);
    const Vec3d boundsExtent(volume.localBoundsExtent.x, volume.localBoundsExtent.y,
                             volume.localBoundsExtent.z);
    const Vec3d cacheMin = boundsOrigin - boundsExtent;
    const Vec3d cacheSize = boundsExtent * 2.0;
    const Vec3d uvMin = (center - extent - cacheMin) / cacheSize;
    const Vec3d uvMax = (center + extent - cacheMin) / cacheSize;
    // 범위를 double에서 먼저 잘라 int 변환이 넘치지 않게 한다.
    const auto lower = [](double uv, int32 size, int32 top) noexcept {
        const double v = PlatformMath::Floor(uv * static_cast<double>(size));
        return static_cast<int32>(math::Clamp(v, 0.0, static_cast<double>(top)));
    };
    const auto upper = [](double uv, int32 size, int32 top) noexcept {
        const double v = PlatformMath::Ceil(uv * static_cast<double>(size));
        return static_cast<int32>(math::Clamp(v, 0.0, static_cast<double>(top)));
    };
    range.min = IntVec3(lower(uvMin.x, last.x + 1, last.x), lower(uvMin.y, last.y + 1, last.y),
                        lower(uvMin.z, last.z + 1, last.z));
    range.max = IntVec3(upper(uvMax.x, last.x + 1, last.x), upper(uvMax.y, last.y + 1, last.y),
                        upper(uvMax.z, last.z + 1, last.z));
    return range;
}

bool HeterogeneousVolumeLightingCacheDispatches(
    const HeterogeneousVolumeVoxelRange& range) noexcept {
    return range.max.x - range.min.x > 0 && range.max.y - range.min.y > 0 &&
           range.max.z - range.min.z > 0;
}

float HeterogeneousVolumeShadowBias(const RenderHeterogeneousVolumeDesc& volume,
                                    const IntVec3& cacheResolution) noexcept {
    if (cacheResolution.x <= 0 || cacheResolution.y <= 0 || cacheResolution.z <= 0) {
        return 0.0f;
    }

    const Vec3d voxel(2.0 * volume.localBoundsExtent.x / cacheResolution.x,
                      2.0 * volume.localBoundsExtent.y / cacheResolution.y,
                      2.0 * volume.localBoundsExtent.z / cacheResolution.z);
    const Vec3d world = (volume.instanceToLocal * volume.localToWorld).TransformVector(voxel);
    return static_cast<float>(world.Length()) * volume.shadowBiasFactor;
}

Result<void> GatherHeterogeneousVolumeLights(const RenderLightTable& table,
                                             const ViewLights& lights, uint32 localCount,
                                             const HeterogeneousVolumeSettings& settings,
                                             const RenderHeterogeneousVolumeDesc& volume,
                                             const HeterogeneousVolumeBounds& worldBounds,
                                             Array<uint32>& out) noexcept {
    const uint32 directionalCount = static_cast<uint32>(lights.directional.Size());
    for (uint32 index = 0; index < directionalCount; ++index) {
        if (auto added = AddLightIfAffects(table, lights.directional[index], index, settings,
                                           volume, worldBounds, out);
            !added) {
            return added;
        }
    }

    const uint32 kept = math::Min(localCount, static_cast<uint32>(lights.local.Size()));
    for (uint32 index = 0; index < kept; ++index) {
        if (auto added = AddLightIfAffects(table, lights.local[index], directionalCount + index,
                                           settings, volume, worldBounds, out);
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> GatherHeterogeneousVolumes(const RenderHeterogeneousVolumeTable& table,
                                        Array<HeterogeneousVolumeViewItem>& out) noexcept {
    out.Clear();
    for (uint32 row = 0; row < table.RowCount(); ++row) {
        if (!table.IsRowAlive(row)) {
            continue;
        }

        const RenderHeterogeneousVolumeDesc& desc = table.Desc(row);
        if (!desc.visible || desc.material.IsNull()) {
            continue;
        }

        const HeterogeneousVolumeBounds local{
            Vec3d(desc.localBoundsOrigin.x, desc.localBoundsOrigin.y, desc.localBoundsOrigin.z),
            Vec3d(desc.localBoundsExtent.x, desc.localBoundsExtent.y, desc.localBoundsExtent.z)};
        HeterogeneousVolumeViewItem item;
        item.row = row;
        item.material = desc.material;
        item.desc = desc;
        item.worldBounds =
            HeterogeneousVolumeWorldBounds(local, desc.instanceToLocal, desc.localToWorld);
        if (auto added = out.TryPushBack(item); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> BuildHeterogeneousVolumeView(const RenderHeterogeneousVolumeTable& table,
                                          const RenderLightTable& lightTable,
                                          const ViewLights& lights, uint32 localCount,
                                          const HeterogeneousVolumeSettings& settings,
                                          const RenderView& view, bool wanted,
                                          HeterogeneousVolumeView& out) noexcept {
    out.volumes.Clear();
    out.lightIndices.Clear();
    out.lightRanges.Clear();
    out.lightVolumetricShadows.Clear();
    if (!wanted) {
        return Result<void>::Success();
    }

    if (auto gathered = GatherHeterogeneousVolumes(table, out.volumes); !gathered) {
        return gathered;
    }

    usize kept = 0;
    for (usize index = 0; index < out.volumes.Size(); ++index) {
        const HeterogeneousVolumeBounds world = out.volumes[index].worldBounds;
        const Box<double> box(world.origin - world.extent - view.cameraLocation,
                              world.origin + world.extent - view.cameraLocation);
        const Containment containment = ClassifyContainment(view.frustum, box);
        if (containment == Containment::Inside || containment == Containment::Intersecting) {
            out.volumes[kept++] = out.volumes[index];
        }
    }

    if (auto trimmed = out.volumes.TryRemoveAt(kept, out.volumes.Size() - kept); !trimmed) {
        return trimmed;
    }

    // 거리 제곱 오름차순, 같으면 행 순서다(삽입 정렬 — 볼륨 수는 작다). 깊이 정렬을 끄면 행
    // 순서다(47.5d절 HV5).
    for (usize index = 1; settings.depthSort && index < out.volumes.Size(); ++index) {
        const HeterogeneousVolumeViewItem item = out.volumes[index];
        const double distance = (item.worldBounds.origin - view.cameraLocation).LengthSquared();
        usize position = index;
        while (
            position > 0 &&
            (out.volumes[position - 1].worldBounds.origin - view.cameraLocation).LengthSquared() >
                distance) {
            out.volumes[position] = out.volumes[position - 1];
            --position;
        }

        out.volumes[position] = item;
    }

    for (HeterogeneousVolumeViewItem& item : out.volumes) {
        item.lightOffset = static_cast<uint32>(out.lightIndices.Size());
        if (auto gathered =
                GatherHeterogeneousVolumeLights(lightTable, lights, localCount, settings, item.desc,
                                                item.worldBounds, out.lightIndices);
            !gathered) {
            return gathered;
        }

        item.lightCount = static_cast<uint32>(out.lightIndices.Size()) - item.lightOffset;
        item.lod = HeterogeneousVolumeContinuousLod(settings, view, item.desc, item.worldBounds,
                                                    HeterogeneousVolumeDownsampleFactor(settings));
        item.cacheResolution =
            HeterogeneousVolumeLightingCacheResolution(item.desc, settings, item.lod.lod);
        // 광원 행과 캐시 voxel 범위(47.5c절 HV3)다. 번호는 directional 먼저, 그다음 local이다.
        const uint32 directionalCount = static_cast<uint32>(lights.directional.Size());
        for (uint32 slot = item.lightOffset; slot < out.lightIndices.Size(); ++slot) {
            const uint32 index = out.lightIndices[slot];
            const uint32 lightRow = index < directionalCount
                                        ? lights.directional[index]
                                        : lights.local[index - directionalCount];
            const HeterogeneousVolumeVoxelRange range = HeterogeneousVolumeLightingCacheVoxelRange(
                lightTable.Desc(lightRow), item.desc, item.cacheResolution,
                settings.lightingCacheBoundsCulling);
            if (auto added = out.lightRanges.TryPushBack(range); !added) {
                return added;
            }

            const uint8 shadow = lightTable.Desc(lightRow).castVolumetricShadow ? 1u : 0u;
            if (auto added = out.lightVolumetricShadows.TryPushBack(shadow); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::render
