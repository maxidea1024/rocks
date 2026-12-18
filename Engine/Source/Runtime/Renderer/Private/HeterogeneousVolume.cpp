#include <Renderer/HeterogeneousVolume.h>
#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>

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

Vec3 ExpNegative(const Vec3& opticalDepth) noexcept {
    return Vec3(PlatformMath::Exp(-opticalDepth.x), PlatformMath::Exp(-opticalDepth.y),
                PlatformMath::Exp(-opticalDepth.z));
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
    const uint32 diagonalSteps =
        ratio >= 1.0f ? static_cast<uint32>(ratio) : 1u;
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
    float jitter) noexcept {
    HeterogeneousVolumeReferenceResult result;
    const HeterogeneousVolumeHit hit =
        IntersectHeterogeneousVolumeBox(origin, direction, boundsOrigin, boundsExtent);
    if (!hit.hit) {
        return result;
    }

    const bool lit = medium.lightLuminance.x > 0.0f || medium.lightLuminance.y > 0.0f ||
                     medium.lightLuminance.z > 0.0f;
    const Vec3 scattering = medium.albedo * medium.extinction;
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
        if (lit && (medium.extinction.x > 0.0f || medium.extinction.y > 0.0f ||
                    medium.extinction.z > 0.0f)) {
            Vec3 incoming = medium.lightLuminance;
            if (medium.shadowTransmittance) {
                const Vec3 position = origin + direction * t;
                const HeterogeneousVolumeHit exit = IntersectHeterogeneousVolumeBox(
                    position, medium.toLight, boundsOrigin, boundsExtent);
                const float distance = exit.hit ? exit.tMax : 0.0f;
                incoming = incoming * ExpNegative(medium.extinction * distance);
            }

            radiance += incoming * scattering * HeterogeneousVolumeIsotropicPhase *
                        transmittance * stepSize;
        }

        transmittance = transmittance * ExpNegative(medium.extinction * stepSize);
        if (transmittance.x < HeterogeneousVolumeTransmittanceEpsilon &&
            transmittance.y < HeterogeneousVolumeTransmittanceEpsilon &&
            transmittance.z < HeterogeneousVolumeTransmittanceEpsilon) {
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

} // namespace rocks::render
