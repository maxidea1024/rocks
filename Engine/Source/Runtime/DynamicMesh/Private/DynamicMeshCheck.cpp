#include "DynamicMeshAccess.h"

#include <Core/Containers/Array.h>
#include <DynamicMesh/DynamicMeshCheck.h>

namespace rocks {

namespace {

using MeshAccess = detail::DynamicMeshAccess;

bool Report(MeshCheckIssue& issue, MeshCheckRule rule, uint32 element) noexcept {
    issue.rule = rule;
    issue.element = element;
    return false;
}

// 번호가 가리키는 요소가 모두 있는지 먼저 본다. 이것이 맞아야 나머지를 안전하게 읽는다.
bool CheckReferences(const DynamicMesh& mesh, MeshCheckIssue& issue) noexcept {
    for (const uint32 triangle : mesh.Triangles()) {
        const MeshIndexTriple vertices = mesh.TriangleVertices(triangle);
        const MeshIndexTriple edges = mesh.TriangleEdges(triangle);
        for (uint32 side = 0; side < 3; ++side) {
            if (!mesh.IsVertex(vertices[side]) || vertices[side] == vertices[(side + 1) % 3]) {
                return Report(issue, MeshCheckRule::TriangleVertices, triangle);
            }

            if (!mesh.IsEdge(edges[side])) {
                return Report(issue, MeshCheckRule::TriangleEdges, triangle);
            }
        }
    }

    for (const uint32 edge : mesh.Edges()) {
        const MeshIndexPair vertices = mesh.EdgeVertices(edge);
        if (!mesh.IsVertex(vertices[0]) || !mesh.IsVertex(vertices[1]) ||
            vertices[0] >= vertices[1]) {
            return Report(issue, MeshCheckRule::EdgeVertices, edge);
        }

        const MeshIndexPair triangles = mesh.EdgeTriangles(edge);
        const bool hasSecond = triangles[1] != InvalidMeshId;
        if (!mesh.IsTriangle(triangles[0]) || (hasSecond && !mesh.IsTriangle(triangles[1])) ||
            triangles[0] == triangles[1]) {
            return Report(issue, MeshCheckRule::EdgeTriangles, edge);
        }
    }

    return true;
}

// 삼각형과 모서리가 서로를 가리키는지 본다.
bool CheckSides(const DynamicMesh& mesh, MeshCheckIssue& issue) noexcept {
    for (const uint32 triangle : mesh.Triangles()) {
        const MeshIndexTriple vertices = mesh.TriangleVertices(triangle);
        const MeshIndexTriple edges = mesh.TriangleEdges(triangle);
        for (uint32 side = 0; side < 3; ++side) {
            const MeshIndexPair ends = mesh.EdgeVertices(edges[side]);
            if (!ends.Contains(vertices[side]) || !ends.Contains(vertices[(side + 1) % 3]) ||
                !mesh.EdgeTriangles(edges[side]).Contains(triangle)) {
                return Report(issue, MeshCheckRule::TriangleEdges, triangle);
            }
        }
    }

    for (const uint32 edge : mesh.Edges()) {
        for (const uint32 triangle : mesh.EdgeTriangles(edge).ids) {
            if (triangle != InvalidMeshId && !mesh.TriangleEdges(triangle).Contains(edge)) {
                return Report(issue, MeshCheckRule::EdgeTriangles, edge);
            }
        }
    }

    return true;
}

// vertex가 모서리의 첫째 정점이면 0, 둘째면 1이다.
uint32 SideOf(const MeshIndexPair& vertices, uint32 vertex) noexcept {
    return vertices[0] == vertex ? 0 : 1;
}

// 정점의 고리를 적힌 개수만큼 돌아 제자리로 오는지 본다. 끊긴 고리에서도 끝난다.
bool IsRingSound(const DynamicMesh& mesh, uint32 vertex) noexcept {
    const auto& edges = MeshAccess::Edges(mesh);
    const auto& item = MeshAccess::Vertices(mesh)[vertex];
    if (item.firstEdge == InvalidMeshId || item.edgeCount == 0) {
        return item.firstEdge == InvalidMeshId && item.edgeCount == 0;
    }

    uint32 current = item.firstEdge;
    for (uint32 step = 0; step < item.edgeCount; ++step) {
        if (!mesh.IsEdge(current) || !edges[current].vertices.Contains(vertex)) {
            return false;
        }

        const auto& edge = edges[current];
        const uint32 next = edge.next[SideOf(edge.vertices, vertex)];
        if (!mesh.IsEdge(next) || !edges[next].vertices.Contains(vertex) ||
            edges[next].previous[SideOf(edges[next].vertices, vertex)] != current ||
            (next == item.firstEdge && step + 1 != item.edgeCount)) {
            return false;
        }

        current = next;
    }

    return current == item.firstEdge;
}

// 두 정점 가운데 한쪽 고리에 들지 않은 모서리를 찾아 알린다. 고리마다 온전해야 한다.
Result<bool> ReportMissingRingEdge(const DynamicMesh& mesh, MeshCheckIssue& issue) noexcept {
    // 모서리마다 고리에서 만난 쪽의 비트다.
    Array<uint8> sides(mesh.GetAllocator());
    if (auto resized = sides.TryResize(mesh.EdgeIdLimit()); !resized) {
        return Result<bool>::Failure(resized.Error());
    }

    for (const uint32 vertex : mesh.Vertices()) {
        for (const uint32 edge : mesh.VertexEdges(vertex)) {
            const uint32 side = SideOf(mesh.EdgeVertices(edge), vertex);
            sides[edge] = static_cast<uint8>(sides[edge] | (1u << side));
        }
    }

    for (const uint32 edge : mesh.Edges()) {
        for (uint32 side = 0; side < 2; ++side) {
            if ((sides[edge] & (1u << side)) == 0) {
                return Result<bool>::Success(
                    Report(issue, MeshCheckRule::EdgeRing, mesh.EdgeVertices(edge)[side]));
            }
        }
    }

    // 모두 만났으면 고리의 합이 맞으므로 여기 오지 않는다.
    return Result<bool>::Success(true);
}

Result<bool> CheckVertices(const DynamicMesh& mesh, MeshCheckIssue& issue) noexcept {
    Array<uint32> uses(mesh.GetAllocator());
    if (auto resized = uses.TryResize(mesh.VertexIdLimit()); !resized) {
        return Result<bool>::Failure(resized.Error());
    }

    for (const uint32 triangle : mesh.Triangles()) {
        for (const uint32 vertex : mesh.TriangleVertices(triangle).ids) {
            ++uses[vertex];
        }
    }

    uint64 ringEdges = 0;
    for (const uint32 vertex : mesh.Vertices()) {
        if (!mesh.Position(vertex).IsFinite()) {
            return Result<bool>::Success(Report(issue, MeshCheckRule::Position, vertex));
        }

        if (!IsRingSound(mesh, vertex)) {
            return Result<bool>::Success(Report(issue, MeshCheckRule::EdgeRing, vertex));
        }

        if (mesh.VertexTriangleCount(vertex) != uses[vertex]) {
            return Result<bool>::Success(Report(issue, MeshCheckRule::TriangleCount, vertex));
        }

        ringEdges += mesh.VertexEdgeCount(vertex);
    }

    // 고리마다 맞아도, 두 정점 가운데 한쪽 고리에 들지 않은 모서리가 있을 수 있다.
    return ringEdges == uint64{mesh.EdgeCount()} * 2 ? Result<bool>::Success(true)
                                                     : ReportMissingRingEdge(mesh, issue);
}

// 두 정점을 잇는 모서리가 하나뿐인지 본다. 고리가 모두 온전해야 한다.
Result<bool> CheckDuplicateEdges(const DynamicMesh& mesh, MeshCheckIssue& issue) noexcept {
    // 정점마다, 그 정점으로 가는 모서리를 본 마지막 정점이다. 정점 번호는 1을 더해 담는다. 0은 아직
    // 보지 않은 것이다.
    Array<uint32> seenFrom(mesh.GetAllocator());
    if (auto resized = seenFrom.TryResize(mesh.VertexIdLimit()); !resized) {
        return Result<bool>::Failure(resized.Error());
    }

    for (const uint32 vertex : mesh.Vertices()) {
        for (const uint32 edge : mesh.VertexEdges(vertex)) {
            const MeshIndexPair vertices = mesh.EdgeVertices(edge);
            uint32& seen = seenFrom[vertices[1 - SideOf(vertices, vertex)]];
            if (seen == vertex + 1) {
                return Result<bool>::Success(Report(issue, MeshCheckRule::DuplicateEdge, edge));
            }

            seen = vertex + 1;
        }
    }

    return Result<bool>::Success(true);
}

// 두 삼각형이 모서리를 같은 방향으로 지나면 서로 반대로 도는 것이다.
bool IsOrientationMatched(const DynamicMesh& mesh, uint32 edge) noexcept {
    const MeshIndexPair triangles = mesh.EdgeTriangles(edge);
    if (triangles[1] == InvalidMeshId) {
        return true;
    }

    uint32 starts[2];
    for (uint32 side = 0; side < 2; ++side) {
        const uint32 slot = mesh.TriangleEdges(triangles[side]).IndexOf(edge);
        starts[side] = mesh.TriangleVertices(triangles[side])[slot];
    }

    return starts[0] != starts[1];
}

// 코너 값 층 하나를 본다. uses는 작업 배열이다.
Result<bool> CheckOverlay(const DynamicMesh& mesh, const MeshOverlayBase& overlay,
                          Array<uint32>& uses, MeshCheckIssue& issue) noexcept {
    uses.Clear();
    if (auto resized = uses.TryResize(overlay.ElementIdLimit()); !resized) {
        return Result<bool>::Failure(resized.Error());
    }

    // 끝 번호 밖에 남은 값은 다음에 더하는 삼각형의 값이 되므로 함께 본다.
    const uint32 limit = detail::DynamicMeshAccess::Corners(overlay).Size();
    for (uint32 triangle = 0; triangle < limit; ++triangle) {
        const MeshIndexTriple elements = overlay.TriangleElements(triangle);
        if (elements == MeshIndexTriple{}) {
            continue;
        }

        if (!mesh.IsTriangle(triangle)) {
            return Result<bool>::Success(Report(issue, MeshCheckRule::LayerCorners, triangle));
        }

        const MeshIndexTriple vertices = mesh.TriangleVertices(triangle);
        for (uint32 corner = 0; corner < 3; ++corner) {
            const uint32 element = elements[corner];
            if (!overlay.IsElement(element) || overlay.ElementVertex(element) != vertices[corner]) {
                return Result<bool>::Success(Report(issue, MeshCheckRule::LayerCorners, triangle));
            }

            ++uses[element];
        }
    }

    for (const uint32 element : overlay.Elements()) {
        const bool used = overlay.ElementVertex(element) != InvalidMeshId;
        if (overlay.ElementUseCount(element) != uses[element] || used != (uses[element] != 0)) {
            return Result<bool>::Success(Report(issue, MeshCheckRule::LayerElements, element));
        }
    }

    return Result<bool>::Success(true);
}

Result<bool> CheckAttributes(const DynamicMesh& mesh, MeshCheckIssue& issue) noexcept {
    const MeshAttributes& attributes = mesh.Attributes();
    Array<uint32> uses(mesh.GetAllocator());
    for (uint32 layer = 0; layer < attributes.UvLayerCount(); ++layer) {
        auto checked = CheckOverlay(mesh, *attributes.UvLayer(layer), uses, issue);
        if (!checked || !checked.Value()) {
            return checked;
        }
    }

    const MeshOverlayBase* const others[] = {attributes.Normals(), attributes.Tangents(),
                                             attributes.Colors()};
    for (const MeshOverlayBase* const overlay : others) {
        if (overlay == nullptr) {
            continue;
        }

        auto checked = CheckOverlay(mesh, *overlay, uses, issue);
        if (!checked || !checked.Value()) {
            return checked;
        }
    }

    return Result<bool>::Success(true);
}

bool CheckShape(const DynamicMesh& mesh, const MeshCheckOptions& options,
                MeshCheckIssue& issue) noexcept {
    if (!options.allowBowties) {
        for (const uint32 vertex : mesh.Vertices()) {
            if (mesh.IsBowtieVertex(vertex)) {
                return Report(issue, MeshCheckRule::Bowtie, vertex);
            }
        }
    }

    if (!options.allowOppositeOrientation) {
        for (const uint32 edge : mesh.Edges()) {
            if (!IsOrientationMatched(mesh, edge)) {
                return Report(issue, MeshCheckRule::Orientation, edge);
            }
        }
    }

    return true;
}

} // namespace

Result<bool> CheckMesh(const DynamicMesh& mesh, const MeshCheckOptions& options,
                       MeshCheckIssue& issue) noexcept {
    issue = MeshCheckIssue{};
    if (!CheckReferences(mesh, issue) || !CheckSides(mesh, issue)) {
        return Result<bool>::Success(false);
    }

    auto vertices = CheckVertices(mesh, issue);
    if (!vertices || !vertices.Value()) {
        return vertices;
    }

    auto edges = CheckDuplicateEdges(mesh, issue);
    if (!edges || !edges.Value()) {
        return edges;
    }

    auto attributes = CheckAttributes(mesh, issue);
    if (!attributes || !attributes.Value()) {
        return attributes;
    }

    return Result<bool>::Success(CheckShape(mesh, options, issue));
}

} // namespace rocks
