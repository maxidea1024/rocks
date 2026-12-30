#include "MeshEdgePicking.h"

#include <Core/Math/Intersection.h>
#include <Core/Math/MathUtility.h>

namespace rocks::editor {

namespace mesh_edge_picking_file {

namespace {

constexpr usize EdgesPerTriangle = 3;
// 변을 찾을 광선의 길이다(cm). 선분끼리의 거리 식을 쓰려고 끝을 둔다.
constexpr double PickRayLength = 1.0e7;
// 같은 자리로 보는 축마다의 차이다(cm — UE KINDA_SMALL_NUMBER).
constexpr float SamePointTolerance = 1.0e-4f;

bool SamePoint(const Vec3& a, const Vec3& b) noexcept {
    return (a - b).MaxAbsComponent() <= SamePointTolerance;
}

// 두 변의 거리가 이만큼(cm) 안이면 같다고 보고 눈에 가까운 것을 고른다.
constexpr double SameDistance = 1.0e-4;

// 삼각형의 앞이 보이는지다. 옆으로 서서 선으로만 보이면 거짓이다. 엔진 메시는 앞에서 볼 때 Cross(b
// − a, c − a)가 안쪽을 본다.
bool FacesViewer(const Vec3d& a, const Vec3d& b, const Vec3d& c,
                 const MeshEdgePickRay& ray) noexcept {
    const Vec3d inward = Cross(b - a, c - a);
    const Vec3d toward = ray.perspective ? a - ray.eye : ray.ray.direction;
    return Dot(inward, toward) > 0.0;
}

struct EdgeSpot {
    Vec3 a{};
    Vec3 b{};
};

bool SameSpot(const EdgeSpot& left, const EdgeSpot& right) noexcept {
    return (SamePoint(left.a, right.a) && SamePoint(left.b, right.b)) ||
           (SamePoint(left.a, right.b) && SamePoint(left.b, right.a));
}

} // namespace

} // namespace mesh_edge_picking_file

using namespace mesh_edge_picking_file;

Result<void> FindMeshEdges(const MeshDrawGeometry& geometry, Span<const bool> twoSided,
                           const MeshEdgePickRay& ray, Array<MeshEdge>& out) noexcept {
    out.Clear();
    const Segment<double> line{ray.ray.origin, ray.ray.origin + ray.ray.direction * PickRayLength};
    const Span<const Vec3> positions = geometry.positions.View();
    const Span<const uint32> triangles = geometry.triangles.View();
    double nearest = MeshEdgePickDistance;
    // 고른 변까지 광선을 따라 잰 깊이다(광선 길이의 비).
    double depth = 1.0;
    bool found = false;
    EdgeSpot spot;
    for (usize section = 0; section < geometry.sections.Size(); ++section) {
        const bool bothSides = section < twoSided.Size() && twoSided[section];
        const usize first = usize{geometry.sections[section].firstTriangle} * EdgesPerTriangle;
        const usize count = usize{geometry.sections[section].triangleCount} * EdgesPerTriangle;
        for (usize at = first; at < first + count; at += EdgesPerTriangle) {
            const Vec3 corners[] = {positions[triangles[at]], positions[triangles[at + 1]],
                                    positions[triangles[at + 2]]};
            if (!bothSides &&
                !FacesViewer(Vec3d(corners[0]), Vec3d(corners[1]), Vec3d(corners[2]), ray)) {
                continue;
            }

            for (usize corner = 0; corner < EdgesPerTriangle; ++corner) {
                const EdgeSpot edge{corners[corner], corners[(corner + 1) % EdgesPerTriangle]};
                if (SamePoint(edge.a, edge.b)) {
                    continue;
                }

                const auto closest =
                    TryClosestPoints(line, Segment<double>{Vec3d(edge.a), Vec3d(edge.b)});
                const double limit = nearest + SameDistance;
                if (!closest || closest.Value().distanceSquared > limit * limit) {
                    continue;
                }

                const double distance = math::Sqrt(closest.Value().distanceSquared);
                const bool closer = distance < nearest - SameDistance;
                if (distance > MeshEdgePickDistance ||
                    (found && !closer && closest.Value().s >= depth)) {
                    continue;
                }

                nearest = distance;
                depth = closest.Value().s;
                spot = edge;
                found = true;
            }
        }
    }

    if (!found) {
        return Result<void>::Success();
    }

    // 이음새에서는 자리가 같은 변이 여럿이다. 번호 짝마다 하나씩 모은다.
    for (usize at = 0; at + EdgesPerTriangle <= triangles.Size(); at += EdgesPerTriangle) {
        for (usize corner = 0; corner < EdgesPerTriangle; ++corner) {
            const uint32 a = triangles[at + corner];
            const uint32 b = triangles[at + (corner + 1) % EdgesPerTriangle];
            if (a == b || !SameSpot(spot, {positions[a], positions[b]})) {
                continue;
            }

            const MeshEdge edge{.a = a < b ? a : b, .b = a < b ? b : a};
            bool known = false;
            for (const MeshEdge& listed : out) {
                known = known || listed == edge;
            }

            if (!known) {
                if (auto added = out.TryPushBack(edge); !added) {
                    out.Clear();
                    return added;
                }
            }
        }
    }

    return Result<void>::Success();
}

bool MeshEdgeSelection::Contains(const MeshEdge& edge) const noexcept {
    for (const MeshEdge& selected : edges_) {
        if (selected == edge) {
            return true;
        }
    }

    return false;
}

Result<void> MeshEdgeSelection::Add(Span<const MeshEdge> edges) noexcept {
    // 자리를 먼저 잡으므로 실패하면 그대로다.
    if (auto reserved = edges_.TryReserve(edges_.Size() + edges.Size()); !reserved) {
        return reserved;
    }

    for (const MeshEdge& edge : edges) {
        if (!Contains(edge)) {
            (void)edges_.TryPushBack(edge);
        }
    }

    return Result<void>::Success();
}

Result<void> MeshEdgeSelection::Toggle(Span<const MeshEdge> edges) noexcept {
    if (edges.IsEmpty() || !Contains(edges[0])) {
        return Add(edges);
    }

    for (const MeshEdge& edge : edges) {
        for (usize index = edges_.Size(); index > 0; --index) {
            if (edges_[index - 1] == edge) {
                (void)edges_.TryRemoveAt(index - 1);
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor
