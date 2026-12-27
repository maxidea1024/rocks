#include "RaySceneReference.h"

#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <Shared/RaySceneLayout.h>

namespace sandbox {

using namespace rocks;

namespace {

// 무게가 0이나 1에 이보다 가까우면 모서리다.
constexpr double RayEdgeWeight = 2.0e-4;
// 거리(cm)가 이보다 가까운 두 면과 광선의 끝은 어느 쪽이든 될 수 있다.
constexpr double RayTieDistance = 0.02;
// 이보다 스치듯 만나면 거리가 흔들린다.
constexpr double RayGrazingCosine = 0.005;

Vec3 FloatPosition(const Vec3d& position) noexcept {
    return Vec3(static_cast<float>(position.x), static_cast<float>(position.y),
                static_cast<float>(position.z));
}

Vec3d DoublePosition(const Vec3& position) noexcept {
    return Vec3d(position.x, position.y, position.z);
}

// RayScene 1.4절의 마스크 표다.
bool SeesRayTestSection(uint32 flags, bool instanceCastsShadow, uint32 mask) noexcept {
    if ((flags & render::RayGeometryHidden) != 0) {
        return false;
    }

    if ((flags & render::RayGeometryWater) != 0) {
        return (mask & (render::RayMaskCamera | render::RayMaskPathIndirect)) != 0;
    }

    const bool shadow = instanceCastsShadow && (flags & render::RayGeometryCastShadow) != 0;
    if ((flags & render::RayGeometryTranslucent) != 0) {
        return (mask & render::RayMaskTranslucent) != 0 ||
               (shadow && (mask & render::RayMaskTranslucentShadow) != 0);
    }

    return (mask & (render::RayMaskOpaque | render::RayMaskOpaqueReflection)) != 0 ||
           (shadow && (mask & render::RayMaskOpaqueShadow) != 0);
}

bool IsTwoSidedInstance(const RayTestInstance& instance) noexcept {
    bool twoSided = false;
    for (usize index = 0; index < instance.mesh->sections.Size(); ++index) {
        twoSided = twoSided || (instance.mesh->sections[index].indexCount != 0 &&
                                (instance.sectionFlags[index] & render::RayGeometryTwoSided) != 0);
    }

    return twoSided;
}

} // namespace

bool RayTestMesh::AddTriangle(uint32 a, uint32 b, uint32 c, const Vec3d& outward) noexcept {
    const Vec3d p0 = DoublePosition(positions[a]);
    const Vec3d normal =
        Cross(DoublePosition(positions[c]) - p0, DoublePosition(positions[b]) - p0);
    const bool faces = Dot(normal, outward) > 0.0;
    return indices.TryPushBack(a).IsOk() && indices.TryPushBack(faces ? b : c).IsOk() &&
           indices.TryPushBack(faces ? c : b).IsOk();
}

bool RayTestMesh::BuildBox(const Vec3d& halfExtent) noexcept {
    half = halfExtent;
    // 면 여섯이 정점을 나누지 않는다.
    for (uint32 face = 0; face < 6; ++face) {
        const uint32 axis = face / 2;
        const double side = face % 2 == 0 ? 1.0 : -1.0;
        const uint32 base = static_cast<uint32>(positions.Size());
        for (uint32 corner = 0; corner < 4; ++corner) {
            const double u = (corner & 1u) != 0 ? 1.0 : -1.0;
            const double v = (corner & 2u) != 0 ? 1.0 : -1.0;
            const Vec3d unit = axis == 0   ? Vec3d(side, u, v)
                               : axis == 1 ? Vec3d(u, side, v)
                                           : Vec3d(u, v, side);
            const Vec3d position(unit.x * half.x, unit.y * half.y, unit.z * half.z);
            if (!positions.TryPushBack(FloatPosition(position))) {
                return false;
            }
        }

        const Vec3d outward(axis == 0 ? side : 0.0, axis == 1 ? side : 0.0, axis == 2 ? side : 0.0);
        if (!AddTriangle(base, base + 1, base + 2, outward) ||
            !AddTriangle(base + 1, base + 2, base + 3, outward)) {
            return false;
        }
    }

    return sections.TryPushBack(render::RenderMeshSection{0, 12}).IsOk() &&
           sections.TryPushBack(render::RenderMeshSection{12, 0}).IsOk() &&
           sections.TryPushBack(render::RenderMeshSection{12, 12}).IsOk() &&
           sections.TryPushBack(render::RenderMeshSection{24, 12}).IsOk();
}

bool RayTestMesh::BuildSphere(double radius, uint32 rings) noexcept {
    half = Vec3d::Splat(radius);
    const uint32 columns = rings * 2;
    for (uint32 ring = 0; ring <= rings; ++ring) {
        const double latitude = math::Pi<double> * ring / rings;
        for (uint32 column = 0; column < columns; ++column) {
            const double longitude = 2.0 * math::Pi<double> * column / columns;
            const double around = platform::PlatformMath::Sin(latitude) * radius;
            const Vec3d position(platform::PlatformMath::Cos(longitude) * around,
                                 platform::PlatformMath::Sin(longitude) * around,
                                 platform::PlatformMath::Cos(latitude) * radius);
            if (!positions.TryPushBack(FloatPosition(position))) {
                return false;
            }
        }
    }

    for (uint32 ring = 0; ring < rings; ++ring) {
        for (uint32 column = 0; column < columns; ++column) {
            const uint32 next = (column + 1) % columns;
            const uint32 a = ring * columns + column;
            const uint32 b = ring * columns + next;
            const uint32 c = a + columns;
            const uint32 d = b + columns;
            const Vec3d outward = DoublePosition(positions[a]) + DoublePosition(positions[d]);
            // 극에서는 한 변이 점이라 삼각형이 하나다.
            const bool top = ring == 0 || AddTriangle(a, b, d, outward);
            const bool bottom = ring + 1 == rings || AddTriangle(a, d, c, outward);
            if (!top || !bottom) {
                return false;
            }
        }
    }

    return sections.TryPushBack(render::RenderMeshSection{0, static_cast<uint32>(indices.Size())})
        .IsOk();
}

bool RayTestMesh::BuildPlane(double halfSide) noexcept {
    half = Vec3d(halfSide, halfSide, 0.0);
    const float side = static_cast<float>(halfSide);
    const Vec3d up(0.0, 0.0, 1.0);
    return positions.TryPushBack(Vec3(-side, -side, 0.0f)).IsOk() &&
           positions.TryPushBack(Vec3(side, -side, 0.0f)).IsOk() &&
           positions.TryPushBack(Vec3(-side, side, 0.0f)).IsOk() &&
           positions.TryPushBack(Vec3(side, side, 0.0f)).IsOk() && AddTriangle(0, 1, 2, up) &&
           AddTriangle(1, 2, 3, up) && sections.TryPushBack(render::RenderMeshSection{0, 6}).IsOk();
}

RayTestHit TraceRayTestScene(Span<const RayTestInstance> instances,
                             const RayTestRay& ray) noexcept {
    RayTestHit best;
    best.distance = ray.maximum;
    // 답이 갈릴 수 있는 만남 가운데 가장 가까운 것이다.
    double nearestDoubt = ray.maximum + 1.0;
    // 두 번째로 가까운 확실한 만남이다.
    double second = ray.maximum + 1.0;
    for (const RayTestInstance& instance : instances) {
        const auto inverse = instance.localToWorld.TryInverse();
        // 지운 자리에는 메시가 없다.
        if (instance.mesh == nullptr || !instance.traced || !inverse) {
            continue;
        }

        const Mat4d& worldToLocal = inverse.Value();
        const Vec3d start = worldToLocal.TransformPoint(ray.start);
        const Vec3d direction = worldToLocal.TransformVector(ray.direction);
        const bool culls = ray.cullsBackFaces && !IsTwoSidedInstance(instance);
        const RayTestMesh& mesh = *instance.mesh;
        uint32 triangle = 0;
        for (usize section = 0; section < mesh.sections.Size(); ++section) {
            const uint32 flags = instance.sectionFlags[section];
            const uint32 count = mesh.sections[section].indexCount / 3;
            const uint32 first = mesh.sections[section].firstIndex;
            const uint32 base = triangle;
            triangle += count;
            if (!SeesRayTestSection(flags, instance.castsShadow, ray.mask)) {
                continue;
            }

            for (uint32 index = 0; index < count; ++index) {
                const uint32* corner = mesh.indices.Data() + first + usize{index} * 3;
                const Vec3d p0 = DoublePosition(mesh.positions[corner[0]]);
                const Vec3d edge1 = DoublePosition(mesh.positions[corner[1]]) - p0;
                const Vec3d edge2 = DoublePosition(mesh.positions[corner[2]]) - p0;
                const Vec3d normal = Cross(edge2, edge1);
                const double facing = Dot(normal, direction);
                if (facing == 0.0 || (culls && facing > 0.0)) {
                    continue;
                }

                // 평면에서 만나는 거리와 그 자리의 무게다. 방향을 정규화하지 않아 거리는 world
                // 값이다.
                const double distance = Dot(normal, p0 - start) / facing;
                const Vec3d offset = start + direction * distance - p0;
                const double area = normal.LengthSquared();
                const double weight1 = Dot(Cross(edge2, offset), normal) / area;
                const double weight2 = Dot(Cross(offset, edge1), normal) / area;
                const double inside =
                    math::Min(math::Min(weight1, weight2), 1.0 - weight1 - weight2);
                if (inside < -RayEdgeWeight || distance < ray.minimum - RayTieDistance ||
                    distance > ray.maximum + RayTieDistance) {
                    continue;
                }

                const double cosine = math::Abs(facing) / (normal.Length() * direction.Length());
                if (inside < RayEdgeWeight || cosine < RayGrazingCosine ||
                    distance < ray.minimum + RayTieDistance ||
                    distance > ray.maximum - RayTieDistance) {
                    nearestDoubt = math::Min(nearestDoubt, distance);
                    continue;
                }

                if (best.found && distance >= best.distance) {
                    second = math::Min(second, distance);
                    continue;
                }

                if (best.found) {
                    second = best.distance;
                }

                best.found = true;
                best.frontFace = facing < 0.0;
                best.distance = distance;
                best.gpuRow = instance.gpuRow;
                best.triangle = instance.firstTriangle + base + index;
                best.section = static_cast<uint32>(section);
                best.flags = flags;
                best.weight1 = weight1;
                best.weight2 = weight2;
                // 법선은 역행렬의 전치로 옮긴다. 행 벡터 규약의 역행렬이라 행마다 내적한다.
                best.normal = Vec3d(Dot(worldToLocal.Row(0).Xyz(), normal),
                                    Dot(worldToLocal.Row(1).Xyz(), normal),
                                    Dot(worldToLocal.Row(2).Xyz(), normal))
                                  .NormalizedOr(Vec3d{});
            }
        }
    }

    const double limit = best.found ? best.distance + RayTieDistance : ray.maximum + 0.5;
    best.ambiguous = nearestDoubt <= limit || second <= limit;
    return best;
}

} // namespace sandbox
