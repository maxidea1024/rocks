#include "TerrainSplineOrientation.h"

#include <Core/Math/Quaternion.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Vector3.h>
#include <Terrain/Splines/TerrainSplineNetwork.h>
#include <Terrain/Splines/TerrainSplinePointValues.h>
#include <Terrain/Splines/TerrainSplineSegmentValues.h>

// spline 점의 자동 회전과 접선 부호다(Docs/Design/Terrain 8.12.4절).
namespace rocks {

namespace {

// 앞뒤 방향의 가운데로 맞추는 연결 수다(UE AutoCalcRotation의 bAlwaysRotateForward).
constexpr usize SplineForwardConnections = 2;

constexpr double SplineHalf = 0.5;
constexpr double SplineHalfTurn = 180.0;

// point에 이어진 끝 하나다.
struct SplineNeighbor {
    // 이웃으로 가는 방향이다(길이는 거리).
    Vec3d direction;
    // 이쪽 접선이 뒤로 나간다.
    bool isReversed = false;
};

bool IsUsableSplinePoint(const TerrainSplineNetwork& network, uint32 point) noexcept {
    return point < network.points.Size() && network.points[point].IsUsable();
}

// segment의 한 끝이 point면 그 이웃을 visit에 준다. 두 끝이 모두 point면(손상된 자료) 두 번 준다.
template <class Visit>
void VisitSplineNeighbors(const TerrainSplineNetwork& network, uint32 point,
                          Visit& visit) noexcept {
    const Vec3d location = network.points[point].location;
    for (const TerrainSplineSegmentValues& segment : network.segments) {
        if (segment.startPoint == point && IsUsableSplinePoint(network, segment.endPoint)) {
            visit(SplineNeighbor{network.points[segment.endPoint].location - location,
                                 segment.startTangentLength < 0.0f});
        }

        if (segment.endPoint == point && IsUsableSplinePoint(network, segment.startPoint)) {
            visit(SplineNeighbor{network.points[segment.startPoint].location - location,
                                 segment.endTangentLength < 0.0f});
        }
    }
}

Quatd SplineTurnAround() noexcept {
    return Rotator<double>(0.0, SplineHalfTurn, 0.0).ToQuaternion();
}

// 회전 값을 넣는다. 유한하지 않은 값은 점을 그대로 둔다.
void SetSplineRotation(TerrainSplinePointValues& point, const Rotator<double>& rotation) noexcept {
    if (rotation.IsFinite()) {
        point.rotation = rotation;
    }
}

// 첫 이웃과, 둘째 이웃의 반대 사이의 가운데다.
void RotateSplineForward(TerrainSplinePointValues& point,
                         const SplineNeighbor (&neighbors)[SplineForwardConnections]) noexcept {
    const Rotator<double> outgoing = Rotator<double>::FromDirection(neighbors[0].direction);
    const Rotator<double> incoming = Rotator<double>::FromDirection(-neighbors[1].direction);
    auto middle = Rotator<double>::TryFromQuaternion(
        Slerp(outgoing.ToQuaternion(), incoming.ToQuaternion(), SplineHalf));
    if (!middle) {
        return;
    }

    Rotator<double> desired = middle.Value();
    desired.pitch = (outgoing.pitch + incoming.pitch) * SplineHalf;
    Quatd turned = desired.ToQuaternion();
    if (neighbors[0].isReversed) {
        turned = turned * SplineTurnAround().Conjugate();
    }

    if (auto rotation = Rotator<double>::TryFromQuaternion(turned)) {
        SetSplineRotation(point, rotation.Value().GetNormalized());
    }
}

// 이웃 쪽 방향의 반대로 나가는 길이면 부호를 바꾼 길이다.
float FlippedSplineTangent(const TerrainSplinePointValues& from, const TerrainSplinePointValues& to,
                           float length) noexcept {
    const Vec3d direction = to.location - from.location;
    return Dot(direction * static_cast<double>(length), from.rotation.Vector()) < 0.0 ? -length
                                                                                      : length;
}

} // namespace

void AutoRotateTerrainSplinePoint(TerrainSplineNetwork& network, uint32 point,
                                  bool isForward) noexcept {
    if (!IsUsableSplinePoint(network, point)) {
        return;
    }

    TerrainSplinePointValues& values = network.points[point];
    const Rotator<double> current = values.rotation;
    SplineNeighbor first[SplineForwardConnections];
    usize count = 0;
    Vec3d delta;
    auto visit = [&](const SplineNeighbor& neighbor) noexcept {
        if (count < SplineForwardConnections) {
            first[count] = neighbor;
        }

        ++count;
        Quatd toward = Rotator<double>::FromDirection(neighbor.direction).ToQuaternion();
        if (neighbor.isReversed) {
            toward = toward * SplineTurnAround().Conjugate();
        }

        if (auto desired = Rotator<double>::TryFromQuaternion(toward)) {
            const Rotator<double>& to = desired.Value();
            delta.x += Rotator<double>::NormalizeAxis(to.pitch - current.pitch);
            delta.y += Rotator<double>::NormalizeAxis(to.yaw - current.yaw);
            delta.z += Rotator<double>::NormalizeAxis(to.roll - current.roll);
        }
    };
    VisitSplineNeighbors(network, point, visit);
    if (count == 0) {
        return;
    }

    if (isForward && count == SplineForwardConnections) {
        RotateSplineForward(values, first);
        for (uint32 segment = 0; segment < network.segments.Size(); ++segment) {
            const TerrainSplineSegmentValues& joined = network.segments[segment];
            if (joined.startPoint == point || joined.endPoint == point) {
                AutoFlipTerrainSplineTangents(network, segment);
            }
        }

        return;
    }

    const Vec3d average = delta * (1.0 / static_cast<double>(count));
    SetSplineRotation(values, Rotator<double>(current.pitch + average.x, current.yaw + average.y,
                                              current.roll + average.z)
                                  .GetNormalized());
}

void AutoFlipTerrainSplineTangents(TerrainSplineNetwork& network, uint32 segment) noexcept {
    if (segment >= network.segments.Size()) {
        return;
    }

    TerrainSplineSegmentValues& values = network.segments[segment];
    if (!IsUsableSplinePoint(network, values.startPoint) ||
        !IsUsableSplinePoint(network, values.endPoint)) {
        return;
    }

    const TerrainSplinePointValues& start = network.points[values.startPoint];
    const TerrainSplinePointValues& end = network.points[values.endPoint];
    values.startTangentLength = FlippedSplineTangent(start, end, values.startTangentLength);
    values.endTangentLength = FlippedSplineTangent(end, start, values.endTangentLength);
}

} // namespace rocks
