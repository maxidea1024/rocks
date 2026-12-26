#include "DynamicMeshStorage.h"

#include <Core/Math/MathUtility.h>
#include <DynamicMesh/DynamicMesh.h>
#include <DynamicMesh/MeshOverlay.h>

namespace rocks {

namespace {

// 섞은 방향의 길이가 이보다 짧으면 방향이 없는 것으로 본다.
constexpr double MinDirectionLength = 1.0e-8;

} // namespace

Result<void> MeshOverlayBase::ReserveTriangles(usize capacity) noexcept {
    if (auto reserved = corners_.Reserve(capacity); !reserved) {
        return reserved;
    }

    triangleCapacity_ = capacity > triangleCapacity_ ? capacity : triangleCapacity_;
    return Result<void>::Success();
}

MeshEditStatus MeshOverlayBase::ReserveElements(uint32 count) noexcept {
    if (const MeshEditStatus reserved = detail::ReserveItems(elements_, count);
        reserved != MeshEditStatus::Ok) {
        return reserved;
    }

    const usize size = elements_.Capacity() * componentCount_;
    return size <= components_.Size() ? MeshEditStatus::Ok
                                      : detail::ReserveStatus(components_.TryResize(size));
}

bool MeshOverlayBase::CanFlip(uint32 edge) const noexcept {
    return !IsSeamEdge(edge);
}

bool MeshOverlayBase::CanCollapse(uint32 edge) const noexcept {
    return !IsSeamEndEdge(edge);
}

void MeshOverlayBase::OnRemoveTriangle(uint32 triangle) noexcept {
    const MeshIndexTriple corners = corners_.Get(triangle);
    if (corners[0] == InvalidMeshId) {
        return;
    }

    corners_.Set(triangle, MeshIndexTriple{});
    for (const uint32 element : corners.ids) {
        Release(element);
    }
}

void MeshOverlayBase::OnReverseTriangle(uint32 triangle) noexcept {
    const MeshIndexTriple corners = corners_.Get(triangle);
    corners_.Set(triangle, {{corners[1], corners[0], corners[2]}});
}

void MeshOverlayBase::OnSplitEdge(const MeshEdgeSplit& split) noexcept {
    uint32 firstA = InvalidMeshId;
    uint32 firstB = InvalidMeshId;
    uint32 middle = InvalidMeshId;
    for (uint32 side = 0; side < 2; ++side) {
        const uint32 front = split.triangles[side];
        if (front == InvalidMeshId || !IsTriangleSet(front)) {
            continue;
        }

        const MeshIndexTriple corners = corners_.Get(front);
        const uint32 slotA = SlotOf(corners, split.vertices[0]);
        const uint32 slotB = SlotOf(corners, split.vertices[1]);
        const uint32 a = corners[slotA];
        const uint32 b = corners[slotB];
        // 이음매면 양쪽에 새 원소를 하나씩 둔다.
        if (middle == InvalidMeshId || a != firstA || b != firstB) {
            middle = AddReservedElement(split.newVertex);
            const uint32 sources[2] = {a, b};
            const double weights[2] = {1.0 - split.t, split.t};
            Mix(middle, sources, weights);
            firstA = a;
            firstB = b;
        }

        MeshIndexTriple changed = corners;
        changed[slotB] = middle;
        corners_.Set(front, changed);
        changed = corners;
        changed[slotA] = middle;
        corners_.Set(split.newTriangles[side], changed);
        elements_[middle].useCount += 2;
        ++elements_[corners[3 - slotA - slotB]].useCount;
    }
}

void MeshOverlayBase::OnFlipEdge(const MeshEdgeFlip& flip) noexcept {
    if (!IsTriangleSet(flip.triangles[0])) {
        return;
    }

    const MeshIndexTriple first = corners_.Get(flip.triangles[0]);
    const MeshIndexTriple second = corners_.Get(flip.triangles[1]);
    const uint32 a = first[SlotOf(first, flip.oldVertices[0])];
    const uint32 b = first[SlotOf(first, flip.oldVertices[1])];
    const uint32 c = first[SlotOf(first, flip.newVertices[0])];
    const uint32 d = second[SlotOf(second, flip.newVertices[1])];
    corners_.Set(flip.triangles[0], {{c, d, b}});
    corners_.Set(flip.triangles[1], {{d, c, a}});
    ++elements_[c].useCount;
    ++elements_[d].useCount;
    Release(a);
    Release(b);
}

void MeshOverlayBase::OnPokeTriangle(const MeshTrianglePoke& poke) noexcept {
    if (!IsTriangleSet(poke.triangle)) {
        return;
    }

    const MeshIndexTriple corners = corners_.Get(poke.triangle);
    const uint32 center = AddReservedElement(poke.newVertex);
    const double weights[3] = {poke.weights.x, poke.weights.y, poke.weights.z};
    Mix(center, corners.ids, weights);
    corners_.Set(poke.triangle, {{corners[0], corners[1], center}});
    corners_.Set(poke.newTriangles[0], {{corners[1], corners[2], center}});
    corners_.Set(poke.newTriangles[1], {{corners[2], corners[0], center}});
    elements_[center].useCount = 3;
    for (const uint32 element : corners.ids) {
        ++elements_[element].useCount;
    }
}

void MeshOverlayBase::OnCollapseEdge(const MeshEdgeCollapse& collapse) noexcept {
    MeshIndexPair kept;
    MeshIndexPair removed;
    for (uint32 side = 0; side < 2; ++side) {
        const uint32 triangle = collapse.removedTriangles[side];
        if (triangle == InvalidMeshId || !IsTriangleSet(triangle)) {
            continue;
        }

        kept[side] = ElementAt(triangle, collapse.keptVertex);
        removed[side] = ElementAt(triangle, collapse.removedVertex);
        // 이음매가 아니면 두 삼각형의 원소가 같다. 한 번만 섞는다.
        if (side == 0 || kept[1] != kept[0]) {
            const uint32 sources[2] = {kept[side], removed[side]};
            const double weights[2] = {1.0 - collapse.t, collapse.t};
            Mix(kept[side], sources, weights);
        }
    }

    // 남는 원소를 쓰는 삼각형이 없어질 둘뿐일 수 있으므로 먼저 옮기고 나중에 뗀다.
    OnMergeVertex(collapse.keptVertex, collapse.removedVertex, removed, kept);
    for (const uint32 triangle : collapse.removedTriangles.ids) {
        if (triangle != InvalidMeshId) {
            OnRemoveTriangle(triangle);
        }
    }
}

void MeshOverlayBase::OnMergeVertex(uint32 keep, uint32 remove, const MeshIndexPair& from,
                                    const MeshIndexPair& to) noexcept {
    for (const uint32 triangle : mesh_->VertexTriangles(keep)) {
        const uint32 element = ElementAt(triangle, remove);
        if (element == InvalidMeshId) {
            continue;
        }

        if (from.Contains(element)) {
            const uint32 slot = corners_.Get(triangle).IndexOf(element);
            ReplaceCorner(triangle, slot, to[from[0] == element ? 0 : 1]);
        } else {
            elements_[element].vertex = keep;
        }
    }
}

void MeshOverlayBase::OnSplitVertex(uint32 vertex, uint32 newVertex) noexcept {
    for (const uint32 triangle : mesh_->VertexTriangles(newVertex)) {
        const uint32 element = ElementAt(triangle, vertex);
        if (element == InvalidMeshId) {
            continue;
        }

        uint32 moved = 0;
        for (const uint32 other : mesh_->VertexTriangles(newVertex)) {
            moved += corners_.Get(other).Contains(element) ? 1 : 0;
        }

        // 쓰는 삼각형이 모두 옮겨졌으면 원소도 옮기고, 아니면 옮겨진 쪽에 하나를 새로 만든다.
        if (moved == elements_[element].useCount) {
            elements_[element].vertex = newVertex;
            continue;
        }

        const uint32 copy = AddReservedElement(newVertex);
        CopyComponents(copy, element);
        for (const uint32 other : mesh_->VertexTriangles(newVertex)) {
            if (const uint32 slot = corners_.Get(other).IndexOf(element); slot != 3) {
                ReplaceCorner(other, slot, copy);
            }
        }
    }
}

void MeshOverlayBase::OnCompact(const MeshCompactMap& map) noexcept {
    corners_.Compact(map.triangles);
    for (Element& element : elements_) {
        if (element.vertex != InvalidMeshId) {
            element.vertex = map.vertices[element.vertex];
        }
    }
}

MeshEditStatus MeshOverlayBase::ReserveAppend(const MeshOverlayBase& other) noexcept {
    if (const MeshEditStatus reserved =
            detail::ReserveIds(elements_, usize{ElementIdLimit()} + other.ElementIdLimit());
        reserved != MeshEditStatus::Ok) {
        return reserved;
    }

    return ReserveElements(0);
}

void MeshOverlayBase::OnAppend(const MeshOverlayBase& other, uint32 vertexStart,
                               uint32 triangleStart, uint32 triangleLimit) noexcept {
    // other가 이 층일 수 있으므로 끝을 먼저 읽는다.
    const uint32 start = ElementIdLimit();
    const uint32 limit = other.ElementIdLimit();
    for (uint32 id = 0; id < limit; ++id) {
        if (!other.IsElement(id)) {
            continue;
        }

        Element element = other.elements_[id];
        element.vertex += element.vertex == InvalidMeshId ? 0 : vertexStart;
        const bool added = elements_.TryEmplaceAt(usize{start} + id, element).IsOk();
        ROCKS_ASSERT(added);
        const float* source = other.Components(id);
        for (uint32 component = 0; component < componentCount_; ++component) {
            MutableComponents(start + id)[component] = source[component];
        }
    }

    for (uint32 triangle = 0; triangle < triangleLimit; ++triangle) {
        MeshIndexTriple corners = other.corners_.Get(triangle);
        if (corners[0] == InvalidMeshId) {
            continue;
        }

        for (uint32& corner : corners.ids) {
            corner += start;
        }

        corners_.Set(triangleStart + triangle, corners);
    }
}

void MeshOverlayBase::Mix(uint32 target, Span<const uint32> sources,
                          Span<const double> weights) noexcept {
    double mixed[detail::MaxMeshComponents] = {};
    usize nearest = 0;
    for (usize index = 0; index < sources.Size(); ++index) {
        nearest = weights[index] > weights[nearest] ? index : nearest;
        for (uint32 component = 0; component < componentCount_; ++component) {
            mixed[component] +=
                double{MutableComponents(sources[index])[component]} * weights[index];
        }
    }

    // 끝에서는 값을 그대로 둔다. 길이가 1이 아닌 법선을 부르는 쪽이 넣었을 수 있다.
    if (weights[nearest] == 1.0) {
        CopyComponents(target, sources[nearest]);
        return;
    }

    if (blend_ != MeshOverlayBlend::Linear) {
        const float* fallback = MutableComponents(sources[nearest]);
        const double length =
            math::Sqrt(mixed[0] * mixed[0] + mixed[1] * mixed[1] + mixed[2] * mixed[2]);
        for (uint32 component = 0; component < 3; ++component) {
            mixed[component] = length > MinDirectionLength ? mixed[component] / length
                                                           : double{fallback[component]};
        }

        mixed[3] = blend_ == MeshOverlayBlend::Tangent ? double{fallback[3]} : 0.0;
    }

    for (uint32 component = 0; component < componentCount_; ++component) {
        MutableComponents(target)[component] = static_cast<float>(mixed[component]);
    }
}

} // namespace rocks
