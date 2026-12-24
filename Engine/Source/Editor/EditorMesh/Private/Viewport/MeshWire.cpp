#include "MeshWire.h"

#include "MeshDrawGeometry.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>

namespace rocks::editor {

namespace mesh_wire_file {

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

// center에서 x 방향이 0이고 y 쪽으로 도는 호다(라디안).
Result<void> AppendArc(const Vec3d& center, const Vec3d& x, const Vec3d& y, double from, double to,
                       double radius, uint32 sides, Array<MeshWireLine>& out) noexcept {
    const auto at = [&](uint32 side) noexcept {
        const double angle = from + (to - from) * (static_cast<double>(side) / sides);
        return center + (x * math::Cos(angle) + y * math::Sin(angle)) * radius;
    };
    Vec3d last = at(0);
    for (uint32 side = 1; side <= sides; ++side) {
        const Vec3d next = at(side);
        if (auto added = AppendLine(last, next, out); !added) {
            return added;
        }

        last = next;
    }

    return Result<void>::Success();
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
                added = AppendArc(frame.center + half * end, across, frame.z * end, 0.0, HalfTurn,
                                  radius, MeshWireCircleSides / 2, out);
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
                added = AppendArc(end.center, across, frame.z * end.outward, from, HalfTurn - from,
                                  end.radius, MeshWireCircleSides, out);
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

} // namespace mesh_wire_file

using namespace mesh_wire_file;

Result<void> AppendCircleWire(const Vec3d& center, const Vec3d& x, const Vec3d& y, double radius,
                              Array<MeshWireLine>& out, uint32 sides) noexcept {
    return AppendArc(center, x, y, 0.0, FullTurn, radius, sides, out);
}

Result<void> AppendBoxWire(const Box<double>& box, const Transform& pose,
                           Array<MeshWireLine>& out) noexcept {
    // 비트 0·1·2가 X·Y·Z의 + 쪽이다.
    constexpr uint32 Axes = 3;
    constexpr uint32 Corners = 8;
    const auto corner = [&](uint32 bits) noexcept {
        return pose.TransformPoint(Vec3d((bits & 1u) != 0 ? box.max.x : box.min.x,
                                         (bits & 2u) != 0 ? box.max.y : box.min.y,
                                         (bits & 4u) != 0 ? box.max.z : box.min.z));
    };
    for (uint32 bits = 0; bits < Corners; ++bits) {
        for (uint32 axis = 0; axis < Axes; ++axis) {
            if ((bits & (1u << axis)) == 0) {
                if (auto added = AppendLine(corner(bits), corner(bits | (1u << axis)), out);
                    !added) {
                    return added;
                }
            }
        }
    }

    return Result<void>::Success();
}

Result<void> AppendSocketWire(const Transform& socket, Array<MeshWireLine>& out,
                              double size) noexcept {
    const double across = size / math::Sqrt(2.0);
    const Vec3d square[] = {socket.TransformPoint(Vec3d(across, across, 0.0)),
                            socket.TransformPoint(Vec3d(across, -across, 0.0)),
                            socket.TransformPoint(Vec3d(-across, -across, 0.0)),
                            socket.TransformPoint(Vec3d(-across, across, 0.0))};
    const Vec3d tips[] = {socket.TransformPoint(Vec3d(0.0, 0.0, size)),
                          socket.TransformPoint(Vec3d(0.0, 0.0, -size))};
    constexpr usize SquareCorners = 4;
    for (usize index = 0; index < SquareCorners; ++index) {
        Result<void> added = AppendLine(square[index], square[(index + 1) % SquareCorners], out);
        for (const Vec3d& tip : tips) {
            if (added) {
                added = AppendLine(tip, square[index], out);
            }
        }

        if (!added) {
            return added;
        }
    }

    return Result<void>::Success();
}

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
