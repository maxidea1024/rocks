#include "PlantLightScene.h"

#include <Core/Math/MathUtility.h>

namespace rocks::plant {

namespace {

// 맞지 않았다는 거리다. 맞은 거리는 선분의 비율이라 1 이하다.
constexpr double NoHitDistance = 2.0;
constexpr uint32 NoShadowItem = NumericLimits<uint32>::Max();
// 나무는 상자를 float로 담는다. 이보다 먼 것은 여유를 더하다 넘친다(cm).
constexpr double FarthestShadow = 1.0e30;

// NaN도 아니라고 답한다.
bool IsInShadowRange(const Vec3d& point) noexcept {
    return math::Abs(point.x) <= FarthestShadow && math::Abs(point.y) <= FarthestShadow &&
           math::Abs(point.z) <= FarthestShadow;
}

PlantBox BoxAround(const Vec3d& a, const Vec3d& b, double margin) noexcept {
    return PlantBox{Vec3d(math::Min(a.x, b.x) - margin, math::Min(a.y, b.y) - margin,
                          math::Min(a.z, b.z) - margin),
                    Vec3d(math::Max(a.x, b.x) + margin, math::Max(a.y, b.y) + margin,
                          math::Max(a.z, b.z) + margin)};
}

} // namespace

Result<void> PlantLightField::Scene::Build(Span<const PlantShadowSegment> segments,
                                           Span<const PlantShadowMesh> meshes) noexcept {
    Array<PlantBox> boxes(allocator_);
    if (auto reserved = boxes.TryReserve(segments.Size() + meshes.Size()); !reserved) {
        return reserved;
    }

    if (auto added = AddSegments(segments, boxes); !added) {
        return added;
    }

    if (auto added = AddMeshes(meshes, boxes); !added) {
        return added;
    }

    return tree_.Build(boxes.View());
}

Result<void> PlantLightField::Scene::AddSegments(Span<const PlantShadowSegment> segments,
                                                 Array<PlantBox>& boxes) noexcept {
    for (const PlantShadowSegment& segment : segments) {
        if (!segment.start.IsFinite() || !segment.end.IsFinite() ||
            !math::IsFinite(segment.radius) || segment.radius < 0.0f) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        const Vec3d start(segment.start);
        const Vec3d end(segment.end);
        const double length = (end - start).Length();
        if (length <= 0.0 || segment.radius <= 0.0f) {
            continue;
        }

        const double radius = static_cast<double>(segment.radius);
        const PlantBox box = BoxAround(start, end, radius);
        if (!IsInShadowRange(box.min) || !IsInShadowRange(box.max)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (auto pushed = segments_.TryPushBack({.start = start,
                                                 .axis = (end - start) / length,
                                                 .length = length,
                                                 .radius = radius,
                                                 .branch = segment.branch});
            !pushed) {
            return pushed;
        }

        if (auto pushed = boxes.TryPushBack(box); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> PlantLightField::Scene::AddMeshes(Span<const PlantShadowMesh> meshes,
                                               Array<PlantBox>& boxes) noexcept {
    for (const PlantShadowMesh& shadow : meshes) {
        const Transform3d& placement = shadow.placement;
        if (!placement.IsValid()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        const Vec3d& scale = placement.scale;
        if (shadow.mesh == nullptr || shadow.mesh->IsEmpty() || scale.x == 0.0 || scale.y == 0.0 ||
            scale.z == 0.0) {
            continue;
        }

        Mesh mesh{.mesh = shadow.mesh,
                  .rows = {placement.TransformDirection(Vec3d(1.0, 0.0, 0.0)) / scale.x,
                           placement.TransformDirection(Vec3d(0.0, 1.0, 0.0)) / scale.y,
                           placement.TransformDirection(Vec3d(0.0, 0.0, 1.0)) / scale.z},
                  .origin = placement.translation,
                  .branch = shadow.branch};
        const Vec3 corners[2] = {shadow.mesh->Min(), shadow.mesh->Max()};
        PlantBox box;
        for (uint32 corner = 0; corner < 8; ++corner) {
            const Vec3d local(static_cast<double>(corners[corner & 1u].x),
                              static_cast<double>(corners[(corner >> 1) & 1u].y),
                              static_cast<double>(corners[(corner >> 2) & 1u].z));
            const Vec3d point = placement.TransformPoint(local);
            const PlantBox grown = corner == 0 ? BoxAround(point, point, 0.0)
                                               : PlantBox{BoxAround(box.min, point, 0.0).min,
                                                          BoxAround(box.max, point, 0.0).max};
            box = grown;
        }

        if (!IsInShadowRange(box.min) || !IsInShadowRange(box.max) || !mesh.rows[0].IsFinite() ||
            !mesh.rows[1].IsFinite() || !mesh.rows[2].IsFinite()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (auto pushed = meshes_.TryPushBack(mesh); !pushed) {
            return pushed;
        }

        if (auto pushed = boxes.TryPushBack(box); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

PlantLightField::Scene::Hit PlantLightField::Scene::Cast(const Vec3d& origin,
                                                         const Vec3d& direction, uint32 branch,
                                                         double resting) const noexcept {
    // 거리는 모든 상자를 지나치는 선분의 비율이다. 메시의 좌표로 옮겨도 비율은 그대로다.
    const double reach = tree_.ReachFrom(origin);
    const Vec3d whole = direction * reach;
    double limit = 1.0;
    double best = NoHitDistance;
    uint32 bestItem = NoShadowItem;
    Vec3d bestNormal;
    const auto take = [&](uint32 item, double distance, const Vec3d& normal) noexcept {
        if (distance < best || (distance == best && item < bestItem)) {
            best = distance;
            bestItem = item;
            bestNormal = normal;
            limit = math::Min(limit, distance);
        }
    };

    const auto segmentCount = static_cast<uint32>(segments_.Size());
    const auto hitSegment = [&](uint32 item, const Segment& segment) noexcept {
        // 축에 수직인 면에서 원과 직선의 만남이다.
        const Vec3d from = origin - segment.start;
        const double fromAlong = Dot(from, segment.axis);
        const double rayAlong = Dot(whole, segment.axis);
        const Vec3d fromAcross = from - segment.axis * fromAlong;
        const Vec3d rayAcross = whole - segment.axis * rayAlong;
        const double a = rayAcross.LengthSquared();
        const double b = Dot(rayAcross, fromAcross);
        const double c = fromAcross.LengthSquared() - segment.radius * segment.radius;
        const double inside = b * b - a * c;
        if (a <= 0.0 || inside < 0.0) {
            return;
        }

        const double root = math::Sqrt(inside);
        const double distances[2] = {(-b - root) / a, (-b + root) / a};
        for (const double distance : distances) {
            const double along = fromAlong + rayAlong * distance;
            if (distance > 0.0 && distance <= 1.0 && along >= 0.0 && along <= segment.length) {
                take(item, distance, fromAcross + rayAcross * distance);
                return;
            }
        }
    };

    const auto hitMesh = [&](uint32 item, const Mesh& mesh) noexcept {
        const Vec3d from = origin - mesh.origin;
        const Vec3d localOrigin(Dot(mesh.rows[0], from), Dot(mesh.rows[1], from),
                                Dot(mesh.rows[2], from));
        const Vec3d localWhole(Dot(mesh.rows[0], whole), Dot(mesh.rows[1], whole),
                               Dot(mesh.rows[2], whole));
        const TriangleBvh& triangles = mesh.mesh->Tree();
        const auto normalOf = [&](uint32 triangle) noexcept {
            const Vec3d facing = mesh.mesh->FacingOf(triangle);
            return mesh.rows[0] * facing.x + mesh.rows[1] * facing.y + mesh.rows[2] * facing.z;
        };
        TriangleBvhHit hit = triangles.ClosestHit(localOrigin, localWhole);
        if (hit.triangle != TriangleBvhNoTriangle && hit.distance * reach < resting &&
            Dot(normalOf(hit.triangle), direction) > 0.0) {
            hit = triangles.ClosestHitAfter(localOrigin, localWhole, resting / reach, hit.triangle);
        }

        if (hit.triangle != TriangleBvhNoTriangle) {
            take(item, hit.distance, normalOf(hit.triangle));
        }
    };

    tree_.VisitAlong(origin, whole, limit, [&](uint32 item) noexcept {
        if (item < segmentCount) {
            const Segment& segment = segments_[item];
            if (branch == 0 || segment.branch != branch) {
                hitSegment(item, segment);
            }
        } else {
            const Mesh& mesh = meshes_[item - segmentCount];
            if (branch == 0 || mesh.branch != branch) {
                hitMesh(item, mesh);
            }
        }
    });

    Hit hit;
    if (bestItem == NoShadowItem) {
        return hit;
    }

    const double length = bestNormal.Length();
    const Vec3d normal = length > 0.0 ? bestNormal / length : direction * -1.0;
    hit.found = true;
    hit.position = origin + whole * best;
    hit.normal = Dot(normal, direction) > 0.0 ? normal * -1.0 : normal;
    return hit;
}

} // namespace rocks::plant
