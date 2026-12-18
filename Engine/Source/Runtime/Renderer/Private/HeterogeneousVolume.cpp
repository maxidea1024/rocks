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

bool BelowEpsilon(const Vec3& transmittance) noexcept {
    return transmittance.x < HeterogeneousVolumeTransmittanceEpsilon &&
           transmittance.y < HeterogeneousVolumeTransmittanceEpsilon &&
           transmittance.z < HeterogeneousVolumeTransmittanceEpsilon;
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
        return {};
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
    float jitter, const HeterogeneousVolumeReferenceShadow& shadow) noexcept {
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
                incoming = incoming * HeterogeneousVolumeReferenceShadowTransmittance(
                                          origin + direction * t, medium.toLight, boundsOrigin,
                                          boundsExtent, medium.extinction, shadow);
            }

            radiance += incoming * scattering * HeterogeneousVolumeIsotropicPhase *
                        transmittance * stepSize;
        }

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

Vec3 HeterogeneousVolumeReferenceShadowTransmittance(
    const Vec3& position, const Vec3& toLight, const Vec3& boundsOrigin, const Vec3& boundsExtent,
    const Vec3& extinction, const HeterogeneousVolumeReferenceShadow& shadow) noexcept {
    Vec3 transmittance(1.0f, 1.0f, 1.0f);
    const HeterogeneousVolumeHit hit =
        IntersectHeterogeneousVolumeBox(position, toLight, boundsOrigin, boundsExtent);
    const float tMax = math::Min(hit.tMax, shadow.distance);
    if (!hit.hit || !(tMax - hit.tMin > 0.0f)) {
        return transmittance;
    }

    const float stepSize = HeterogeneousVolumeStepSize(
        toLight, shadow.stepSize, shadow.stepFactor, boundsExtent, shadow.resolution);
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

bool HeterogeneousVolumesWanted(const HeterogeneousVolumeSettings& settings,
                                const RenderView& view, bool reflectionCapture) noexcept {
    return settings.enabled && view.heterogeneousVolumes &&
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

    return {};
}

Result<void> BuildHeterogeneousVolumeView(const RenderHeterogeneousVolumeTable& table,
                                          const RenderLightTable& lightTable,
                                          const ViewLights& lights, uint32 localCount,
                                          const HeterogeneousVolumeSettings& settings,
                                          const RenderView& view, bool wanted,
                                          HeterogeneousVolumeView& out) noexcept {
    out.volumes.Clear();
    out.lightIndices.Clear();
    if (!wanted) {
        return {};
    }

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
        const HeterogeneousVolumeBounds world =
            HeterogeneousVolumeWorldBounds(local, desc.instanceToLocal, desc.localToWorld);
        const Box<double> box(world.origin - world.extent - view.cameraLocation,
                              world.origin + world.extent - view.cameraLocation);
        const Containment containment = ClassifyContainment(view.frustum, box);
        if (containment != Containment::Inside && containment != Containment::Intersecting) {
            continue;
        }

        HeterogeneousVolumeViewItem item;
        item.row = row;
        item.material = desc.material;
        item.desc = desc;
        item.worldBounds = world;
        if (auto added = out.volumes.TryPushBack(item); !added) {
            return added;
        }
    }

    // 거리 제곱 오름차순, 같으면 행 순서다(삽입 정렬 — 볼륨 수는 작다).
    for (usize index = 1; index < out.volumes.Size(); ++index) {
        const HeterogeneousVolumeViewItem item = out.volumes[index];
        const double distance = (item.worldBounds.origin - view.cameraLocation).LengthSquared();
        usize position = index;
        while (position > 0 &&
               (out.volumes[position - 1].worldBounds.origin - view.cameraLocation)
                       .LengthSquared() > distance) {
            out.volumes[position] = out.volumes[position - 1];
            --position;
        }

        out.volumes[position] = item;
    }

    for (HeterogeneousVolumeViewItem& item : out.volumes) {
        item.lightOffset = static_cast<uint32>(out.lightIndices.Size());
        if (auto gathered =
                GatherHeterogeneousVolumeLights(lightTable, lights, localCount, settings,
                                                item.desc, item.worldBounds,
                                                out.lightIndices);
            !gathered) {
            return gathered;
        }

        item.lightCount = static_cast<uint32>(out.lightIndices.Size()) - item.lightOffset;
    }

    return {};
}

} // namespace rocks::render
