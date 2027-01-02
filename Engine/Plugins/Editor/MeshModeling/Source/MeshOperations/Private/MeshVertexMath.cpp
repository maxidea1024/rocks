#include "MeshVertexMath.h"

#include <Core/Math/MathUtility.h>
#include <DynamicMesh/DynamicMesh.h>
#include <DynamicMesh/MeshAttributes.h>
#include <DynamicMesh/MeshNormals.h>

namespace rocks::mesh_vertex_math {

Result<void> ReadPositions(const DynamicMesh& mesh, Array<Vec3d>& positions) noexcept {
    positions.Clear();
    if (auto sized = positions.TryResize(mesh.VertexIdLimit()); !sized) {
        return sized;
    }

    for (const uint32 vertex : mesh.Vertices()) {
        positions[vertex] = mesh.Position(vertex);
    }

    return Result<void>::Success();
}

Result<void> WritePositions(DynamicMesh& mesh, Span<const Vec3d> positions) noexcept {
    for (const uint32 vertex : mesh.Vertices()) {
        if (mesh.SetPosition(vertex, positions[vertex]) != MeshEditStatus::Ok) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    return mesh.Attributes().Normals() != nullptr ? RecomputeNormals(mesh)
                                                  : Result<void>::Success();
}

bool AreFinite(const DynamicMesh& mesh, Span<const Vec3d> positions) noexcept {
    for (const uint32 vertex : mesh.Vertices()) {
        if (!positions[vertex].IsFinite()) {
            return false;
        }
    }

    return true;
}

Result<void> MarkBoundary(const DynamicMesh& mesh, Array<uint8>& boundary) noexcept {
    boundary.Clear();
    if (auto sized = boundary.TryResize(mesh.VertexIdLimit()); !sized) {
        return sized;
    }

    for (const uint32 edge : mesh.Edges()) {
        if (mesh.IsBoundaryEdge(edge)) {
            const MeshIndexPair ends = mesh.EdgeVertices(edge);
            boundary[ends[0]] = 1;
            boundary[ends[1]] = 1;
        }
    }

    return Result<void>::Success();
}

void ComputeNormals(const DynamicMesh& mesh, Span<const Vec3d> positions,
                    Span<Vec3d> normals) noexcept {
    for (Vec3d& normal : normals) {
        normal = Vec3d();
    }

    for (const uint32 triangle : mesh.Triangles()) {
        const MeshIndexTriple corners = mesh.TriangleVertices(triangle);
        const Vec3d points[3] = {positions[corners[0]], positions[corners[1]],
                                 positions[corners[2]]};
        // 길이가 넓이의 두 배이고, 방향은 DynamicMesh::TriangleNormal과 같다.
        const Vec3d area = Cross(points[2] - points[0], points[1] - points[0]);
        for (uint32 corner = 0; corner < 3; ++corner) {
            const Vec3d toNext = points[(corner + 1) % 3] - points[corner];
            const Vec3d toLast = points[(corner + 2) % 3] - points[corner];
            const double angle = math::Atan2(Cross(toNext, toLast).Length(), Dot(toNext, toLast));
            normals[corners[corner]] += area * angle;
        }
    }

    for (Vec3d& normal : normals) {
        const double length = normal.Length();
        normal = length > 0.0 ? normal * (1.0 / length) : Vec3d();
    }
}

Vec3d NeighborCenter(const DynamicMesh& mesh, Span<const Vec3d> positions, uint32 vertex,
                     Span<const uint8> boundary, bool boundaryOnly) noexcept {
    Vec3d sum;
    uint32 count = 0;
    for (const uint32 neighbor : mesh.VertexNeighbors(vertex)) {
        if (!boundaryOnly || boundary[neighbor] != 0) {
            sum += positions[neighbor];
            ++count;
        }
    }

    return count > 0 ? sum * (1.0 / static_cast<double>(count)) : positions[vertex];
}

double Weighted(const DynamicMesh& mesh, const MeshWeightMap& map, uint32 vertex, double atZero,
                double atOne) noexcept {
    const MeshVertexLayer* layer = mesh.Attributes().WeightLayer(map.layer);
    if (layer == nullptr) {
        return atOne;
    }

    const double weight = math::Clamp(static_cast<double>(layer->Get(vertex)), 0.0, 1.0);
    return atZero + (atOne - atZero) * weight;
}

} // namespace rocks::mesh_vertex_math
