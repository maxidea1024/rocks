// 경로를 모서리에서 띄우기(Docs/Design/Navigation 10.6절 — UE FNavMeshPath::OffsetFromCorners).
#include <Navigation/NavMesh.h>

#include "NavCoordinates.h"
#include "NavMeshState.h"

#include <Core/Containers/Array.h>
#include <Core/Math/IntersectionDistance.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Shapes.h>
#include <Core/Move.h>
#include <Navigation/NavigationAllocator.h>
#include <World/Navigation/NavPath.h>
#include <World/Navigation/NavPathPoint.h>

namespace rocks {

namespace {

// 이보다 점이 많은 경로는 띄우지 않는다. 긴 경로의 비용이 프레임에 드러난다.
constexpr usize PathOffsetMaxPoints = 100;
// 점이 문 위에 있다고 보는 거리(cm)다. 꺾이는 점은 문의 끝과 같은 값이라 0에 가깝다.
constexpr double PathOffsetTolerance = 1.0e-4;
// 점을 건너뛰는 선이 문의 끝에서 떨어져야 하는 거리를 띄우는 거리에 견준 비다. 그냥 지나기만
// 하면 되면 건너뛴 선이 다시 모서리에 스친다.
constexpr double PathOffsetSkipMargin = 0.5;

// 통로의 이웃한 두 다각형이 맞닿은 변이다. link를 드나드는 문은 점이라 길이가 0이다.
struct PathGate {
    Vec3d left;
    Vec3d right;
    bool entersLink = false;
};

// 고치는 동안의 경로 점이다.
struct PathCorner {
    NavPathPoint point;
    // 이 점으로 오는 선은 arrive보다 앞의 문을 지나고, 이 점에서 나가는 선은 leave부터 지난다.
    usize arrive = 0;
    usize leave = 0;
    // 건너뛰지 않는다.
    bool fixed = false;
    // 다음 점까지 link로 간다.
    bool startsLink = false;
};

// 선이 막힌 문과 그 문에서 선에 가장 가까운 자리(left에서 right로 0부터 1)다.
struct BlockedGate {
    usize gate = 0;
    double along = 0.0;
};

Vec3d PathOnGround(const Vec3d& point) noexcept {
    return Vec3d(point.x, point.y, 0.0);
}

class PathCornerOffsetter {
public:
    PathCornerOffsetter(const NavMesh::State& state, const NavPath& path, double distance) noexcept
        : state_(state), path_(path), distance_(distance), gates_(NavigationAllocator()),
          corners_(NavigationAllocator()) {
    }

    // 옮긴 경로를 out에 쓴다. 옮길 점이 없으면 out은 빈다.
    Result<void> Run(Array<NavPathPoint>& out) noexcept {
        if (Result<void> collected = CollectGates(); !collected) {
            return collected;
        }

        if (Result<void> moved = MoveCorners(); !moved || !moved_) {
            return moved;
        }

        return JoinVisible(out);
    }

private:
    Result<void> CollectGates() noexcept {
        const Span<const NavPolyRef> corridor = path_.corridor.View();
        if (corridor.IsEmpty() || !state_.mesh->isValidPolyRef(corridor[0])) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (!gates_.TryReserve(corridor.Size() - 1)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        for (usize i = 0; i + 1 < corridor.Size(); ++i) {
            float left[3];
            float right[3];
            unsigned char fromType = 0;
            unsigned char toType = 0;
            if (dtStatusFailed(state_.context.query->getPortalPoints(
                    corridor[i], corridor[i + 1], left, right, fromType, toType))) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            PathGate gate;
            gate.left = navigation::FromRecastPoint(left, state_.origin);
            gate.right = navigation::FromRecastPoint(right, state_.origin);
            gate.entersLink = toType == DT_POLYTYPE_OFFMESH_CONNECTION;
            (void)gates_.TryPushBack(gate);
        }

        return Result<void>::Success();
    }

    // 꺾이는 점마다 그 점이 끝인 문을 찾아 문을 따라 옮긴다.
    Result<void> MoveCorners() noexcept {
        const Span<const NavPathPoint> points = path_.points.View();
        usize gate = 0;
        bool leavingLink = false;
        for (usize i = 0; i < points.Size(); ++i) {
            const bool startsLink = (points[i].flags & NavPathPointOffMeshLink) != 0;
            const bool ends = i == 0 || i + 1 == points.Size();
            if (!startsLink && !leavingLink && !ends) {
                if (Result<void> added = AddCorner(points[i], gate); !added) {
                    return added;
                }

                continue;
            }

            PathCorner corner;
            corner.point = points[i];
            corner.fixed = true;
            corner.startsLink = startsLink;
            // link에서 나온 점과 시작점은 지나온 문이 없다. 끝점은 남은 문을 모두 지나야 닿는다.
            corner.arrive = i + 1 == points.Size() && !leavingLink ? gates_.Size() : gate;
            if (startsLink) {
                while (gate < gates_.Size() && !gates_[gate].entersLink) {
                    ++gate;
                }

                if (gate == gates_.Size() || i + 1 == points.Size()) {
                    return Result<void>::Failure(ErrorCode::InvalidArgument);
                }

                corner.arrive = i == 0 || leavingLink ? corner.arrive : gate;
                // link의 두 문 다음부터다. 부분 경로는 link에서 끝나 나가는 문이 없을 수 있다.
                gate = math::Min(gate + 2, gates_.Size());
            }

            corner.leave = gate;
            leavingLink = startsLink;
            if (!corners_.TryPushBack(corner)) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }

        return Result<void>::Success();
    }

    // point의 옮긴 점들을 더한다. gate는 아직 지나지 않은 첫 문이고, 지난 만큼 는다.
    Result<void> AddCorner(const NavPathPoint& point, usize& gate) noexcept {
        bool offset = false;
        usize nearest = gate;
        double nearestSquared = 0.0;
        // link의 문은 그 link의 점만 지난다.
        for (usize i = gate; i < gates_.Size() && !gates_[i].entersLink; ++i) {
            const double apart = DistanceSquaredToGate(point.location, gates_[i]);
            if (i == gate || apart < nearestSquared) {
                nearest = i;
                nearestSquared = apart;
            }

            if (apart > math::Square(PathOffsetTolerance)) {
                // 한 모서리에 모인 문은 이어져 있다.
                if (offset) {
                    break;
                }

                continue;
            }

            if (!IsNearGateEnd(point, gates_[i])) {
                continue;
            }

            PathCorner corner;
            corner.point.location = MovedAlong(point.location, gates_[i]);
            corner.point.polyRef = path_.corridor[i + 1];
            corner.arrive = i;
            corner.leave = i + 1;
            if (!corners_.TryPushBack(corner)) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            gate = i + 1;
            offset = true;
            moved_ = true;
        }

        if (offset) {
            return Result<void>::Success();
        }

        // 어느 문의 끝에도 있지 않은 점은 그대로 둔다. 가장 가까운 문을 지나는 점으로 본다.
        PathCorner corner;
        corner.point = point;
        corner.fixed = true;
        corner.arrive = nearest;
        corner.leave = math::Min(nearest + 1, gates_.Size());
        gate = corner.leave;
        return corners_.TryPushBack(corner) ? Result<void>::Success()
                                            : Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    static double DistanceSquaredToGate(const Vec3d& point, const PathGate& gate) noexcept {
        const Result<Vec3d> closest =
            TryClosestPoint(Segment<double>{gate.left, gate.right}, point);
        return closest ? (closest.Value() - point).LengthSquared()
                       : (gate.left - point).LengthSquared();
    }

    bool IsNearGateEnd(const NavPathPoint& point, const PathGate& gate) const noexcept {
        const double nearest = math::Min((gate.left - point.location).LengthSquared(),
                                         (gate.right - point.location).LengthSquared());
        return nearest <= math::Square(distance_) &&
               (gate.right - gate.left).LengthSquared() > math::Square(PathOffsetTolerance);
    }

    // 문의 끝에서 이만큼(문 길이에 대한 비) 떨어진다. 문이 좁으면 가운데다.
    double GateInset(const PathGate& gate) const noexcept {
        const double length = (gate.right - gate.left).Length();
        return length <= distance_ * 2.0 ? 0.5 : distance_ / length;
    }

    Vec3d MovedAlong(const Vec3d& corner, const PathGate& gate) const noexcept {
        const bool atLeft =
            (gate.left - corner).LengthSquared() < (gate.right - corner).LengthSquared();
        const Vec3d& from = atLeft ? gate.left : gate.right;
        const Vec3d& to = atLeft ? gate.right : gate.left;
        return from + (to - from) * GateInset(gate);
    }

    // from에서 to로 가는 곧은 선이 [first, last)의 문을 차례로 지나는지 위에서 내려다보고 본다.
    // 막히면 blocked에 그 문을 쓰고 거짓이다. margin은 문의 끝에서 떨어져야 하는 비다.
    bool Passes(const Vec3d& from, const Vec3d& to, usize first, usize last, double margin,
                BlockedGate& blocked) const noexcept {
        const Segment<double> line{PathOnGround(from), PathOnGround(to)};
        const double length = (line.end - line.start).Length();
        double passed = 0.0;
        for (usize i = first; i < last; ++i) {
            const Segment<double> gate{PathOnGround(gates_[i].left), PathOnGround(gates_[i].right)};
            const auto closest = TryClosestPoints(line, gate);
            if (!closest) {
                blocked = BlockedGate{i, 0.5};
                return false;
            }

            // 되돌아온 문은 층이 다른 문이다. 위에서 보면 겹쳐도 지난 것이 아니다.
            const double along = closest.Value().s * length;
            const double inset = GateInset(gates_[i]) * margin;
            if (closest.Value().distanceSquared > math::Square(PathOffsetTolerance) ||
                along < passed - PathOffsetTolerance || closest.Value().t < inset ||
                closest.Value().t > 1.0 - inset) {
                blocked = BlockedGate{i, closest.Value().t};
                return false;
            }

            passed = math::Max(passed, along);
        }

        return true;
    }

    PathCorner CornerOnGate(const BlockedGate& blocked) const noexcept {
        const PathGate& gate = gates_[blocked.gate];
        const double inset = GateInset(gate);
        const double along = math::Clamp(blocked.along, inset, 1.0 - inset);
        PathCorner corner;
        corner.point.location = gate.left + (gate.right - gate.left) * along;
        corner.point.polyRef = path_.corridor[blocked.gate + 1];
        corner.arrive = blocked.gate;
        corner.leave = blocked.gate + 1;
        return corner;
    }

    // 점에서 나가는 다각형의 area다.
    unsigned char AreaAfter(const PathCorner& corner) const noexcept {
        unsigned char area = 0;
        (void)state_.mesh->getPolyArea(path_.corridor[corner.leave], &area);
        return area;
    }

    // 점들을 곧은 선으로 잇는다. 곧게 보이는 점은 건너뛰고, 막은 문에는 점을 넣는다.
    Result<void> JoinVisible(Array<NavPathPoint>& out) noexcept {
        if (!out.TryReserve(corners_.Size())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        (void)out.TryPushBack(corners_[0].point);
        usize index = 0;
        PathCorner current = corners_[0];
        while (index + 1 < corners_.Size()) {
            BlockedGate blocked;
            PathCorner next = corners_[index + 1];
            if (!current.startsLink && !Passes(current.point.location, next.point.location,
                                               current.leave, next.arrive, 0.0, blocked)) {
                // 막은 문으로 가는 선도 그 앞의 문에 막힐 수 있다. 막는 문은 매번 앞으로 온다.
                do {
                    next = CornerOnGate(blocked);
                } while (!Passes(current.point.location, next.point.location, current.leave,
                                 next.arrive, 0.0, blocked));
            } else {
                ++index;
                while (!current.startsLink && index + 1 < corners_.Size() && !next.fixed &&
                       AreaAfter(next) == AreaAfter(current) &&
                       Passes(current.point.location, corners_[index + 1].point.location,
                              current.leave, corners_[index + 1].arrive, PathOffsetSkipMargin,
                              blocked)) {
                    next = corners_[++index];
                }
            }

            if (!out.TryPushBack(next.point)) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            current = next;
        }

        return Result<void>::Success();
    }

    const NavMesh::State& state_;
    const NavPath& path_;
    const double distance_;
    // 통로의 i번째와 i+1번째 다각형 사이의 문이 gates_[i]다.
    Array<PathGate> gates_;
    Array<PathCorner> corners_;
    bool moved_ = false;
};

} // namespace

Result<void> NavMesh::OffsetPathFromCorners(NavPath& path, double distance) const noexcept {
    if (!math::IsFinite(distance) || distance <= 0.0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!state_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // 꺾이는 점이 없거나 너무 많다.
    if (path.points.Size() < 3 || path.points.Size() > PathOffsetMaxPoints) {
        return Result<void>::Success();
    }

    Array<NavPathPoint> moved(path.points.GetAllocator());
    if (Result<void> offset = PathCornerOffsetter(*state_, path, distance).Run(moved); !offset) {
        return offset;
    }

    if (!moved.IsEmpty()) {
        path.points = Move(moved);
    }

    return Result<void>::Success();
}

} // namespace rocks
