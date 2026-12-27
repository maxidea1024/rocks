#include "DynamicMeshStorage.h"

#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <DynamicMesh/DynamicMesh.h>

namespace rocks {

namespace {

// 무게의 합이 1에서 벗어날 수 있는 폭이다.
constexpr double WeightSumTolerance = 1.0e-6;

bool IsWeight(double value) noexcept {
    return math::IsFinite(value) && value >= 0.0 && value <= 1.0;
}

} // namespace

MeshEditStatus DynamicMesh::SplitEdge(uint32 edge, double t, MeshEdgeSplit& split) noexcept {
    if (!IsEdge(edge)) {
        return MeshEditStatus::NotAnEdge;
    }

    if (!IsWeight(t)) {
        return MeshEditStatus::InvalidValue;
    }

    MeshEdgeSplit result;
    result.edge = edge;
    result.vertices = edges_[edge].vertices;
    result.triangles = edges_[edge].triangles;
    result.t = t;
    const uint32 sideCount = result.triangles[1] == InvalidMeshId ? 1 : 2;
    for (uint32 side = 0; side < sideCount; ++side) {
        result.opposingVertices[side] = OpposingVertex(edge, result.triangles[side]);
    }

    if (sideCount == 2 && result.opposingVertices[0] == result.opposingVertices[1]) {
        return MeshEditStatus::InvalidNeighborhood;
    }

    if (const MeshEditStatus reserved = ReserveMore(1, 1 + sideCount, sideCount);
        reserved != MeshEditStatus::Ok) {
        return reserved;
    }

    // 이음매면 양쪽에 원소를 하나씩 만든다.
    if (const MeshEditStatus reserved = attributes_.ReserveElements(sideCount);
        reserved != MeshEditStatus::Ok) {
        return reserved;
    }

    const uint32 a = result.vertices[0];
    const uint32 b = result.vertices[1];
    Vertex middle;
    middle.position = Lerp(vertices_[a].position, vertices_[b].position, t);
    const uint32 f = detail::AddReserved(vertices_, middle);
    result.newVertex = f;
    ReplaceEdgeVertex(edge, b, f);
    result.newEdge = CreateEdge(f, b);
    for (uint32 side = 0; side < sideCount; ++side) {
        const uint32 front = result.triangles[side];
        const uint32 opposing = result.opposingVertices[side];
        const Triangle before = triangles_[front];
        const uint32 slotA = before.vertices.IndexOf(a);
        const uint32 slotB = before.vertices.IndexOf(b);
        // 정점 건너편의 모서리다. a의 건너편이 b와 opposing을 잇는다.
        const uint32 edgeSlotB = (slotA + 1) % 3;
        const uint32 edgeSlotA = (slotB + 1) % 3;
        const uint32 spoke = CreateEdge(f, opposing);

        Triangle back = before;
        back.vertices[slotA] = f;
        back.edges[before.edges.IndexOf(edge)] = result.newEdge;
        back.edges[edgeSlotA] = spoke;
        const uint32 added = detail::AddReserved(triangles_, back);
        triangles_[front].vertices[slotB] = f;
        triangles_[front].edges[edgeSlotB] = spoke;

        ReplaceEdgeTriangle(before.edges[edgeSlotB], front, added);
        AddEdgeTriangle(result.newEdge, added);
        AddEdgeTriangle(spoke, front);
        AddEdgeTriangle(spoke, added);
        vertices_[f].triangleCount += 2;
        ++vertices_[opposing].triangleCount;
        result.newTriangles[side] = added;
        result.newSpokes[side] = spoke;
    }

    attributes_.OnSplitEdge(result);
    MarkTopologyChanged();
    split = result;
    return MeshEditStatus::Ok;
}

MeshEditStatus DynamicMesh::FlipEdge(uint32 edge, MeshEdgeFlip& flip) noexcept {
    if (!IsEdge(edge)) {
        return MeshEditStatus::NotAnEdge;
    }

    if (IsBoundaryEdge(edge)) {
        return MeshEditStatus::IsBoundaryEdge;
    }

    const MeshIndexPair sides = edges_[edge].triangles;
    const Triangle first = triangles_[sides[0]];
    const Triangle second = triangles_[sides[1]];
    const uint32 slot0 = first.edges.IndexOf(edge);
    const uint32 slot1 = second.edges.IndexOf(edge);
    // first는 [a, b, c], second는 [b, a, d]의 차례로 돈다.
    const uint32 a = first.vertices[slot0];
    const uint32 b = first.vertices[(slot0 + 1) % 3];
    const uint32 c = first.vertices[(slot0 + 2) % 3];
    const uint32 d = second.vertices[(slot1 + 2) % 3];
    if (c == d) {
        return MeshEditStatus::InvalidNeighborhood;
    }

    if (second.vertices[slot1] != b) {
        return MeshEditStatus::OrientationMismatch;
    }

    if (FindEdge(c, d) != InvalidMeshId) {
        return MeshEditStatus::EdgeExists;
    }

    if (!attributes_.CanFlip(edge)) {
        return MeshEditStatus::AttributeSeam;
    }

    const uint32 edgeBc = first.edges[(slot0 + 1) % 3];
    const uint32 edgeCa = first.edges[(slot0 + 2) % 3];
    const uint32 edgeAd = second.edges[(slot1 + 1) % 3];
    const uint32 edgeDb = second.edges[(slot1 + 2) % 3];
    ReplaceEdgeVertex(edge, a, c);
    ReplaceEdgeVertex(edge, b, d);
    triangles_[sides[0]] = Triangle{{{c, d, b}}, {{edge, edgeDb, edgeBc}}};
    triangles_[sides[1]] = Triangle{{{d, c, a}}, {{edge, edgeCa, edgeAd}}};
    ReplaceEdgeTriangle(edgeCa, sides[0], sides[1]);
    ReplaceEdgeTriangle(edgeDb, sides[1], sides[0]);
    --vertices_[a].triangleCount;
    --vertices_[b].triangleCount;
    ++vertices_[c].triangleCount;
    ++vertices_[d].triangleCount;

    flip.edge = edge;
    flip.oldVertices = {{a, b}};
    flip.newVertices = {{c, d}};
    flip.triangles = sides;
    attributes_.OnFlipEdge(flip);
    MarkTopologyChanged();
    return MeshEditStatus::Ok;
}

MeshEditStatus DynamicMesh::PokeTriangle(uint32 triangle, const Vec3d& weights,
                                         MeshTrianglePoke& poke) noexcept {
    if (!IsTriangle(triangle)) {
        return MeshEditStatus::NotATriangle;
    }

    if (!IsWeight(weights.x) || !IsWeight(weights.y) || !IsWeight(weights.z) ||
        math::Abs(weights.x + weights.y + weights.z - 1.0) > WeightSumTolerance) {
        return MeshEditStatus::InvalidValue;
    }

    // 자리를 늘리면 weights가 가리키는 값이 옮겨 갈 수 있어 먼저 베낀다. 합의 오차는 없앤다.
    const Vec3d normalized = weights * (1.0 / (weights.x + weights.y + weights.z));
    if (const MeshEditStatus reserved = ReserveMore(1, 3, 2); reserved != MeshEditStatus::Ok) {
        return reserved;
    }

    if (const MeshEditStatus reserved = attributes_.ReserveElements(1);
        reserved != MeshEditStatus::Ok) {
        return reserved;
    }

    const Triangle before = triangles_[triangle];
    MeshTrianglePoke result;
    result.triangle = triangle;
    result.vertices = before.vertices;
    result.weights = normalized;
    Vertex center;
    // 첫 정점에서 잰 차이로 더해야 원점에서 먼 메시에서도 자리가 밀리지 않는다.
    const Vec3d& origin = vertices_[before.vertices[0]].position;
    center.position = origin + (vertices_[before.vertices[1]].position - origin) * normalized.y +
                      (vertices_[before.vertices[2]].position - origin) * normalized.z;
    center.triangleCount = 3;
    result.newVertex = detail::AddReserved(vertices_, center);
    for (uint32 corner = 0; corner < 3; ++corner) {
        result.newEdges[corner] = CreateEdge(before.vertices[corner], result.newVertex);
        ++vertices_[before.vertices[corner]].triangleCount;
    }

    // side번 조각은 원래 삼각형의 side번 모서리와 새 정점을 잇는다.
    uint32 pieces[3] = {triangle, InvalidMeshId, InvalidMeshId};
    for (uint32 side = 0; side < 3; ++side) {
        const uint32 next = (side + 1) % 3;
        const Triangle piece{{{before.vertices[side], before.vertices[next], result.newVertex}},
                             {{before.edges[side], result.newEdges[next], result.newEdges[side]}}};
        if (side == 0) {
            triangles_[triangle] = piece;
        } else {
            pieces[side] = detail::AddReserved(triangles_, piece);
            result.newTriangles[side - 1] = pieces[side];
            ReplaceEdgeTriangle(before.edges[side], triangle, pieces[side]);
        }

        AddEdgeTriangle(result.newEdges[side], pieces[side]);
        AddEdgeTriangle(result.newEdges[next], pieces[side]);
    }

    attributes_.OnPokeTriangle(result);
    MarkTopologyChanged();
    poke = result;
    return MeshEditStatus::Ok;
}

void DynamicMesh::ReplaceEdgeVertex(uint32 edge, uint32 from, uint32 to) noexcept {
    Edge& item = edges_[edge];
    uint32 side = item.vertices[0] == from ? 0 : 1;
    UnlinkEdge(edge, side);
    item.vertices[side] = to;
    if (item.vertices[0] > item.vertices[1]) {
        const uint32 other = 1 - side;
        // 작은 번호가 먼저 오게 두 끝을 바꾼다. 고리의 앞뒤도 끝을 따라간다.
        item.vertices = {{item.vertices[1], item.vertices[0]}};
        item.next[side] = item.next[other];
        item.previous[side] = item.previous[other];
        side = other;
    }

    LinkEdge(edge, side);
}

void DynamicMesh::ReplaceEdgeTriangle(uint32 edge, uint32 from, uint32 to) noexcept {
    MeshIndexPair& sides = edges_[edge].triangles;
    sides[sides[0] == from ? 0 : 1] = to;
}

void DynamicMesh::AddEdgeTriangle(uint32 edge, uint32 triangle) noexcept {
    MeshIndexPair& sides = edges_[edge].triangles;
    ROCKS_ASSERT(sides[1] == InvalidMeshId);
    sides[sides[0] == InvalidMeshId ? 0 : 1] = triangle;
}

} // namespace rocks
