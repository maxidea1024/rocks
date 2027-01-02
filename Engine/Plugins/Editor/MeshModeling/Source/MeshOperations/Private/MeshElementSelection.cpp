#include <Core/Algorithms.h>
#include <Core/Containers/BitArray.h>
#include <Core/Move.h>
#include <DynamicMesh/DynamicMesh.h>
#include <MeshOperations/MeshElementSelection.h>

namespace rocks {

namespace mesh_element_selection_file {

uint32 IdLimit(const DynamicMesh& mesh, MeshElementKind kind) noexcept {
    return kind == MeshElementKind::Vertex ? mesh.VertexIdLimit()
           : kind == MeshElementKind::Edge ? mesh.EdgeIdLimit()
                                           : mesh.TriangleIdLimit();
}

Result<void> Mark(BitArray& marks, uint32 limit, Span<const uint32> ids) noexcept {
    if (auto sized = marks.TryResize(limit); !sized) {
        return sized;
    }

    for (const uint32 id : ids) {
        marks[id] = true;
    }

    return Result<void>::Success();
}

Result<void> ListMarked(const BitArray& marks, Array<uint32>& out) noexcept {
    out.Clear();
    if (auto reserved = out.TryReserve(marks.CountSetBits()); !reserved) {
        return reserved;
    }

    for (usize id = 0; id < marks.Size(); ++id) {
        if (marks[id]) {
            (void)out.TryPushBack(static_cast<uint32>(id));
        }
    }

    return Result<void>::Success();
}

// 요소의 정점마다 visit을 부른다.
template <typename Visit>
void VisitVertices(const DynamicMesh& mesh, MeshElementKind kind, uint32 id,
                   Visit&& visit) noexcept {
    if (kind == MeshElementKind::Vertex) {
        visit(id);
    } else if (kind == MeshElementKind::Edge) {
        const MeshIndexPair ends = mesh.EdgeVertices(id);
        visit(ends[0]);
        visit(ends[1]);
    } else {
        const MeshIndexTriple corners = mesh.TriangleVertices(id);
        for (uint32 corner = 0; corner < 3; ++corner) {
            visit(corners[corner]);
        }
    }
}

// vertex 둘레의 요소마다 visit을 부른다. 정점이면 이웃 정점이다.
template <typename Visit>
void VisitAround(const DynamicMesh& mesh, MeshElementKind kind, uint32 vertex,
                 Visit&& visit) noexcept {
    if (kind == MeshElementKind::Vertex) {
        for (const uint32 neighbor : mesh.VertexNeighbors(vertex)) {
            visit(neighbor);
        }
    } else if (kind == MeshElementKind::Edge) {
        for (const uint32 edge : mesh.VertexEdges(vertex)) {
            visit(edge);
        }
    } else {
        for (const uint32 triangle : mesh.VertexTriangles(vertex)) {
            visit(triangle);
        }
    }
}

// Flood가 한 걸음에 가는 요소마다 visit을 부른다.
template <typename Visit>
void VisitLinked(const DynamicMesh& mesh, MeshElementKind kind, uint32 id, Visit&& visit) noexcept {
    if (kind != MeshElementKind::Triangle) {
        VisitVertices(mesh, kind, id,
                      [&](uint32 vertex) noexcept { VisitAround(mesh, kind, vertex, visit); });
        return;
    }

    for (uint32 side = 0; side < 3; ++side) {
        if (const uint32 next = mesh.NeighborTriangle(id, side); next != InvalidMeshId) {
            visit(next);
        }
    }
}

} // namespace mesh_element_selection_file

using namespace mesh_element_selection_file;

bool MeshElementSelection::Contains(MeshElementKind kind, uint32 id) const noexcept {
    const usize at = algo::LowerBound(ids_.View(), id);
    return kind == kind_ && at < ids_.Size() && ids_[at] == id;
}

bool MeshElementSelection::Equals(const MeshElementSelection& other) const noexcept {
    if (ids_.Size() != other.ids_.Size() || (!IsEmpty() && kind_ != other.kind_)) {
        return false;
    }

    for (usize index = 0; index < ids_.Size(); ++index) {
        if (ids_[index] != other.ids_[index]) {
            return false;
        }
    }

    return true;
}

Result<void> MeshElementSelection::CopyFrom(const MeshElementSelection& other) noexcept {
    return Set(other.kind_, other.Ids());
}

Result<void> MeshElementSelection::Set(MeshElementKind kind, Span<const uint32> ids) noexcept {
    Array<uint32> sorted(ids_.GetAllocator());
    if (auto copied = sorted.TryAppend(ids); !copied) {
        return copied;
    }

    sorted.Sort();
    usize kept = 0;
    for (usize index = 0; index < sorted.Size(); ++index) {
        if (kept == 0 || sorted[index] != sorted[kept - 1]) {
            sorted[kept++] = sorted[index];
        }
    }

    if (auto trimmed = sorted.TryResize(kept); !trimmed) {
        return trimmed;
    }

    kind_ = kind;
    ids_ = Move(sorted);
    return Result<void>::Success();
}

Result<void> MeshElementSelection::Combine(MeshSelectionAction action, MeshElementKind kind,
                                           Span<const uint32> ids) noexcept {
    if (action == MeshSelectionAction::Replace) {
        return Set(kind, ids);
    }

    if (!IsEmpty() && kind != kind_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    MeshElementSelection picked(ids_.GetAllocator());
    Array<uint32> merged(ids_.GetAllocator());
    Result<void> made = picked.Set(kind, ids);
    if (made) {
        made = merged.TryReserve(ids_.Size() + picked.ids_.Size());
    }

    if (!made) {
        return made;
    }

    // 둘 다 작은 번호부터다.
    usize mine = 0;
    usize theirs = 0;
    while (mine < ids_.Size() || theirs < picked.ids_.Size()) {
        const bool hasMine = mine < ids_.Size();
        const bool hasTheirs = theirs < picked.ids_.Size();
        const bool isMine = hasMine && (!hasTheirs || ids_[mine] <= picked.ids_[theirs]);
        const bool isTheirs = hasTheirs && (!hasMine || picked.ids_[theirs] <= ids_[mine]);
        const uint32 id = isMine ? ids_[mine] : picked.ids_[theirs];
        const bool keeps = action == MeshSelectionAction::Add      ? true
                           : action == MeshSelectionAction::Remove ? !isTheirs
                                                                   : isMine != isTheirs;
        if (keeps) {
            (void)merged.TryPushBack(id);
        }

        mine += isMine ? 1 : 0;
        theirs += isTheirs ? 1 : 0;
    }

    kind_ = kind;
    ids_ = Move(merged);
    return Result<void>::Success();
}

Result<void> MeshElementSelection::CollectVertices(const DynamicMesh& mesh,
                                                   Array<uint32>& vertices) const noexcept {
    BitArray marks(ids_.GetAllocator());
    if (auto sized = marks.TryResize(mesh.VertexIdLimit()); !sized) {
        return sized;
    }

    for (const uint32 id : ids_) {
        VisitVertices(mesh, kind_, id, [&](uint32 vertex) noexcept { marks[vertex] = true; });
    }

    return ListMarked(marks, vertices);
}

Result<void> MeshElementSelection::CollectBorder(const DynamicMesh& mesh,
                                                 Array<uint32>& vertices) const noexcept {
    BitArray selected(ids_.GetAllocator());
    if (auto marked = Mark(selected, IdLimit(mesh, kind_), Ids()); !marked) {
        return marked;
    }

    if (auto read = CollectVertices(mesh, vertices); !read) {
        return read;
    }

    usize kept = 0;
    for (const uint32 vertex : vertices) {
        bool isBorder = mesh.IsBoundaryVertex(vertex);
        VisitAround(mesh, kind_, vertex,
                    [&](uint32 id) noexcept { isBorder = isBorder || !selected[id]; });
        if (isBorder) {
            vertices[kept++] = vertex;
        }
    }

    return vertices.TryResize(kept);
}

Result<void> MeshElementSelection::Grow(const DynamicMesh& mesh) noexcept {
    BitArray selected(ids_.GetAllocator());
    Array<uint32> border(ids_.GetAllocator());
    Result<void> made = Mark(selected, IdLimit(mesh, kind_), Ids());
    if (made) {
        made = CollectBorder(mesh, border);
    }

    if (!made) {
        return made;
    }

    for (const uint32 vertex : border) {
        VisitAround(mesh, kind_, vertex, [&](uint32 id) noexcept { selected[id] = true; });
    }

    Array<uint32> grown(ids_.GetAllocator());
    made = ListMarked(selected, grown);
    if (made) {
        ids_ = Move(grown);
    }

    return made;
}

Result<void> MeshElementSelection::Shrink(const DynamicMesh& mesh) noexcept {
    Array<uint32> border(ids_.GetAllocator());
    BitArray removed(ids_.GetAllocator());
    Result<void> made = CollectBorder(mesh, border);
    if (made) {
        made = Mark(removed, mesh.VertexIdLimit(), border.View());
    }

    if (!made) {
        return made;
    }

    usize kept = 0;
    for (const uint32 id : ids_) {
        bool touches = false;
        VisitVertices(mesh, kind_, id,
                      [&](uint32 vertex) noexcept { touches = touches || removed[vertex]; });
        if (!touches) {
            ids_[kept++] = id;
        }
    }

    return ids_.TryResize(kept);
}

Result<void> MeshElementSelection::Flood(const DynamicMesh& mesh) noexcept {
    BitArray selected(ids_.GetAllocator());
    Array<uint32> reached(ids_.GetAllocator());
    Result<void> made = Mark(selected, IdLimit(mesh, kind_), Ids());
    if (made) {
        made = reached.TryAppend(Ids());
    }

    for (usize next = 0; made && next < reached.Size(); ++next) {
        VisitLinked(mesh, kind_, reached[next], [&](uint32 id) noexcept {
            if (made && !selected[id]) {
                selected[id] = true;
                made = reached.TryPushBack(id);
            }
        });
    }

    if (!made) {
        return made;
    }

    reached.Sort();
    ids_ = Move(reached);
    return Result<void>::Success();
}

Result<void> MeshElementSelection::Convert(const DynamicMesh& mesh, MeshElementKind kind) noexcept {
    if (kind == kind_) {
        return Result<void>::Success();
    }

    Array<uint32> converted(ids_.GetAllocator());
    if (auto read = CollectVertices(mesh, converted); !read) {
        return read;
    }

    if (kind != MeshElementKind::Vertex) {
        BitArray corners(ids_.GetAllocator());
        if (auto marked = Mark(corners, mesh.VertexIdLimit(), converted.View()); !marked) {
            return marked;
        }

        converted.Clear();
        Result<void> made = Result<void>::Success();
        const auto addIfWhole = [&](uint32 id) noexcept {
            bool isWhole = true;
            VisitVertices(mesh, kind, id,
                          [&](uint32 vertex) noexcept { isWhole = isWhole && corners[vertex]; });
            if (made && isWhole) {
                made = converted.TryPushBack(id);
            }
        };
        if (kind == MeshElementKind::Edge) {
            for (const uint32 edge : mesh.Edges()) {
                addIfWhole(edge);
            }
        } else {
            for (const uint32 triangle : mesh.Triangles()) {
                addIfWhole(triangle);
            }
        }

        if (!made) {
            return made;
        }
    }

    kind_ = kind;
    ids_ = Move(converted);
    return Result<void>::Success();
}

} // namespace rocks
