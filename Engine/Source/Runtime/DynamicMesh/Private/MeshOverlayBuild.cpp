#include "DynamicMeshStorage.h"

#include <Core/Move.h>
#include <DynamicMesh/DynamicMesh.h>

namespace rocks {

namespace {

// SplitBowties가 새 원소로 옮길 코너다.
struct BowtieCorner {
    uint32 triangle = InvalidMeshId;
    uint32 element = InvalidMeshId;
    // 같은 값이면 같은 새 원소다. 0부터 이어진다.
    uint32 group = 0;
};

// 부채꼴 하나에서 같은 원소가 이어진 구간을 돈다. visit(first, count)의 first는 부채꼴 안의
// 자리이고, 닫힌 부채꼴에서는 끝을 넘어 처음으로 이어진다.
template <typename ElementOf, typename Visit>
Result<void> ForEachRun(const MeshFan& fan, const ElementOf& elementOf, Visit&& visit) noexcept {
    // 닫힌 부채꼴은 원소가 바뀌는 자리에서 시작해야 한 구간이 둘로 나뉘지 않는다.
    uint32 start = 0;
    while (fan.closed && start < fan.count &&
           elementOf(start) == elementOf((start + fan.count - 1) % fan.count)) {
        ++start;
    }

    start = start == fan.count ? 0 : start;
    for (uint32 step = 0; step < fan.count;) {
        uint32 count = 1;
        while (step + count < fan.count && elementOf((start + step + count) % fan.count) ==
                                               elementOf((start + step) % fan.count)) {
            ++count;
        }

        if (auto visited = visit(start + step, count); !visited) {
            return visited;
        }

        step += count;
    }

    return Result<void>::Success();
}

} // namespace

Result<void> MeshOverlayBase::CreatePerVertex() noexcept {
    Allocator& allocator = elements_.GetAllocator();
    MeshOverlayBase built(allocator, componentCount_, blend_);
    if (auto reserved = built.ReserveTriangles(triangleCapacity_); !reserved) {
        return reserved;
    }

    Array<uint32> byVertex(allocator);
    if (auto resized = byVertex.TryResize(mesh_->VertexIdLimit()); !resized) {
        return resized;
    }

    uint32 count = 0;
    for (const uint32 vertex : mesh_->Vertices()) {
        count += mesh_->VertexTriangleCount(vertex) != 0 ? 1 : 0;
    }

    if (const MeshEditStatus reserved = built.ReserveElements(count);
        reserved != MeshEditStatus::Ok) {
        return detail::ToResult(reserved);
    }

    for (const uint32 vertex : mesh_->Vertices()) {
        if (mesh_->VertexTriangleCount(vertex) != 0) {
            byVertex[vertex] = built.AddReservedElement(vertex);
        }
    }

    for (const uint32 triangle : mesh_->Triangles()) {
        MeshIndexTriple corners = mesh_->TriangleVertices(triangle);
        for (uint32& corner : corners.ids) {
            corner = byVertex[corner];
            ++built.elements_[corner].useCount;
        }

        built.corners_.Set(triangle, corners);
    }

    Adopt(built);
    return Result<void>::Success();
}

Result<void> MeshOverlayBase::CreateFromCorners(Span<const uint32> groups,
                                                uint32 groupCount) noexcept {
    const uint32 limit = mesh_->TriangleIdLimit();
    if (groups.Size() != usize{limit} * 3 || groupCount > groups.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    MeshOverlayBase built(elements_.GetAllocator(), componentCount_, blend_);
    if (auto reserved = built.ReserveTriangles(triangleCapacity_); !reserved) {
        return reserved;
    }

    if (const MeshEditStatus reserved = built.ReserveElements(groupCount);
        reserved != MeshEditStatus::Ok) {
        return detail::ToResult(reserved);
    }

    for (uint32 group = 0; group < groupCount; ++group) {
        (void)built.AddReservedElement(InvalidMeshId);
    }

    for (uint32 triangle = 0; triangle < limit; ++triangle) {
        const usize first = usize{triangle} * 3;
        const MeshIndexTriple corners{{groups[first], groups[first + 1], groups[first + 2]}};
        if (corners == MeshIndexTriple{}) {
            continue;
        }

        if (!mesh_->IsTriangle(triangle)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        const MeshIndexTriple vertices = mesh_->TriangleVertices(triangle);
        for (uint32 corner = 0; corner < 3; ++corner) {
            if (corners[corner] >= groupCount) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            Element& element = built.elements_[corners[corner]];
            if (element.vertex != InvalidMeshId && element.vertex != vertices[corner]) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            element.vertex = vertices[corner];
            ++element.useCount;
        }

        built.corners_.Set(triangle, corners);
    }

    for (const Element& element : built.elements_) {
        if (element.useCount == 0) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    Adopt(built);
    return Result<void>::Success();
}

Result<void> MeshOverlayBase::CreateShared(const void* context, ShareTest canShare) noexcept {
    Allocator& allocator = elements_.GetAllocator();
    MeshOverlayBase built(allocator, componentCount_, blend_);
    if (auto reserved = built.ReserveTriangles(triangleCapacity_); !reserved) {
        return reserved;
    }

    Array<uint32> triangles(allocator);
    Array<MeshFan> fans(allocator);
    for (const uint32 vertex : mesh_->Vertices()) {
        if (auto walked = mesh_->VertexFans(vertex, triangles, fans); !walked) {
            return walked;
        }

        if (const MeshEditStatus reserved =
                built.ReserveElements(static_cast<uint32>(triangles.Size()));
            reserved != MeshEditStatus::Ok) {
            return detail::ToResult(reserved);
        }

        for (const MeshFan& fan : fans) {
            const auto put = [&](uint32 step, uint32 element) noexcept {
                const uint32 triangle = triangles[fan.first + step];
                MeshIndexTriple corners = built.corners_.Get(triangle);
                corners[mesh_->TriangleVertices(triangle).IndexOf(vertex)] = element;
                built.corners_.Set(triangle, corners);
                ++built.elements_[element].useCount;
            };
            const auto share = [&](uint32 first, uint32 second) noexcept {
                return canShare(context, vertex, triangles[fan.first + first],
                                triangles[fan.first + second]);
            };
            // 닫힌 부채꼴이 한 바퀴 이어지지 않으면 끊긴 자리 다음에서 시작한다. 그러면 마지막
            // 묶음이 첫 묶음과 만나지 않는다.
            uint32 start = 0;
            while (fan.closed && start < fan.count &&
                   share((start + fan.count - 1) % fan.count, start)) {
                ++start;
            }

            start = start == fan.count ? 0 : start;
            uint32 element = InvalidMeshId;
            for (uint32 step = 0; step < fan.count; ++step) {
                const uint32 current = (start + step) % fan.count;
                if (step == 0 || !share((current + fan.count - 1) % fan.count, current)) {
                    element = built.AddReservedElement(vertex);
                }

                put(current, element);
            }
        }
    }

    Adopt(built);
    return Result<void>::Success();
}

Result<void> MeshOverlayBase::SplitBowties() noexcept {
    Allocator& allocator = elements_.GetAllocator();
    Array<uint32> triangles(allocator);
    Array<MeshFan> fans(allocator);
    // 원소는 정점 하나에만 속하므로 정점마다 비우지 않아도 된다.
    Array<bool> seen(allocator);
    if (auto resized = seen.TryResize(ElementIdLimit()); !resized) {
        return resized;
    }

    Array<BowtieCorner> moved(allocator);
    uint32 groups = 0;
    for (const uint32 vertex : mesh_->Vertices()) {
        if (auto walked = mesh_->VertexFans(vertex, triangles, fans); !walked) {
            return walked;
        }

        for (const MeshFan& fan : fans) {
            const auto elementOf = [&](uint32 step) noexcept {
                return ElementAt(triangles[fan.first + step], vertex);
            };
            auto walked = ForEachRun(
                fan, elementOf, [&](uint32 first, uint32 count) noexcept -> Result<void> {
                    const uint32 element = elementOf(first % fan.count);
                    if (element == InvalidMeshId) {
                        return Result<void>::Success();
                    }

                    // 처음 나온 구간은 원소를 그대로 쓴다.
                    if (!seen[element]) {
                        seen[element] = true;
                        return Result<void>::Success();
                    }

                    for (uint32 step = 0; step < count; ++step) {
                        const uint32 triangle = triangles[fan.first + (first + step) % fan.count];
                        auto added = moved.TryPushBack(BowtieCorner{triangle, element, groups});
                        if (!added) {
                            return Result<void>::Failure(added.Error());
                        }
                    }

                    ++groups;
                    return Result<void>::Success();
                });
            if (!walked) {
                return walked;
            }
        }
    }

    if (const MeshEditStatus reserved = ReserveElements(groups); reserved != MeshEditStatus::Ok) {
        return detail::ToResult(reserved);
    }

    uint32 element = InvalidMeshId;
    for (usize index = 0; index < moved.Size(); ++index) {
        const BowtieCorner& corner = moved[index];
        if (index == 0 || corner.group != moved[index - 1].group) {
            element = AddReservedElement(elements_[corner.element].vertex);
            CopyComponents(element, corner.element);
        }

        ReplaceCorner(corner.triangle, corners_.Get(corner.triangle).IndexOf(corner.element),
                      element);
    }

    version_ += groups != 0 ? 1 : 0;
    return Result<void>::Success();
}

void MeshOverlayBase::Adopt(MeshOverlayBase& built) noexcept {
    elements_ = Move(built.elements_);
    components_ = Move(built.components_);
    corners_ = Move(built.corners_);
    for (float& component : components_) {
        component = 0.0f;
    }

    ++version_;
}

} // namespace rocks
