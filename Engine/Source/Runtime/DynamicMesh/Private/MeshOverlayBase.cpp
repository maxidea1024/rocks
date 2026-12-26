#include "DynamicMeshStorage.h"

#include <Core/Algorithms.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <DynamicMesh/DynamicMesh.h>
#include <DynamicMesh/MeshOverlay.h>

namespace rocks {

MeshOverlayBase::MeshOverlayBase(Allocator& allocator, uint32 componentCount,
                                 MeshOverlayBlend blend) noexcept
    : elements_(allocator), components_(allocator), corners_(allocator),
      componentCount_(componentCount), blend_(blend) {
}

uint32 MeshOverlayBase::RemoveUnusedElements() noexcept {
    uint32 removed = 0;
    for (uint32 element = 0; element < ElementIdLimit(); ++element) {
        if (IsElement(element) && elements_[element].useCount == 0) {
            detail::RemoveExisting(elements_, element);
            ++removed;
        }
    }

    version_ += removed != 0 ? 1 : 0;
    return removed;
}

uint32 MeshOverlayBase::ElementAt(uint32 triangle, uint32 vertex) const noexcept {
    const MeshIndexTriple corners = corners_.Get(triangle);
    if (corners[0] == InvalidMeshId || vertex == InvalidMeshId) {
        return InvalidMeshId;
    }

    const uint32 slot = SlotOf(corners, vertex);
    return slot == 3 ? InvalidMeshId : corners[slot];
}

MeshEditStatus MeshOverlayBase::SetTriangle(uint32 triangle,
                                            const MeshIndexTriple& elements) noexcept {
    if (!mesh_->IsTriangle(triangle)) {
        return MeshEditStatus::NotATriangle;
    }

    const MeshIndexTriple vertices = mesh_->TriangleVertices(triangle);
    for (uint32 corner = 0; corner < 3; ++corner) {
        const uint32 element = elements[corner];
        if (!IsElement(element)) {
            return MeshEditStatus::NotAnElement;
        }

        const uint32 owner = elements_[element].vertex;
        if ((owner != InvalidMeshId && owner != vertices[corner]) ||
            element == elements[(corner + 1) % 3]) {
            return MeshEditStatus::ElementOfOtherVertex;
        }
    }

    // 같은 원소를 다시 쓸 수 있으므로 새 원소를 먼저 센다.
    const MeshIndexTriple before = corners_.Get(triangle);
    for (uint32 corner = 0; corner < 3; ++corner) {
        elements_[elements[corner]].vertex = vertices[corner];
        ++elements_[elements[corner]].useCount;
    }

    corners_.Set(triangle, elements);
    if (before[0] != InvalidMeshId) {
        for (const uint32 element : before.ids) {
            Release(element);
        }
    }

    ++version_;
    return MeshEditStatus::Ok;
}

MeshEditStatus MeshOverlayBase::UnsetTriangle(uint32 triangle) noexcept {
    if (!mesh_->IsTriangle(triangle)) {
        return MeshEditStatus::NotATriangle;
    }

    if (IsTriangleSet(triangle)) {
        OnRemoveTriangle(triangle);
        ++version_;
    }

    return MeshEditStatus::Ok;
}

void MeshOverlayBase::Clear() noexcept {
    elements_.Clear();
    corners_.Clear();
    ++version_;
}

bool MeshOverlayBase::IsSeamEdge(uint32 edge) const noexcept {
    const MeshIndexPair sides = mesh_->EdgeTriangles(edge);
    if (sides[1] == InvalidMeshId) {
        return false;
    }

    const bool firstSet = IsTriangleSet(sides[0]);
    if (firstSet != IsTriangleSet(sides[1])) {
        return true;
    }

    if (!firstSet) {
        return false;
    }

    bool sameFirst = false;
    bool sameSecond = false;
    CompareSides(edge, sameFirst, sameSecond);
    return !sameFirst || !sameSecond;
}

bool MeshOverlayBase::IsSeamEndEdge(uint32 edge) const noexcept {
    const MeshIndexPair sides = mesh_->EdgeTriangles(edge);
    if (sides[1] == InvalidMeshId || !IsTriangleSet(sides[0]) || !IsTriangleSet(sides[1])) {
        return false;
    }

    bool sameFirst = false;
    bool sameSecond = false;
    CompareSides(edge, sameFirst, sameSecond);
    return sameFirst != sameSecond;
}

bool MeshOverlayBase::IsSeamVertex(uint32 vertex) const noexcept {
    uint32 found = InvalidMeshId;
    for (const uint32 triangle : mesh_->VertexTriangles(vertex)) {
        const uint32 element = ElementAt(triangle, vertex);
        if (element != InvalidMeshId && found != InvalidMeshId && element != found) {
            return true;
        }

        found = element != InvalidMeshId ? element : found;
    }

    for (const uint32 edge : mesh_->VertexEdges(vertex)) {
        if (IsSeamEdge(edge)) {
            return true;
        }
    }

    return false;
}

Result<void> MeshOverlayBase::VertexElements(uint32 vertex,
                                             Array<uint32>& elements) const noexcept {
    elements.Clear();
    for (const uint32 triangle : mesh_->VertexTriangles(vertex)) {
        const uint32 element = ElementAt(triangle, vertex);
        if (element == InvalidMeshId) {
            continue;
        }

        if (auto added = elements.TryPushBack(element); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    algo::Sort(elements.View());
    usize kept = 0;
    for (const uint32 element : elements) {
        if (kept == 0 || elements[kept - 1] != element) {
            elements[kept++] = element;
        }
    }

    return elements.TryResize(kept);
}

MeshEditStatus MeshOverlayBase::SplitElement(uint32 element, Span<const uint32> triangles,
                                             uint32& created) noexcept {
    if (!IsElement(element)) {
        return MeshEditStatus::NotAnElement;
    }

    if (triangles.IsEmpty()) {
        return MeshEditStatus::InvalidValue;
    }

    for (const uint32 triangle : triangles) {
        if (!mesh_->IsTriangle(triangle)) {
            return MeshEditStatus::NotATriangle;
        }

        if (!corners_.Get(triangle).Contains(element)) {
            return MeshEditStatus::InvalidValue;
        }
    }

    if (const MeshEditStatus reserved = ReserveElements(1); reserved != MeshEditStatus::Ok) {
        return reserved;
    }

    const uint32 added = AddReservedElement(elements_[element].vertex);
    CopyComponents(added, element);
    for (const uint32 triangle : triangles) {
        // 두 번 준 삼각형은 이미 옮겼다.
        if (const uint32 slot = corners_.Get(triangle).IndexOf(element); slot != 3) {
            ReplaceCorner(triangle, slot, added);
        }
    }

    ++version_;
    created = added;
    return MeshEditStatus::Ok;
}

MeshEditStatus MeshOverlayBase::MergeElements(uint32 keep, uint32 remove) noexcept {
    if (!IsElement(keep) || !IsElement(remove)) {
        return MeshEditStatus::NotAnElement;
    }

    if (keep == remove) {
        return MeshEditStatus::InvalidValue;
    }

    const uint32 vertex = elements_[remove].vertex;
    if (vertex == InvalidMeshId || elements_[keep].vertex != vertex) {
        return MeshEditStatus::ElementOfOtherVertex;
    }

    for (const uint32 triangle : mesh_->VertexTriangles(vertex)) {
        if (const uint32 slot = corners_.Get(triangle).IndexOf(remove); slot != 3) {
            ReplaceCorner(triangle, slot, keep);
        }
    }

    ++version_;
    return MeshEditStatus::Ok;
}

const float* MeshOverlayBase::Components(uint32 element) const noexcept {
    ROCKS_ASSERT(IsElement(element));
    return components_.Data() + usize{element} * componentCount_;
}

float* MeshOverlayBase::MutableComponents(uint32 element) noexcept {
    return components_.Data() + usize{element} * componentCount_;
}

Result<uint32> MeshOverlayBase::AddComponents(const float* values) noexcept {
    for (uint32 component = 0; component < componentCount_; ++component) {
        if (!math::IsFinite(values[component])) {
            return Result<uint32>::Failure(ErrorCode::InvalidArgument);
        }
    }

    if (const MeshEditStatus reserved = ReserveElements(1); reserved != MeshEditStatus::Ok) {
        return Result<uint32>::Failure(ToErrorCode(reserved));
    }

    const uint32 element = AddReservedElement(InvalidMeshId);
    (void)SetComponents(element, values);
    return Result<uint32>::Success(element);
}

MeshEditStatus MeshOverlayBase::SetComponents(uint32 element, const float* values) noexcept {
    if (!IsElement(element)) {
        return MeshEditStatus::NotAnElement;
    }

    for (uint32 component = 0; component < componentCount_; ++component) {
        if (!math::IsFinite(values[component])) {
            return MeshEditStatus::InvalidValue;
        }
    }

    float* target = MutableComponents(element);
    for (uint32 component = 0; component < componentCount_; ++component) {
        target[component] = values[component];
    }

    ++version_;
    return MeshEditStatus::Ok;
}

void MeshOverlayBase::CompareSides(uint32 edge, bool& sameFirst, bool& sameSecond) const noexcept {
    const MeshIndexPair ends = mesh_->EdgeVertices(edge);
    const MeshIndexPair sides = mesh_->EdgeTriangles(edge);
    sameFirst = ElementAt(sides[0], ends[0]) == ElementAt(sides[1], ends[0]);
    sameSecond = ElementAt(sides[0], ends[1]) == ElementAt(sides[1], ends[1]);
}

uint32 MeshOverlayBase::SlotOf(const MeshIndexTriple& corners, uint32 vertex) const noexcept {
    uint32 slot = 0;
    while (slot < 3 && elements_[corners[slot]].vertex != vertex) {
        ++slot;
    }

    return slot;
}

uint32 MeshOverlayBase::AddReservedElement(uint32 vertex) noexcept {
    return detail::AddReserved(elements_, Element{vertex, 0});
}

void MeshOverlayBase::ReplaceCorner(uint32 triangle, uint32 slot, uint32 element) noexcept {
    MeshIndexTriple corners = corners_.Get(triangle);
    const uint32 before = corners[slot];
    corners[slot] = element;
    corners_.Set(triangle, corners);
    ++elements_[element].useCount;
    Release(before);
}

void MeshOverlayBase::Release(uint32 element) noexcept {
    Element& item = elements_[element];
    --item.useCount;
    if (item.useCount == 0) {
        detail::RemoveExisting(elements_, element);
    }
}

void MeshOverlayBase::CopyComponents(uint32 target, uint32 source) noexcept {
    for (uint32 component = 0; component < componentCount_; ++component) {
        MutableComponents(target)[component] = MutableComponents(source)[component];
    }
}

} // namespace rocks
