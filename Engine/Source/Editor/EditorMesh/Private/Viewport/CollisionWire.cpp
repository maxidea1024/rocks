#include "CollisionWire.h"

#include "MeshDrawGeometry.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>

namespace rocks::editor {

namespace collision_wire_file {

namespace {

constexpr double FullTurn = math::TwoPi<double>;
constexpr double HalfTurn = math::Pi<double>;
// 캡슐 옆선의 수다(UE DrawWireCapsule).
constexpr uint32 SideLines = 4;

// 형상의 자리와 축이다.
struct WireFrame {
    Vec3d center{};
    Vec3d x = Vec3d::UnitX();
    Vec3d y = Vec3d::UnitY();
    Vec3d z = Vec3d::UnitZ();
};

template <class Shape>
WireFrame FrameOf(const Shape& shape) noexcept {
    const Quatd rotation = shape.rotation.ToQuaternion();
    return {.center = shape.center,
            .x = rotation.RotateVector(Vec3d::UnitX()),
            .y = rotation.RotateVector(Vec3d::UnitY()),
            .z = rotation.RotateVector(Vec3d::UnitZ())};
}

Result<void> AppendLine(const Vec3d& start, const Vec3d& end, Array<MeshWireLine>& out) noexcept {
    return out.TryPushBack({.start = start, .end = end});
}

// 세 축의 원이다.
Result<void> AppendSphere(const WireFrame& frame, double radius,
                          Array<MeshWireLine>& out) noexcept {
    Result<void> added = AppendCircleWire(frame.center, frame.x, frame.y, radius, out);
    if (added) {
        added = AppendCircleWire(frame.center, frame.x, frame.z, radius, out);
    }

    if (added) {
        added = AppendCircleWire(frame.center, frame.y, frame.z, radius, out);
    }

    return added;
}

// 반지름이 같은 두 원과 그 사이의 옆선이다.
Result<void> AppendTube(const WireFrame& frame, double radius, double length,
                        Array<MeshWireLine>& out) noexcept {
    const Vec3d half = frame.z * (length * 0.5);
    Result<void> added = AppendCircleWire(frame.center + half, frame.x, frame.y, radius, out);
    if (added) {
        added = AppendCircleWire(frame.center - half, frame.x, frame.y, radius, out);
    }

    for (uint32 side = 0; added && side < SideLines; ++side) {
        const double angle = FullTurn * side / SideLines;
        const Vec3d edge =
            frame.center + (frame.x * math::Cos(angle) + frame.y * math::Sin(angle)) * radius;
        added = AppendLine(edge - half, edge + half, out);
    }

    return added;
}

Result<void> AppendCapsule(const CollisionCapsule& capsule, Array<MeshWireLine>& out) noexcept {
    const WireFrame frame = FrameOf(capsule);
    const double radius = capsule.radius;
    const Vec3d half = frame.z * (static_cast<double>(capsule.length) * 0.5);
    Result<void> added = AppendTube(frame, radius, capsule.length, out);
    for (const double end : {1.0, -1.0}) {
        for (const Vec3d& across : {frame.y, frame.x}) {
            if (added) {
                added = AppendArcWire(frame.center + half * end, across, frame.z * end, 0.0,
                                      HalfTurn, radius, MeshWireCircleSides / 2, out);
            }
        }
    }

    return added;
}

// 반지름이 다른 두 구에 함께 닿는 원뿔 면이다. 닿는 자리는 구의 적도가 아니라 기울어진 만큼
// 옮겨간 원이다.
Result<void> AppendTaperedCapsule(const CollisionTaperedCapsule& capsule,
                                  Array<MeshWireLine>& out) noexcept {
    const WireFrame frame = FrameOf(capsule);
    const double top = capsule.radius0;
    const double bottom = capsule.radius1;
    const double length = capsule.length;
    const Vec3d half = frame.z * (length * 0.5);
    WireFrame larger = frame;
    larger.center = top > bottom ? frame.center + half : frame.center - half;
    const double largest = math::Max(top, bottom);
    if (length <= math::Abs(top - bottom) || length <= 0.0) {
        // 한쪽 구가 다른 쪽을 삼켰다.
        return AppendSphere(larger, largest, out);
    }

    // 닿는 원의 높이와 너비다(반지름의 배수).
    const double rise = (bottom - top) / length;
    const double width = math::Sqrt(1.0 - rise * rise);
    const double tilt = math::Asin(rise);
    struct End {
        Vec3d center{};
        double radius = 0.0;
        // 이 끝의 바깥쪽이 +1이면 위다.
        double outward = 1.0;
    };

    const End ends[] = {{frame.center + half, top, 1.0}, {frame.center - half, bottom, -1.0}};
    Result<void> added = AppendCircleWire(larger.center, frame.x, frame.y, largest, out);
    for (const End& end : ends) {
        const Vec3d ring = end.center + frame.z * (rise * end.radius);
        if (added) {
            added = AppendCircleWire(ring, frame.x, frame.y, width * end.radius, out);
        }

        // 닿는 원에서 바깥 끝을 지나 반대쪽까지다.
        const double from = tilt * end.outward;
        for (const Vec3d& across : {frame.y, frame.x}) {
            if (added) {
                added = AppendArcWire(end.center, across, frame.z * end.outward, from,
                                      HalfTurn - from, end.radius, MeshWireCircleSides, out);
            }
        }
    }

    for (uint32 side = 0; added && side < SideLines; ++side) {
        const double angle = FullTurn * side / SideLines;
        const Vec3d touch =
            (frame.x * math::Cos(angle) + frame.y * math::Sin(angle)) * width + frame.z * rise;
        added = AppendLine(ends[0].center + touch * top, ends[1].center + touch * bottom, out);
    }

    return added;
}

Result<void> AppendHull(const CollisionConvex& convex, const ConvexGeometry& hull,
                        Array<MeshWireLine>& out) noexcept {
    Array<MeshEdge> edges(out.GetAllocator());
    if (auto collected = CollectMeshEdges(hull.indices.View(), edges); !collected) {
        return collected;
    }

    if (auto reserved = out.TryEnsureCapacity(out.Size() + edges.Size()); !reserved) {
        return reserved;
    }

    const usize points = hull.vertices.Size();
    for (const MeshEdge& edge : edges) {
        if (edge.a < points && edge.b < points) {
            (void)AppendLine(convex.transform.TransformPoint(hull.vertices[edge.a]),
                             convex.transform.TransformPoint(hull.vertices[edge.b]), out);
        }
    }

    return Result<void>::Success();
}

} // namespace

} // namespace collision_wire_file

using namespace collision_wire_file;

Result<void> AppendCollisionShapeWire(const SimpleCollision& collision,
                                      const CollisionShapeRef& shape, const ConvexGeometry* hull,
                                      Array<MeshWireLine>& out) noexcept {
    if (!HasCollisionShape(collision, shape)) {
        return Result<void>::Success();
    }

    switch (shape.kind) {
    case SimpleCollisionShapeKind::Sphere: {
        const CollisionSphere& sphere = collision.spheres[shape.index];
        return AppendSphere({.center = sphere.center}, sphere.radius, out);
    }
    case SimpleCollisionShapeKind::Box: {
        const CollisionBox& box = collision.boxes[shape.index];
        return AppendBoxWire({box.size * -0.5, box.size * 0.5},
                             Transform(box.rotation.ToQuaternion(), box.center, Vec3d::One()), out);
    }
    case SimpleCollisionShapeKind::Capsule:
        return AppendCapsule(collision.capsules[shape.index], out);
    case SimpleCollisionShapeKind::TaperedCapsule:
        return AppendTaperedCapsule(collision.taperedCapsules[shape.index], out);
    case SimpleCollisionShapeKind::Cylinder: {
        const CollisionCylinder& cylinder = collision.cylinders[shape.index];
        return AppendTube(FrameOf(cylinder), cylinder.radius, cylinder.length, out);
    }
    case SimpleCollisionShapeKind::Convex:
        return hull != nullptr ? AppendHull(collision.convexes[shape.index], *hull, out)
                               : Result<void>::Success();
    case SimpleCollisionShapeKind::None:
        break;
    }

    return Result<void>::Success();
}

} // namespace rocks::editor
