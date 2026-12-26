#include <Core/Assert.h>
#include <DynamicMesh/DynamicMesh.h>

namespace rocks {

namespace {

// 더할 수 있는 번호의 수다. InvalidMeshId는 번호로 쓰지 않는다.
constexpr usize MaxMeshIds = InvalidMeshId;

MeshEditStatus StatusOf(ErrorCode error) noexcept {
    return error == ErrorCode::Overflow || error == ErrorCode::CapacityExceeded
               ? MeshEditStatus::TooManyElements
               : MeshEditStatus::OutOfMemory;
}

// 번호가 limit 미만인 자리를 모두 잡는다. 되풀이해 조금씩 늘려도 할당 횟수가 로그로 는다.
template <typename Item>
MeshEditStatus ReserveIds(SparseArray<Item>& items, usize limit) noexcept {
    if (limit <= items.Capacity()) {
        return MeshEditStatus::Ok;
    }

    if (limit > MaxMeshIds) {
        return MeshEditStatus::TooManyElements;
    }

    const usize grown = ArrayGrowthCapacity(items.Capacity(), limit, sizeof(Item));
    auto reserved = items.TryReserve(grown < MaxMeshIds ? grown : MaxMeshIds);
    return reserved ? MeshEditStatus::Ok : StatusOf(reserved.Error());
}

// count개를 더할 자리를 잡는다. 빈 번호를 먼저 쓴다.
template <typename Item>
MeshEditStatus ReserveItems(SparseArray<Item>& items, usize count) noexcept {
    const usize reusable = items.MaxIndex() - items.Size();
    return count <= reusable ? MeshEditStatus::Ok
                             : ReserveIds(items, items.MaxIndex() + (count - reusable));
}

// 잡아 둔 자리에 더한다.
template <typename Item>
uint32 AddReserved(SparseArray<Item>& items, const Item& item) noexcept {
    auto added = items.TryAdd(item);
    ROCKS_ASSERT(added.IsOk());
    return static_cast<uint32>(added.Value());
}

template <typename Item>
void RemoveExisting(SparseArray<Item>& items, uint32 id) noexcept {
    const bool removed = items.TryRemoveAt(id).IsOk();
    ROCKS_ASSERT(removed);
}

void SwapIds(uint32& left, uint32& right) noexcept {
    const uint32 kept = left;
    left = right;
    right = kept;
}

} // namespace

DynamicMesh::DynamicMesh(Allocator& allocator) noexcept
    : vertices_(allocator), edges_(allocator), triangles_(allocator) {
}

Result<uint32> DynamicMesh::AddVertex(const Vec3d& position) noexcept {
    if (!position.IsFinite()) {
        return Result<uint32>::Failure(ErrorCode::InvalidArgument);
    }

    if (const MeshEditStatus reserved = ReserveMore(1, 0, 0); reserved != MeshEditStatus::Ok) {
        return Result<uint32>::Failure(ToErrorCode(reserved));
    }

    Vertex vertex;
    vertex.position = position;
    const uint32 id = AddReserved(vertices_, vertex);
    MarkTopologyChanged();
    return Result<uint32>::Success(id);
}

MeshEditStatus DynamicMesh::InsertVertex(uint32 vertex, const Vec3d& position) noexcept {
    if (vertex == InvalidMeshId || !position.IsFinite()) {
        return MeshEditStatus::InvalidValue;
    }

    if (IsVertex(vertex)) {
        return MeshEditStatus::AlreadyExists;
    }

    if (const MeshEditStatus reserved = ReserveIds(vertices_, usize{vertex} + 1);
        reserved != MeshEditStatus::Ok) {
        return reserved;
    }

    Vertex item;
    item.position = position;
    const bool inserted = vertices_.TryEmplaceAt(vertex, item).IsOk();
    ROCKS_ASSERT(inserted);
    MarkTopologyChanged();
    return MeshEditStatus::Ok;
}

MeshEditStatus DynamicMesh::AddTriangle(const MeshIndexTriple& vertices,
                                        uint32& triangle) noexcept {
    if (const MeshEditStatus checked = CheckTriangle(vertices, InvalidMeshId);
        checked != MeshEditStatus::Ok) {
        return checked;
    }

    if (const MeshEditStatus reserved = ReserveMore(0, 3, 1); reserved != MeshEditStatus::Ok) {
        return reserved;
    }

    const uint32 id = AddReserved(triangles_, Triangle{});
    AttachTriangle(id, vertices);
    MarkTopologyChanged();
    triangle = id;
    return MeshEditStatus::Ok;
}

MeshEditStatus DynamicMesh::InsertTriangle(uint32 triangle,
                                           const MeshIndexTriple& vertices) noexcept {
    if (triangle == InvalidMeshId) {
        return MeshEditStatus::InvalidValue;
    }

    if (IsTriangle(triangle)) {
        return MeshEditStatus::AlreadyExists;
    }

    if (const MeshEditStatus checked = CheckTriangle(vertices, InvalidMeshId);
        checked != MeshEditStatus::Ok) {
        return checked;
    }

    if (const MeshEditStatus reserved = ReserveMore(0, 3, 0); reserved != MeshEditStatus::Ok) {
        return reserved;
    }

    if (const MeshEditStatus reserved = ReserveIds(triangles_, usize{triangle} + 1);
        reserved != MeshEditStatus::Ok) {
        return reserved;
    }

    const bool inserted = triangles_.TryEmplaceAt(triangle, Triangle{}).IsOk();
    ROCKS_ASSERT(inserted);
    AttachTriangle(triangle, vertices);
    MarkTopologyChanged();
    return MeshEditStatus::Ok;
}

MeshEditStatus DynamicMesh::RemoveTriangle(uint32 triangle, IsolatedVertices isolated) noexcept {
    if (!IsTriangle(triangle)) {
        return MeshEditStatus::NotATriangle;
    }

    const MeshIndexTriple vertices = triangles_[triangle].vertices;
    DetachTriangle(triangle);
    RemoveExisting(triangles_, triangle);
    if (isolated == IsolatedVertices::Remove) {
        for (const uint32 vertex : vertices.ids) {
            RemoveIfIsolated(vertex);
        }
    }

    MarkTopologyChanged();
    return MeshEditStatus::Ok;
}

MeshEditStatus DynamicMesh::RemoveVertex(uint32 vertex) noexcept {
    if (!IsVertex(vertex)) {
        return MeshEditStatus::NotAVertex;
    }

    while (vertices_[vertex].firstEdge != InvalidMeshId) {
        const uint32 triangle = edges_[vertices_[vertex].firstEdge].triangles[0];
        DetachTriangle(triangle);
        RemoveExisting(triangles_, triangle);
    }

    RemoveExisting(vertices_, vertex);
    MarkTopologyChanged();
    return MeshEditStatus::Ok;
}

uint32 DynamicMesh::RemoveIsolatedVertices() noexcept {
    const uint32 before = VertexCount();
    for (uint32 vertex = 0; vertex < VertexIdLimit(); ++vertex) {
        if (IsVertex(vertex)) {
            RemoveIfIsolated(vertex);
        }
    }

    const uint32 removed = before - VertexCount();
    if (removed != 0) {
        MarkTopologyChanged();
    }

    return removed;
}

MeshEditStatus DynamicMesh::SetTriangle(uint32 triangle, const MeshIndexTriple& vertices,
                                        IsolatedVertices isolated) noexcept {
    if (!IsTriangle(triangle)) {
        return MeshEditStatus::NotATriangle;
    }

    if (const MeshEditStatus checked = CheckTriangle(vertices, triangle);
        checked != MeshEditStatus::Ok) {
        return checked;
    }

    if (const MeshEditStatus reserved = ReserveMore(0, 3, 0); reserved != MeshEditStatus::Ok) {
        return reserved;
    }

    const MeshIndexTriple before = triangles_[triangle].vertices;
    DetachTriangle(triangle);
    AttachTriangle(triangle, vertices);
    if (isolated == IsolatedVertices::Remove) {
        for (const uint32 vertex : before.ids) {
            RemoveIfIsolated(vertex);
        }
    }

    MarkTopologyChanged();
    return MeshEditStatus::Ok;
}

MeshEditStatus DynamicMesh::ReverseTriangle(uint32 triangle) noexcept {
    if (!IsTriangle(triangle)) {
        return MeshEditStatus::NotATriangle;
    }

    Triangle& item = triangles_[triangle];
    // (a, b, c)가 (b, a, c)가 되면 bc와 ca 모서리의 자리가 서로 바뀐다.
    SwapIds(item.vertices[0], item.vertices[1]);
    SwapIds(item.edges[1], item.edges[2]);
    MarkTopologyChanged();
    return MeshEditStatus::Ok;
}

void DynamicMesh::ReverseOrientation() noexcept {
    if (TriangleCount() == 0) {
        return;
    }

    for (Triangle& item : triangles_) {
        SwapIds(item.vertices[0], item.vertices[1]);
        SwapIds(item.edges[1], item.edges[2]);
    }

    MarkTopologyChanged();
}

MeshEditStatus DynamicMesh::SetPosition(uint32 vertex, const Vec3d& position) noexcept {
    if (!IsVertex(vertex)) {
        return MeshEditStatus::NotAVertex;
    }

    if (!position.IsFinite()) {
        return MeshEditStatus::InvalidValue;
    }

    vertices_[vertex].position = position;
    MarkShapeChanged();
    return MeshEditStatus::Ok;
}

Result<void> DynamicMesh::Reserve(uint32 vertexCount, uint32 triangleCount) noexcept {
    if (auto reserved = vertices_.TryReserve(vertexCount); !reserved) {
        return reserved;
    }

    if (auto reserved = triangles_.TryReserve(triangleCount); !reserved) {
        return reserved;
    }

    return edges_.TryReserve(usize{triangleCount} + usize{triangleCount} / 2);
}

void DynamicMesh::Clear() noexcept {
    if (vertices_.MaxIndex() == 0) {
        return;
    }

    vertices_.Clear();
    edges_.Clear();
    triangles_.Clear();
    MarkTopologyChanged();
}

MeshEditStatus DynamicMesh::ReserveMore(uint32 vertexCount, uint32 edgeCount,
                                        uint32 triangleCount) noexcept {
    MeshEditStatus status = ReserveItems(vertices_, vertexCount);
    if (status == MeshEditStatus::Ok) {
        status = ReserveItems(edges_, edgeCount);
    }

    if (status == MeshEditStatus::Ok) {
        status = ReserveItems(triangles_, triangleCount);
    }

    return status;
}

MeshEditStatus DynamicMesh::ReserveLimits(usize vertexLimit, usize edgeLimit,
                                          usize triangleLimit) noexcept {
    MeshEditStatus status = ReserveIds(vertices_, vertexLimit);
    if (status == MeshEditStatus::Ok) {
        status = ReserveIds(edges_, edgeLimit);
    }

    if (status == MeshEditStatus::Ok) {
        status = ReserveIds(triangles_, triangleLimit);
    }

    return status;
}

MeshEditStatus DynamicMesh::CheckTriangle(const MeshIndexTriple& vertices,
                                          uint32 replaced) const noexcept {
    for (const uint32 vertex : vertices.ids) {
        if (!IsVertex(vertex)) {
            return MeshEditStatus::NotAVertex;
        }
    }

    if (vertices[0] == vertices[1] || vertices[1] == vertices[2] || vertices[2] == vertices[0]) {
        return MeshEditStatus::RepeatedVertex;
    }

    for (uint32 side = 0; side < 3; ++side) {
        const uint32 edge = FindEdge(vertices[side], vertices[(side + 1) % 3]);
        if (edge != InvalidMeshId && !IsBoundaryEdge(edge) &&
            !edges_[edge].triangles.Contains(replaced)) {
            return MeshEditStatus::NonmanifoldEdge;
        }
    }

    return MeshEditStatus::Ok;
}

uint32 DynamicMesh::CreateEdge(uint32 vertexA, uint32 vertexB) noexcept {
    Edge edge;
    edge.vertices =
        vertexA < vertexB ? MeshIndexPair{{vertexA, vertexB}} : MeshIndexPair{{vertexB, vertexA}};
    const uint32 id = AddReserved(edges_, edge);
    LinkEdge(id, 0);
    LinkEdge(id, 1);
    return id;
}

void DynamicMesh::DestroyEdge(uint32 edge) noexcept {
    UnlinkEdge(edge, 0);
    UnlinkEdge(edge, 1);
    RemoveExisting(edges_, edge);
}

void DynamicMesh::LinkEdge(uint32 edge, uint32 side) noexcept {
    Edge& item = edges_[edge];
    const uint32 vertexId = item.vertices[side];
    Vertex& vertex = vertices_[vertexId];
    ++vertex.edgeCount;
    if (vertex.firstEdge == InvalidMeshId) {
        vertex.firstEdge = edge;
        item.next[side] = edge;
        item.previous[side] = edge;
        return;
    }

    // 고리의 끝, 곧 첫 모서리의 앞에 넣는다.
    Edge& first = edges_[vertex.firstEdge];
    const uint32 firstSide = first.vertices[0] == vertexId ? 0 : 1;
    const uint32 lastEdge = first.previous[firstSide];
    Edge& last = edges_[lastEdge];
    item.next[side] = vertex.firstEdge;
    item.previous[side] = lastEdge;
    last.next[last.vertices[0] == vertexId ? 0 : 1] = edge;
    first.previous[firstSide] = edge;
}

void DynamicMesh::UnlinkEdge(uint32 edge, uint32 side) noexcept {
    Edge& item = edges_[edge];
    const uint32 vertexId = item.vertices[side];
    Vertex& vertex = vertices_[vertexId];
    --vertex.edgeCount;
    if (item.next[side] == edge) {
        vertex.firstEdge = InvalidMeshId;
        return;
    }

    Edge& next = edges_[item.next[side]];
    Edge& previous = edges_[item.previous[side]];
    next.previous[next.vertices[0] == vertexId ? 0 : 1] = item.previous[side];
    previous.next[previous.vertices[0] == vertexId ? 0 : 1] = item.next[side];
    if (vertex.firstEdge == edge) {
        vertex.firstEdge = item.next[side];
    }
}

void DynamicMesh::AttachTriangle(uint32 triangle, const MeshIndexTriple& vertices) noexcept {
    Triangle item;
    item.vertices = vertices;
    for (uint32 side = 0; side < 3; ++side) {
        const uint32 start = item.vertices[side];
        const uint32 end = item.vertices[(side + 1) % 3];
        uint32 edge = FindEdge(start, end);
        if (edge == InvalidMeshId) {
            edge = CreateEdge(start, end);
        }

        MeshIndexPair& sides = edges_[edge].triangles;
        sides[sides[0] == InvalidMeshId ? 0 : 1] = triangle;
        item.edges[side] = edge;
        ++vertices_[start].triangleCount;
    }

    triangles_[triangle] = item;
}

void DynamicMesh::DetachTriangle(uint32 triangle) noexcept {
    const Triangle item = triangles_[triangle];
    for (uint32 side = 0; side < 3; ++side) {
        --vertices_[item.vertices[side]].triangleCount;
        MeshIndexPair& sides = edges_[item.edges[side]].triangles;
        if (sides[0] == triangle) {
            sides[0] = sides[1];
        }

        sides[1] = InvalidMeshId;
        if (sides[0] == InvalidMeshId) {
            DestroyEdge(item.edges[side]);
        }
    }
}

void DynamicMesh::RemoveIfIsolated(uint32 vertex) noexcept {
    if (vertices_[vertex].triangleCount == 0) {
        RemoveExisting(vertices_, vertex);
    }
}

} // namespace rocks
