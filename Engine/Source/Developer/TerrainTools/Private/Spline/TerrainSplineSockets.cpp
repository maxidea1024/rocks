// segment의 끝이 붙을 socket 고르기(Docs/Design/Terrain 8.13.3절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainSplineSockets.h"

#include <Base/NumericLimits.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Terrain/Splines/TerrainSplineGeometry.h>
#include <Terrain/Splines/TerrainSplineNetwork.h>
#include <TerrainTools/Spline/TerrainSplineMeshInfo.h>
#include <TerrainTools/Spline/TerrainSplineMeshSource.h>

namespace rocks {

namespace {

// point의 메시를 묻는다. 메시가 없거나 읽지 못하면 null이다. 오류: 할당 실패.
Result<const TerrainSplineMeshInfo*> FindSplinePointMesh(const TerrainSplinePointValues& point,
                                                         TerrainSplineMeshSource& meshes) noexcept {
    using Out = Result<const TerrainSplineMeshInfo*>;
    if (!point.HasMesh()) {
        return Out::Success(nullptr);
    }

    auto found = meshes.Find(point.mesh->mesh);
    return found || found.Error() == ErrorCode::OutOfMemory ? Move(found) : Out::Success(nullptr);
}

bool IsUsableSplineEnd(const TerrainSplineNetwork& network, uint32 point) noexcept {
    return point < network.points.Size() && network.points[point].IsUsable();
}

// segment의 한쪽 끝의 값들이다.
struct SplineEndRef {
    uint32 farPoint;
    const TerrainSplineSocket& farSocket;
    TerrainSplineSocket& socket;
    float& tangentLength;
};

// 끝 하나를 다시 고른다. mesh가 null이면 점에 메시가 없다.
void ReconnectSplineEnd(const TerrainSplineNetwork& network, const TerrainSplinePointValues& point,
                        const TerrainSplineMeshInfo* mesh, bool isAll,
                        const SplineEndRef& end) noexcept {
    const TerrainSplineSocket* const kept =
        mesh == nullptr ? nullptr : mesh->FindSocket(end.socket.name);
    const bool isValid = mesh == nullptr ? end.socket.name.IsNone() : kept != nullptr;
    if (!isAll && isValid) {
        if (kept != nullptr) {
            end.socket = *kept;
            // socket에서는 뒤로 나갈 수 없다(UE ULandscapeSplineSegment::PostEditChangeProperty).
            end.tangentLength = math::Abs(end.tangentLength);
        }

        return;
    }

    if (!IsUsableSplineEnd(network, end.farPoint)) {
        return;
    }

    const Vec3d target =
        TerrainSplineConnectionPlace(network.points[end.farPoint], end.farSocket).location;
    end.socket =
        mesh == nullptr ? TerrainSplineSocket{} : BestTerrainSplineSocket(point, *mesh, target);
    end.tangentLength = math::Abs(end.tangentLength);
    if (end.socket.name.IsNone() && Dot(target - point.location, point.rotation.Vector()) < 0.0) {
        end.tangentLength = -end.tangentLength;
    }
}

} // namespace

TerrainSplineSocket BestTerrainSplineSocket(const TerrainSplinePointValues& point,
                                            const TerrainSplineMeshInfo& mesh,
                                            const Vec3d& destination) noexcept {
    TerrainSplineSocket best;
    double bestScore = NumericLimits<double>::Lowest();
    const double pointDistance = (destination - point.location).Length();
    for (const TerrainSplineSocket& socket : mesh.sockets) {
        const TerrainSplinePlace place = TerrainSplineConnectionPlace(point, socket);
        const Vec3d toDestination = destination - place.location;
        // 가까울수록, 앞뒤로 그쪽을 볼수록 높다.
        const double score = (pointDistance - toDestination.Length()) *
                             math::Abs(Dot(toDestination, place.rotation.Vector()));
        if (!socket.name.IsNone() && score > bestScore) {
            best = socket;
            bestScore = score;
        }
    }

    return best;
}

Result<void> ConnectNewTerrainSplineSegment(TerrainSplineNetwork& network, uint32 segment,
                                            TerrainSplineMeshSource& meshes) noexcept {
    TerrainSplineSegmentValues& values = network.segments[segment];
    const TerrainSplinePointValues& start = network.points[values.startPoint];
    const TerrainSplinePointValues& end = network.points[values.endPoint];
    auto mesh = FindSplinePointMesh(start, meshes);
    if (!mesh) {
        return Result<void>::Failure(mesh.Error());
    }

    values.startSocket = mesh.Value() == nullptr
                             ? TerrainSplineSocket{}
                             : BestTerrainSplineSocket(start, *mesh.Value(), end.location);
    mesh = FindSplinePointMesh(end, meshes);
    if (!mesh) {
        return Result<void>::Failure(mesh.Error());
    }

    values.endSocket = mesh.Value() == nullptr
                           ? TerrainSplineSocket{}
                           : BestTerrainSplineSocket(end, *mesh.Value(), start.location);
    return Result<void>::Success();
}

Result<void> ReconnectTerrainSplinePoint(TerrainSplineNetwork& network, uint32 point, bool isAll,
                                         TerrainSplineMeshSource& meshes) noexcept {
    if (!IsUsableSplineEnd(network, point)) {
        return Result<void>::Success();
    }

    const TerrainSplinePointValues& values = network.points[point];
    auto mesh = FindSplinePointMesh(values, meshes);
    if (!mesh) {
        return Result<void>::Failure(mesh.Error());
    }

    if (mesh.Value() == nullptr && values.HasMesh()) {
        return Result<void>::Success();
    }

    for (TerrainSplineSegmentValues& segment : network.segments) {
        if (segment.startPoint == point) {
            ReconnectSplineEnd(network, values, mesh.Value(), isAll,
                               SplineEndRef{segment.endPoint, segment.endSocket,
                                            segment.startSocket, segment.startTangentLength});
        }

        if (segment.endPoint == point) {
            ReconnectSplineEnd(network, values, mesh.Value(), isAll,
                               SplineEndRef{segment.startPoint, segment.startSocket,
                                            segment.endSocket, segment.endTangentLength});
        }
    }

    return Result<void>::Success();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
