#include "DynamicMeshStorage.h"

#include <Core/Math/MathUtility.h>
#include <DynamicMesh/DynamicMesh.h>
#include <DynamicMesh/MeshOverlay.h>

namespace rocks {

namespace {

// 섞은 방향의 길이가 섞기 전 길이의 이 비율보다 짧으면 방향이 없는 것으로 본다. 반대 방향의 두 값을
// float로 따로 구하면 6e-8쯤 어긋나므로 그보다 넉넉히 크다.
constexpr double MinDirectionRatio = 1.0e-6;

template <typename Component>
double DirectionLength(const Component* components) noexcept {
    const double x = components[0];
    const double y = components[1];
    const double z = components[2];
    return math::Sqrt(x * x + y * y + z * z);
}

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

MeshEditStatus MeshOverlayBase::ReserveElementIds(usize limit) noexcept {
    const MeshEditStatus reserved = detail::ReserveIds(elements_, limit);
    return reserved == MeshEditStatus::Ok ? ReserveElements(0) : reserved;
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
    // 없어질 정점의 둘레만 돈다. keep에 삼각형이 아주 많아도 비용이 늘지 않는다.
    for (const uint32 triangle : mesh_->VertexTriangles(remove)) {
        const uint32 element = ElementAt(triangle, remove);
        if (element == InvalidMeshId) {
            continue;
        }

        // 접기에서 없어질 삼각형은 잠시 한 원소를 두 코너에 쓴다. 곧 OnRemoveTriangle이 뗀다.
        if (from.Contains(element)) {
            const uint32 slot = corners_.Get(triangle).IndexOf(element);
            ReplaceCorner(triangle, slot, to[from[0] == element ? 0 : 1]);
        } else {
            elements_[element].vertex = keep;
        }
    }
}

void MeshOverlayBase::OnSplitVertex(uint32 vertex, uint32 newVertex) noexcept {
    // 옮긴 삼각형을 세 번 돈다. 원소마다 둘레를 다시 훑지 않으므로 비용이 삼각형 수에 비례한다.
    // 먼저 옮긴 만큼 쓰임을 뺀다. 0이 된 원소는 남은 쪽이 쓰지 않는다.
    const auto slotOf = [&](uint32 triangle) noexcept {
        return mesh_->TriangleVertices(triangle).IndexOf(newVertex);
    };
    for (const uint32 triangle : mesh_->VertexTriangles(newVertex)) {
        if (IsTriangleSet(triangle)) {
            --elements_[corners_.Get(triangle)[slotOf(triangle)]].useCount;
        }
    }

    // 쓰는 삼각형이 모두 옮겨졌으면 원소도 옮기고, 아니면 옮겨진 쪽에 하나를 새로 만든다.
    for (const uint32 triangle : mesh_->VertexTriangles(newVertex)) {
        if (!IsTriangleSet(triangle)) {
            continue;
        }

        MeshIndexTriple corners = corners_.Get(triangle);
        uint32& corner = corners[slotOf(triangle)];
        Element& element = elements_[corner];
        if (element.useCount == 0) {
            element.vertex = newVertex;
        }

        if (element.vertex == vertex) {
            if (element.link == InvalidMeshId) {
                const uint32 copy = AddReservedElement(newVertex);
                CopyComponents(copy, corner);
                elements_[corner].link = copy;
                elements_[copy].link = corner;
            }

            corner = elements_[corner].link;
            corners_.Set(triangle, corners);
        }

        ++elements_[corner].useCount;
    }

    for (const uint32 triangle : mesh_->VertexTriangles(newVertex)) {
        if (IsTriangleSet(triangle)) {
            uint32& link = elements_[corners_.Get(triangle)[slotOf(triangle)]].link;
            if (link != InvalidMeshId) {
                elements_[link].link = InvalidMeshId;
                link = InvalidMeshId;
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
    return ReserveElementIds(usize{ElementIdLimit()} + other.ElementIdLimit());
}

void MeshOverlayBase::OnAppend(const MeshOverlayBase& other, uint32 vertexStart,
                               uint32 triangleStart, uint32 triangleLimit) noexcept {
    // other가 이 층일 수 있으므로 끝을 먼저 읽는다.
    const uint32 start = ElementIdLimit();
    const uint32 limit = other.ElementIdLimit();
    // 정점이 없는 메시에도 쓰지 않는 원소가 있을 수 있다.
    version_ += limit != 0 ? 1 : 0;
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
        double unmixed = 0.0;
        for (usize index = 0; index < sources.Size(); ++index) {
            unmixed += DirectionLength(MutableComponents(sources[index])) * weights[index];
        }

        const double length = DirectionLength(mixed);
        const bool hasDirection = length > unmixed * MinDirectionRatio;
        for (uint32 component = 0; component < 3; ++component) {
            mixed[component] =
                hasDirection ? mixed[component] / length : double{fallback[component]};
        }

        mixed[3] = blend_ == MeshOverlayBlend::Tangent ? double{fallback[3]} : 0.0;
    }

    for (uint32 component = 0; component < componentCount_; ++component) {
        MutableComponents(target)[component] = static_cast<float>(mixed[component]);
    }
}

} // namespace rocks
