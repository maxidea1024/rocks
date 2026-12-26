#include <Core/Math/MathUtility.h>
#include <DynamicMesh/DynamicMesh.h>

namespace rocks {

namespace {

// triangle에서 vertex에 닿는 두 모서리 가운데 edge가 아닌 쪽이다.
uint32 OtherSpoke(const DynamicMesh& mesh, uint32 triangle, uint32 vertex, uint32 edge) noexcept {
    const uint32 corner = mesh.TriangleVertices(triangle).IndexOf(vertex);
    const MeshIndexTriple edges = mesh.TriangleEdges(triangle);
    const uint32 leaving = edges[corner];
    return leaving == edge ? edges[(corner + 2) % 3] : leaving;
}

struct FanWalk {
    uint32 count = 0;
    // 마지막으로 넘으려던 모서리다. 닫힌 묶음이면 시작 모서리다.
    uint32 lastEdge = InvalidMeshId;
    bool closed = false;
};

// vertex 둘레를 edge에서 시작해 한 묶음의 끝까지 돌며 visit(삼각형)을 부른다. edge가 경계가
// 아니면 묶음이 닫혀 있을 때만 모두 지난다.
template <typename Visit>
FanWalk WalkFan(const DynamicMesh& mesh, uint32 vertex, uint32 edge, Visit&& visit) noexcept {
    FanWalk walk;
    const uint32 start = mesh.EdgeTriangles(edge)[0];
    uint32 triangle = start;
    walk.lastEdge = edge;
    while (triangle != InvalidMeshId) {
        visit(triangle);
        ++walk.count;
        walk.lastEdge = OtherSpoke(mesh, triangle, vertex, walk.lastEdge);
        triangle = mesh.OtherTriangle(walk.lastEdge, triangle);
        if (triangle == start) {
            walk.closed = true;
            break;
        }
    }

    return walk;
}

} // namespace

bool DynamicMesh::IsCompact() const noexcept {
    return vertices_.Size() == vertices_.MaxIndex() && edges_.Size() == edges_.MaxIndex() &&
           triangles_.Size() == triangles_.MaxIndex();
}

uint32 DynamicMesh::FindEdge(uint32 vertexA, uint32 vertexB) const noexcept {
    if (!IsVertex(vertexA) || !IsVertex(vertexB) || vertexA == vertexB) {
        return InvalidMeshId;
    }

    const bool fromA = VertexEdgeCount(vertexA) <= VertexEdgeCount(vertexB);
    const uint32 from = fromA ? vertexA : vertexB;
    const uint32 to = fromA ? vertexB : vertexA;
    for (const uint32 edge : VertexEdges(from)) {
        if (OtherVertex(edge, from) == to) {
            return edge;
        }
    }

    return InvalidMeshId;
}

uint32 DynamicMesh::FindTriangle(uint32 vertexA, uint32 vertexB, uint32 vertexC) const noexcept {
    const uint32 edge = FindEdge(vertexA, vertexB);
    if (edge == InvalidMeshId) {
        return InvalidMeshId;
    }

    for (const uint32 triangle : EdgeTriangles(edge).ids) {
        if (triangle != InvalidMeshId && OpposingVertex(edge, triangle) == vertexC) {
            return triangle;
        }
    }

    return InvalidMeshId;
}

uint32 DynamicMesh::OpposingVertex(uint32 edge, uint32 triangle) const noexcept {
    const Triangle& item = triangles_[triangle];
    const uint32 side = item.edges.IndexOf(edge);
    return side == 3 ? InvalidMeshId : item.vertices[(side + 2) % 3];
}

bool DynamicMesh::IsBoundaryVertex(uint32 vertex) const noexcept {
    for (const uint32 edge : VertexEdges(vertex)) {
        if (IsBoundaryEdge(edge)) {
            return true;
        }
    }

    return false;
}

bool DynamicMesh::IsBoundaryTriangle(uint32 triangle) const noexcept {
    for (const uint32 edge : TriangleEdges(triangle).ids) {
        if (IsBoundaryEdge(edge)) {
            return true;
        }
    }

    return false;
}

bool DynamicMesh::IsBowtieVertex(uint32 vertex) const noexcept {
    uint32 start = vertices_[vertex].firstEdge;
    if (start == InvalidMeshId) {
        return false;
    }

    for (const uint32 edge : VertexEdges(vertex)) {
        if (IsBoundaryEdge(edge)) {
            start = edge;
            break;
        }
    }

    return WalkFan(*this, vertex, start, [](uint32) noexcept {}).count !=
           VertexTriangleCount(vertex);
}

bool DynamicMesh::IsClosed() const noexcept {
    for (const Edge& edge : edges_) {
        if (edge.triangles[1] == InvalidMeshId) {
            return false;
        }
    }

    return TriangleCount() != 0;
}

Result<void> DynamicMesh::VertexFans(uint32 vertex, Array<uint32>& triangles,
                                     Array<MeshFan>& fans) const noexcept {
    triangles.Clear();
    fans.Clear();
    const uint32 total = VertexTriangleCount(vertex);
    // 묶음의 수는 삼각형의 수를 넘지 않는다. 자리를 앞에서 잡았으므로 아래에서는 실패하지 않는다.
    if (auto reserved = triangles.TryEnsureCapacity(total); !reserved) {
        return reserved;
    }

    if (auto reserved = fans.TryEnsureCapacity(total); !reserved) {
        return reserved;
    }

    const auto add = [&](uint32 edge) noexcept {
        MeshFan fan;
        fan.first = static_cast<uint32>(triangles.Size());
        const FanWalk walk = WalkFan(*this, vertex, edge, [&](uint32 triangle) noexcept {
            (void)triangles.TryPushBack(triangle);
        });
        fan.count = walk.count;
        fan.closed = walk.closed;
        (void)fans.TryPushBack(fan);
    };

    // 열린 묶음에는 끝 모서리가 둘이다. 번호가 작은 쪽에서만 시작한다.
    for (const uint32 edge : VertexEdges(vertex)) {
        if (IsBoundaryEdge(edge) &&
            edge < WalkFan(*this, vertex, edge, [](uint32) noexcept {}).lastEdge) {
            add(edge);
        }
    }

    for (const uint32 edge : VertexEdges(vertex)) {
        if (triangles.Size() == total) {
            break;
        }

        if (!IsBoundaryEdge(edge) && !triangles.Contains(EdgeTriangles(edge)[0])) {
            add(edge);
        }
    }

    return Result<void>::Success();
}

void DynamicMesh::TrianglePositions(uint32 triangle, Vec3d (&positions)[3]) const noexcept {
    const MeshIndexTriple corners = TriangleVertices(triangle);
    for (uint32 corner = 0; corner < 3; ++corner) {
        positions[corner] = Position(corners[corner]);
    }
}

Vec3d DynamicMesh::TriangleNormal(uint32 triangle) const noexcept {
    const MeshIndexTriple corners = TriangleVertices(triangle);
    const Vec3d& a = Position(corners[0]);
    return Cross(Position(corners[2]) - a, Position(corners[1]) - a).NormalizedOr(Vec3d());
}

double DynamicMesh::TriangleArea(uint32 triangle) const noexcept {
    const MeshIndexTriple corners = TriangleVertices(triangle);
    const Vec3d& a = Position(corners[0]);
    return 0.5 * Cross(Position(corners[2]) - a, Position(corners[1]) - a).Length();
}

Vec3d DynamicMesh::TriangleCentroid(uint32 triangle) const noexcept {
    const MeshIndexTriple corners = TriangleVertices(triangle);
    return (Position(corners[0]) + Position(corners[1]) + Position(corners[2])) / 3.0;
}

Box<double> DynamicMesh::Bounds() const noexcept {
    Box<double> bounds = Box<double>::Empty();
    for (const Vertex& vertex : vertices_) {
        bounds = bounds.ExpandedToInclude(vertex.position);
    }

    return bounds;
}

} // namespace rocks
