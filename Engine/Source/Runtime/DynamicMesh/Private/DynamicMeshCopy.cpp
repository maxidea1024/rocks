#include <Core/Assert.h>
#include <Core/Move.h>
#include <DynamicMesh/DynamicMesh.h>

namespace rocks {

namespace {

uint32 Moved(uint32 id, uint32 offset) noexcept {
    return id == InvalidMeshId ? InvalidMeshId : id + offset;
}

// 칸 번호가 옛 번호, 값이 차례를 지켜 앞으로 당긴 번호인 표를 만든다.
template <typename Item>
Result<void> BuildMap(const SparseArray<Item>& items, Array<uint32>& map) noexcept {
    map.Clear();
    if (auto resized = map.TryResize(items.MaxIndex()); !resized) {
        return resized;
    }

    uint32 next = 0;
    for (usize id = 0; id < items.MaxIndex(); ++id) {
        map[id] = items.IsValidIndex(id) ? next++ : InvalidMeshId;
    }

    return Result<void>::Success();
}

void Remap(uint32& id, const Array<uint32>& map) noexcept {
    if (id != InvalidMeshId) {
        id = map[id];
    }
}

} // namespace

Result<void> DynamicMesh::CopyFrom(const DynamicMesh& other) noexcept {
    if (this == &other) {
        return Result<void>::Success();
    }

    DynamicMesh copy(GetAllocator());
    MeshAppendOffsets offsets;
    if (auto appended = copy.Append(other, offsets); !appended) {
        return appended;
    }

    *this = Move(copy);
    return Result<void>::Success();
}

Result<void> DynamicMesh::Append(const DynamicMesh& other, MeshAppendOffsets& offsets) noexcept {
    MeshAppendOffsets start;
    start.vertex = VertexIdLimit();
    start.edge = EdgeIdLimit();
    start.triangle = TriangleIdLimit();
    // other가 이 메시일 수 있으므로 끝을 먼저 읽는다.
    const uint32 vertexLimit = other.VertexIdLimit();
    const uint32 edgeLimit = other.EdgeIdLimit();
    const uint32 triangleLimit = other.TriangleIdLimit();
    if (const MeshEditStatus reserved =
            ReserveLimits(usize{start.vertex} + vertexLimit, usize{start.edge} + edgeLimit,
                          usize{start.triangle} + triangleLimit);
        reserved != MeshEditStatus::Ok) {
        return Result<void>::Failure(ToErrorCode(reserved));
    }

    MeshAttributes added(GetAllocator());
    if (const MeshEditStatus prepared = attributes_.PrepareAppend(other.attributes_, added);
        prepared != MeshEditStatus::Ok) {
        return Result<void>::Failure(ToErrorCode(prepared));
    }

    attributes_.AdoptLayers(added);
    attributes_.OnAppend(other.attributes_, start, vertexLimit, triangleLimit);
    if (vertexLimit == 0) {
        offsets = start;
        return Result<void>::Success();
    }

    for (uint32 id = 0; id < vertexLimit; ++id) {
        if (!other.IsVertex(id)) {
            continue;
        }

        Vertex vertex = other.vertices_[id];
        vertex.firstEdge = Moved(vertex.firstEdge, start.edge);
        const bool added = vertices_.TryEmplaceAt(usize{start.vertex} + id, vertex).IsOk();
        ROCKS_ASSERT(added);
    }

    for (uint32 id = 0; id < edgeLimit; ++id) {
        if (!other.IsEdge(id)) {
            continue;
        }

        Edge edge = other.edges_[id];
        for (uint32 side = 0; side < 2; ++side) {
            edge.vertices[side] += start.vertex;
            edge.triangles[side] = Moved(edge.triangles[side], start.triangle);
            edge.next[side] += start.edge;
            edge.previous[side] += start.edge;
        }

        const bool added = edges_.TryEmplaceAt(usize{start.edge} + id, edge).IsOk();
        ROCKS_ASSERT(added);
    }

    for (uint32 id = 0; id < triangleLimit; ++id) {
        if (!other.IsTriangle(id)) {
            continue;
        }

        Triangle triangle = other.triangles_[id];
        for (uint32 corner = 0; corner < 3; ++corner) {
            triangle.vertices[corner] += start.vertex;
            triangle.edges[corner] += start.edge;
        }

        const bool added = triangles_.TryEmplaceAt(usize{start.triangle} + id, triangle).IsOk();
        ROCKS_ASSERT(added);
    }

    MarkTopologyChanged();
    offsets = start;
    return Result<void>::Success();
}

Result<void> DynamicMesh::Compact(MeshCompactMap* map) noexcept {
    if (map == nullptr && IsCompact()) {
        return Result<void>::Success();
    }

    MeshCompactMap local(GetAllocator());
    MeshCompactMap& ids = map != nullptr ? *map : local;
    if (auto built = BuildMap(vertices_, ids.vertices); !built) {
        return built;
    }

    if (auto built = BuildMap(edges_, ids.edges); !built) {
        return built;
    }

    if (auto built = BuildMap(triangles_, ids.triangles); !built) {
        return built;
    }

    if (IsCompact()) {
        return Result<void>::Success();
    }

    (void)vertices_.CompactStable();
    (void)edges_.CompactStable();
    (void)triangles_.CompactStable();
    attributes_.OnCompact(ids);
    for (Vertex& vertex : vertices_) {
        Remap(vertex.firstEdge, ids.edges);
    }

    // 차례를 지켜 당기므로 모서리의 두 정점은 여전히 작은 번호가 먼저다.
    for (Edge& edge : edges_) {
        for (uint32 side = 0; side < 2; ++side) {
            Remap(edge.vertices[side], ids.vertices);
            Remap(edge.triangles[side], ids.triangles);
            Remap(edge.next[side], ids.edges);
            Remap(edge.previous[side], ids.edges);
        }
    }

    for (Triangle& triangle : triangles_) {
        for (uint32 corner = 0; corner < 3; ++corner) {
            Remap(triangle.vertices[corner], ids.vertices);
            Remap(triangle.edges[corner], ids.edges);
        }
    }

    MarkTopologyChanged();
    return Result<void>::Success();
}

} // namespace rocks
