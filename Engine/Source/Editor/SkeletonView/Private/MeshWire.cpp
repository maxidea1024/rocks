#include <SkeletonView/MeshWire.h>

#include <Core/Math/MathUtility.h>

namespace rocks::editor {

namespace mesh_wire_file {

namespace {

constexpr double FullTurn = math::TwoPi<double>;

Result<void> AppendLine(const Vec3d& start, const Vec3d& end, Array<MeshWireLine>& out) noexcept {
    return out.TryPushBack({.start = start, .end = end});
}

} // namespace

} // namespace mesh_wire_file

using namespace mesh_wire_file;

Result<void> AppendArcWire(const Vec3d& center, const Vec3d& x, const Vec3d& y, double from,
                           double to, double radius, uint32 sides,
                           Array<MeshWireLine>& out) noexcept {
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

Result<void> AppendCircleWire(const Vec3d& center, const Vec3d& x, const Vec3d& y, double radius,
                              Array<MeshWireLine>& out, uint32 sides) noexcept {
    return AppendArcWire(center, x, y, 0.0, FullTurn, radius, sides, out);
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

} // namespace rocks::editor
