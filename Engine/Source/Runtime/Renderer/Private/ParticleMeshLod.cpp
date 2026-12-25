#include <Renderer/ParticleMeshLod.h>

#include <Core/Math/MathUtility.h>

namespace rocks::render {

namespace {

Vec3d MultiplyComponents(const Vec3d& left, const Vec3& right) noexcept {
    return Vec3d(left.x * static_cast<double>(right.x), left.y * static_cast<double>(right.y),
                 left.z * static_cast<double>(right.z));
}

// 배율 벡터에서 구에 거는 배율이다.
double LargestScale(const Vec3d& scale) noexcept {
    return math::Max(math::Max(math::Abs(scale.x), math::Abs(scale.y)), math::Abs(scale.z));
}

double LargestAxisScale(const Mat4d& localToWorld) noexcept {
    const double x = localToWorld.TransformVector(Vec3d(1.0, 0.0, 0.0)).LengthSquared();
    const double y = localToWorld.TransformVector(Vec3d(0.0, 1.0, 0.0)).LengthSquared();
    const double z = localToWorld.TransformVector(Vec3d(0.0, 0.0, 1.0)).LengthSquared();
    return math::Sqrt(math::Max(math::Max(x, y), z));
}

// 월드 벡터를 물체의 배율 없는 축으로 옮긴다. 셰이더 ParticleMeshVectorFromWorld와 같다.
Vec3d ObjectAxesFromWorld(const Mat4d& localToWorld, const Vec3d& value) noexcept {
    const auto component = [&](const Vec3d& axis) noexcept {
        const Vec3d world = localToWorld.TransformVector(axis);
        const double length = math::Sqrt(world.LengthSquared());
        return length > 0.0 ? Dot(value, world) / length : 0.0;
    };
    return Vec3d(component(Vec3d(1.0, 0.0, 0.0)), component(Vec3d(0.0, 1.0, 0.0)),
                 component(Vec3d(0.0, 0.0, 1.0)));
}

Quat NormalizedRotation(const Quat& rotation) noexcept {
    auto normalized = rotation.TryNormalize();
    return normalized ? normalized.Value() : Quat::Identity();
}

} // namespace

uint32 SelectParticleMeshLod(Span<const RenderMeshParticleLod> lods, double distanceFactor,
                             float screenRadiusSquared) noexcept {
    for (uint32 index = static_cast<uint32>(lods.Size()); index > 1; --index) {
        const double half = static_cast<double>(lods[index - 1].screenSize) * distanceFactor * 0.5;
        if (half * half > static_cast<double>(screenRadiusSquared)) {
            return index - 1;
        }
    }

    return 0;
}

ParticleMeshSphere ParticleMeshObjectSphere(const RenderMeshParticleSettings& settings,
                                            const RenderLocalBounds& bounds,
                                            const Mat4d& localToWorld) noexcept {
    const Vec3d extent = MultiplyComponents(MultiplyComponents(bounds.extent, settings.meshScale),
                                            settings.boundsScale);
    const Vec3d x = localToWorld.TransformVector(Vec3d(extent.x, 0.0, 0.0));
    const Vec3d y = localToWorld.TransformVector(Vec3d(0.0, extent.y, 0.0));
    const Vec3d z = localToWorld.TransformVector(Vec3d(0.0, 0.0, extent.z));
    const Vec3d worldExtent(math::Abs(x.x) + math::Abs(y.x) + math::Abs(z.x),
                            math::Abs(x.y) + math::Abs(y.y) + math::Abs(z.y),
                            math::Abs(x.z) + math::Abs(y.z) + math::Abs(z.z));
    ParticleMeshSphere sphere;
    sphere.center =
        localToWorld.TransformPoint(MultiplyComponents(bounds.center, settings.meshScale));
    sphere.radius = math::Sqrt(worldExtent.LengthSquared());
    return sphere;
}

ParticleMeshSphere ParticleMeshParticleSphere(const RenderMeshParticleSettings& settings,
                                              const RenderLocalBounds& bounds,
                                              const Mat4d& localToWorld, const Vec3d& position,
                                              const Quat& rotation, const Vec3& scale,
                                              const Vec3d& worldOffset) noexcept {
    Vec3d center = MultiplyComponents(bounds.center, settings.meshScale);
    if (settings.meshOffsetSpace == RenderMeshParticleOffsetSpace::Mesh) {
        center = center + Vec3d(settings.meshOffset);
    }

    const Quatd turned(NormalizedRotation(rotation) * NormalizedRotation(settings.meshRotation));
    const Vec3d simulated = position + turned.RotateVector(MultiplyComponents(center, scale));
    const Vec3d meshScale = MultiplyComponents(Vec3d(settings.meshScale), settings.boundsScale);
    ParticleMeshSphere sphere;
    sphere.radius = bounds.sphereRadius * LargestScale(MultiplyComponents(meshScale, scale));
    if (settings.localSpace) {
        // 그리는 메시처럼 offset을 시뮬레이션 공간에서 더한다. 물체 배율이 offset에도 걸린다(UE GPU
        // 식. UE CPU 구는 배율을 걸지 않아 그린 자리와 어긋난다).
        sphere.center =
            localToWorld.TransformPoint(simulated + ObjectAxesFromWorld(localToWorld, worldOffset));
        sphere.radius *= LargestAxisScale(localToWorld);
    } else {
        sphere.center = settings.worldOrigin + simulated + worldOffset;
    }

    return sphere;
}

Vec3d ParticleMeshWorldOffset(const RenderMeshParticleSettings& settings,
                              const Mat4d& localToWorld) noexcept {
    const Vec3d offset(settings.meshOffset);
    switch (settings.meshOffsetSpace) {
    case RenderMeshParticleOffsetSpace::Mesh:
        return Vec3d();
    case RenderMeshParticleOffsetSpace::World:
        return offset;
    case RenderMeshParticleOffsetSpace::Local:
        return localToWorld.TransformVector(offset);
    case RenderMeshParticleOffsetSpace::Simulation:
        return settings.localSpace ? localToWorld.TransformVector(offset) : offset;
    }

    return Vec3d();
}

} // namespace rocks::render
