#include <Core/Containers/BitArray.h>
#include <DynamicMesh/DynamicMesh.h>
#include <DynamicMesh/MeshAttributes.h>
#include <MeshOperations/MeshGroupEdges.h>

namespace rocks {

namespace mesh_group_edges_file {

// 묶음으로 나뉜 메시를 읽는다.
class GroupReader {
public:
    explicit GroupReader(const DynamicMesh& mesh) noexcept
        : mesh_(mesh), layer_(mesh.Attributes().GroupLayer(0)) {
    }

    uint32 GroupOf(uint32 triangle) const noexcept {
        return layer_ != nullptr ? layer_->Get(triangle) : 0;
    }
    bool Divides(uint32 edge) const noexcept {
        const MeshIndexPair sides = mesh_.EdgeTriangles(edge);
        return sides[1] != InvalidMeshId && GroupOf(sides[0]) != GroupOf(sides[1]);
    }
    bool IsLine(uint32 edge) const noexcept {
        return mesh_.IsBoundaryEdge(edge) || Divides(edge);
    }

    // edge를 따라 vertex에 왔을 때 이어 갈 모서리다. 멈추면 InvalidMeshId다.
    uint32 Next(uint32 edge, uint32 vertex) const noexcept {
        uint32 lines = 0;
        uint32 next = InvalidMeshId;
        uint32 rims = 0;
        uint32 rim = InvalidMeshId;
        for (const uint32 other : mesh_.VertexEdges(vertex)) {
            if (other == edge || !IsLine(other)) {
                continue;
            }

            ++lines;
            next = other;
            if (mesh_.IsBoundaryEdge(other)) {
                ++rims;
                rim = other;
            }
        }

        if (lines <= 1) {
            return next;
        }

        if (mesh_.IsBoundaryEdge(edge)) {
            return rims == 1 ? rim : InvalidMeshId;
        }

        return mesh_.IsBoundaryVertex(vertex) || !HasFourGroups(vertex) ? InvalidMeshId
                                                                        : Opposite(edge, vertex);
    }

private:
    bool HasFourGroups(uint32 vertex) const noexcept {
        uint32 groups[4] = {};
        uint32 count = 0;
        for (const uint32 triangle : mesh_.VertexTriangles(vertex)) {
            const uint32 group = GroupOf(triangle);
            uint32 at = 0;
            while (at < count && groups[at] != group) {
                ++at;
            }

            if (at < count) {
                continue;
            }

            if (count == 4) {
                return false;
            }

            groups[count++] = group;
        }

        return count == 4;
    }

    // edge와 묶음을 하나도 나눠 쓰지 않는 경계다.
    uint32 Opposite(uint32 edge, uint32 vertex) const noexcept {
        const MeshIndexPair mine = mesh_.EdgeTriangles(edge);
        const uint32 left = GroupOf(mine[0]);
        const uint32 right = GroupOf(mine[1]);
        for (const uint32 other : mesh_.VertexEdges(vertex)) {
            if (other == edge || !Divides(other)) {
                continue;
            }

            const MeshIndexPair sides = mesh_.EdgeTriangles(other);
            const uint32 first = GroupOf(sides[0]);
            const uint32 second = GroupOf(sides[1]);
            if (first != left && first != right && second != left && second != right) {
                return other;
            }
        }

        return InvalidMeshId;
    }

    const DynamicMesh& mesh_;
    const MeshTriangleLayer* layer_;
};

} // namespace mesh_group_edges_file

using namespace mesh_group_edges_file;

Result<void> CollectGroupEdges(const DynamicMesh& mesh, Array<uint32>& edges) noexcept {
    edges.Clear();
    const GroupReader groups(mesh);
    for (const uint32 edge : mesh.Edges()) {
        if (groups.Divides(edge)) {
            if (auto added = edges.TryPushBack(edge); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> CollectGroupEdgeLoop(const DynamicMesh& mesh, uint32 edge,
                                  Array<uint32>& edges) noexcept {
    edges.Clear();
    const GroupReader groups(mesh);
    if (!mesh.IsEdge(edge) || !groups.IsLine(edge)) {
        return Result<void>::Success();
    }

    BitArray visited(edges.GetAllocator());
    Result<void> made = visited.TryResize(mesh.EdgeIdLimit());
    if (made) {
        made = edges.TryPushBack(edge);
    }

    if (!made) {
        return made;
    }

    visited[edge] = true;
    const MeshIndexPair ends = mesh.EdgeVertices(edge);
    for (uint32 side = 0; side < 2; ++side) {
        uint32 vertex = ends[side];
        uint32 next = groups.Next(edge, vertex);
        while (next != InvalidMeshId && !visited[next]) {
            visited[next] = true;
            if (auto added = edges.TryPushBack(next); !added) {
                return added;
            }

            vertex = mesh.OtherVertex(next, vertex);
            next = groups.Next(next, vertex);
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
